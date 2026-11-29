import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
sys.path.insert(0, WS)

import usb.core, usb.util
import usb.backend.libusb1
import libusb_package

backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
pids = sorted({d.idProduct for d in usb.core.find(find_all=True, idVendor=0x054c, backend=backend)})
print('Sony PIDs:', [hex(p) for p in pids])
dev = usb.core.find(idVendor=0x054c, idProduct=0x0336, backend=backend)
if not dev:
    print('0x0336 not found')
    sys.exit(1)
print('found 0x0336 bus', dev.bus, 'addr', dev.address)
try:
    usb.util.claim_interface(dev, 0)
    print('claim ok')
    usb.util.release_interface(dev, 0)
except Exception as e:
    print('claim failed:', type(e).__name__, e)
    sys.exit(2)

import jiritsu_lib as jl
j = jl.connect(verbose=True)
if not j:
    print('connect failed')
    sys.exit(3)
print('jiritsu connected')
try:
    data = j.read_file('/proc/version')
    print('read /proc/version len', len(data))
    print(bytes(data[:80]))
except Exception as e:
    print('read /proc/version failed:', type(e).__name__, e)
try:
    j.stop()
except Exception:
    pass
