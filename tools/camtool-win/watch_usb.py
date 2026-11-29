"""USB 监视器：轮询 10 分钟，记录任何 Sony 设备 / 新出现的设备。"""
import time

import usb.core
import usb.backend.libusb1
import libusb_package

backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)


def snapshot():
    out = {}
    try:
        for d in usb.core.find(find_all=True, backend=backend):
            out[(d.idVendor, d.idProduct)] = out.get((d.idVendor, d.idProduct), 0) + 1
    except Exception as e:
        return {'err': str(e)}
    return out


def main() -> int:
    print('watching USB for 600s...')
    prev = snapshot()
    print('start:', prev)
    t0 = time.time()
    while time.time() - t0 < 600:
        time.sleep(0.5)
        cur = snapshot()
        if cur != prev:
            sony = {k: v for k, v in cur.items() if isinstance(k, tuple) and k[0] == 0x054C}
            added = {k: v for k, v in cur.items() if k not in prev}
            removed = {k: v for k, v in prev.items() if k not in cur}
            if sony or added or removed:
                print('t=%4.1fs sony=%s added=%s removed=%s' % (time.time() - t0, sony, added, removed))
            prev = cur
    print('done')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
