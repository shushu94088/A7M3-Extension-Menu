import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
sys.path.insert(0, WS)
import jiritsu_lib as jl

j = jl.connect(timeout=60, verbose=True)
if not j:
    print('connect failed', jl.LAST_ERROR); sys.exit(1)

def call(name, fn):
    try:
        r = fn()
        if isinstance(r, tuple):
            print('%-38s -> %r len=%s' % (name, r[0], len(r[1])))
        else:
            print('%-38s -> %r' % (name, r))
    except Exception as e:
        print('%-38s !! %s: %s' % (name, type(e).__name__, e))

call('jiritsu(0x4001 MODE)', lambda: j.jiritsu(0x4001))
call('jiritsu(0x4002 MOUNT)', lambda: j.jiritsu(0x4002))
call('file_read /tmp/jiritsu/tmmc.jit', lambda: j.file_read('/tmp/jiritsu/tmmc.jit'))
call('select /tmp/jiritsu', lambda: j.jiritsu(15, b'\0/tmp/jiritsu\0'))
call('read after mount', lambda: j.jiritsu(17, b'\0\xff\0'))
for p in ('/tmp/jiritsu/.', '/tmp/jiritsu/tmmc.jit', '/version.txt', '/dev/nflasha15'):
    call('select %s' % p, lambda p=p: j.jiritsu(15, b'\0' + p.encode() + b'\0'))
try:
    j.stop()
except Exception:
    pass
