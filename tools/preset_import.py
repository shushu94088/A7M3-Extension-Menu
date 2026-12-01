#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""preset_import.py - 预置相机色彩风格滤镜一键批量导入（A7M3 便携包配套）

用法：
  python preset_import.py                  # 上传预置目录全部 *.bin（3840B 表束）
  python preset_import.py --dir 目录       # 指定预置目录（默认：包内 luts/ 或 tools/presets/）
  python preset_import.py --apply 03_Velvia.bin   # 上传后立即应用一款
  python preset_import.py --no-apply       # 只上传不应用（菜单里手动选）

流程：
  1. 连接相机（USB 自愈：重试 + 设备复位）；
  2. 逐个上传 .bin 到 /tmp/jiritsu/luts/<文件名>；
  3. --apply 时写 /tmp/jiritsu/lut_cmd.txt="L <文件名>" 立即应用，
     并写入选择记忆（下次注入自动重放）。

预置表以 tools/originals.bin（真机导出原厂基线）生成——换机身/固件请用
tools/gen_color_styles.py --originals 你的originals.bin 重新生成后再导入。
菜单「自定义 LUT」会自动扫描 /tmp/jiritsu/luts/*.bin 显示列表；
「恢复原厂色彩」或选「关闭」随时还原。
"""
import argparse
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
PKG = HERE.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win')))
os.environ.setdefault('PMCA_ROOT', os.path.join(os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win')), 'Sony-PMCA-RE-master'))

LUT_BYTES = 3 * 1280


def wfile(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def default_preset_dir():
    for cand in (PKG / 'luts', HERE / 'presets'):
        if cand.is_dir() and list(cand.glob('*.bin')):
            return cand
    return PKG / 'luts'


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--dir', type=Path, default=None, help='预置 .bin 目录')
    ap.add_argument('--apply', default='', help='上传后立即应用的文件名（如 03_Velvia.bin）')
    ap.add_argument('--no-apply', action='store_true', help='只上传不应用')
    args = ap.parse_args()

    src = (args.dir or default_preset_dir()).expanduser().resolve()
    bins = sorted(p for p in src.glob('*.bin') if p.stat().st_size == LUT_BYTES)
    if not bins:
        print('X 预置目录没有 3840B 的 .bin：%s' % src)
        sys.exit(1)
    print('预置目录：%s（%d 款）' % (src, len(bins)))

    import usb.backend.libusb0  # noqa: E402
    import jiritsu_lib as jl  # noqa: E402
    jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()
    j = _robust_connect(jl)
    if not j:
        print('X 相机未连接（USB 连接后重试）')
        sys.exit(1)
    try:
        ok = 0
        for i, p in enumerate(bins, 1):
            print('[%d/%d] 上传 %s (%d B) ...' % (i, len(bins), p.name, LUT_BYTES))
            r = wfile(j, '/tmp/jiritsu/luts/' + p.name, p.read_bytes())
            print('      ', r)
            if r[0] == 'write' and r[1] == 1:
                ok += 1
        print('上传完成：%d/%d' % (ok, len(bins)))
        if args.apply and not args.no_apply:
            name = os.path.basename(args.apply)
            if not any(p.name == name for p in bins):
                print('X --apply 文件不在预置目录：%s' % name)
                sys.exit(1)
            print('应用 %s ...' % name)
            wfile(j, '/tmp/jiritsu/lut_cmd.txt', ('L ' + name + '\n').encode())
            time.sleep(2)
            st, d = j.read_file('/tmp/jiritsu/tab7lut.txt')
            t = d.decode('utf-8', 'replace') if st == 0 and d else ''
            lines = [x for x in t.splitlines() if 'recv x' not in x]
            print('\n'.join(lines[-6:]))
        print()
        print('完成！菜单「自定义 LUT」里选择风格；看效果切一次「创意风格」刷新取景。')
        print('还原：菜单「恢复原厂色彩」或选「关闭」。')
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
