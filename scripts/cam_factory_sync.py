"""上传可信原厂色彩基线 tools/factory.bin 到相机 /tmp/jiritsu/luts/factory.bin。
m3_lut 插件加载时优先用它作为“原厂表”，从而修复“恢复原厂色彩无效”。"""
import os
import sys
import time

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
HERE = os.path.dirname(os.path.abspath(__file__))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import usb.core  # noqa: E402
import usb.util  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

BE = usb.backend.libusb0.get_backend()
jl.libusb_backend = lambda: BE

FACTORY = os.path.join(os.path.dirname(HERE), 'tools', 'factory.bin')
REMOTE = '/tmp/jiritsu/luts/factory.bin'


def reset_cam_usb():
    try:
        devs = list(usb.core.find(find_all=True, idVendor=0x054c, backend=BE))
    except Exception:
        return
    for d in devs:
        try:
            d.reset()
        except Exception:
            pass
        try:
            usb.util.dispose_resources(d)
        except Exception:
            pass
        time.sleep(1.0)


def connect_robust():
    for attempt in (1, 2, 3):
        try:
            j = jl.connect(timeout=60, verbose=False)
        except Exception:
            j = None
        if j:
            return j
        print('connect failed attempt %d, reset usb...' % attempt)
        reset_cam_usb()
        time.sleep(2)
    return None


def main():
    if not os.path.isfile(FACTORY):
        print('[factory] 本地缺少 tools/factory.bin，跳过（恢复原厂色彩将退回旧逻辑）')
        return 0
    data = open(FACTORY, 'rb').read()
    if len(data) != 3 * 1280:
        print('[factory] factory.bin 大小异常 (%d)，跳过' % len(data))
        return 0
    j = connect_robust()
    if not j:
        print('connect failed: %s' % jl.LAST_ERROR)
        return 1
    try:
        j.jiritsu(0x4002)
        time.sleep(0.4)
        j.write_file('/tmp/jiritsu/luts/.keep', b'x')
        rc = j.write_file(REMOTE, data)[0]
        st, readback = j.read_file(REMOTE)
        ok = (rc == 0 and st == 0 and readback == data)
        print('[factory] upload %d B rc=%d verify=%s' % (len(data), rc, ok))
        return 0 if ok else 1
    except Exception as e:
        print('[factory] upload failed: %s' % type(e).__name__)
        return 1
    finally:
        try:
            j.stop()
        except Exception:
            pass


if __name__ == '__main__':
    sys.exit(main())
