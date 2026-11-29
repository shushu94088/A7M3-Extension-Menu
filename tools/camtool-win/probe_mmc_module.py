"""查找 mmc_drv 模块文件与 modprobe/insmod 可用性。"""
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
exec >/tmp/jiritsu/mod.log 2>&1
BB=/bin/busybox
echo "== applets =="
$BB --list | $BB grep -E "^(insmod|rmmod|modprobe|lsmod|depmod)$"
echo "== module files =="
for d in /lib/modules /usr/kmod /kmod /system/kmod /usr/lib/modules; do
  echo "-- $d"
  ls $d 2>/dev/null | $BB head -40
done
echo "== find mmc_drv.ko =="
find / -name "mmc_drv*" 2>/dev/null
echo "== lsmod =="
cat /proc/modules 2>/dev/null | $BB grep -i -E "mmc|emmc"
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
    time.sleep(10)
    j2 = jl.connect(timeout=90, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/mod.log')
    print('mod.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace')[:5000])
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
