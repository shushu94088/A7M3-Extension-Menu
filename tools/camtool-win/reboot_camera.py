"""重启相机（写入后验证能否正常启动）。"""
import os
import sys
import time

WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '20000')
sys.path.insert(0, WS)

import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')

RUN_SH = b'''#!/bin/sh
exec >/tmp/jiritsu/reboot.log 2>&1
sync
echo "rebooting"
/bin/busybox reboot -f
echo "reboot rc=$?"
'''


def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def main() -> int:
    j = jl.connect(timeout=60, verbose=True)
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return 1
    try:
        print('deploy:', wr(j, REMOTE + '/run.sh', RUN_SH),
              wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read()))
    except Exception as e:
        print('deploy during reboot (expected):', e)
    try:
        j.stop()
    except Exception:
        pass
    time.sleep(30)
    print('reboot command sent')
    return 0


if __name__ == '__main__':
    sys.exit(main())
