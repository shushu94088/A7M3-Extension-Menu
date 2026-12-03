#!/usr/bin/env python3
"""gen_lut_m3.py - 用户自定义 LUT（.cube）→ A7M3 4.04 机内色彩表束

原理（移植 refs/Sony_A7M3/research/native_fl.py 的 build_table 逐节点算法；
.docs 见 a7m3/A7M3-Astra/docs/39_lut_mechanics.md §4.2）：
  机内 5×9×9 三平面表的每个节点 = 网格坐标 + 修正码（[-64,63]）。
  1. 修正码展开 → 假设显示模型 Y/CbCr → RGB；
  2. 对 RGB 施加用户 .cube LUT（三线性插值）；
  3. 取增量（strength × (cube(rgb) − rgb)），逆变换回修正码增量（经 Codec 非线性压缩）；
  4. 限幅 MAX_DELTA + 端点保护 + 拍摄表 cap_level 边界检查；65B 尾逐字节不变。

输入：--originals originals.bin（m3_lut 插件从机身导出的 3×1280 原厂表）
     --cube look.cube（Adobe Cube 1.0，N³ 三线性，红最快）
输出：--out candidate.bin（3×1280 表束：预览 / 拍摄AdobeRGB / 拍摄sRGB）
自检：--selftest（恒等 cube 应逐字节 = 原厂；反相 cube 应零越界）

注意：Y/CbCr↔RGB 是实验性显示模型（非实测 ISP）；颜色精确匹配不承诺。
"""
import argparse
import struct
import sys
from pathlib import Path

CODEC_PATH = Path(__file__).resolve().parent / 'codec_tables.bin'
LUT_BYTES = 1280
NODES = 1215
MAX_DELTA = (8, 12, 12)


class Codec:
    def __init__(self, data):
        assert len(data) == 129 * 2 + 513, 'codec length'
        self.expansion = struct.unpack('<129H', data[:258])
        self.compression = data[258:]
        assert self.expansion[0] == self.compression[0] == 0
        assert self.expansion[-1] == 512 and self.compression[-1] == 128
        assert all(a <= b for a, b in zip(self.expansion, self.expansion[1:]))
        assert all(a <= b for a, b in zip(self.compression, self.compression[1:]))

    def expand(self, v):
        return (-1 if v < 0 else 1) * self.expansion[min(abs(v), 128)]

    def compress(self, v):
        return (-1 if v < 0 else 1) * self.compression[min(abs(v), 512)]


def bounded(v, lo, hi):
    return min(hi, max(lo, v))


