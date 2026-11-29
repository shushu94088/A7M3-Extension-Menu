"""SD 诊断：sysfs 容量、首扇区、尝试多种文件系统类型挂载（只读为主）。"""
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
exec >/tmp/jiritsu/sdd.log 2>&1
BB=/bin/busybox
echo "== sysblock mmc =="
ls /sys/block | grep mmc
for d in /sys/block/mmc*; do
  n=${d##*/}
  s=$(cat $d/size 2>/dev/null)
  echo "$n size=$s"
done
echo "== boot sector mmcb1 =="
$BB xxd -l 64 /dev/mmcb1 2>&1
echo "== boot sector mmca1 =="
$BB xxd -l 64 /dev/mmca1 2>&1
echo "== try mounts =="
D=/tmp/jiritsu/sd
rm -rf $D; mkdir -p $D
for fs in vfat exfat msdos; do
  for dev in /dev/mmcb1 /dev/mmca1 /dev/mmcb; do
    mount -t $fs -o ro $dev $D 2>/dev/null && { echo "MOUNTED $fs $dev"; ls -l $D; umount $D; break 2; }
  done
done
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
    st, log = rd(j2, REMOTE + '/sdd.log')
    print('sdd.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace')[:4000])
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
