"""探测 SD 驱动结构，寻找重新初始化（unbind/bind 或 rmmod/insmod）的入口。"""
import os
import sys
import time

WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')

RUN_SH = b'''#!/bin/sh
exec >/tmp/jiritsu/mmcdrv.log 2>&1
BB=/bin/busybox
echo "== /proc/devices =="
cat /proc/devices
echo "== modules =="
ls /sys/module | $BB grep -i -E "mmc|sdhci|sd" 
echo "== platform drivers =="
ls /sys/bus/platform/drivers 2>/dev/null | $BB grep -i -E "mmc|sdhci|sd"
echo "== platform devices =="
ls /sys/bus/platform/devices 2>/dev/null | $BB grep -i -E "mmc|sdhci|sd"
echo "== /dev char nodes =="
ls -l /dev/mmcb* /dev/mmca* 2>/dev/null
echo "== end =="
'''


def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def rd(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')


def main() -> int:
    j = jl.connect(timeout=90, verbose=True)
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return 1
    print('deploy:', wr(j, REMOTE + '/run.sh', RUN_SH),
          wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read()))
    try:
        j.stop()
    except Exception:
        pass
    time.sleep(8)
    j2 = jl.connect(timeout=90, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/mmcdrv.log')
    print('mmcdrv.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace')[:5000])
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
