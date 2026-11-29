import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
sys.path.insert(0, WS)
import jiritsu_lib as jl

REMOTE = '/tmp/jiritsu'
R_LIB = REMOTE + '/libJit.so'
R_RUN = REMOTE + '/run.sh'
R_OUT = REMOTE + '/out.txt'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')

RUN_SH = b'''#!/bin/sh
exec >/tmp/jiritsu/out.txt 2>&1
echo "== camtool a7m3 payload =="
uname -a
cat /proc/version
echo "== /setting =="
ls -l /setting
echo "== dd backup =="
dd if=/setting/Backup.bin of=/tmp/jiritsu/backup.bin bs=4096 2>/tmp/jiritsu/dd.err
echo "dd rc=$?"
echo "== ls /tmp/jiritsu =="
ls -l /tmp/jiritsu
echo "== end =="
'''

def connect():
    j = jl.connect(timeout=60, verbose=True)
    return j

def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        print('  select %s -> %r' % (path, st)); return None
    st, resp = j.jiritsu(16, b'\0\xff\0' + data)
    print('  write %s (%d bytes) -> st=%r' % (path, len(data), st))
    return st

def rd(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')

j = connect()
if not j:
    print('connect failed:', jl.LAST_ERROR); sys.exit(1)

print('--- write run.sh ---')
wr(j, R_RUN, RUN_SH)
st, data = rd(j, R_RUN)
print('  readback st=%r len=%s' % (st, len(data)))

blob = open(PAYLOAD, 'rb').read()
print('--- deploy libJit.so (%d bytes) ---' % len(blob))
st = wr(j, R_LIB, blob)
if st != 0:
    for pad in (4, 8, 12, 16):
        print('  retry pad=%d' % pad)
        st = wr(j, R_LIB, blob + b'\x00' * pad)
        if st == 0:
            break
print('deploy status:', st)

print('--- wait for payload ---')
time.sleep(6)
try:
    j.stop()
except Exception:
    pass
time.sleep(2)

print('--- reconnect and read out.txt ---')
j2 = jl.connect(timeout=60, verbose=True)
if not j2:
    print('reconnect failed:', jl.LAST_ERROR)
    sys.exit(2)
st, out = rd(j2, R_OUT)
print('out.txt st=%r len=%s' % (st, len(out)))
if len(out):
    print(out.decode('latin1', errors='replace')[:2000])
else:
    print('no output file')
st, b = rd(j2, REMOTE + '/backup.bin')
print('backup.bin st=%r len=%s' % (st, len(b)))
if st == 0 and len(b) > 0:
    open(os.path.join(WS, 'a7m3_Backup.bin'), 'wb').write(b)
    print('saved a7m3_Backup.bin', len(b))
try:
    j2.stop()
except Exception:
    pass
