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
OUTDIR = os.path.join(WS, 'cam_dump')
os.makedirs(OUTDIR, exist_ok=True)
CHUNK = 16384
SRC = '/log/AccessLog.dat'
TOTAL = 2097220
N = (TOTAL + CHUNK - 1) // CHUNK
BATCH = 48
print('total chunks', N)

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

def run_batch(start, count, tag):
    run_sh = ('''#!/bin/sh
exec >/tmp/jiritsu/batch.log 2>&1
cd /tmp/jiritsu
rm -f c_*.bin
i=0
while [ $i -lt %d ]; do
  dd if=%s of=c_$i.bin bs=%d skip=$((%d+i)) count=1 2>/dev/null
  i=$((i+1))
done
echo batch_done
''' % (count, SRC, CHUNK, start)).encode()
    j = connect_fresh()
    if not j:
        print('batch', tag, 'connect failed', jl.LAST_ERROR); return b''
    print('batch', tag, 'deploy:', wr(j, REMOTE + '/run.sh', run_sh), wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read()))
    try: j.stop()
    except Exception: pass
    time.sleep(7)
    j2 = connect_fresh()
    if not j2:
        print('batch', tag, 'reconnect failed', jl.LAST_ERROR); return b''
    st, log = rd(j2, REMOTE + '/batch.log')
    buf = bytearray()
    for i in range(count):
        st, data = rd(j2, '%s/c_%d.bin' % (REMOTE, i))
        if st != 0 or not data:
            print('batch', tag, 'chunk', i, 'failed st=%r' % st); break
        buf += data
    try: j2.stop()
    except Exception: pass
    print('batch', tag, 'got', len(buf))
    return bytes(buf)

out = bytearray()
start = 0
while start < N:
    count = min(BATCH, N - start)
    out += run_batch(start, count, '%d..%d' % (start, start + count - 1))
    start += count

print('total', len(out), 'expect', TOTAL)
if out:
    p = os.path.join(OUTDIR, 'AccessLog.dat')
    open(p, 'wb').write(out)
    print('saved', p, hashlib.sha256(out).hexdigest()[:16])
