#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""cam_read_file.py - 直接用 Jiritsu 文件 API 读相机上的文件（不经 run.sh）。

用途：/tmp 可能写满导致 cam_shell 的 run.sh 无输出时，仍能读取日志/文件。
用法: python scripts\\cam_read_file.py <remote-path> [local-out-path]
"""
import os
import sys
import time
from pathlib import Path

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import usb.core  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

BE = usb.backend.libusb0.get_backend()
jl.libusb_backend = lambda: BE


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
        time.sleep(1.5)


def connect_robust():
    for attempt in (1, 2, 3):
        try:
            j = jl.connect(timeout=60, verbose=False)
        except Exception as e:
            print('connect exception %d: %s' % (attempt, type(e).__name__))
            j = None
        if j:
            return j
        reset_cam_usb()
        time.sleep(3)
    return None


def read_file(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st), b''
    return ('read', j.jiritsu(17, b'\0\xff\0')[0]), j.jiritsu(17, b'\0\xff\0')[1]


def main():
    if len(sys.argv) < 2:
        print('usage: cam_read_file.py <remote-path> [local-out]')
        return 1
    remote = sys.argv[1]
    j = connect_robust()
    if not j:
        print('connect failed:', getattr(jl, 'LAST_ERROR', '?'))
        return 1
    try:
        print('mount:', j.jiritsu(0x4002))
        time.sleep(0.4)
        st, _ = j.jiritsu(15, b'\0' + remote.encode() + b'\0')
        if st != 0:
            print('select failed, status=', st)
            return 1
        try:
            rc, data = j.jiritsu(17, b'\0\xff\0')
        except Exception as e:
            print('read exception:', type(e).__name__, e)
            return 1
        print('read rc=%r len=%d' % (rc, len(data) if data else 0))
        if len(sys.argv) > 2:
            Path(sys.argv[2]).write_bytes(data or b'')
            print('->', sys.argv[2])
        else:
            sys.stdout.write((data or b'').decode('utf-8', 'replace'))
        return 0
    finally:
        try:
            j.stop()
        except Exception:
            pass


if __name__ == '__main__':
    sys.exit(main())
