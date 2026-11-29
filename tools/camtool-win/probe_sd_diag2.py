"""SD 诊断 v2：整盘 vs 分区、错误输出、FAT 引导签名。"""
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
exec >/tmp/jiritsu/sdd2.log 2>&1
BB=/bin/busybox
echo "== mmcb30 sysfs =="
ls /sys/block/mmcb30/ 2>&1
cat /sys/block/mmcb30/size 2>&1
cat /sys/block/mmcb30/dev 2>&1
[ -e /sys/block/mmcb30/mmcb30p1 ] && cat /sys/block/mmcb30/mmcb30p1/dev 2>&1
echo "== whole device boot sector =="
$BB xxd -l 96 /dev/mmcb 2>&1
echo "== whole device mount =="
D=/tmp/jiritsu/sd
rm -rf $D; mkdir -p $D
mount -t vfat -o ro /dev/mmcb $D
echo "mount_whole_rc=$?"
ls -l $D 2>&1
umount $D 2>/dev/null
echo "== partition mount =="
mount -t vfat -o ro /dev/mmcb1 $D
echo "mount_p1_rc=$?"
umount $D 2>/dev/null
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
    st, log = rd(j2, REMOTE + '/sdd2.log')
    print('sdd2.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace')[:4000])
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
