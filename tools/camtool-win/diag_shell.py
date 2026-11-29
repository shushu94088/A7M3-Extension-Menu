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
PAYLOAD = os.path.join(WS, 'libJit_exec.so')
RUN_SH = b'''#!/bin/sh
exec >/tmp/jiritsu/diag.log 2>&1
echo "== pwd/ls =="
cd /tmp/jiritsu
ls -l
echo "== df =="
df -h /tmp/jiritsu
df -h /tmp
echo "== dd test =="
dd if=backup.bin of=chunk_0.bin bs=32768 skip=0 count=1
echo "dd0 rc=$?"
ls -l chunk_0.bin
echo "== mount =="
mount
echo "== end =="
'''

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
    return jl.connect(timeout=90, verbose=True)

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
time.sleep(6)

j2 = connect_fresh()
if not j2:
    print('reconnect failed', jl.LAST_ERROR); sys.exit(2)
st, log = rd(j2, REMOTE + '/diag.log')
print('diag.log st=%r len=%s' % (st, len(log)))
print(log.decode('latin1', errors='replace')[:3000])
try: j2.stop()
except Exception: pass
