# 第三方组件与合规声明（THIRD PARTY NOTICES）

本项目（A7M3-Extension-Menu）以 **GNU GPL v3** 发布（见 LICENSE）。
除本项目原创代码外，发布包内包含以下第三方组件，按其各自许可证使用：

| 组件 | 位置 | 许可证 | 说明 |
|---|---|---|---|
| Zadig 2.9（zadig-2.9.exe） | `tools/camtool-win/zadig-2.9.exe` | **GPL-3.0** | USB 驱动安装器，官方二进制原样再分发；源码 https://github.com/pbatard/libwdi ；许可证全文见 LICENSE；SHA-256 `4ECAA95DF3DA3621486A043AEF8B3050B8BAFE7C901402871E816229EF82039B` |
| Sony-PMCA-RE（ma1co） | `tools/camtool-win/Sony-PMCA-RE-master/` | MIT | Sony 相机 USB (PTP/PMCA) 协议实现；仅用于与相机通信（服务模式认证/文件读写/注入通道） |
| pyusb | Python 依赖（由用户 pip 安装） | BSD-3-Clause | USB 访问库，不在包内分发 |
| pycryptodome | Python 依赖（由用户 pip 安装） | Public Domain / BSD-2-Clause | Sony USB 认证所需加密库，不在包内分发 |
| libusb / libusb-win32 | 用户自行安装（Zadig 或系统驱动） | LGPL-2.1 | USB 驱动层，不在包内分发 |
| Python 标准库 | 用户系统 Python | PSF License | 运行时解释器 |

## 未包含的 Sony 内容（重要）

本发布包**不包含**任何 Sony 固件、官方资源文件（`.uxc`/`.dat`/`.so`）、升级签名密钥、
相机完整备份、分区镜像、校准数据、日志转储或用户个人数据。功能所需的基线数据
（如 LUT 原厂色彩表 `originals.bin`）由使用者本人的相机在运行时导出到 `/tmp/jiritsu/`，
仅在本机使用，不随包分发。

## 用户自行导入的内容

您通过 `[4] 导入自定义 LUT` / `[5] 导入自定义快门音效` 或 SD 卡导入的图片、音频、
LUT 等素材，其版权与使用授权由您自行负责；请确保拥有合法使用权。

## Zadig 驱动安装

本包附带官方 Zadig 2.9 二进制（GPL-3.0，原样再分发，源码 https://github.com/pbatard/libwdi ，声明见 `tools/camtool-win/ZADIG-NOTICE.txt`）。若不便使用随包版本，可自行从 https://zadig.akeo.ie/ 下载同版本。

## 商标声明

“Sony”“α”“ILCE-7M3”等为 Sony 集团商标，本项目为社区研究项目，与 Sony 无隶属、
无授权、无认可关系，仅供个人学习研究使用。
