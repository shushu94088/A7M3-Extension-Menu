import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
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
        return []

print('PIDs:', [hex(p) for p in pids()])
for pid in (0x0c02, 0x0336):
    d = usb.core.find(idVendor=0x054c, idProduct=pid, backend=backend())
    if d is None:
        continue
    print('reset', hex(pid))
    try:
        d.reset(); print(' reset ok')
    except Exception as e:
        print(' reset failed', e)
    try:
        usb.util.dispose_resources(d)
    except Exception:
        pass
time.sleep(8)
print('PIDs after reset:', [hex(p) for p in pids()])

import jiritsu_lib as jl
try:
    j = jl.connect(timeout=60, verbose=True)
    print('connect:', 'ok' if j else 'failed', jl.LAST_ERROR)
    if j:
        st, d = j.jiritsu(15, b'\0/tmp/jiritsu\0')
        print('select sandbox:', st)
        j.stop()
except Exception as e:
    print('connect exception:', type(e).__name__, e)
