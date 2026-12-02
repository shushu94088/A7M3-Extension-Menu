<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/许可证-GPLv3-blue?style=flat-square" height="20" alt="GPL-3.0"></a>
  <a href="#-安全红线"><img src="https://img.shields.io/badge/安全性-零Flash零.text-brightgreen?style=flat-square" height="20" alt="Safe"></a>
  <img src="https://img.shields.io/badge/平台-Sony%20A7M3%204.04-black?style=flat-square" height="20" alt="Platform">
  <a href="https://github.com/shushu94088/A7M3-Extension-Menu/stargazers"><img src="https://img.shields.io/github/stars/shushu94088/A7M3-Extension-Menu?style=flat-square" height="20" alt="Stars"></a>
  <a href="https://github.com/shushu94088/A7M3-Extension-Menu/releases"><img src="https://img.shields.io/github/v/release/shushu94088/A7M3-Extension-Menu?style=flat-square" height="20" alt="Release"></a>
</p>

<h1 align="center">A7M3-Extension-Menu · 稳定版 v2.14</h1>

<p align="center">
  <b>索尼 A7M3（ILCE-7M3）4.04 纯 RAM 拓展菜单插件</b><br>
  原生第 7 大类 14 项功能（3 页 6+6+2）· 自定义 LUT · 自定义快门音效
</p>

<p align="center">
  <a href="#-核心亮点">核心亮点</a> ·
  <a href="#-快速上手">快速上手</a> ·
  <a href="#-功能一览">功能一览</a> ·
  <a href="#-自定义快门声">快门声</a> ·
  <a href="#-自定义-lut">LUT</a> ·
  <a href="#-编译说明">编译</a> ·
  <a href="#-常见问题排障">排障</a> ·
  <a href="#-社群交流">社群</a>
</p>

> **纯 RAM 注入**：零 Flash 写入、零 `.text` 补丁、断电重启 100% 恢复原厂。仅支持 **ILCE-7M3 固件 4.04**。

**索尼 A7M3（ILCE-7M3）4.04 纯 RAM 拓展菜单插件 · 原生第 7 大类 14 项功能（3 页 6+6+2）+ 自定义 LUT**

<p>
  <a href="LICENSE"><img src="https://img.shields.io/badge/许可证-GPLv3-blue?style=flat-square" height="20" alt="GPL-3.0 License"></a>
  <a href="#-安全红线"><img src="https://img.shields.io/badge/安全性-零Flash零.text-brightgreen?style=flat-square" height="20" alt="Safe"></a>
  <img src="https://img.shields.io/badge/平台-Sony%20A7M3%204.04-black?style=flat-square" height="20" alt="Platform">
  <a href="../../stargazers"><img src="https://img.shields.io/github/stars/shushu94088/A7M3-Extension-Menu?style=flat-square" height="20" alt="GitHub Stars"></a>
  <a href="../../issues"><img src="https://img.shields.io/github/issues/shushu94088/A7M3-Extension-Menu?style=flat-square" height="20" alt="GitHub Issues"></a>
</p>

