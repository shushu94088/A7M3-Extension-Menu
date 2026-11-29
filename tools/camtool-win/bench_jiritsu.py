"""测 Jiritsu 写/读吞吐，评估 USB 通道刷写可行性。"""
import os
import sys
import time

WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'
BLOB = bytes(range(256)) * 64  # 16 KiB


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
    p = REMOTE + '/bench.bin'
    n = 50
    t0 = time.time()
    ok_w = 0
    for i in range(n):
        st = wr(j, p, BLOB)
        if st == ('write', 0):
            ok_w += 1
    t1 = time.time()
    ok_r = 0
    for i in range(n):
        st, data = rd(j, p)
        if st == 0 and len(data) == len(BLOB):
            ok_r += 1
    t2 = time.time()
    print('writes ok %d/%d, %.1f ms/op -> %.0f KB/s' % (ok_w, n, (t1 - t0) * 1000 / n, (ok_w * 16) / (t1 - t0)))
    print('reads  ok %d/%d, %.1f ms/op -> %.0f KB/s' % (ok_r, n, (t2 - t1) * 1000 / n, (ok_r * 16) / (t2 - t1)))
    try:
        j.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
