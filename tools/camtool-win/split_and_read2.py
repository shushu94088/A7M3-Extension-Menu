import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)
import usb.core, usb.util
import usb.backend.libusb1
import libusb_package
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

def backend():
    return usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)

def reset_all(settle=8):
    for pid in (0x0c02, 0x0336):
        d = usb.core.find(idVendor=0x054c, idProduct=pid, backend=backend())
        if d is not None:
            try:
                d.reset()
            except Exception:
                pass
            try:
                usb.util.dispose_resources(d)
            except Exception:
                pass
    time.sleep(settle)

def connect_fresh():
    reset_all()
    return jl.connect(timeout=90, verbose=True)

def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    st, _ = j.jiritsu(16, b'\0\xff\0' + data)
    return ('write', st)

def rd(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')

j = connect_fresh()
if not j:
    print('phase1 connect failed', jl.LAST_ERROR); sys.exit(1)
print('run.sh:', wr(j, R_RUN, RUN_SH))
blob = open(PAYLOAD, 'rb').read()
print('payload:', wr(j, R_LIB, blob))
try:
    j.stop()
except Exception:
    pass
time.sleep(6)

j2 = connect_fresh()
if not j2:
    print('phase2 connect failed', jl.LAST_ERROR); sys.exit(2)
st, log = rd(j2, R_LOG)
print('split.log st=%r len=%s' % (st, len(log)))
print(log.decode('latin1', errors='replace')[:600])

buf = bytearray()
for i in range(N):
    st, data = rd(j2, '%s/chunk_%d.bin' % (REMOTE, i))
    if st != 0 or not data:
        print('chunk %d failed st=%r len=%s' % (i, st, len(data)))
        break
    buf += data
print('total bytes:', len(buf))
if buf:
    out = os.path.join(WS, 'a7m3_Backup_real.bin')
    open(out, 'wb').write(bytes(buf))
    print('saved', out, len(buf))
try:
    j2.stop()
except Exception:
    pass