[English](README.en.md) · [✨ 核心亮点](#-核心亮点) · [🚀 快速上手](#-快速上手) · [🎛️ 功能一览](#️-功能一览) · [🔊 自定义快门声](#-自定义快门声) · [🎨 自定义 LUT](#-自定义-lut) · [🛠️ 编译说明](#️-编译说明) · [💬 社群交流](#-社群交流) · [☕ 捐赠 Token 助力开发](#-捐赠-token-助力开发) · [🙏 致谢](#-致谢)

</div>

---

## ✨ 核心亮点

> [!NOTE]
> 本项目为 Sony A7M3（ILCE-7M3）4.04 的**原厂菜单嫁接方案**：拓展菜单由**原厂 GPU 与系统字库**渲染，与原生菜单体验一致。所有功能**纯 RAM 注入**运行中的 `im.elf`：**零 Flash 写入、零 `.text` 补丁、断电重启 100% 恢复原厂**。

- **原生第 7 大类拓展菜单**：MENU 顶栏新增「拓展菜单」，3 页共 **14 项**（6+6+2，原生单页可视上限 6 行），图标排版/分隔线与原生一致。目录：`src/m3_tab7d.c`
- **自定义 LUT 导入**：`.cube` 文件拖入即导入，机内**预览 + 拍摄（AdobeRGB/sRGB）三张色彩表**事务式生效，一键恢复原厂。目录：`tools/gen_lut_m3.py` + `src/m3_lut.c`
- **预置色彩风格（12 款滤镜包）**：富士 Classic Chrome / Classic Negative / Velvia / Provia / Astia / Eterna、理光 Positive Film、柯达 Portra / Gold、电影 Teal & Orange、黑白红滤镜 / 高反差——`导入预置滤镜.bat` 一键批量导入，菜单直接选风格。目录：`luts/` + `tools/gen_color_styles.py`
- **自定义快门声**：4 模式（关闭/机械/电子/均启用）× 3 档音量，支持 SD 卡 `.wav` **机内自动编码**与 `.adf`，菜单试听/刷新列表。目录：`src/m3_sfx13.c`
- **相册对焦红框**：回放照片叠加对焦位置标注（解析 EXIF MakerNote 0x2027），退出逐像素精确还原。目录：`src/m3_pbfocus.c`
- **菜单触摸控制 / EV 波轮屏蔽**：触摸翻页与弹窗选择；曝光补偿拨盘输入固定为 0 防误触
- **控制台 + 一键导入**：`A7M3稳定版控制台.bat`（数字菜单：依赖/注入 6 插件/预置滤镜/LUT/音效/清理/日志/更新检查/驱动助手）、`一键注入.bat`（老流程，保留备选）与 `导入自定义LUT.bat`（.cube 拖入即用）

---


## 📝 更新记录

| 版本 | 主要变化 |
|---|---|
| **v2.14** | 控制台新增 **[U] USB 诊断**；注入前自动预检相机（海量存储器 + 0x0D95/0x0336），失败时给出明确修复步骤 |
| **v2.13** | 快门声：换曲**热重载**(v2.12)、快速连按不再被吞、`PLAY r=1` 自动重试、注入后映射自检；弹窗选项修复(v2.11)；控制台重建（GBK+CRLF / `启动控制台.vbs` / `检查安装包.bat`） |
| **v2.10** | 内置官方 **Zadig 2.9**（GPL-3.0 合规再分发，附 `ZADIG-NOTICE.txt`）；驱动步骤恢复包内路径 |
| **v2.8** | 控制台新增 `[9]` 检查更新 / `[G]` 捐赠 / `[S]` 社区；零素材首启（本地合成默认点击音 + 相机导出 LUT 基线） |
| **v2.7** | 新增稳定版控制台；菜单定为 **14 项 / 3 页（6+6+2）**：移除「试听当前快门音效」「水平仪+直方图同显」 |
| **v2.5 ~ v2.6** | 快门声 v2.7d：GOT 解析后挂钩，修复"完全没声 / 重启失效"；刷新音效列表异步化，修复 UI 卡死；SD 卡 `SFX/` `LUTS/` 导入 |
| **更早** | 原生第 7 大类菜单、自定义 LUT 三表事务写入、12 款预置风格、回放对焦红框、EV 波轮屏蔽、菜单触摸 |
| **合规** | 移除真机备份/转储、Sony 原厂色彩表、来源不明音效样本、双显载荷、Sony fdat 与 ASTRA 图标实验；新增 `THIRD_PARTY_NOTICES.md` + 法律声明 |

> 完整历史与下载：[GitHub Releases](https://github.com/shushu94088/A7M3-Extension-Menu/releases)

## 🚀 快速上手

### 1. 硬件 / 固件要求
- **机型**：Sony **ILCE-7M3（A7M3）**，固件 **4.04**（其他固件版本未适配，请勿使用）
- **电脑**：Windows 10/11 + Python 3.8+（安装时勾选 *Add to PATH*）
- **连接**：原装 USB 线；相机菜单 *设置 → USB 连接 → **海量存储器（Mass Storage）***

### 2. 安装 USB 驱动（一次性）
本包已附带官方 **Zadig 2.9**：`tools\camtool-win\zadig-2.9.exe`（GPL-3.0，原样再分发；源码 https://github.com/pbatard/libwdi ，声明见 `tools\camtool-win\ZADIG-NOTICE.txt`；若不便使用也可从 https://zadig.akeo.ie/ 下载同版本覆盖）：
1. 运行 `tools\camtool-win\zadig-2.9.exe`（需管理员）
2. *Options → List All Devices*
2. 选中 Sony 设备（VID:PID `054C:0D95`），Driver 选 **libusb-win32** → *Install*


> 🚀 **首次使用零素材**：控制台 [2] 会自动 ① 在你电脑上**本地合成**一个默认快门点击音（原创合成，不随包分发音频）；② 注入后从**你自己的相机**导出 LUT 基线到 `tools/originals.bin`（仅存本机、会自动加入 .gitignore，不上传）。之后 [4] 导入 .cube 即可直接使用。

### 3. 一键注入（推荐：稳定版控制台）

```bat
双击 A7M3稳定版控制台.bat → 按 [2] 一键注入 6 插件
```

> 控制台还提供 [1] 装依赖、[3] 预置滤镜、[4] LUT、[5] 音效、[7] 清缓存、[8] 看日志、[9] 检查更新、[D] 驱动助手。
> 老的 `一键注入.bat` 仍保留作为备选（已同步为 6 插件 / 14 项菜单）。

[2] 共 4 步全自动：
1. 上传快门音效（包内无样本时**在你电脑本地合成**一个默认点击音）
2. 挂载 `/tmp_bt` 准备注入环境
3. 依次注入 6 个插件 → 结束后打印 `grep -c plugin /proc/163/maps`（**期望 18 = 6×3**，少则说明有插件没注入成功）
4. 从**你自己的相机**导出 LUT 基线到本机 `tools/originals.bin`（仅本机，不上传）

### 4. 导入自定义 LUT
把 `.cube` 文件**拖到 `导入自定义LUT.bat` 上**——自动完成基线导出 → 转换 → 上传 → 应用。
**想直接用现成风格**：双击 `导入预置滤镜.bat` 一键导入 12 款预置色彩风格（富士/理光/柯达/电影/黑白），
菜单「自定义 LUT」里直接选。
看效果：切一次「创意风格」（切到别的值再切回）即可刷新取景（原厂缓存机制）。

> [!TIP]
> 自定义 LUT 需注意：`.cube` 为 3D LUT（`LUT_3D_SIZE` 17/33/65 均支持）；颜色为**近似实验效果**（机内为 Y/CbCr 非线性编码，转换走假设显示模型）。「恢复原厂色彩」随时一键还原。

---

## 🎛️ 功能一览

| # | 功能 | 菜单操作 | 说明 |
|:-:|:--|:--|:--|
| 1 | **屏蔽曝光补偿波轮** | 开/关 | 曝光补偿拨盘输入固定为 0，防误触 |
| 2 | **相册显示焦点位置** | 开/关 | 回放照片叠加对焦红框；放大/菜单期间自动隐藏 |
| 3 | **菜单触摸控制** | 开/关 | 触摸翻页 / 弹窗 / 选择 |
| 4 | **自定义快门音效** | 4 模式 | 关闭 / 机械快门 / 电子快门 / 均启用（含连拍去重） |
| 5 | **快门音效音量** | 3 档 | 低 / 中 / 高（热更新，无需重启） |
| 6 | **选择快门音效** | 列表 | 本地音效 + **SD 卡音效**（SD 条目标注 `[SD]`；.wav 机内编码 / .adf） |
| 7 | **刷新音效列表** | 执行 | 重扫音效目录（本地 + SD 卡 `SFX/`）并显示结果 |
| 8 | **恢复全部默认设置** | 执行 | 全部开关与音效恢复默认 |
| 9 | **自定义 LUT** | 列表 | 选择机内色彩表（关闭 / 预置风格 / 导入的 .cube / **SD 卡 `LUTS/` 滤镜**，最多 14 项） |
| 10 | **恢复原厂色彩** | 执行 | 写回原厂三张色彩表 |
| 11 | **快门次数** | 查询 | 按 OK 弹窗显示累计曝光次数（EXIF MakerNote 0x9050 缓存） |
| 12 | **构图比例遮罩** | 12 档 | ⚠️ 实验行：遮罩绘制当前已禁用（避免闪烁） |
| 13 | **遮罩浓度** | 4 档 | ⚠️ 实验行（仅配置占位） |
| 14 | **构图辅助线** | 无/框/框+三分 | ⚠️ 实验行（仅配置占位） |

> 菜单布局：14 项固定为 **3 页（6+6+2）**。
---

## 🔊 自定义快门声

支持 **`.wav`**（推荐，机内自动编码）与 **`.adf`**（索尼原生格式）两种音效格式。
两种导入方式任选：**SD 卡直拷**（免电脑连接，推荐）或 **USB 上传**。

### 方式 A：SD 卡导入（免 USB）

1. **准备音频文件**（`.wav` 或 `.adf`，可多个）：
   - 推荐格式：未压缩 PCM WAV，**16-bit / 44100Hz / 单声道**，时长 **0.1~1.5 秒**（连拍体验更佳）
   - 支持 8/16/24-bit、单/双声道、8000–192000Hz；单个文件 **≤ 1MB**（约 5 秒以内）
2. **放上 SD 卡**：在 SD 卡根目录新建 **`SFX`** 文件夹，把 `.wav`/`.adf` 拷进去
   （FAT32/exFAT 均支持；卡槽 1/2 自动扫描）
   - ⚠️ **文件名须为 8.3 短名**（≤8 字符名字 + ≤3 字符扩展名，如 `CLICK.WAV`、`MY-SHUT.ADF`）。
     相机原厂文件接口（`Fsys_Open`）只接受 8.3 路径，长文件名（如 `my_sound_long.wav`）不会出现在列表里
3. **菜单刷新**：相机 MENU → 拓展菜单 → **「刷新音效列表」** → 弹窗显示找到数量
4. **菜单选择**：**「选择快门音效」** → 选中你的音效（SD 来源条目带 `[SD]` 标注）
5. **确认效果**：菜单已移除「试听」行——直接拍一张照片听自定义快门音（模式需设为「均启用」或对应快门类型）；换文件后重新「刷新音效列表」即可

> 💡 SD 卡里的音效**不占用**相机内存目录，随拷随用；拔卡后刷新列表会自动清掉对应条目
> （若正选中 SD 条目且拔卡，播放安全回退到内置快门音，不会崩溃）。

### 方式 B：USB 上传到相机内存

1. **准备音频文件**（`.wav` 或 `.adf`，可多个一起导入）：
   - 推荐格式：未压缩 PCM WAV，**16-bit / 44100Hz / 单声道**，时长 **0.1~1.5 秒**（连拍体验更佳）
   - 支持 8/16/24-bit、单/双声道、8000–192000Hz；单个文件 **≤ 1MB**（约 5 秒以内）
2. **拖入导入**：把 `.wav`/`.adf` 文件拖到 **`导入自定义音效.bat`** 上（或双击后输入路径）
   - 自动上传到相机 `/tmp/jiritsu/sounds/` 目录
3. **菜单选择**：相机 MENU → 拓展菜单 → **「选择快门音效」** → 选中你的音效
4. **确认效果**：菜单已移除「试听」行——直接拍一张照片确认音效
5. **调音量**：「快门音效音量」→ 低/中/高（热更新，无需重启）

> 💡 **批量导入**：把多个 `.wav`/`.adf` 放进便携包的 `sounds/` 文件夹，然后运行 `导入自定义音效.bat`（不带参数）一次全部上传。
>
> ⚠️ 建议在「静音快门」模式下使用自定义快门声；「机械快门启用」档受机械/电子判定限制。

## 🎨 自定义 LUT

1. **导出原厂基线**：注入后插件自动导出 `originals.bin`（`/tmp/jiritsu/luts/`），`导入自定义LUT.bat` 会自动取回
2. **转换**：`python tools\gen_lut_m3.py --originals originals.bin --cube 你的LUT.cube --out 我的表.bin`
   （可选 `--strength 0.5` 半强度 / `--max-delta 20,28,28` 加大效果）
3. **导入**：拖 `.cube` 到 `导入自定义LUT.bat`，或手动上传 `.bin` 到 `/tmp/jiritsu/luts/` 后菜单选择

> [!IMPORTANT]
> LUT 写入为**事务式**：前像检查 → 写入 → 全量读回比对 → 失败自动回滚原厂表；未知前像拒绝覆盖（fail-closed）。色彩表走原厂 Backup RAM 接口，**不写 Flash**；「恢复原厂色彩」随时可达。

### 📥 SD 卡 `LUTS/` 目录（按需加载 · 不占机身内存）

`/tmp/jiritsu` 分区极小（约 64KB，46KB 就满），无法预上传大量滤镜。可把 `.bin` 滤镜直接放 SD 卡，菜单按需读取：

1. **放上 SD 卡**：在 SD 卡根目录新建 **`LUTS`** 文件夹，把要用的 `.bin` 滤镜拷进去
   （FAT32/exFAT 均支持；卡槽 1/2 自动扫描）
   - ⚠️ **文件名须为 8.3 短名**（如 `TEAL.BIN`、`PORTRA400.BIN` ≤8 字符名字；同快门声的 SD 限制）
2. **菜单选择**：相机 MENU → 拓展菜单 → **「自定义 LUT」** → 选中你的滤镜（SD 来源条目带 `[SD]` 标注）
3. **按需加载**：选中时才从 SD 卡读取该表并事务式写入，**不占用 `/tmp/jiritsu` 空间**；换滤镜/拔卡安全回退（fail-closed），不改变当前色彩、不崩溃

> 💡 与快门声的 SD `SFX/` 同一套用法：随拷随用、不占机身内存、拔卡即清。
> SD 滤镜与本地 `/tmp/jiritsu/luts/` 的预置风格、导入 `.cube` **合并显示**（本地在前、SD 在后，最多 14 项）。
> 选中的 SD 滤镜会被记住并开机自动重放；拔卡时安全保持原厂（不会套错表）。

### 🎞️ 预置色彩风格（12 款滤镜包）

包内 `luts/` 目录自带 12 款**预置相机色彩风格**（参考富士/理光/柯达胶片与
机内风格的公开色彩描述、电影调色理论合成）：

| 文件 | 风格 | 特征 |
|:--|:--|:--|
| `01_ClassicChrome.bin` | 富士 Classic Chrome | 低饱和、青色调阴影、暖高光、柔和对比 |
| `02_ClassicNeg.bin` | 富士 Classic Negative | 高对比、冷阴影、品红偏移、复古感 |
| `03_Velvia.bin` | 富士 Velvia | 高饱和、高对比、蓝天增强、绿色鲜艳 |
| `04_Provia.bin` | 富士 Provia | 标准饱和、平衡对比、自然肤色 |
| `05_Astia.bin` | 富士 Astia | 柔和肤色、低对比、暖调 |
| `06_Eterna.bin` | 富士 Eterna | 电影感、低饱和、平滑灰阶、冷调 |
| `07_PositiveFilm.bin` | 理光 Positive Film | 高饱和、暖调、正片反转感 |
| `08_Portra.bin` | 柯达 Portra | 低饱和、暖肤色、柔和高光、奶油色调 |
| `09_KodakGold.bin` | 柯达 Gold | 暖调、金黄色偏、中等饱和 |
| `10_TealOrange.bin` | 电影 Teal & Orange | 青色阴影 + 橙色高光、电影感 |
| `11_BW_Classic.bin` | 黑白 Classic（红滤镜） | 单色、中高对比、红滤镜效果（蓝天压暗） |
| `12_BW_HiContrast.bin` | 黑白 High Contrast | 单色、高对比、强阴影压缩（近似暗角调性） |

**一键导入**：双击 `导入预置滤镜.bat`——12 款全部上传到 `/tmp/jiritsu/luts/`，
随后在菜单「自定义 LUT」里直接选择；选中后切一次「创意风格」刷新取景。
（等价于快门声的 `sounds/` 批量导入体验：想换/加风格就把 `.bin` 放进 `luts/`
再跑一次 bat；单款立即应用可用 `导入预置滤镜.bat --apply 03_Velvia.bin`。）

> [!TIP]
> - 预置表以本包 `tools\originals.bin`（真机导出原厂基线）生成；换机身/固件请用
>   `python tools\gen_color_styles.py --originals 你的originals.bin` 重新生成后再导入。
> - 参数、色彩依据与验证报告见 `luts\README.txt` 与 `luts\preview_report.txt`
>   （含 12 款风格间 RMS 差异矩阵：最小 7.1/255，差异目测可见）。
> - 黑白两款为「强去饱和单色倾向」：3D 色彩 LUT 无空间信息，真暗角无法实现；
>   高饱和原色（如纯蓝天）残留轻微色偏属预期。增量预算 (24,32,32) 取 r5 真机
>   实测包络，黑白色度预算 (24,48,48) 为实验性。

---

## 🛠️ 编译说明

### 1. 依赖
- Linux / WSL + `gcc-arm-linux-gnueabihf`（`sudo apt install gcc-arm-linux-gnueabihf`）
- 预编译 `.so` 已随包发布，普通用户**无需编译**

### 2. 构建
```bash
cd ram_ext_m3
sh build_release_v3.sh     # 全量构建 6 插件 + ELF 冒烟（DYN/无 TEXTREL/无异常 UND）
```

### 3. 目录结构
<details>
<summary><b>展开</b></summary>

```text
A7M3-Extension-Menu/
├─ 一键注入.bat              # 7 插件一键注入（USB 自愈 + Python 自动探测）
├─ 导入自定义LUT.bat          # .cube 拖入即导入
├─ 导入预置滤镜.bat           # 12 款预置色彩风格一键批量导入
├─ luts/                     # 预置色彩风格滤镜包（12 款 .bin + README + 验证报告）
├─ plugins/                  # 预编译插件 + 双显载荷 + 自定义快门音
├─ tools/
│  ├─ gen_lut_m3.py          # .cube → 机内 5×9×9 三平面表转换器（含自检）
│  ├─ lut_import.py          # LUT 一键导入引擎
│  ├─ gen_color_styles.py    # 预置色彩风格生成器（12 款参数可复现）
│  ├─ preset_import.py       # 预置滤镜批量导入引擎
│  ├─ codec_tables.bin       # 坐标编解码表
│  └─ camtool-win/           # USB/注入运行时（jiritsu + injector + zadig-2.9.exe）
├─ scripts/                  # 注入/上传/日志脚本
├─ src/                      # 全部插件源码（freestanding C）
├─ build_*.sh                # 各插件构建脚本
└─ docs/                     # 验收报告 + LUT 机制文档
```

</details>

---

## ⚠️ 风险与兼容性

> [!CAUTION]
> - 仅支持 **Sony A7M3（ILCE-7M3）4.04**，其他机型/固件请勿使用
> - 纯 RAM 注入，**断电/重启即恢复原厂**，不写 Flash、零 `.text` 补丁
> - 自定义快门声建议在「静音快门」模式下使用；「机械快门启用」档受机械/电子判定限制
> - 本项目仅供学习研究，使用风险自负

## 🔧 常见问题排障

### 控制台 / 安装包

| 现象 | 原因 | 解决 |
|---|---|---|
| **双击控制台一闪而过** | ① 从 GitHub "Download ZIP" 下的旧包，`.bat` 被存成 LF 换行；② `.bat` 关联被 VSCode 等抢走；③ 没在 cmd 里运行 | ① 用 **Release 附件**里的包（已修 CRLF）；② 双击 **`启动控制台.vbs`** 兜底；③ 修复关联：`assoc .bat=batfile` + `ftype batfile="%1" %*` |
| 控制台报 **`'xxx' 不是内部或外部命令`** | 同上（批处理行尾/编码被破坏） | 同上；或直接跑 `启动控制台.vbs` |
| 提示 **「安装包不完整！以下文件缺失」** | 只解压了 `.bat`、或在压缩包里双击运行、杀毒软件删文件、解压中断 | 先双击 **`检查安装包.bat`** 自检；重新**全部解压** zip 到新文件夹（不要双击 zip 内的 bat） |
| **找不到 Python / Microsoft Store 弹窗** | 装的是 Store 占位版或未加 PATH | 装 [python.org](https://www.python.org/) 版并勾选 *Add to PATH*；或把便携版放到 `tools\python\` |
| `No module named 'usb'` / `'Crypto'` | 依赖没装 | 控制台 **[1] 安装依赖**（或 `pip install pyusb pycryptodome libusb-package`） |
| 杀毒软件拦截 `.bat`/`zadig` | 启发式误报 | 把包目录加入信任；或用 Release 附件（同名） |
| 解压后出现**双层文件夹** | WinRAR/资源管理器默认行为 | 进入里面那层（能看到 `plugins/` `scripts/` `tools/` 与 bat 同级）再运行 |

### 驱动 / 连接

| 现象 | 原因 | 解决 |
|---|---|---|
| 注入提示**找不到设备**（`0x0D95`/`0x0336`） | USB 驱动未装 / 相机不在海量存储器 / 线或口问题 | 控制台 **[D]** 用包内 Zadig 2.9 给 **Sony 设备**装 **libusb-win32**（不是 libusbK）；相机设「海量存储器」；换线换口；关掉其他相机软件 |
| Zadig 里设备装完又出现 / 装的驱动不对 | 相机切换服务模式后 PID 变了，需要再装一次 | 切到海量存储器后重新插拔，对出现的 Sony 设备再装 **libusb-win32** |
| `connect failed` / `usb.core.USBError` | USB 过渡期 / 驱动刚装 | 拔插 USB 或断电重启相机后重试；控制台脚本自带 USB 复位重试 |
| 注入中途断开 | 相机休眠 / USB 供电不足 | 相机设为不休眠；用原装线；插机身 USB 口而非扩展坞 |

### 注入 / 分区

| 现象 | 原因 | 解决 |
|---|---|---|
| 某个插件 `[!] 注入失败` | USB 过渡 / 包不完整 / 分区满 | 看控制台打印的插件错误；先 **[7] 清缓存** → 断电重启 → 再 `[2]` |
| `dlopen FAILED (handle=0)` | injector 参数/路径错误（旧版 bug）或包缺文件 | 用最新包；`检查安装包.bat` 自检 |
| 写入 128 失败 / `partition full` | `/tmp/jiritsu` 满（日志/旧插件残留） | 控制台 **[7] 清理相机缓存** → 断电重启 |
| `cp: can't create ... Read-only file system` / `injector_rc=127` | `/tmp_bt` 被 bt-daemon 挂成只读 | 脚本会自动挂 tmpfs 或回退 `/tmp/jiritsu`（看日志 `stage=`）；仍失败就 `[7]` + 断电重启 |
| **`grep -c plugin` 少于 18（测试版 21）** | 有插件没注入成功（常见 USB 过渡） | 断电重启 → 重新 `[2]`；确认控制台打印的失败插件名 |
| 同一开机重复注入 | 第 7 类菜单双实例、菜单错乱 | **一次开机只注入一次**；已重复 → 断电重启恢复 |
| 相机重启后拓展菜单消失 | 纯 RAM 注入的预期行为 | 重新注入即可；不影响相机原始固件 |

### 菜单显示

| 现象 | 原因 | 解决 |
|---|---|---|
| 第 7 类「拓展菜单」没出现 | 插件没注入成功 / 只注入了部分 | 看 `grep -c plugin` 数（18/21）；断电重启重注入 |
| 菜单文字乱码 / 空白 | 旧版注入时 GOT 未解析或补丁损坏 | 用最新版（v2.9+ 已修）；`.bat` 用 Release 包 |
| 菜单出现**两个「拓展菜单」** | 同一开机注入了两次 | 断电重启（RAM 清空）后只注入一次 |
| 弹窗只有「关闭 + 1 项」 | v2.11 前的行号映射 bug | 升级到 v2.11+（`选择快门音效`/`自定义 LUT` 应列全） |
| 行数/页码对不上 | 旧版布局（13 项 6+6+1 / 16 项） | 当前稳定版 **14 项 3 页 6+6+2**；测试版 **20 项 4 页 6+6+6+2** |
| 触摸无反应 | 「菜单触摸控制」关了 | 菜单里打开该项 |
| 想确认注入是否成功 | — | 控制台注入后打印的 `grep -c plugin`；或 `[8] 看日志` 里 `mounted tab7d (pages=3 rows=14)` |

### 快门声

| 现象 | 原因 | 解决 |
|---|---|---|
| 快门完全没声 | 模式/音量没开 | 菜单「快门自定义音效」→ **均启用**；音量 **高**；相机用静音/电子快门 |
| 选了「机械快门启用」但电子快门不出声（或反之） | 相机真实快门类型没读取（死值默认按电子） | 用 **「均启用」** 最稳；「机械/电子」分档待后续读取相机参数 |
| 注入了但一声都不响 | `m3_sfx13.so` 没注入成功 | `grep -c plugin` 应为 18/21；看日志 `m3_sfx13 ... enter` |
| **换了音效没变化** | v2.12 前只在注入时加载一次 | **v2.12 起热重载**：选完直接拍就生效；看日志 `RELOAD '文件名'` |
| 选完仍然播旧音 | 选中的文件不存在 / `cur.txt` 指向失效 | 用 `[5]` 重新导入音效；确认文件在 `/tmp/jiritsu/sounds/`；看日志 `ADF cur=` |
| **快速连拍只响一声** | 同参数去重窗口 | v2.13 起 `<300ms` 才算同一张照片；1 秒间隔的正常连按会逐张响（日志 `SKIP d=... same=1`） |
| **偶发某一枪不响** | `PLAY r=1`（通道忙/请求被拒） | v2.13 起等 20ms **自动重试一次**；日志 `PLAY RETRY` |
| 声音太短/太轻 | 音源或音量 | 音量「高」；音源用 **0.3~1.2 秒 PCM WAV（16-bit / 44100Hz / 单声道）** |
| 音效格式不对 | `.wav` 不是 PCM / 采样率异常 | 先转成 16-bit 44100Hz 单声道；`.adf` 直通 |
| 「刷新音效列表」卡死 | v2.5 的同步 SD 扫描死锁 | v2.6 起已异步；升级到最新 |
| SD 卡音效不出现 | 目录/文件名不对 | SD 卡 **`SFX/`** 目录 + **8.3 短文件名**（`CLICK.WAV`） |
| 连拍每帧都响 | 未启用（0x1003 钩子判据未收敛） | 当前为已知限制：连拍会合并；单拍不受影响 |

### LUT / 色彩

| 现象 | 原因 | 解决 |
|---|---|---|
| LUT 看不到效果 | 取景缓存机制 | **切一次「创意风格」**（切到别的值再切回） |
| LUT 菜单列表空 | 没导入 | `导入预置滤镜.bat`（12 款）或 `导入自定义LUT.bat`（.cube） |
| 导入 .cube 后没变化 | 转换失败/文件不合规 | 确认 `LUT_3D_SIZE` 为 17/33/65；看控制台错误输出 |
| SD 卡 LUT 不出现 | 目录/命名 | SD 卡 **`LUTS/`** + **8.3 短文件名**（`TEAL.BIN`） |
| 「恢复原厂色彩」无效 | 没刷新 | 恢复后同样切一次创意风格 |
| LUT 颜色偏差大 | 近似转换 | 机内为 Y/CbCr 非线性编码，属预期；「恢复原厂色彩」可还原 |
| 重启相机后 LUT 回原厂 | 纯 RAM，需重新注入 | 重新 `[2]` 后选择会被记忆重放 |

### 回放 / 其他

| 现象 | 原因 | 解决 |
|---|---|---|
| 回放没有对焦红框 | 照片无对焦数据 / 开关没开 | 用自动对焦拍一张再回放；菜单「相册显示焦点位置」设为开 |
| 回放红框闪一下就消失 | v2.8 前在逐图显示结束时错误擦框 | v2.8+ 已修（只在退出回放时隐藏） |
| **连续进出回放后死机/相机重启** | v2.9 前擦框写到已失效的 VSPB 缓冲 | **v2.9.1 已修**：擦框前校验 `/proc/self/maps`，失效则跳过写入 |
| 水平仪+直方图同显没了 | 实验版导致 UI 卡死，已下架 | 预期：`m3_dualhud.so` 随包但不再注入 |
| 快门次数显示 0 / 不更新 | 还没拍过 / EXIF 未缓存 | 拍一张后再看；重启后需重新累计 |
| 构图遮罩/浓度/辅助线无效 | 实验行：绘制已禁用 | 预期（防闪烁），仅配置占位 |
| 相机卡死 / 花屏 | 注入异常/双实例 | **断电重启**（RAM 零残留，恢复原厂）；再按正确步骤重注入 |
| 想彻底恢复原厂 | — | 关机重启即可；本项目不写 flash |

### 更新 / 网络 / 其他

| 现象 | 原因 | 解决 |
|---|---|---|
| `[9] 检查更新` 失败 | 网络无法访问 GitHub（443 超时） | 换网络/稍后重试；不影响本地使用 |
| 想知道自己版本 | — | 控制台标题栏版本号；`[9]` 会打印本地/线上版本 |
| 相机固件不是 4.04 | 未适配 | 仅支持 **ILCE-7M3 + 4.04**；其他固件请勿使用 |
| 想反馈问题 | — | 带上控制台输出 + `[8]` 日志（`tab7d.txt` / `tab7sfx13.txt`）发 GitHub Issues 或 QQ 群 |

## ⚖️ 法律与合规声明

- 本项目与 **Sony 无关**，未获 Sony 授权或认可；仅供**个人学习研究**使用，请勿用于商业用途或违法行为。
- 发布内容**不包含** Sony 固件、官方资源、升级密钥、相机备份/分区转储/校准数据或个人数据；
  所需的固件与驱动请从 Sony 官方渠道获取。
- 相机注入为**纯 RAM**（断电即恢复原厂），不修改相机 flash；请在使用前阅读「风险与兼容性」并自行承担风险。
- 你自行导入的 LUT、快门音效等素材，其版权与合法性由你负责。
- 本项目以 **GPL-3.0** 发布，第三方组件许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 💬 社群交流

欢迎加入 A7M3 研究社区，一起探索相机的无限可能！

| QQ 群 | 微信群 |
|:---:|:---:|
| **A7M3 交流研究学习** | **A7M3 研究交流** |
| 群号：`854713912` | 扫码入群（7 天有效） |
| <img src="docs/assets/group-qq.jpg" width="200" alt="QQ 群二维码"> | <img src="docs/assets/group-wechat.png" width="200" alt="微信群二维码"> |

> 📱 **抖音**：搜索 **`shushu94088`**（鼠鼠🐀），关注获取最新开发动态与教程！

## ☕ 捐赠 Token 助力开发

开发不易，每一行代码都凝聚着热爱与坚持。如果这个项目让你的 A7M3 焕发新生，欢迎投喂 Token 助力持续开发——你的支持就是下一次更新的燃料！⚡

如果这个项目让你的创作之旅更精彩，每一份支持都是推动我们前进的力量 ✨

| 微信赞赏 | 支付宝 |
|:--:|:--:|
| <img src="docs/assets/sponsor-wechat.jpg" width="220" alt="微信赞赏码"> | <img src="docs/assets/sponsor-alipay.jpg" width="220" alt="支付宝收款码"> |


## 🙏 致谢

| 项目 | 许可 | 说明 |
|:--|:--|:--|
| [ma1co/Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE) | `MIT` | Sony USB MSC/Sensor 协议与驱动（`third_party/pmca`） |
| [lvgl/lvgl](https://github.com/lvgl/lvgl) | `MIT` | 嵌入式 GUI 参考 |

---

<div align="center">
本项目以 <a href="LICENSE">GNU GPLv3</a> 发布 · 仅供学习研究 · 使用风险自负
</div>
