import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
sys.path.insert(0, WS)
import jiritsu_lib as jl

j = jl.connect(timeout=60, verbose=True)
if not j:
    print('connect failed', jl.LAST_ERROR); sys.exit(1)

def sel(path):
    try:
        st, data = j.jiritsu(15, b'\0' + path.encode() + b'\0')
        print('select %-28s -> st=%r len=%s' % (path, st, len(data)))
        return st
    except Exception as e:
        print('select %-28s !! %s' % (path, e)); return None

def rd():
    try:
        st, data = j.jiritsu(17, b'\0\xff\0')
        print('   read -> st=%r len=%s head=%s' % (st, len(data), data[:16].hex()))
        return st, data
    except Exception as e:
        print('   read !! %s' % e); return None, b''

for path in ('/', '/proc/version', '/setting/Backup.bin', '/tmp', '/tmp/jiritsu'):
    if sel(path) == 0:
        rd()

print('--- pfunc 0xff01 file_read ---')
for name in ('/version.txt', '/tmp/jiritsu/tmmc.jit'):
    try:
        resp, data = j.file_read(name)
        print('file_read %-24s resp=%r len=%s' % (name, resp, len(data)))
    except Exception as e:
        print('file_read %-24s !! %s' % (name, e))
try:
    j.stop()
except Exception:
    pass
