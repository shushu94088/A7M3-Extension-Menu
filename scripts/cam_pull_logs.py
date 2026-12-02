"""cam_pull_logs.py - 拉取 5 个插件的运行日志全文"""
import os
import sys

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()

LOGS = [
    '/tmp/jiritsu/tab7d.txt',
    '/tmp/jiritsu/tab7sfx13.txt',
    '/tmp/jiritsu/tab7dual.txt',
    '/tmp/jiritsu/tab7pb.txt',
    '/tmp/jiritsu/tab7touch.txt',
]


def main():
    j = _robust_connect(jl)
    if not j:
        print('connect failed')
        sys.exit(1)
    try:
        for p in LOGS:
            print(f'========== {p} ==========')
            try:
                st, d = j.read_file(p)
                if st == 0 and d:
                    print(d.decode('utf-8', 'replace'))
                else:
                    print(f'(empty st={st})')
            except Exception as e:
                print(f'(read fail {type(e).__name__})')
    finally:
        try:
            j.stop()
        except Exception:
            pass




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
