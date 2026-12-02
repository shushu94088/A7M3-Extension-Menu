"""cam_shell.py - 在相机上执行一段 shell（经 Jiritsu run.sh 通道）
用法: python cam_shell.py <script文件路径 或 直接的 shell 命令串>
输出打印到 stdout，结尾追加 '== done ==' 哨兵。
"""
import os
import sys
import time

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()

REMOTE = '/tmp/jiritsu'
R_RUN = REMOTE + '/run.sh'
R_LIB = REMOTE + '/libJit.so'
OUT = REMOTE + '/out_plugin.txt'
PAYLOAD = os.path.join(WS, 'payload', 'libJit_exec.so')


def write_file(j, path, data):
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
    if len(sys.argv) < 2:
        print('usage: cam_shell.py <script-file | shell command>')
        return 1
    arg = sys.argv[1]
    if os.path.isfile(arg):
        body = open(arg, 'r', encoding='utf-8').read()
    else:
        body = arg
    cmd = '#!/bin/sh\nexec > /tmp/jiritsu/out_plugin.txt 2>&1\n' + body + '\necho "== done =="\n'

    j = _robust_connect(jl)
    if not j:
        print('connect failed')
        return 1
    try:
        print('mount:', j.jiritsu(0x4002))
        time.sleep(0.6)
        # 先删旧输出，防止轮询命中上一次运行的 '== done ==' 残留
        try:
            j.delete_file(OUT)
        except Exception:
            pass
        print('run.sh:', write_file(j, R_RUN, cmd.encode()))
        print('libJit:', write_file(j, R_LIB, open(PAYLOAD, 'rb').read()))
        t0 = time.time()
        out = b''
        while time.time() - t0 < 60:
            try:
                st, data = read_file(j, OUT)
            except Exception:
                data = b''
            if data and b'== done ==' in data:
                out = data
                break
            time.sleep(0.8)
        text = out.decode('utf-8', 'replace') if out else '(no output)'
        print(text[:16000])
    finally:
        try:
            j.stop()
        except Exception:
            pass
    return 0




def _robust_connect(jl):
    """USB 过渡期自救：重试 + 设备复位（同 cam_run_plugin.connect_robust）"""
    import time as _t
    import usb.core as _uc
    import usb.util as _uu
    for _attempt in (1, 2, 3):
        try:
            _j = jl.connect(timeout=60, verbose=True)
        except Exception:
            _j = None
        if _j:
            return _j
        print('connect failed attempt %d, reset usb...' % _attempt)
        try:
            for _d in list(_uc.find(find_all=True, idVendor=0x054c, backend=jl.libusb_backend())):
                try:
                    _d.reset()
                except Exception:
                    pass
                try:
                    _uu.dispose_resources(_d)
                except Exception:
                    pass
        except Exception:
            pass
        _t.sleep(3)
    return None

if __name__ == '__main__':
    import sys as _sys
    _sys.exit(main())
