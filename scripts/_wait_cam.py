#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""_wait_cam.py - 等待相机 USB 出现（pyusb + libusb0 后端枚举 Sony 0x054c）。

用法: python scripts\\_wait_cam.py [超时秒数，默认 180]
退出码 0 = 发现设备（打印 bus/addr/pid）；1 = 超时未发现。
只读枚举，不建立 Jiritsu 通道、不改相机状态。
"""
import sys
import time

try:
    import usb.backend.libusb0
    import usb.core
except Exception as e:
    print('PYUSB-ERROR: %s' % type(e).__name__)
    sys.exit(2)

SONY_VID = 0x054c
timeout = int(sys.argv[1]) if len(sys.argv) > 1 else 180


def find():
    be = usb.backend.libusb0.get_backend()
    try:
        return list(usb.core.find(find_all=True, idVendor=SONY_VID, backend=be))
    except Exception:
        return []


t0 = time.time()
last = None
while time.time() - t0 < timeout:
    devs = find()
    if devs:
        for d in devs:
            print('FOUND bus=%s addr=%s pid=0x%04x' % (d.bus, d.address, d.idProduct))
        sys.exit(0)
    if last is None:
        print('waiting for Sony 0x%04x ...' % SONY_VID)
    last = time.time()
    time.sleep(3)

print('TIMEOUT: no Sony device after %ds' % timeout)
sys.exit(1)
