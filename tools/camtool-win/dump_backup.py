import os, sys, time, hashlib
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)
import usb.core, usb.util
import usb.backend.libusb1
import libusb_package
import jiritsu_lib as jl

REMOTE = '/tmp/jiritsu'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')
TOTAL = 1153748
CHUNK = 16384
N = (TOTAL + CHUNK - 1) // CHUNK
print('chunks:', N, 'chunk size:', CHUNK)

RUN_SH = ('''#!/bin/sh
exec >/tmp/jiritsu/split2.log 2>&1
cd /tmp/jiritsu
i=0
while [ $i -lt %d ]; do
  dd if=backup.bin of=c_$i.bin bs=%d skip=$i count=1 2>/dev/null
  i=$((i+1))
done
echo split2_done
''' % (N, CHUNK)).encode()

def backend():
    return usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)

def reset_all(settle=8):
    for pid in (0x0c02, 0x0336):
        d = usb.core.find(idVendor=0x054c, idProduct=pid, backend=backend())
        if d is not None:
            try: d.reset()
            except Exception: pass
            try: usb.util.dispose_resources(d)
            except Exception: pass
    time.sleep(settle)

def connect_fresh():
    reset_all()
    return jl.connect(timeout=90, verbose=False)

def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0: return ('select', st)
    st, _ = j.jiritsu(16, b'\0\xff\0' + data)
    return ('write', st)

def rd(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0: return st, b''
    return j.jiritsu(17, b'\0\xff\0')

j = connect_fresh()
if not j:
    print('connect failed', jl.LAST_ERROR); sys.exit(1)
print('run.sh:', wr(j, REMOTE + '/run.sh', RUN_SH))
print('payload:', wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read()))
try: j.stop()
except Exception: pass
time.sleep(8)

j2 = connect_fresh()
if not j2:
    print('reconnect failed', jl.LAST_ERROR); sys.exit(2)
st, log = rd(j2, REMOTE + '/split2.log')
print('split2.log:', log.decode('latin1', errors='replace')[:200])

buf = bytearray()
for i in range(N):
    st, data = rd(j2, '%s/c_%d.bin' % (REMOTE, i))
    if st != 0 or not data:
        print('chunk %d failed st=%r len=%s' % (i, st, len(data)))
        break
    buf += data
print('read bytes:', len(buf), '(expect %d)' % TOTAL)
if len(buf) == TOTAL:
    out = os.path.join(WS, 'a7m3_Backup_real.bin')
    open(out, 'wb').write(bytes(buf))
    print('saved', out, hashlib.sha256(bytes(buf)).hexdigest())
try: j2.stop()
except Exception: pass
