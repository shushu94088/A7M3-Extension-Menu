"""cam0.py - 以 libusb0 后端运行 cam.py（相机当前绑定 libusb-win32 驱动）。

用法与原 cam.py 完全一致：
  python cam0.py info
  python cam0.py sh "uname -a; cat /proc/version"
"""
import os
import sys
import runpy

WS = os.path.dirname(os.path.abspath(__file__))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
os.environ.setdefault('PYTHONIOENCODING', 'utf-8')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

jl.libusb_backend = lambda: usb.backend.libusb0.get_backend()

cam = os.path.join(WS, 'cam.py')
sys.argv = [cam] + sys.argv[1:]
runpy.run_path(cam, run_name='__main__')
