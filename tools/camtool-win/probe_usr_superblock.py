"""读取 /dev/nflasha15 的 ext2 超级块（只读），判断当前 /usr 文件系统大小。"""
import os
import struct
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
exec >/tmp/jiritsu/sb.log 2>&1
dd if=/dev/nflasha15 bs=4096 count=1 of=/tmp/jiritsu/sb.bin 2>/dev/null
echo "dd_rc=$?"
ls -l /tmp/jiritsu/sb.bin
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
    st, log = rd(j2, REMOTE + '/sb.log')
    print('sb.log:', log.decode('latin1', errors='replace'))
    st, sb = rd(j2, REMOTE + '/sb.bin')
    print('sb st=%r len=%s' % (st, len(sb) if sb else 0))
    if sb and len(sb) >= 2048:
        s = sb[1024:2048]
        inodes, blocks, rblocks = struct.unpack_from('<III', s, 0)
        log_bs = struct.unpack_from('<I', s, 0x18)[0]
        magic = struct.unpack_from('<H', s, 0x38)[0]
        label = s[0x78:0x88].split(b'\0')[0]
        bs = 1024 << log_bs
        print('magic=0x%04x inodes=%d blocks=%d free=%d block_size=%d fs_bytes=%d label=%r'
              % (magic, inodes, blocks, rblocks, bs, blocks * bs, label))
    try:
        j2.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
