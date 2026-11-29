"""读取 SD 相关设备首扇区，判断文件系统类型。"""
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
exec >/tmp/jiritsu/sd6.log 2>&1
for d in mmca mmca1 mmcb mmcb1 mmcc mmcc1; do
  echo "== /dev/$d =="
  dd if=/dev/$d bs=512 count=1 of=/tmp/jiritsu/h_$d.bin 2>/dev/null
  echo "dd_rc=$?"
  ls -l /tmp/jiritsu/h_$d.bin 2>/dev/null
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
    st, log = rd(j2, REMOTE + '/sd6.log')
    print('sd6.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    for name in ('mmca', 'mmca1', 'mmcb', 'mmcb1', 'mmcc', 'mmcc1'):
        st2, b = rd(j2, REMOTE + '/h_%s.bin' % name)
        if b:
            print('%s head: %s' % (name, b[:48].hex()), repr(b[3:11]))
        else:
            print('%s: st=%r (no data)' % (name, st2))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
