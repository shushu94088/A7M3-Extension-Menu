"""测试后台 worker 存活：只重连一次，同时读 bg.log 与 /log/bgtest.bin。"""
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
exec >/tmp/jiritsu/bg.log 2>&1
BB=/bin/busybox
echo "== applets =="
$BB --list | $BB grep -E "setsid|nohup|df|wc|sha256sum"
echo "== df /log =="
$BB df -h /log 2>&1
echo "== start bg =="
rm -f /log/bgtest.bin
( i=0; while [ $i -lt 20 ]; do echo x >> /log/bgtest.bin; i=$((i+1)); sleep 1; done ) &
echo "bg_pid=$!"
echo "== end (payload exits now) =="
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
    time.sleep(12)
    j2 = jl.connect(timeout=90, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/bg.log')
    print('bg.log:', (log or b'').decode('latin1', errors='replace'))
    st2, data = rd(j2, '/log/bgtest.bin')
    print('bgtest.bin st=%r len=%s' % (st2, len(data) if data else 0))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
