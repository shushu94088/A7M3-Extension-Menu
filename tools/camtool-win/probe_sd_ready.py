"""检查 SD 卡是否插回、是否已有两个镜像；顺带探测 busybox 的 cmp/od/cksum 能力。"""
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
exec >/tmp/jiritsu/sd7.log 2>&1
echo "== tools =="
for t in cmp cksum od sha1sum md5sum sum busybox; do
  if command -v $t >/dev/null 2>&1; then echo "have $t"; else echo "no $t"; fi
done
echo "== nodes =="
ls -l /dev/mmcb1 /dev/mmca1 2>&1
echo "== mount =="
D=/tmp/jiritsu/sd
umount $D 2>/dev/null
mkdir -p $D
mount -t vfat /dev/mmcb1 $D 2>&1
echo "mount_rc=$?"
ls -l $D 2>&1
for f in $D/usr_prod_a7m3_v1.img $D/nflasha15_official.img; do
  if [ -f "$f" ]; then
    echo "FOUND $f size=$(wc -c < $f 2>/dev/null)"
  else
    echo "missing $f"
  fi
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
    time.sleep(6)
    j2 = jl.connect(timeout=90, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/sd7.log')
    print('sd7.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
