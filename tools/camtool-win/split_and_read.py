import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)
import jiritsu_lib as jl

REMOTE = '/tmp/jiritsu'
R_LIB = REMOTE + '/libJit.so'
R_RUN = REMOTE + '/run.sh'
R_LOG = REMOTE + '/split.log'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')
TOTAL = 1153748
CHUNK = 32768
N = (TOTAL + CHUNK - 1) // CHUNK

RUN_SH = ('''#!/bin/sh
exec >/tmp/jiritsu/split.log 2>&1
cd /tmp/jiritsu
i=0
while [ $i -lt %d ]; do
  dd if=backup.bin of=chunk_$i.bin bs=%d skip=$i count=1 2>/dev/null
  i=$((i+1))
done
ls -l chunk_*.bin | tail -3
echo split_done
''' % (N, CHUNK)).encode()

def connect():
    return jl.connect(timeout=90, verbose=True)

def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    st, _ = j.jiritsu(16, b'\0\xff\0' + data)
    return ('write', st)

def rd(j, path, payload=b'\0\xff\0'):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, payload)

j = connect()
if not j:
    print('connect failed', jl.LAST_ERROR); sys.exit(1)
print('write run.sh:', wr(j, R_RUN, RUN_SH))
blob = open(PAYLOAD, 'rb').read()
print('deploy libJit.so:', wr(j, R_LIB, blob))
try:
    j.stop()
except Exception:
    pass
time.sleep(8)

j2 = connect()
if not j2:
    print('reconnect failed', jl.LAST_ERROR); sys.exit(2)
st, log = rd(j2, R_LOG)
print('split.log st=%r len=%s' % (st, len(log)))
print(log.decode('latin1', errors='replace')[:800])

buf = bytearray()
ok = 0
for i in range(N):
    st, data = rd(j2, '%s/chunk_%d.bin' % (REMOTE, i))
    if st != 0 or not data:
        print('chunk %d failed st=%r len=%s' % (i, st, len(data)))
        break
    buf += data
    ok += 1
print('chunks read:', ok, 'bytes:', len(buf))
if len(buf) > 0:
    out = os.path.join(WS, 'a7m3_Backup_real.bin')
    open(out, 'wb').write(bytes(buf))
    print('saved', out, len(buf))
try:
    j2.stop()
except Exception:
    pass
