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

RUN_SH = b'''#!/bin/sh
exec >/tmp/jiritsu/collect.log 2>&1
cd /tmp/jiritsu
echo "== mode ==" ; ls -l /setting/mode > ls_mode.txt 2>&1
echo "== appfw_infra ==" ; ls -l /setting/appfw_infra > ls_appfw.txt 2>&1
echo "== updater ==" ; ls -l /setting/updater > ls_updater.txt 2>&1
echo "== gps ==" ; ls -l /setting/gps > ls_gps.txt 2>&1
echo "== log ==" ; ls -l /log > ls_log.txt 2>&1
echo "== dmode ==" ; cat /setting/mode/dmode > dmode.txt 2>&1
echo "== warm ==" ; cat /setting/mode/warm.mode > warm.txt 2>&1
echo "== dmmconfig ==" ; cp /setting/DmmConfig.bin DmmConfig.bin 2>/dev/null ; echo rc=$?
echo "== ulogio ==" ; cat /setting/ulogio.bin > ulogio.bin 2>&1 ; echo rc=$?
ls -l > ls_all.txt
echo collect_done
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

files = ['collect.log', 'ls_mode.txt', 'ls_appfw.txt', 'ls_updater.txt', 'ls_gps.txt',
         'ls_log.txt', 'dmode.txt', 'warm.txt', 'ulogio.bin', 'ls_all.txt']
for f in files:
    st, data = rd(j2, REMOTE + '/' + f)
    print('%-16s st=%r len=%s' % (f, st, len(data)))
    if st == 0 and data:
        open(os.path.join(OUTDIR, f), 'wb').write(data)

# DmmConfig.bin 分片读
total = 76524
n = (total + CHUNK - 1) // CHUNK
buf = bytearray()
for i in range(n):
    st, data = rd(j2, '%s/cfg_%d.bin' % (REMOTE, i))
    if st != 0 or not data:
        print('cfg chunk %d failed st=%r' % (i, st)); break
    buf += data
if buf:
    open(os.path.join(OUTDIR, 'DmmConfig.bin'), 'wb').write(bytes(buf))
    print('DmmConfig bytes', len(buf), hashlib.sha256(bytes(buf)).hexdigest()[:16])
try: j2.stop()
except Exception: pass
