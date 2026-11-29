import sys, os
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
sys.path.insert(0, WS)
sys.path.insert(0, os.path.join(WS, 'pmca'))
sys.path.insert(0, os.path.join(WS, 'Sony-PMCA-RE-master'))

import usb.core, usb.util
import usb.backend.libusb1
import libusb_package

backend = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
dev = usb.core.find(idVendor=0x054c, idProduct=0x0c02, backend=backend)
print('device:', dev)
if not dev:
    print('camera not found via libusb')
    sys.exit(1)
print('bus', dev.bus, 'addr', dev.address, 'speed', dev.speed)
try:
    print('manufacturer:', dev.manufacturer)
    print('product:', dev.product)
    print('serial:', dev.serial_number)
except Exception as e:
    print('string read failed:', e)
for cfg in dev:
    print('config', cfg.bConfigurationValue, 'attrs', hex(cfg.bmAttributes))
    for intf in cfg:
        print('  interface', intf.bInterfaceNumber, 'alt', intf.bAlternateSetting,
              'class', intf.bInterfaceClass, 'sub', intf.bInterfaceSubClass,
              'proto', intf.bInterfaceProtocol, 'endpoints', len(intf))
        for ep in intf:
            print('    ep', hex(ep.bEndpointAddress), ep.bmAttributes, ep.wMaxPacketSize)
try:
    dev.set_configuration()
    print('set_configuration ok')
except Exception as e:
    print('set_configuration failed:', e)
try:
    usb.util.claim_interface(dev, 0)
    print('claim interface 0 ok')
    usb.util.release_interface(dev, 0)
except Exception as e:
    print('claim interface 0 failed:', e)
