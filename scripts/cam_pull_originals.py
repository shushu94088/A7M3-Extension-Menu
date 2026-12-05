"""cam_pull_originals.py - 从相机取回 m3_lut 导出的原厂色彩表（仅保存到本机 tools/originals.bin）"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PKG = os.path.dirname(HERE)
CAMTOOL = os.environ.get('CAMTOOL', os.path.join(PKG, 'tools', 'camtool-win'))
sys.path.insert(0, CAMTOOL)
os.environ.setdefault('PMCA_ROOT', os.path.join(CAMTOOL, 'Sony-PMCA-RE-master'))
if os.environ.get('PYTHONIOENCODING') is None:
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()
OUT = os.path.join(PKG, 'tools', 'originals.bin')


def robust_connect():
    import time as _t
    import usb.core as _uc
    import usb.util as _uu
    for attempt in (1, 2, 3):
        try:
            j = jl.connect(timeout=60, verbose=True)
        except Exception:
            j = None
        if j:
            return j
        print('connect failed attempt %d, reset usb...' % attempt)
        try:
            for d in _uc.find(find_all=True):
                try:
                    _uu.dispose_resources(d)
                except Exception:
                    pass
        except Exception:
            pass
        _t.sleep(3)
    return None


def main():
    j = robust_connect()
    if not j:
        print('connect failed')
        return 1
    try:
        st, d = j.read_file('/tmp/jiritsu/luts/originals.bin')
        if st == 0 and d and len(d) == 3840:
            os.makedirs(os.path.dirname(OUT), exist_ok=True)
            open(OUT, 'wb').write(d)
            print('已从你的相机导出 LUT 基线: %s (%d B，仅存本机)' % (OUT, len(d)))
            return 0
        print('相机上还没有 originals.bin（先完成 [2] 注入 m3_lut，插件会自动导出）')
        return 1
    finally:
        try:
            j.stop()
        except Exception:
            pass


if __name__ == '__main__':
    sys.exit(main())
