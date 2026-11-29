"""刷机 + 回滚演练执行器（真机，写 /dev/nflasha15）。

流程（全部记录到 /tmp/jiritsu/reh.log）：
  STEP0 挂 SD
  STEP1 校验 SD 上两个镜像的 sha256（不匹配就中止，绝不写）
  STEP2 dd 生产镜像 -> /dev/nflasha15
  STEP3 整分区 sha256（应与生产镜像一致）
  STEP4 dd 官方镜像（回滚）-> /dev/nflasha15
  STEP5 前 217,267,200 B 的 sha256（应与官方镜像一致）
  STEP6 完成

用法：
  python flash_rehearsal.py --run      # 真正执行
  python flash_rehearsal.py --poll     # 只读取 reh.log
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

PROD_SHA = '90d6f2fefb0fc4c3a7e6842361a539638ceddaff3f0dce39a64ccdbae72a58f2'
OFF_SHA = 'f92837a9fd3819628b8eeb27c1be1af9bc9f338ca9e2053c0c4e45a2aedb322c'

RUN_SH = (b'''#!/bin/sh
exec >/tmp/jiritsu/reh.log 2>&1
BB=/bin/busybox
D=/tmp/jiritsu/sd
echo "STEP0 start"
umount $D 2>/dev/null
mkdir -p $D
if mount -t vfat /dev/mmcb1 $D 2>/dev/null; then
  echo "mount=mmcb1"
elif mount -t vfat /dev/mmca1 $D 2>/dev/null; then
  echo "mount=mmca1"
else
  echo "ABORT: cannot mount SD"; exit 1
fi
ls -l $D
echo "STEP1 hash sources"
set -- $($BB sha256sum $D/usr_prod_a7m3_v1.img 2>/dev/null)
PH=$1
set -- $($BB sha256sum $D/nflasha15_official.img 2>/dev/null)
OH=$1
echo "prod_sd=$PH"
echo "off_sd=$OH"
if [ "$PH" != "''' + PROD_SHA.encode() + b'''" ]; then
  echo "ABORT: prod image hash mismatch"; umount $D 2>/dev/null; exit 2
fi
if [ "$OH" != "''' + OFF_SHA.encode() + b'''" ]; then
  echo "ABORT: official image hash mismatch"; umount $D 2>/dev/null; exit 3
fi
echo "STEP2 write prod"
dd if=$D/usr_prod_a7m3_v1.img of=/dev/nflasha15 bs=1M
echo "dd_prod_rc=$?"
sync
echo "STEP3 verify prod (whole partition)"
$BB sha256sum /dev/nflasha15
echo "STEP4 write official (rollback)"
dd if=$D/nflasha15_official.img of=/dev/nflasha15 bs=1M
echo "dd_off_rc=$?"
sync
echo "STEP5 verify official (first 217,267,200 B)"
dd if=/dev/nflasha15 bs=1024 count=212175 2>/dev/null | $BB sha256sum
echo "STEP6 done"
umount $D 2>/dev/null
''')

DRY_SH = (b'''#!/bin/sh
exec >/tmp/jiritsu/reh.log 2>&1
BB=/bin/busybox
D=/tmp/jiritsu/sd
echo "STEP0 dry start"
umount $D 2>/dev/null
mkdir -p $D
if mount -t vfat /dev/mmcb1 $D 2>/dev/null; then echo "mount=mmcb1"
elif mount -t vfat /dev/mmca1 $D 2>/dev/null; then echo "mount=mmca1"
else echo "ABORT: cannot mount SD"; exit 1; fi
ls -l $D
echo "STEP1 hash sources"
$BB sha256sum $D/usr_prod_a7m3_v1.img $D/nflasha15_official.img
echo "DRY done (no block device write)"
umount $D 2>/dev/null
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


def read_log():
    j = jl.connect(timeout=90, verbose=False)
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return None
    st, log = rd(j, REMOTE + '/reh.log')
    try:
        j.stop()
    except Exception:
        pass
    if st != 0:
        return None
    return log.decode('latin1', errors='replace')


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--run', action='store_true')
    ap.add_argument('--dry', action='store_true')
    ap.add_argument('--poll', action='store_true')
    a = ap.parse_args()

    if a.poll:
        txt = read_log()
        print(txt if txt else '(no log)')
        return 0

    script = DRY_SH if a.dry else RUN_SH
    j = jl.connect(timeout=90, verbose=True)
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return 1
    print('run.sh :', wr(j, REMOTE + '/run.sh', script))
    print('payload:', wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read()))
    try:
        j.stop()
    except Exception:
        pass
    print('deployed; waiting...')
    time.sleep(10 if a.dry else 20)

    if a.dry:
        print(read_log())
        return 0

    # 轮询日志直到 STEP6 done 或超时
    for i in range(25):
        time.sleep(30)
        txt = read_log()
        if txt:
            print('--- poll %d ---' % i)
            print(txt[-3000:])
            if 'STEP6 done' in txt or 'ABORT' in txt:
                return 0
    print('timeout waiting for completion')
    return 2


if __name__ == '__main__':
    sys.exit(main())
