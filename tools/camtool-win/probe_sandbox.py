import os, sys, time
WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '30000')
sys.path.insert(0, WS)
import jiritsu_lib as jl

j = jl.connect(timeout=60, verbose=True)
if not j:
    print('connect failed', jl.LAST_ERROR); sys.exit(1)
print('connected')

def st(name, fn):
    try:
        r = fn()
        if isinstance(r, tuple):
            print('%-34s -> st=%r len=%s %s' % (name, r[0], len(r[1]), r[1][:12].hex()))
        else:
            print('%-34s -> %r' % (name, r))
    except Exception as e:
        print('%-34s !! %s: %s' % (name, type(e).__name__, e))

# 1) 沙箱写入 + 读回
print('--- sandbox write/read ---')
st("select /tmp/jiritsu/probe.txt", lambda: j.jiritsu(15, b'\0/tmp/jiritsu/probe.txt\0'))
st("write(16) 'hello'", lambda: j.jiritsu(16, b'\0\xff\0' + b'hello'))
st("select again", lambda: j.jiritsu(15, b'\0/tmp/jiritsu/probe.txt\0'))
st("read(17) variant A", lambda: j.jiritsu(17, b'\0\xff\0'))
st("select again2", lambda: j.jiritsu(15, b'\0/tmp/jiritsu/probe.txt\0'))
st("read(17) variant B", lambda: j.jiritsu(17, b'\0\xff'))
st("select again3", lambda: j.jiritsu(15, b'\0/tmp/jiritsu/probe.txt\0'))
st("read(17) variant C", lambda: j.jiritsu(17, b'\0'))

# 2) 命令扫描（只扫小号命令，避开 0x4003 等危险命令）
print('--- command scan (1..32) ---')
for cmd in range(1, 33):
    try:
        r = j.jiritsu(cmd, b'')
        if isinstance(r, tuple):
            code, data = r
            if code != 128 and code != 0x10000000 | 0x10000006:
                print('cmd %-3d -> st=%r len=%s %s' % (cmd, code, len(data), data[:16].hex()))
        else:
            print('cmd %-3d -> %r' % (cmd, r))
    except Exception as e:
        print('cmd %-3d !! %s' % (cmd, e))
try:
    j.stop()
except Exception:
    pass
print('done')
