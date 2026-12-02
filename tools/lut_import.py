#!/usr/bin/env python3
"""lut_import.py - 自定义 LUT 一键导入（A7M3 纯 RAM 拓展菜单配套）

用法：
  python lut_import.py 你的LUT.cube [--name 表名] [--strength 0..1] [--max-delta 8,12,12] [--no-apply]

流程：
  1. 连接相机，确保 originals.bin（真机原厂表）在本地 tools/；
     不存在则从相机 /tmp/jiritsu/luts/originals.bin 自动取回；
  2. .cube → 机内 5×9×9 三平面表束（gen_lut_m3.py 算法，尾部 65B 原样保留）；
  3. 上传到相机 /tmp/jiritsu/luts/<表名>.bin；
  4. 默认立即应用（写 lut_cmd），并写入选择记忆（下次注入自动重放）。
"""
import argparse
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win')))
os.environ.setdefault('PMCA_ROOT', os.path.join(os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win')), 'Sony-PMCA-RE-master'))

import gen_lut_m3 as G  # noqa: E402


def wfile(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('cube', type=Path, help='.cube 文件（3D LUT）')
    ap.add_argument('--name', default=None, help='表名（默认取 cube 文件名）')
    ap.add_argument('--strength', type=float, default=1.0)
    ap.add_argument('--max-delta', default='8,12,12')
    ap.add_argument('--no-apply', action='store_true', help='只上传不应用')
    args = ap.parse_args()

    cube_path = args.cube.expanduser().resolve()
    if not cube_path.exists():
        print('X 找不到 .cube 文件:', cube_path)
        sys.exit(1)
    name = (args.name or cube_path.stem).strip() or 'custom'
    name = ''.join(c for c in name if c.isalnum() or c in '-_')[:24] or 'custom'
    bin_name = name + '.bin'

    # 1. 原厂基线
    orig_local = HERE / 'originals.bin'
    print('[1/4] 连接相机 ...')
    import usb.backend.libusb0  # noqa: E402
    import jiritsu_lib as jl  # noqa: E402
    jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()
    j = _robust_connect(jl)
    if not j:
        print('X 相机未连接（USB 连接后重试）')
        sys.exit(1)
    try:
        if orig_local.exists() and orig_local.stat().st_size == 3840:
            print('      originals.bin 已在本地 ✓')
        else:
            print('      从相机取回 originals.bin ...')
            st, d = j.read_file('/tmp/jiritsu/luts/originals.bin')
            if st == 0 and d and len(d) == 3840:
                orig_local.write_bytes(d)
                print('      已取回并保存 ✓')
            else:
                print('X 相机上也没有 originals.bin —— 请先运行 一键注入.bat（会自动导出）')
                sys.exit(1)

        # 2. 转换
        print('[2/4] 转换 %s ...' % cube_path.name)
        raw = orig_local.read_bytes()
        codec = G.Codec((HERE / 'codec_tables.bin').read_bytes())
        cube = G.load_cube(cube_path)
        md = tuple(int(x) for x in args.max_delta.split(','))
        bundle = bytearray()
        for t in range(3):
            original = raw[t * G.LUT_BYTES:(t + 1) * G.LUT_BYTES]
            changed = G.build_table(original, codec, cube, args.strength,
                                    capture_table=(t if t else None), max_delta=md)
            diff = sum(1 for a, b in zip(changed, original) if a != b)
            print('      [%s] 变化 %d 字节' % (('预览', '拍摄Adobe', '拍摄sRGB')[t], diff))
            bundle += changed

        # 3. 上传
        print('[3/4] 上传 %s (%d 字节) ...' % (bin_name, len(bundle)))
        r = wfile(j, '/tmp/jiritsu/luts/' + bin_name, bytes(bundle))
        print('      ', r)

        # 4. 应用
        if args.no_apply:
            print('[4/4] 跳过应用（--no-apply）')
        else:
            print('[4/4] 应用 ...')
            wfile(j, '/tmp/jiritsu/lut_cmd.txt', ('L ' + bin_name + '\n').encode())
            time.sleep(2)
            st, d = j.read_file('/tmp/jiritsu/tab7lut.txt')
            t = d.decode('utf-8', 'replace') if st == 0 and d else ''
            lines = [x for x in t.splitlines() if 'recv x' not in x]
            print('\n'.join(lines[-6:]))
        print()
        print('完成！菜单「自定义 LUT」里可随时切换「%s」。' % name)
        print('看效果：切一次「创意风格」（切到别的值再切回）刷新取景。')
        print('还原：菜单「恢复原厂色彩」。')
    finally:
        j.stop()




def _robust_connect(jl):
    """USB 过渡期自救：重试 + 设备复位（同 cam_run_plugin.connect_robust）"""
    import time as _t
    import usb.core as _uc
    import usb.util as _uu
    for _attempt in (1, 2, 3):
        try:
            _j = jl.connect(timeout=60, verbose=True)
        except Exception:
            _j = None
        if _j:
            return _j
        print('connect failed attempt %d, reset usb...' % _attempt)
        try:
            for _d in list(_uc.find(find_all=True, idVendor=0x054c, backend=jl.libusb_backend())):
                try:
                    _d.reset()
                except Exception:
                    pass
                try:
                    _uu.dispose_resources(_d)
                except Exception:
                    pass
        except Exception:
            pass
        _t.sleep(3)
    return None


if __name__ == "__main__":
    sys.exit(main())
