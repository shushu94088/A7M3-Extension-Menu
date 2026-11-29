"""查看上传 worker 状态（prog / size / w.log）。"""
import os
import sys
import time

WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'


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
    for name in ('/prog', '/size.txt', '/w.log', '/worker.pid'):
        try:
            st, b = rd(j, REMOTE + name)
            print('%-14s st=%r len=%s %r' % (name, st, len(b) if b else 0,
                                             (b or b'')[:200]))
        except Exception as e:
            print(name, 'ERR', e)
    try:
        j.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
