A7M3 驱动自动绑定 —— driver/ 目录说明

目录内容：
  0C02/   libusb-win32 驱动包（INF/CAT/SYS/DLL），匹配 USB\VID_054C&PID_0C02
  0336/   libusb-win32 驱动包（INF/CAT/SYS/DLL），匹配 USB\VID_054C&PID_0336
  certs/  libwdi 自动生成的设备类证书（公钥 .cer，仅用于 Windows 驱动安装）

来源与许可：
  - 驱动二进制：libusb-win32 项目（LGPL-3.0），源码 https://sourceforge.net/projects/libusb-win32/
  - INF/证书：libwdi / Zadig 自动生成（https://github.com/pbatard/libwdi）
  - 本包仅再分发这些二进制以简化 USB 驱动绑定，未做任何修改

安装方式：右键包根目录 驱动修复.bat → 以管理员身份运行（自动 import 证书 + pnputil 安装）。
