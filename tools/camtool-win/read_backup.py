import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)
import jiritsu_lib as jl

EXPECT = 1153748

def connect():
    return jl.connect(timeout=60, verbose=True)

j = connect()
if not j:
    print('connect failed:', jl.LAST_ERROR); sys.exit(1)

st, _ = j.jiritsu(15, b'\0/tmp/jiritsu/backup.bin\0')
print('select:', st)
st, data = j.jiritsu(17, b'\0\xff\0')
print('read st=%r len=%s (expect %d)' % (st, len(data), EXPECT))
if len(data) > 0:
    out = os.path.join(WS, 'a7m3_Backup_real.bin')
    open(out, 'wb').write(data)
    print('saved', out, len(data))
try:
    j.stop()
except Exception:
    pass
