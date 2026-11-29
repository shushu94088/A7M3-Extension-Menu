"""对 /log/up.bin 做大小 + sha256 校验（相机端计算）。"""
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
exec >/tmp/jiritsu/v.log 2>&1
/bin/busybox ls -l /log/up.bin
/bin/busybox sha256sum /log/up.bin
echo "VERIFY_END"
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
    for i in range(12):
        time.sleep(15)
        j2 = jl.connect(timeout=90, verbose=False)
        if not j2:
            continue
        st, b = rd(j2, REMOTE + '/v.log')
        try:
            j2.stop()
        except Exception:
            pass
        t = (b or b'').decode('latin1', errors='replace')
        print('poll %d: %r' % (i, t))
        if 'VERIFY_END' in t:
            return 0
    return 2


if __name__ == '__main__':
    sys.exit(main())