def cap_level_code(raw, level):
    signed = raw if raw < 128 else raw - 256
    packed = (signed if level == 8 else signed * level // 8) & 127
    return packed if packed < 64 else packed - 128


def load_cube(path):
    """Adobe Cube 1.0：LUT_3D_SIZE N + N³ 行 'R G B'（红最快）；DOMAIN 可选。"""
    size = 0
    dom_min = (0.0, 0.0, 0.0)
    dom_max = (1.0, 1.0, 1.0)
    vals = []
    for line in Path(path).read_text(encoding='utf-8', errors='replace').splitlines():
        s = line.strip()
        if not s or s.startswith('#') or s.startswith('TITLE'):
            continue
        up = s.upper()
        if up.startswith('LUT_3D_SIZE'):
            size = int(s.split()[-1])
        elif up.startswith('LUT_1D_SIZE'):
            raise SystemExit('1D LUT not supported')
        elif up.startswith('DOMAIN_MIN'):
            dom_min = tuple(float(x) for x in s.split()[1:4])
        elif up.startswith('DOMAIN_MAX'):
            dom_max = tuple(float(x) for x in s.split()[1:4])
        else:
            parts = s.split()
            if len(parts) >= 3:
                try:
                    vals.append((float(parts[0]), float(parts[1]), float(parts[2])))
                except ValueError:
                    continue
    assert 2 <= size <= 65, f'bad LUT_3D_SIZE {size}'
    assert len(vals) == size ** 3, f'expected {size**3} entries, got {len(vals)}'
    return size, dom_min, dom_max, vals


def cube_lookup(size, dom_min, dom_max, vals, rgb):
    """三线性插值；rgb 各分量在 [0,1]（域外钳位）。"""
    def norm(v, lo, hi):
        return 0.0 if hi <= lo else (v - lo) / (hi - lo)
    x = bounded(norm(rgb[0], dom_min[0], dom_max[0]), 0.0, 1.0) * (size - 1)
    y = bounded(norm(rgb[1], dom_min[1], dom_max[1]), 0.0, 1.0) * (size - 1)
    z = bounded(norm(rgb[2], dom_min[2], dom_max[2]), 0.0, 1.0) * (size - 1)
    x0, y0, z0 = int(x), int(y), int(z)
    x1, y1, z1 = min(x0 + 1, size - 1), min(y0 + 1, size - 1), min(z0 + 1, size - 1)
    fx, fy, fz = x - x0, y - y0, z - z0

    def at(i, j, k):
        return vals[(k * size + j) * size + i]

    out = []
    for ch in range(3):
        c00 = at(x0, y0, z0)[ch] * (1 - fz) + at(x0, y0, z1)[ch] * fz
        c01 = at(x0, y1, z0)[ch] * (1 - fz) + at(x0, y1, z1)[ch] * fz
        c10 = at(x1, y0, z0)[ch] * (1 - fz) + at(x1, y0, z1)[ch] * fz
        c11 = at(x1, y1, z0)[ch] * (1 - fz) + at(x1, y1, z1)[ch] * fz
        c0 = c00 * (1 - fy) + c01 * fy
        c1 = c10 * (1 - fy) + c11 * fy
        out.append(c0 * (1 - fx) + c1 * fx)
    return out


def build_table(original, codec, cube, strength, capture_table=None, max_delta=MAX_DELTA):
    assert len(original) == LUT_BYTES
    packed7 = capture_table == 2
    sign, wrap = (64, 128) if packed7 else (128, 256)
    src = original[:NODES]
    if packed7:
        assert all(x < wrap for x in src), 'CAP source must use seven-bit nodes'
    old = [x if x < sign else x - wrap for x in src]
    assert all(-64 <= x <= 63 for x in old), 'source node range'
    if strength == 0:
        return original
    out = bytearray(original)
    size, dmin, dmax, vals = cube
    for a in range(5):
        for b in range(9):
            for c in range(9):
                i = a * 81 + b * 9 + c
                base = [old[i + p * 405] for p in range(3)]
                y = bounded(a * 64 + base[0], 0, 256) / 256
                cb_code = bounded((b - 4) * 32 + (base[1] * 3 // 4), -128, 128)
                cr_code = bounded((c - 4) * 32 + (base[2] * 3 // 4), -128, 128)
                cb, cr = codec.expand(cb_code) / 1024, codec.expand(cr_code) / 1024
                rgb = (y + 1.5748 * cr, y - .187324 * cb - .468124 * cr, y + 1.8556 * cb)
                clipped = tuple(bounded(v, 0, 1) for v in rgb)
                look = cube_lookup(size, dmin, dmax, vals, clipped)
                dr, dg, db = (strength * (v - u) for u, v in zip(clipped, look))
                if abs(dr) < 1e-9 and abs(dg) < 1e-9 and abs(db) < 1e-9:
                    continue   # 恒等/零强度：不触碰节点（绕过 Codec 量化噪声）
                dy = .2126 * dr + .7152 * dg + .0722 * db
                next_cb = codec.compress(round((cb + (db - dy) / 1.8556) * 1024))
                next_cr = codec.compress(round((cr + (dr - dy) / 1.5748) * 1024))
                delta = (round(dy * 256), round((next_cb - cb_code) * 4 / 3), round((next_cr - cr_code) * 4 / 3))
                for plane in range(3):
                    step = bounded(delta[plane], -max_delta[plane], max_delta[plane])
                    value = bounded(base[plane] + step, -64, 63)
                    if plane == 0:
                        lo, hi = max(-64, -a * 64), min(63, 256 - a * 64)
                        if capture_table is not None:
                            lo, hi = min(lo, base[plane]), max(hi, base[plane])
                        value = bounded(value, lo, hi)
                    at = i + plane * 405
                    encoded = value & (wrap - 1)
                    if capture_table is not None and any(
                        abs(cap_level_code(encoded, lv) - cap_level_code(original[at], lv)) > max_delta[plane]
                        for lv in range(1, 8)):
                        encoded = original[at]
                    out[at] = encoded
    assert out[NODES:] == original[NODES:], 'tail changed'
    return bytes(out)


def selftest(codec):
    ident = (2, (0.0,) * 3, (1.0,) * 3, [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0),
             (0.0, 1.0, 0.0), (1.0, 1.0, 0.0), (0.0, 0.0, 1.0), (1.0, 0.0, 1.0),
             (0.0, 1.0, 1.0), (1.0, 1.0, 1.0)])   # 恒等 2³
    inv = (2, (0.0,) * 3, (1.0,) * 3, [(1 - c[0], 1 - c[1], 1 - c[2]) for c in ident[3]])
    for cap in (None, 1, 2):
        wrapmask = 127 if cap == 2 else 255
        orig = bytearray()
        for i in range(NODES):
            v = ((i * 7) % 128) - 64            # [-64,63]
            if i < 405:                          # 平面 0：尊重亮度端点域（真实原厂表满足）
                a = i // 81
                lo, hi = max(-64, -a * 64), min(63, 256 - a * 64)
                v = min(hi, max(lo, v))
            orig.append(v & wrapmask)            # 按各表编码存储
        orig += bytes(LUT_BYTES - NODES)         # 尾 65B 零
        orig = bytes(orig)
        for name, cube in (('identity', ident), ('invert', inv)):
            t = build_table(orig, codec, cube, 1.0, capture_table=cap)
            assert t[NODES:] == orig[NODES:], 'tail must be byte-identical'
            if name == 'identity':
                assert t == orig, 'identity must be byte-identical'
            # 反相：各平面增量不得超过 max_delta（编码域差）
            sign, wrap = (64, 128) if cap == 2 else (128, 256)
            for p, md in enumerate(MAX_DELTA):
                for i in range(405):
                    x = t[i + p * 405]; y = orig[i + p * 405]
                    xs = x if x < sign else x - wrap
                    ys = y if y < sign else y - wrap
                    assert abs(xs - ys) <= md, f'delta budget plane {p}'
    print('SELFTEST PASS')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--originals', type=Path, help='m3_lut 导出的 originals.bin（3×1280）')
    ap.add_argument('--cube', type=Path, help='用户 .cube LUT')
    ap.add_argument('--strength', type=float, default=1.0)
    ap.add_argument('--max-delta', default='8,12,12')
    ap.add_argument('--out', type=Path, default=Path('candidate.bin'))
    ap.add_argument('--selftest', action='store_true')
    args = ap.parse_args()

    codec = Codec(CODEC_PATH.read_bytes())
    if args.selftest:
        selftest(codec)
        return
    assert args.originals and args.cube, '--originals 与 --cube 必需'
    raw = args.originals.read_bytes()
    assert len(raw) >= 3 * LUT_BYTES, 'originals.bin 应为 3×1280'
    cube = load_cube(args.cube)
    md = tuple(int(x) for x in args.max_delta.split(','))
    assert len(md) == 3

    bundle = bytearray()
    names = ('preview', 'capture-adobe', 'capture-srgb')
    for t in range(3):
        original = raw[t * LUT_BYTES:(t + 1) * LUT_BYTES]
        changed = build_table(original, codec, cube, args.strength,
                              capture_table=(t if t else None), max_delta=md)
        diff = sum(1 for a, b in zip(changed, original) if a != b)
        print(f'[{names[t]}] changed {diff} bytes')
        bundle += changed
    args.out.write_bytes(bytes(bundle))
    print(f'wrote {args.out} ({len(bundle)} bytes) — 上传 /tmp/jiritsu/luts/<名字>.bin 由 m3_lut 应用')


if __name__ == '__main__':
    main()
