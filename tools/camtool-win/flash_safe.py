"""安全刷写驱动（PC 端）：用 /tmp 的 busybox 执行 dd，避免写入 /usr 时把刷写进程带崩。

流程：
  1. 相机在服务模式（0x0336），/log/up.bin 已是目标镜像；
  2. 部署 safe_flash.sh（镜像路径 / 期望 sha256 / 回读 KB 数）；
  3. 轮询 /tmp/jiritsu/sflash.log 直到 SAFE_FLASH_END。

用法：
  python flash_safe.py --image prod
  python flash_safe.py --image official
"""
import argparse
import os
import sys
import time

WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '90000')
sys.path.insert(0, WS)

import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')

META = {
    'prod': ('90d6f2fefb0fc4c3a7e6842361a539638ceddaff3f0dce39a64ccdbae72a58f2', 307200),
    'official': ('f92837a9fd3819628b8eeb27c1be1af9bc9f338ca9e2053c0c4e45a2aedb322c', 212175),
}

SCRIPT = b'''#!/bin/sh
IMG=/log/up.bin
EXPECT=__SHA__
COUNT_KB=__COUNT__
BB=/tmp/jiritsu/bb
LOG=/tmp/jiritsu/sflash.log
exec >"$LOG" 2>&1
trap '' HUP INT TERM
echo "SAFE_FLASH STEP0 start"
[ -f "$IMG" ] || { echo "ABORT: no image"; exit 1; }
cp -f /bin/busybox "$BB" || { echo "ABORT: no busybox"; exit 1; }
chmod +x "$BB"
echo "SAFE_FLASH STEP1 verify"
SIZE=$($BB wc -c < "$IMG")
echo "size=$SIZE"
set -- $($BB sha256sum "$IMG")
H=$1
echo "sha=$H"
[ "$H" = "$EXPECT" ] || { echo "ABORT: hash mismatch"; exit 2; }
echo "SAFE_FLASH STEP2 dd (writer from /tmp)"
$BB sync
$BB dd if="$IMG" of=/dev/nflasha15 bs=1M
RC=$?
echo "dd_rc=$RC"
$BB sync
[ "$RC" -eq 0 ] || { echo "ABORT: dd failed"; exit 3; }
echo "SAFE_FLASH STEP3 verify partition"
$BB dd if=/dev/nflasha15 bs=1024 count=$COUNT_KB 2>/dev/null | $BB sha256sum
echo "SAFE_FLASH_END"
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
    ap = argparse.ArgumentParser()
    ap.add_argument('--image', choices=['prod', 'official'], required=True)
    ap.add_argument('--skip-upload-check', action='store_true')
    a = ap.parse_args()
    sha, count = META[a.image]
    script = SCRIPT.replace(b'__SHA__', sha.encode()).replace(b'__COUNT__', str(count).encode())

    j = jl.connect(timeout=90, verbose=True)
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return 1
    print('deploy:', wr(j, REMOTE + '/run.sh', script),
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
        st, b = rd(j2, REMOTE + '/sflash.log')
        try:
            j2.stop()
        except Exception:
            pass
        t = (b or b'').decode('latin1', errors='replace')
        print('poll %d: %r' % (i, t[-300:]))
        if 'SAFE_FLASH_END' in t or 'ABORT' in t:
            return 0
    return 2


if __name__ == '__main__':
    sys.exit(main())
