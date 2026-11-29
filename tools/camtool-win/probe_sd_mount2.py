"""SD 卡挂载测试 v2：挂载点放 /tmp/jiritsu/sd（nflasha6，有空间）。"""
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
exec >/tmp/jiritsu/sd3.log 2>&1
D=/tmp/jiritsu/sd
umount $D 2>/dev/null
rm -rf $D
mkdir -p $D
echo "mkdir_rc=$?"
mknod /tmp/jiritsu/sdn b 250 31 2>/dev/null
echo "== mount ro =="
mount -t vfat -o ro /tmp/jiritsu/sdn $D 2>&1
echo "mount_rc=$?"
echo "== ls =="
ls -l $D 2>&1
echo "== check images =="
for f in $D/usr_prod_a7m3_v1.img $D/nflasha15_official.img; do
  if [ -f "$f" ]; then echo "FOUND $f"; else echo "missing $f"; fi
done
echo "== umount =="
umount $D 2>&1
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
    time.sleep(6)
    j2 = jl.connect(timeout=90, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/sd3.log')
    print('sd3.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
