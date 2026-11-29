#!/usr/bin/env python3
"""A7M3 4.04 dual-HUD runtime payload generator (clean-room port of
refs/a7r3-ram-extension-menu/tools/gen_dual_hud_payload.py, MIT).

原理（与 A7R3 完全一致，见 docs/32 §3.4、docs/35 §2.3）：
  1. 从 UXC 容器提取 slot 0x29（水平仪外层布局 0x02008029）与 slot 0x2A（直方图外层 0x0200802a）
     两条 RecordPtr 记录；
  2. SHA-256 双指纹校验（fail-closed，无旁路）；
  3. 从直方图记录里取唯一 60B 主控件（WID@+4 == 0xd1073927）克隆，
     改 ID 为 0xd1153927 后追加进水平仪记录控件表，重建偏移表/长度字段；
  4. 打包 DHUD 运行时容器：[magic 'DHUD'][plen][FNV-1a-32][payload] → dual_hud_payload.bin。

输入源（三选一）：
  --uxc PATH         本地 UXC 文件（真机 /usr/share/app/ 下对应文件的只读拉取）
  --img PATH --blob-off 0x...   生产镜像内嵌 UXC blob（已定位 0x0D176000，见 docs/35）
  --rec-lvl/--rec-hist          直接给两条原始记录文件（跳过容器解析）

用法：
  python3 gen_dual_hud_payload_m3.py --img .../usr_prod_a7m3_v1.img --blob-off 0x0D176000 --print-fingerprints
  python3 gen_dual_hud_payload_m3.py --img .../usr_prod_a7m3_v1.img --blob-off 0x0D176000
"""
from __future__ import annotations

import argparse
import hashlib
import struct
import sys
from pathlib import Path

UXC_MAGIC = b"uxc\x07"
SLOT_LEVEL_OUTER = 0x29
SLOT_HIST_OUTER = 0x2A
WID_HIST_SRC_MASTER = 0xD1073927
WID_NEW_MASTER = 0xD1153927
DUAL_HUD_BIN_MAGIC = 0x44554844  # "DHUD" little-endian

# A7M3 4.04 已知良好记录指纹（由生产镜像 usr_prod_a7m3_v1.img 内 UXC blob 计算，
# 首次生成时用 --print-fingerprints 打印并固化于此；不匹配即拒绝补丁）。
EXPECTED_REC_LVL_SHA256 = "1755d23ddc2d10dafcb2e5a4fd3e8992eb8761b78f0bbec61b59da07928edd2c"
EXPECTED_REC_HIST_SHA256 = "0a51e3731d42d199a26de9e5056a714ec91a5420195963dfd6056e122381f270"

# 允许的最大补丁后记录（防御异常输入）
MAX_PAYLOAD_LEN = 8192


