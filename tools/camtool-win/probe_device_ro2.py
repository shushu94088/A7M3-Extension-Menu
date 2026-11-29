"""只读探针 2：SD 卡设备与 /usr 占用状态（不写任何块设备）。"""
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
exec >/tmp/jiritsu/ro2.log 2>&1
echo "== /dev/mmc* =="
ls -l /dev/mmc* 2>/dev/null
echo "== /dev/nflasha* =="
ls -l /dev/nflasha* 2>/dev/null
echo "== mmcb30 uevent =="
cat /sys/block/mmcb30/uevent 2>/dev/null
echo "== mmcb30 partitions =="
ls /sys/block/mmcb30/ 2>/dev/null
echo "== mmcb30 mbr =="
dd if=/dev/mmcb30 bs=512 count=1 of=/tmp/jiritsu/mbr.bin 2>/dev/null
echo "dd_rc=$?"
echo "== nflasha uevent =="
cat /sys/block/nflasha/uevent 2>/dev/null
echo "== nflasha15 size =="
cat /sys/class/block/nflasha15/size 2>/dev/null
echo "== /usr holders (maps) =="
grep -l "/usr/" /proc/*/maps 2>/dev/null
echo "== ps =="
ps 2>/dev/null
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
    st, log = rd(j2, REMOTE + '/ro2.log')
    print('ro2.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    st2, mbr = rd(j2, REMOTE + '/mbr.bin')
    print('mbr st=%r len=%s' % (st2, len(mbr) if mbr else 0))
    if mbr:
        print('mbr[:64] =', mbr[:64].hex())
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
