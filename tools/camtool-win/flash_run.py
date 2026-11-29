"""a7M3 /usr 刷写/回滚执行器（服务模式 + Jiritsu + SD 卡）。

用法（PC 端，Windows）：
  uv run --with pyusb --with libusb-package --with pycryptodome python camtool-win\\flash_run.py --step dry
  uv run --with pyusb --with libusb-package --with pycryptodome python camtool-win\\flash_run.py --step prod --yes
  uv run --with pyusb --with libusb-package --with pycryptodome python camtool-win\\flash_run.py --step rollback --yes

--step dry      只挂载 SD、列文件、报告大小（不写任何块设备）
--step prod     写生产镜像 usr_prod_a7m3_v1.img（需 --yes）
--step rollback 写官方镜像 nflasha15_official.img（需 --yes）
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

HEADER = b'''#!/bin/sh
exec >/tmp/jiritsu/flash.log 2>&1
D=/tmp/jiritsu/sd
umount $D 2>/dev/null
mkdir -p $D
if mount -t vfat /dev/mmcb1 $D 2>/dev/null; then
  echo "mount=mmcb1"
elif mount -t vfat /dev/mmca1 $D 2>/dev/null; then
  echo "mount=mmca1"
else
  echo "FAIL: cannot mount SD"
  exit 1
fi
ls -l $D
'''

TAIL = b'''umount $D 2>/dev/null
echo "== end =="
'''

DRY = HEADER + b'''echo "== dry run: no block device write =="
ls -l $D/usr_prod_a7m3_v1.img $D/nflasha15_official.img 2>&1
''' + TAIL

PROD = HEADER + b'''IMG=$D/usr_prod_a7m3_v1.img
[ -f "$IMG" ] || { echo "FAIL: missing $IMG"; exit 1; }
echo "== WRITE prod -> /dev/nflasha15 =="
dd if=$IMG of=/dev/nflasha15 bs=1M
echo "dd_rc=$?"
sync
echo "== readback =="
dd if=/dev/nflasha15 of=$D/readback.img bs=1M count=300
echo "rb_rc=$?"
sync
''' + TAIL

ROLLBACK = HEADER + b'''IMG=$D/nflasha15_official.img
[ -f "$IMG" ] || { echo "FAIL: missing $IMG"; exit 1; }
echo "== ROLLBACK official -> /dev/nflasha15 =="
dd if=$IMG of=/dev/nflasha15 bs=1M
echo "dd_rc=$?"
sync
echo "== readback =="
dd if=/dev/nflasha15 of=$D/readback_rollback.img bs=1M count=300
echo "rb_rc=$?"
sync
''' + TAIL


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
    ap.add_argument('--step', choices=['dry', 'prod', 'rollback'], required=True)
    ap.add_argument('--yes', action='store_true', help='真正写入块设备（prod/rollback 必填）')
    a = ap.parse_args()

    script = {'dry': DRY, 'prod': PROD, 'rollback': ROLLBACK}[a.step]
    if a.step != 'dry' and not a.yes:
        print('REFUSE: %s 会写 /dev/nflasha15，必须显式加 --yes' % a.step)
        return 2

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
    time.sleep(8 if a.step == 'dry' else 20)

    j2 = jl.connect(timeout=90, verbose=True)
    if not j2:
        print('reconnect failed:', jl.LAST_ERROR)
        return 2
    st, log = rd(j2, REMOTE + '/flash.log')
    print('flash.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