def fnv1a32(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def extract_uxc_record(uxc_bytes: bytes, slot: int) -> bytes:
    if len(uxc_bytes) < 0x100 or uxc_bytes[:4] != UXC_MAGIC:
        raise ValueError("invalid UXC header (expected magic 'uxc\\x07')")
    slot_cnt = uxc_bytes[0x0C]
    if slot < 0 or slot >= slot_cnt:
        raise ValueError(f"slot {slot:#x} out of range (slot_cnt={slot_cnt})")
    dir_end = 0x10 + slot_cnt * 2
    if dir_end + 6 >= len(uxc_bytes):
        raise ValueError("truncated UXC directory table")
    rec_base = dir_end + 6
    val = struct.unpack_from("<H", uxc_bytes, 0x10 + slot * 2)[0]
    if val == 0xFFFF:
        raise ValueError(f"empty UXC slot {slot:#x}")
    off = rec_base + val * 4
    if off + 0x38 > len(uxc_bytes):
        raise ValueError(f"UXC record {slot:#x} header out of bounds ({off:#x})")
    total_len = struct.unpack_from("<I", uxc_bytes, off + 0x20)[0]
    if total_len < 0x40 or off + total_len > len(uxc_bytes):
        raise ValueError(f"invalid UXC record {slot:#x} length: {total_len}")
    return uxc_bytes[off : off + total_len]


def parse_record_ptr(rec: bytes):
    if len(rec) < 0x40:
        raise ValueError("RecordPtr data too short")
    tbl = struct.unpack_from("<I", rec, 0x18)[0]
    w_end = struct.unpack_from("<I", rec, 0x1C)[0]
    r_len = struct.unpack_from("<I", rec, 0x20)[0]
    if tbl < 0x38 or w_end <= tbl or r_len > len(rec) or w_end > r_len:
        raise ValueError(f"corrupt RecordPtr header: tbl={tbl:#x} w_end={w_end:#x} r_len={r_len:#x}")
    cnt = rec[tbl]
    if cnt == 0 or tbl + 1 + cnt * 2 > w_end:
        raise ValueError(f"invalid widget count {cnt}")
    offs = list(struct.unpack_from(f"<{cnt}H", rec, tbl + 1))
    starts = [tbl + o for o in offs] + [w_end]
    for i in range(cnt):
        if starts[i] < tbl + 1 + cnt * 2 or starts[i + 1] <= starts[i] or starts[i + 1] > w_end:
            raise ValueError(f"non-monotonic widget offset at index {i}")
    widgets = [rec[starts[i] : starts[i + 1]] for i in range(cnt)]
    tail = rec[w_end:r_len]
    return bytearray(rec[:tbl]), tbl, widgets, tail


def patch_records(rec_lvl: bytes, rec_hist: bytes) -> bytes:
    lvl_digest = hashlib.sha256(rec_lvl).hexdigest()
    hist_digest = hashlib.sha256(rec_hist).hexdigest()
    if lvl_digest != EXPECTED_REC_LVL_SHA256 or hist_digest != EXPECTED_REC_HIST_SHA256:
        raise ValueError(
            "record fingerprint mismatch (fail-closed): "
            f"slot 0x29 sha256={lvl_digest} (expected {EXPECTED_REC_LVL_SHA256}), "
            f"slot 0x2a sha256={hist_digest} (expected {EXPECTED_REC_HIST_SHA256}). "
            "这不是已知良好的 A7M3 4.04 记录，拒绝补丁。"
        )

    _, _, hist_widgets, _ = parse_record_ptr(rec_hist)
    src_master = [
        w for w in hist_widgets
        if len(w) == 60 and struct.unpack_from("<I", w, 4)[0] == WID_HIST_SRC_MASTER
    ]
    if len(src_master) != 1:
        raise ValueError(
            f"expected unique {WID_HIST_SRC_MASTER:#010x} 60B master in hist record, found {len(src_master)}"
        )

    cloned = bytearray(src_master[0])
    struct.pack_into("<I", cloned, 4, WID_NEW_MASTER)

    hdr, tbl, lvl_widgets, tail = parse_record_ptr(rec_lvl)
    if any(len(w) >= 8 and struct.unpack_from("<I", w, 4)[0] == WID_NEW_MASTER for w in lvl_widgets):
        raise ValueError(f"target widget ID {WID_NEW_MASTER:#010x} already present in level layout")

    lvl_widgets.append(bytes(cloned))
    new_cnt = len(lvl_widgets)
    pos = 1 + new_cnt * 2
    new_offs = []
    body = bytearray()
    for w in lvl_widgets:
        new_offs.append(pos)
        body.extend(w)
        pos += len(w)

    new_w_end = tbl + pos
    new_r_len = new_w_end + len(tail)
    struct.pack_into("<III", hdr, 0x1C, new_w_end, new_r_len, new_r_len)
    out = (
        bytes(hdr)
        + bytes([new_cnt])
        + struct.pack(f"<{new_cnt}H", *new_offs)
        + bytes(body)
        + tail
    )
    if not (0x40 <= len(out) <= MAX_PAYLOAD_LEN):
        raise ValueError(f"patched payload size out of range: {len(out)}")
    return out


def pack_runtime_payload_bin(payload: bytes) -> bytes:
    return struct.pack("<III", DUAL_HUD_BIN_MAGIC, len(payload), fnv1a32(payload)) + payload


def validate_runtime_bin(data: bytes) -> bytes:
    if len(data) < 12:
        raise ValueError("runtime bin too short")
    magic, plen, csum = struct.unpack("<III", data[:12])
    payload = data[12:]
    if magic != DUAL_HUD_BIN_MAGIC or plen != len(payload) or fnv1a32(payload) != csum:
        raise ValueError("runtime bin magic/length/checksum mismatch")
    return payload


def load_inputs(args) -> tuple[bytes, bytes, str]:
    if args.rec_lvl and args.rec_hist:
        return (
            Path(args.rec_lvl).read_bytes(),
            Path(args.rec_hist).read_bytes(),
            f"{args.rec_lvl}+{args.rec_hist}",
        )
    if args.uxc:
        uxc = Path(args.uxc).read_bytes()
        src = str(args.uxc)
    elif args.img:
        img_path = Path(args.img)
        off = int(args.blob_off, 0)
        blob_len = int(args.blob_len, 0)
        with img_path.open("rb") as f:
            f.seek(off)
            uxc = f.read(blob_len)
        src = f"{img_path}@{off:#x}"
    else:
        raise ValueError("需要 --uxc / --img / (--rec-lvl + --rec-hist) 之一")
    return extract_uxc_record(uxc, SLOT_LEVEL_OUTER), extract_uxc_record(uxc, SLOT_HIST_OUTER), src


def main() -> int:
    ap = argparse.ArgumentParser(description="Generate A7M3 dual-HUD runtime payload (DHUD container)")
    ap.add_argument("--uxc", type=Path, default=None)
    ap.add_argument("--img", type=Path, default=None, help="production image containing UXC blob")
    ap.add_argument("--blob-off", default="0x0D176000", help="UXC blob offset inside --img (docs/35)")
    ap.add_argument("--blob-len", default="0x200000", help="slice length to read from --img")
    ap.add_argument("--rec-lvl", default=None, help="raw level record file (slot 0x29)")
    ap.add_argument("--rec-hist", default=None, help="raw hist record file (slot 0x2a)")
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--print-fingerprints", action="store_true",
                    help="print the two record SHA-256 digests and exit (no patching)")
    ap.add_argument("--dump-recs", type=Path, default=None,
                    help="directory to dump raw rec_lvl/rec_hist for fingerprint pinning")
    args = ap.parse_args()

    try:
        rec_lvl, rec_hist, src = load_inputs(args)
    except Exception as exc:
        print(f"[!] input error: {exc}", file=sys.stderr)
        return 1

    lvl_digest = hashlib.sha256(rec_lvl).hexdigest()
    hist_digest = hashlib.sha256(rec_hist).hexdigest()
    print(f"[*] source: {src}")
    print(f"[*] rec_lvl  len={len(rec_lvl)}  sha256={lvl_digest}")
    print(f"[*] rec_hist len={len(rec_hist)} sha256={hist_digest}")

    if args.dump_recs:
        args.dump_recs.mkdir(parents=True, exist_ok=True)
        (args.dump_recs / "rec_lvl.bin").write_bytes(rec_lvl)
        (args.dump_recs / "rec_hist.bin").write_bytes(rec_hist)
        print(f"[*] raw records dumped to {args.dump_recs}")

    if args.print_fingerprints:
        return 0

    try:
        payload = patch_records(rec_lvl, rec_hist)
    except Exception as exc:
        print(f"[!] patch failed: {exc}", file=sys.stderr)
        return 1

    blob = pack_runtime_payload_bin(payload)
    out = args.out or Path(__file__).resolve().parents[1] / "build" / "dual_hud_payload.bin"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(blob)
    # 自洽回读校验
    validate_runtime_bin(out.read_bytes())
    print(f"[+] patched payload {len(payload)} B -> {out} ({len(blob)} B, FNV={fnv1a32(payload):#010x})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
