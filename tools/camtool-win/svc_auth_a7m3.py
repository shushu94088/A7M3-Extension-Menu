import sys, os, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
RE = os.path.join(WS, 'Sony-PMCA-RE-master')
sys.path.insert(0, RE)

import usb.core, usb.util
import usb.backend.libusb1
import libusb_package
from pmca.usb.driver.generic import GenericUsbDriver
from pmca.usb.driver.generic.libusb import UsbBackend
from pmca.usb.sony import SonySenserAuthDevice

SONY = 0x054c

def backend():
    return usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)

def find(pid):
    ds = list(usb.core.find(find_all=True, idVendor=SONY, idProduct=pid, backend=backend()))
    return ds[0] if ds else None

def all_sony():
    return sorted({d.idProduct for d in usb.core.find(find_all=True, idVendor=SONY, backend=backend())})

print('Sony PIDs before:', [hex(p) for p in all_sony()])

MSC_PID = 0x0c02
dev = find(MSC_PID)
if dev is None:
    for cand in (0x0336, 0x03e2, 0x02a9):
        dev = find(cand)
        if dev is not None:
            print('using existing service PID', hex(cand))
            break
if dev is None:
    print('no Sony device accessible via libusb')
    sys.exit(2)

dev.default_timeout = 15000
print('device:', hex(dev.idVendor), hex(dev.idProduct), 'bus', dev.bus, 'addr', dev.address)
try:
    auth = SonySenserAuthDevice(GenericUsbDriver(UsbBackend(dev)))
    print('sending StartSenser...')
    auth.start()
    print('authenticating...')
    auth.authenticate()
    print('auth OK')
except Exception as e:
    print('auth failed:', type(e).__name__, e)
    sys.exit(3)
try:
    usb.util.dispose_resources(dev)
except Exception:
    pass

for i in range(20):
    time.sleep(0.5)
    pids = all_sony()
    if pids != [MSC_PID]:
        print('Sony PIDs now:', [hex(p) for p in pids])
print('final Sony PIDs:', [hex(p) for p in all_sony()])
