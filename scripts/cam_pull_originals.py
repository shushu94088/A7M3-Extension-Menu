"""cam_pull_originals.py - 从相机取回 m3_lut 导出的原厂表"""
import os
import sys

sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win')))
os.environ.setdefault('PMCA_ROOT', os.path.join(os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win')), 'Sony-PMCA-RE-master'))
import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()
OUT = os.path.join(os.environ.get('PKG', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')), 'tools', 'originals.bin')
j = _robust_connect(jl)
if not j:
    print('connect failed')
    sys.exit(1)
try:
    st, d = j.read_file('/tmp/jiritsu/luts/originals.bin')
    if st == 0 and d and len(d) == 3840:
        open(OUT, 'wb').write(d)
        print('saved', OUT, len(d), 'bytes')
    else:
        print('read fail st=%s len=%s' % (st, len(d) if d else 0))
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
