"""只读探针 3：SD 卡（/dev/mmca）容量/分区/首扇区。"""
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
exec >/tmp/jiritsu/ro3.log 2>&1
echo "== mmca sysfs =="
ls /sys/block/mmca/ 2>/dev/null
cat /sys/block/mmca/size 2>/dev/null
cat /sys/block/mmca/removable 2>/dev/null
echo "== /proc/partitions (mmca/nflasha) =="
cat /proc/partitions
echo "== mmca1 first sector =="
dd if=/dev/mmca1 bs=512 count=1 of=/tmp/jiritsu/mmca1_head.bin 2>/dev/null
echo "dd_rc=$?"
ls -l /tmp/jiritsu/mmca1_head.bin 2>/dev/null
echo "== mmca first sector =="
dd if=/dev/mmca bs=512 count=1 of=/tmp/jiritsu/mmca_head.bin 2>/dev/null
echo "dd_rc=$?"
ls -l /tmp/jiritsu/mmca_head.bin 2>/dev/null
echo "== /usr maps holders =="
ls /proc/*/maps 2>/dev/null | wc -l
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
    j = jl.connect(timeout=60, verbose=True)
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return 1
    print('run.sh :', wr(j, REMOTE + '/run.sh', RUN_SH))
    print('payload:', wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read()))
    try:
        j.stop()
    except Exception:
        pass
    time.sleep(6)
    j2 = jl.connect(timeout=60, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/ro3.log')
    print('ro3.log st=%r len=%s' % (st, len(log)))
    txt = log.decode('latin1', errors='replace')
    print(txt[:4000])
    for name in ('/mmca1_head.bin', '/mmca_head.bin'):
        st2, b = rd(j2, REMOTE + name)
        print('read %s st=%r len=%s' % (name, st2, len(b) if b else 0))
        if b:
            print('  head =', b[:64].hex())
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
