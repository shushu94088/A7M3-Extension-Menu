import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
sys.path.insert(0, WS)
import usb.core, usb.util
import usb.backend.libusb1
import libusb_package

def backend():
    return usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)

def pids():
    try:
        return sorted({d.idProduct for d in usb.core.find(find_all=True, idVendor=0x054c, backend=backend())})
    except Exception as e:
        return 'err:%s' % e

print('PIDs before:', [hex(p) if isinstance(p, int) else p for p in pids()] if not isinstance(pids(), str) else pids())
for pid in (0x0336, 0x0c02):
    d = usb.core.find(idVendor=0x054c, idProduct=pid, backend=backend())
    if d is None:
        continue
    print('resetting', hex(pid), 'bus', d.bus, 'addr', d.address)
    try:
        d.reset()
        print(' reset ok')
    except Exception as e:
        print(' reset failed:', type(e).__name__, e)
    try:
        usb.util.dispose_resources(d)
    except Exception:
        pass
    time.sleep(3)
for i in range(10):
    time.sleep(1)
    p = pids()
    print('PIDs now:', [hex(x) for x in p] if not isinstance(p, str) else p)
