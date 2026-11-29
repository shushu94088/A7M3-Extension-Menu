import os, sys, time, struct
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
sys.path.insert(0, WS)
sys.path.insert(0, os.path.join(WS, 'Sony-PMCA-RE-master'))

import usb.core, usb.util
import usb.backend.libusb1
import libusb_package
from pmca.usb.driver.generic import GenericUsbDriver
from pmca.usb.driver.generic.libusb import UsbBackend
from pmca.usb.sony import SonySenserAuthDevice, SonySenserDevice

import jiritsu_lib as jl

def backend():
    return usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)

def find(pid):
    ds = list(usb.core.find(find_all=True, idVendor=0x054c, idProduct=pid, backend=backend()))
    return ds[0] if ds else None

dev = find(0x0336) or find(0x0c02)
print('dev:', hex(dev.idProduct) if dev else None)
if dev is None:
    sys.exit(1)
dev.default_timeout = 30000
try:
    usb.util.claim_interface(dev, 0)
    usb.util.release_interface(dev, 0)
except Exception as e:
    print('claim:', type(e).__name__, e)
auth = SonySenserAuthDevice(GenericUsbDriver(UsbBackend(dev)))
try:
    auth.start(); auth.authenticate()
    print('auth ok on', hex(dev.idProduct))
except Exception as e:
    print('auth fail:', type(e).__name__, e)
    sys.exit(2)
j = jl.Jiritsu(auth, SonySenserDevice(auth.driver))

tests = [
    ('file_read /version.txt', lambda: j.file_read('/version.txt')),
    ('file_read /', lambda: j.file_read('/')),
    ('file_read /setting/Backup.bin', lambda: j.file_read('/setting/Backup.bin')),
    ('select /proc/version', lambda: j.select('/proc/version')),
    ('read_file /proc/version', lambda: j.read_file('/proc/version')),
    ('jiritsu cmd 1', lambda: j.jiritsu(1)),
]
for name, fn in tests:
    try:
        r = fn()
        if isinstance(r, tuple):
            a, b = r
            print('%-34s -> %r  payload len=%s' % (name, a if not isinstance(a, bytes) else a[:20], len(b) if hasattr(b, '__len__') else '?'))
        else:
            print('%-34s -> %r' % (name, r if not isinstance(r, bytes) else r[:20]))
    except Exception as e:
        print('%-34s !! %s: %s' % (name, type(e).__name__, e))
try:
    j.stop()
except Exception:
    pass
