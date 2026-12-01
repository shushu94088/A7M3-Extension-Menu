"""sound_import.py - 自定义快门声一键导入（A7M3 纯 RAM 拓展菜单配套）

用法：
  python sound_import.py 你的音效.wav [另一个.adf ...]   # 指定文件
  python sound_import.py                                  # 导入 sounds/ 目录下全部

支持 .wav（机内自动编码 ADF）与 .adf（原生格式）。
"""
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
PKG = HERE.parent
sys.path.insert(0, str(PKG / 'tools' / 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', str(PKG / 'tools' / 'camtool-win' / 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()
SOUNDS_DIR = PKG / 'sounds'


def robust_connect():
    import usb.core as _uc
    import usb.util as _uu
    for attempt in (1, 2, 3):
        try:
            j = _robust_connect(jl)
        except Exception:
            j = None
        if j:
            return j
        print('connect failed attempt %d, reset usb...' % attempt)
        try:
            for d in list(_uc.find(find_all=True, idVendor=0x054c, backend=jl.libusb_backend())):
                try:
                    d.reset()
                except Exception:
                    pass
                try:
                    _uu.dispose_resources(d)
                except Exception:
                    pass
        except Exception:
            pass
        time.sleep(3)
    return None


def wfile(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def main():
    # 收集文件
    files = []
    if len(sys.argv) > 1:
        for a in sys.argv[1:]:
            p = Path(a).expanduser().resolve()
            if p.is_file():
                files.append(p)
            else:
                print('[WARN] 找不到: %s' % a)
    else:
        SOUNDS_DIR.mkdir(exist_ok=True)
        for ext in ('*.wav', '*.WAV', '*.adf', '*.ADF'):
            files.extend(sorted(SOUNDS_DIR.glob(ext)))
        if not files:
            print('sounds/ 目录为空。把 .wav/.adf 文件放进来再运行，')
            print('或直接拖文件到 导入自定义音效.bat 上。')
            sys.exit(1)

    print('待导入 %d 个音效文件:' % len(files))
    for f in files:
        sz = f.stat().st_size
        print('  %s (%d KB)' % (f.name, sz // 1024))
        if sz > 1024 * 1024:
            print('    [WARN] 超过 1MB，编码时间较长')

    print('\n连接相机 ...')
    j = robust_connect()
    if not j:
        print('X 相机未连接（USB 连接后重试）')
        sys.exit(1)
    try:
        # 创建 sounds 目录（通过写一个标记文件触发目录创建）
        wfile(j, '/tmp/jiritsu/sounds/.keep', b'')
        ok = 0
        for f in files:
            data = f.read_bytes()
            r = wfile(j, '/tmp/jiritsu/sounds/' + f.name, data)
            status = 'OK' if r[0] == 'write' and r[1] == 0 else str(r)
            print('  %s -> %s' % (f.name, status))
            if status == 'OK':
                ok += 1
        print('\n导入完成: %d/%d' % (ok, len(files)))
        print('下一步: 相机 MENU → 拓展菜单 → 「选择快门音效」选中它')
        print('        然后按「试听当前快门音效」确认效果')
    finally:
        j.stop()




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


if __name__ == "__main__":
    sys.exit(main())
