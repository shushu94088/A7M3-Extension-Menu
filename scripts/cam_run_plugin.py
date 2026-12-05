"""通用纯 RAM 插件注入器：上传任意插件 .so 并注入 im.elf，回读 addon.log。

环境变量：
  PLUGIN_PATH  本地 .so 路径（默认 ram_ext_m3/build/m3_menu_probe2.so）
"""
import os
import sys
import time

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
HERE = os.path.dirname(os.path.abspath(__file__))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import usb.core  # noqa: E402
import usb.util  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

BE = usb.backend.libusb0.get_backend()
jl.libusb_backend = lambda: BE


def reset_cam_usb():
    try:
        devs = list(usb.core.find(find_all=True, idVendor=0x054c, backend=BE))
    except Exception:
        return
    for d in devs:
        try:
            d.reset()
        except Exception:
            pass
        try:
            usb.util.dispose_resources(d)
        except Exception:
            pass
        time.sleep(1.5)


def connect_robust():
    for attempt in (1, 2, 3):
        try:
            j = jl.connect(timeout=60, verbose=True)
        except Exception as e:
            print('connect exception attempt %d: %s' % (attempt, type(e).__name__))
            j = None
        if j:
            return j
        print('connect failed attempt %d, reset usb...' % attempt)
        reset_cam_usb()
        time.sleep(3)
    return None

REMOTE = '/tmp/jiritsu'
R_RUN = REMOTE + '/run.sh'
R_LIB = REMOTE + '/libJit.so'
R_INJ = REMOTE + '/injector'
PAYLOAD = os.path.join(WS, 'payload', 'libJit_exec.so')
INJECTOR = os.path.join(HERE, 'injector', 'injector')
PLUGIN = os.environ.get('PLUGIN_PATH') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'plugins', 'm3_tab7d.so')
_plist = os.environ.get('PLUGIN_PATHS')
PLUGINS = [x.strip() for x in _plist.split(';') if x.strip()] if _plist else [PLUGIN]
OUT = REMOTE + '/out_plugin.txt'

# flash 里用固定名（不累积）；RAM 里用唯一名（保证 dlopen 真正重新加载/执行构造函数）
TAG = 'v%d' % (int(time.time() * 1000) % 10000000)
NAME = 'plugin.so'
BT_NAME = 'plugin_%s.so' % TAG
R_PLUGIN = REMOTE + '/' + NAME
BT_PLUGIN = '/tmp_bt/' + BT_NAME

def build_cmd(n):
    L = [
        '#!/bin/sh\n',
        'exec > /tmp/jiritsu/out_plugin.txt 2>&1\n',
        'S=/tmp_bt\n',
        'if ! touch $S/.wt 2>/dev/null; then\n',
        '  mount -t tmpfs -o size=2048k none /tmp_bt 2>/dev/null\n',
        '  touch $S/.wt 2>/dev/null || S=/tmp/jiritsu\n',
        'fi\n',
        'rm -f $S/.wt $S/*.so /tmp/jiritsu/*_v*.so 2>/dev/null\n',
        'df -k /tmp 2>/dev/null | tail -2\n',
        'IM=""\n',
        'for d in /proc/[0-9]*; do\n',
        '  n=$(cat $d/comm 2>/dev/null)\n',
        '  if [ "$n" = "im.elf" ]; then IM=$d; fi\n',
        'done\n',
        'echo "im=$IM"\n',
        'cp /tmp/jiritsu/injector $S/injector\n',
        'chmod +x $S/injector\n',
        'rm -f $S/addon.log /tmp/m3_probe_test.log\n',
        'P=${IM#/proc/}\n',
        'echo "P=$P"\n',
        'echo "stage=$S"\n',
        'fail=0\n',
    ]
    for k in range(n):
        L += [
            'cp /tmp/jiritsu/p%d.so $S/p%d.so\n' % (k, k),
            'chmod +x $S/p%d.so\n' % k,
            'echo "== plugin %d =="\n' % k,
            '$S/injector $P $S/p%d.so\n' % k,
            'rc=$?\n',
            'echo "PLUGIN %d rc=$rc"\n' % k,
            '[ $rc -ne 0 ] && fail=1\n',
            'sleep 1\n',
        ]
    L += [
        'echo "ALL_OK=$fail"\n',
        'echo "PLUGIN_SEGS=$(grep -c plugin_v /proc/$P/maps 2>/dev/null)"\n',
        'echo "== addon.log =="\n',
        'cat $S/addon.log 2>/dev/null\n',
        'echo "== done =="\n',
    ]
    return ''.join(L).encode()


def write_file(j, path, data):
    # jiritsu select+write（已验证 30KB 可写）
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def read_file(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')


def main():
    j = connect_robust()
    if not j:
        print('connect failed:', jl.LAST_ERROR)
        return 1
    print('mount:', j.jiritsu(0x4002))
    time.sleep(0.6)
    blob = open(PAYLOAD, 'rb').read()
    inj = open(INJECTOR, 'rb').read()
    datas = []
    for pp in PLUGINS:
        datas.append((os.path.basename(pp), open(pp, 'rb').read()))
    print('injector:', write_file(j, R_INJ, inj))
    for idx, (nm, data) in enumerate(datas):
        print('plugin[%d]: %s %d B' % (idx, nm, len(data)),
              write_file(j, '/tmp/jiritsu/p%d.so' % idx, data))
    print('run.sh:', write_file(j, R_RUN, build_cmd(len(datas))))
    print('libJit:', write_file(j, R_LIB, blob))
    time.sleep(3.0)

    t0 = time.time()
    pad = 0
    out = b''
    while time.time() - t0 < 60:
        try:
            st, data = read_file(j, OUT)
        except Exception:
            data = b''
        if data and b'== done ==' in data:
            out = data
            break
        if time.time() - t0 > 3.0 and pad < 3 and not data:
            pad += 1
            print('payload retry pad', pad)
            write_file(j, R_LIB, blob + b'\x00' * (pad * 4))
        time.sleep(0.8)

    print('out len=%d' % len(out))
    text = out.decode('utf-8', 'replace') if out else '(no output)'
    for idx, (nm, _d) in enumerate(datas):
        text = text.replace('== plugin %d ==' % idx, '== %s ==' % nm)
    print(text[:20000])
    try:
        os.makedirs(os.path.join(HERE, 'out'), exist_ok=True)
        open(os.path.join(HERE, 'out', 'last_plugin_out.txt'), 'w', encoding='utf-8').write(text)
    except Exception:
        pass
    try:
        j.stop()
    except Exception:
        pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
