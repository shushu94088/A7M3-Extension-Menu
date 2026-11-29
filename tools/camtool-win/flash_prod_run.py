"""校验 /log/up.bin（生产镜像）并写入 /dev/nflasha15，再回读校验。"""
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
EXPECT = '90d6f2fefb0fc4c3a7e6842361a539638ceddaff3f0dce39a64ccdbae72a58f2'
COUNT_KB = 307200

RUN_SH = (b'''#!/bin/sh
exec >/tmp/jiritsu/prod.log 2>&1
BB=/bin/busybox
echo "STEP1 verify upload"
set -- $($BB sha256sum /log/up.bin)
H=$1
echo "sha=$H"
if [ "$H" != "''' + EXPECT.encode() + b'''" ]; then
  echo "ABORT: upload hash mismatch"
  exit 2
fi
echo "STEP2 dd"
dd if=/log/up.bin of=/dev/nflasha15 bs=1M
echo "dd_rc=$?"
sync
echo "STEP3 verify partition"
dd if=/dev/nflasha15 bs=1024 count=''' + str(COUNT_KB).encode() + b''' 2>/dev/null | $BB sha256sum
echo "PROD_END"
''')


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
    for i in range(40):
        time.sleep(20)
        j2 = jl.connect(timeout=90, verbose=False)
        if not j2:
            continue
        st, b = rd(j2, REMOTE + '/prod.log')
        try:
            j2.stop()
        except Exception:
            pass
        t = (b or b'').decode('latin1', errors='replace')
        print('poll %d: %r' % (i, t[-400:]))
        if 'PROD_END' in t or 'ABORT' in t:
            return 0
    return 2


if __name__ == '__main__':
    sys.exit(main())
