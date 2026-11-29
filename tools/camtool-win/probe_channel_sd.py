"""通道能力测试 + SD 卡内容检查（只读为主；仅写 /tmp/jiritsu 的测试文件）。

1) 写 16 KiB 测试文件并回读校验（验证 Jiritsu 写通道）
2) 试 32 KiB（确认上限）
3) 挂载 SD 卡（mmcb30p1）只读，列根目录，检查是否已有两个镜像
"""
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
exec >/tmp/jiritsu/sd.log 2>&1
mkdir -p /mnt/sd
echo "== mount sd (ro) =="
mount -t vfat -o ro /dev/mmcb30p1 /mnt/sd 2>&1
echo "mount_rc=$?"
echo "== ls /mnt/sd =="
ls -l /mnt/sd 2>&1
echo "== check images =="
for f in /mnt/sd/usr_prod_a7m3_v1.img /mnt/sd/nflasha15_official.img; do
  if [ -f "$f" ]; then
    echo "FOUND $f"
  else
    echo "missing $f"
  fi
done
echo "== df =="
df -h /mnt/sd 2>&1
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

    payload16 = bytes(range(256)) * 64          # 16384
    payload32 = bytes(range(256)) * 128         # 32768
    print('write 16k:', wr(j, REMOTE + '/w16.bin', payload16))
    st, back = rd(j, REMOTE + '/w16.bin')
    print('read  16k: st=%r len=%s match=%s' % (st, len(back) if back else 0, back == payload16))
    print('write 32k:', wr(j, REMOTE + '/w32.bin', payload32))
    st, back2 = rd(j, REMOTE + '/w32.bin')
    print('read  32k: st=%r len=%s match=%s' % (st, len(back2) if back2 else 0, back2 == payload32))

    print('deploy sd probe:', wr(j, REMOTE + '/run.sh', RUN_SH),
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
    st, log = rd(j2, REMOTE + '/sd.log')
    print('sd.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
