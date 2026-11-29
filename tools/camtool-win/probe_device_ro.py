"""a7M3 只读设备探针（服务模式 0x0336 + Jiritsu）。

只做读取：/proc/partitions、/dev/nflasha* 列表、sysfs 大小、nflasha15 前 4 KiB 的字节数。
写 /tmp/jiritsu 的 payload/log（服务模式通道要求），不写任何块设备。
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
exec >/tmp/jiritsu/ro.log 2>&1
echo "== uname =="
uname -a
echo "== cmdline =="
cat /proc/cmdline
echo "== /proc/partitions =="
cat /proc/partitions
echo "== /dev/nflasha* =="
ls -l /dev/nflasha* 2>/dev/null
echo "== sysblock =="
ls /sys/block 2>/dev/null
for d in /sys/block/*; do
  n=${d##*/}
  if [ -f "$d/size" ]; then
    s=$(cat "$d/size")
    echo "$n sectors=$s bytes=$((s * 512))"
  fi
done
echo "== nflasha15 first 4k (read-only) =="
dd if=/dev/nflasha15 bs=4096 count=1 of=/tmp/jiritsu/n15_head.bin 2>/dev/null
echo "dd_rc=$?"
wc -c < /tmp/jiritsu/n15_head.bin
echo "== mounts =="
cat /proc/mounts
echo "== /setting =="
ls -l /setting 2>/dev/null
echo "== /mnt =="
ls -l /mnt 2>/dev/null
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
    st, log = rd(j2, REMOTE + '/ro.log')
    print('ro.log st=%r len=%s' % (st, len(log)))
    print(log.decode('latin1', errors='replace'))
    # 首 4KiB 十六进制（前 128 字节）
    st2, head = rd(j2, REMOTE + '/n15_head.bin')
    print('n15_head st=%r len=%s' % (st2, len(head) if head else 0))
    if head:
        print('head[:128] =', head[:128].hex())
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
