import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
sys.path.insert(0, WS)

import jiritsu_lib as jl

j = jl.connect(timeout=60, verbose=True)
if not j:
    print('connect failed; LAST_ERROR=', jl.LAST_ERROR)
    sys.exit(1)
print('connected')

def show(name, fn):
    try:
        r = fn()
        if isinstance(r, tuple) and len(r) == 2:
            a, b = r
            blen = len(b) if hasattr(b, '__len__') else '?'
            print('%-30s -> %r len=%s' % (name, a, blen))
        else:
            print('%-30s -> %r' % (name, r))
    except Exception as e:
        print('%-30s !! %s: %s' % (name, type(e).__name__, e))

show('file_read /version.txt', lambda: j.file_read('/version.txt'))
show('file_read /', lambda: j.file_read('/'))
show('select /', lambda: j.select('/'))
show('jiritsu(1)', lambda: j.jiritsu(1))
show('jiritsu(2)', lambda: j.jiritsu(2))
show('mem_dump 0x8000,16', lambda: j.mem_dump(0x8000, 16))
try:
    j.stop()
except Exception:
    pass
