#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""cam_free_tmp.py - 清理相机 /tmp 空间（当 /tmp 写满、cam_shell 的 run.sh 无输出时用）。

原理：cam_shell 的 run.sh 第一行 `exec > /tmp/jiritsu/out_plugin.txt` 在磁盘满时失败，
非交互 sh 直接退出 → 什么都不执行、永远 (no output)。
本脚本写一个**不做输出重定向**的 run.sh（输出丢弃），先删旧日志/临时插件再报告 df。

用法: python scripts\\cam_free_tmp.py
"""
import os
import sys
import time

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import usb.core  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

BE = usb.backend.libusb0.get_backend()
jl.libusb_backend = lambda: BE
REMOTE = '/tmp/jiritsu'
R_RUN = REMOTE + '/run.sh'
R_LIB = REMOTE + '/libJit.so'
PAYLOAD = os.path.join(WS, 'payload', 'libJit_exec.so')

BODY = '''#!/bin/sh
# 不做 exec 重定向（/tmp 写满时 exec 会失败导致整脚本退出）
# 先把要保留的日志拷到 /tmp_bt（1MB tmpfs，足够放日志）
cp /tmp/jiritsu/astra_icon_patch.txt /tmp_bt/keep_patch.txt 2>/dev/null
cp /tmp/jiritsu/astra_icon_probe.txt /tmp_bt/keep_probe.txt 2>/dev/null
cp /tmp/jiritsu/astra_menu.txt /tmp_bt/keep_menu.txt 2>/dev/null
rm -f /tmp/jiritsu/astra_icon_probe.txt
rm -f /tmp/jiritsu/astra_icon_patch.txt
rm -f /tmp/jiritsu/astra_menu.txt
rm -f /tmp/jiritsu/tab7*.txt /tmp/jiritsu/m3bootguard.txt
rm -f /tmp/jiritsu/plugin*.so /tmp/jiritsu/injector /tmp/jiritsu/libJit.so
rm -f /tmp/jiritsu/out_plugin.txt
rm -f /tmp_bt/plugin_*.so /tmp_bt/addon.log /tmp_bt/injector
sync
'''


def write_file(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def main():
    for attempt in (1, 2, 3):
        try:
            j = jl.connect(timeout=60, verbose=False)
        except Exception as e:
            print('connect exception %d: %s' % (attempt, type(e).__name__))
            j = None
        if j:
            break
        try:
            for d in usb.core.find(find_all=True, idVendor=0x054c, backend=BE):
                try:
                    d.reset()
                except Exception:
                    pass
        except Exception:
            pass
        time.sleep(3)
    if not j:
        print('connect failed')
        return 1
    try:
        print('mount:', j.jiritsu(0x4002))
        time.sleep(0.5)
        try:
            blob = open(PAYLOAD, 'rb').read()
        except Exception as e:
            print('payload missing:', e)
            return 1
        print('run.sh:', write_file(j, R_RUN, BODY.encode()))
        print('libJit:', write_file(j, R_LIB, blob))
        time.sleep(3.0)
        print('cleanup triggered (no output expected)')
        return 0
    finally:
        try:
            j.stop()
        except Exception:
            pass


if __name__ == '__main__':
    sys.exit(main())
