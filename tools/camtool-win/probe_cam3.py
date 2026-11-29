import sys, os
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
RE = os.path.join(WS, 'Sony-PMCA-RE-master')
sys.path.insert(0, RE)
import usb.core, usb.util
import usb.backend.libusb1
import libusb_package

backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
dev = usb.core.find(idVendor=0x054c, idProduct=0x0c02, backend=backend)
print('device found:', bool(dev), 'bus', dev.bus, 'addr', dev.address)
try:
    dev.set_configuration()
    print('set_configuration ok')
except Exception as e:
    print('set_configuration failed:', type(e).__name__, e)
try:
    usb.util.claim_interface(dev, 0)
    print('claim interface 0 ok')
    usb.util.release_interface(dev, 0)
    print('release ok')
except Exception as e:
    print('claim interface 0 failed:', type(e).__name__, e)
# try a benign control transfer: GET_STATUS on interface 0
try:
    st = dev.ctrl_transfer(0x81, 0x00, 0, 0, 2, timeout=3000)
    print('GET_STATUS(iface0):', bytes(st).hex())
except Exception as e:
    print('ctrl transfer failed:', type(e).__name__, e)
