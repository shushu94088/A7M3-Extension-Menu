"""cam_prep_v2.py - 注入前预处理（完整 10 项功能版）：
  1. 上传自定义快门音 custom_shutter.adf -> /tmp/jiritsu/
  2. 暂存双显运行时载荷 dual_hud_payload.bin -> /tmp/jiritsu/
     （注意：jiritsu 文件 API 与 im.elf 命名空间隔离，写 /tmp_bt 不可见；
       必须再经 cam_shell.py 把它 cp 到 /tmp_bt/ 才生效）
  3. 创建 5 个插件的日志桩文件
用法: python cam_prep_v2.py   （相机 USB 连接、服务模式就绪）
"""
import os
import sys
from pathlib import Path

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()

WSROOT = Path(os.environ.get('PKG', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')))
ADF_LOCAL = WSROOT / 'custom_shutter.adf'
if not ADF_LOCAL.is_file():
    # 首次使用：本地合成默认点击音（本项目原创合成，不随包分发音频样本）
    try:
        sys.path.insert(0, str(WSROOT / 'tools'))
        import encode_adf
        _data = encode_adf.click_adf()
        ADF_LOCAL.write_bytes(_data)
        print('[adf] 已本地合成默认点击音: %d B' % len(_data))
    except Exception as _e:
        print('[adf] 本地无样本且合成失败(%s)；可稍后用 [5] 导入自己的 .wav' % _e)
PAYLOAD_LOCAL = WSROOT / 'plugins' / 'dual_hud_payload.bin'

LOGS = [
    '/tmp/jiritsu/tab7d.txt',
    '/tmp/jiritsu/tab7sfx13.txt',
    '/tmp/jiritsu/tab7touch.txt',
    '/tmp/jiritsu/tab7dual.txt',
    '/tmp/jiritsu/tab7pb.txt',
]


def sync_file(j, local: Path, remote: str, label: str):
    if not local.is_file():
        print(f'[{label}] local missing: {local} -> skip')
        return False
    data = local.read_bytes()
    try:
        st, d = j.read_file(remote)
        ok = (st == 0 and len(d) == len(data) and d == data)
    except Exception:
        ok = False
    if ok:
        print(f'[{label}] present ({len(data)} B)')
        return True
    rc = j.write_file(remote, data)[0]
    print(f'[{label}] upload {len(data)} B rc={rc}')
    return rc == 0


def main():
    j = _robust_connect(jl)
    if not j:
        print('connect failed')
        sys.exit(1)
    try:
        sync_file(j, ADF_LOCAL, '/tmp/jiritsu/custom_shutter.adf', 'adf')
        sync_file(j, PAYLOAD_LOCAL, '/tmp/jiritsu/dual_hud_payload.bin', 'dualhud-payload(stage)')
        for p in LOGS:
            try:
                j.write_file(p, b'== host ==\n')
            except Exception as e:
                print('log stub fail', p, type(e).__name__)
        print('prep v2 done')
    finally:
        try:
            j.stop()
        except Exception:
            pass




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
    main()
