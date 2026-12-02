<div align="center">

> [!IMPORTANT]
> **请自己动手操作，不要让 AI 代劳。**
> 本项目涉及 USB 驱动安装与相机注入，每台电脑环境不同——AI 无法代替你判断现场状况。
> 请认真阅读下方「快速上手」章节，按步骤亲自操作。遇到问题再问 AI（帮你分析原因，但操作由你完成）。

# A7M3-Extension-Menu · 稳定版 v2.10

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

- **原生第 7 大类拓展菜单**：MENU 顶栏新增「拓展菜单」，3 页共 **13 项**（6+6+1，原生单页可视上限 6 行），图标排版/分隔线与原生一致。目录：`src/m3_tab7d.c`
- **自定义 LUT 导入**：`.cube` 文件拖入即导入，机内**预览 + 拍摄（AdobeRGB/sRGB）三张色彩表**事务式生效，一键恢复原厂。目录：`tools/gen_lut_m3.py` + `src/m3_lut.c`
- **预置色彩风格（12 款滤镜包）**：富士 Classic Chrome / Classic Negative / Velvia / Provia / Astia / Eterna、理光 Positive Film、柯达 Portra / Gold、电影 Teal & Orange、黑白红滤镜 / 高反差——`导入预置滤镜.bat` 一键批量导入，菜单直接选风格。目录：`luts/` + `tools/gen_color_styles.py`
- **自定义快门声**：4 模式（关闭/机械/电子/均启用）× 3 档音量，支持 SD 卡 `.wav` **机内自动编码**与 `.adf`，菜单试听/刷新列表。目录：`src/m3_sfx13.c`
- **水平仪 + 直方图同显**：电子水平仪 DISP 模式叠加实时直方图（原生记录替换方案）。目录：`src/m3_dualhud.c`
- **相册对焦红框**：回放照片叠加对焦位置标注（解析 EXIF MakerNote 0x2027），退出逐像素精确还原。目录：`src/m3_pbfocus.c`
- **菜单触摸控制 / EV 波轮屏蔽**：触摸翻页与弹窗选择；曝光补偿拨盘输入固定为 0 防误触
- **控制台 + 一键导入**：`A7M3稳定版控制台.bat`（数字菜单：依赖/注入 6 插件/预置滤镜/LUT/音效/清理/日志）、`一键注入.bat`（老流程，保留备选）与 `导入自定义LUT.bat`（.cube 拖入即用）

---

**驱动工具（v9）**
- ✅ 不再随包附带 `zadig.exe`（GPL 合规）：README 改为 **官方下载** 步骤；控制台新增 **[D] 安装/修复 USB 驱动**（显示步骤 + 打开 https://zadig.akeo.ie/）

**Zadig 已放回包内**
- ✅ `tools/camtool-win/zadig-2.9.exe`（官方 2.9.788，GPL-3.0 原样再分发；附 `ZADIG-NOTICE.txt` 与源码链接）
- ✅ 控制台 [D] 优先启动包内 Zadig；README 驱动步骤恢复为包内路径

## 📝 本次更新（v2.8）

**稳定版控制台新增**
- ✅ `[9]` **检查 GitHub 更新**：读取仓库 release/tag（无 tag 时显示最新 commit），对比本地版本并给出下载地址
- ✅ `[G]` **捐赠支持**：一键跳转 GitHub 仓库「捐赠 Token」页面（含微信/支付宝赞赏码）
- ✅ `[S]` **社区/关注**：GitHub 仓库、QQ 群 `854713912`、抖音 `shushu94088`
- ✅ 版本号统一 **v2.8**

## 📝 v2.7 更新

- ✅ **新增 `A7M3稳定版控制台.bat`（v2.7）**：数字菜单一站式 —— 依赖安装 / 注入 6 插件 / 预置滤镜 / LUT / 快门音效 / 清理缓存 / 看日志；老 `一键注入.bat` 保留备选（已同步 6 插件、14 项）

**新增稳定版控制台**（`A7M3稳定版控制台.bat`）：数字菜单一站式完成 依赖安装 / 注入 6 插件 / 预置滤镜 / LUT / 音效 / 清理 / 看日志；老的 `一键注入.bat` 保留作为备选（已同步改为 6 插件、3 页 14 项）。

**菜单变化**
- ✅ 移除「**试听当前快门音效**」行（价值低、易误触）；行号/proc/配置映射全部重排
- ✅ 移除「**水平仪与直方图同显**」行（双显实验曾导致 UI 卡死，已回退并下架入口；`m3_dualhud.so` 仍随包但无开关）
- 菜单：**14 项 / 3 页（6+6+2）**

**修复**
- ✅ `m3_pbfocus` v2.9.1：连续进出回放后死机/看门狗重启——擦框前校验 `/proc/self/maps` 帧缓冲映射，失效则跳过写入
- ✅ `m3_dualhud` 回退到 v2.9 之前版本（实验停用，避免 UI 卡死）
- ✅ `cam_run_plugin.py`：修复 injector 参数 bug（tag 当路径 → `dlopen FAILED (handle=0)`）
- ✅ `/tmp_bt` 只读：`run.sh`/`inst_files.sh` 自动挂 tmpfs 或回退 `/tmp/jiritsu`（日志 `stage=...`）
- ✅ 工具脚本补 `__main__`：`lut_import.py` / `preset_import.py` / `sound_import.py` / `cam_pull_logs.py`（旧版静默不执行）
- ✅ 快门音效 v2.7d（GOT 解析后挂钩，不再递归崩溃）、刷新音效列表异步化（v2.6）

---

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

> 控制台还提供 [1] 装依赖、[3] 预置滤镜、[4] LUT、[5] 音效、[7] 清缓存、[8] 看日志。
> 老的 `一键注入.bat` 仍保留作为备选（已同步为 6 插件 / 14 项菜单）。
- 自动上传快门音/双显载荷 → 依次注入 7 个 RAM 插件 → `ALL DONE`
- 完成后 MENU 出现第 7 大类「拓展菜单」（3 页 13 项）
- 每个步骤自带 **USB 自愈**（断连自动复位重试）与 **Python 自动探测**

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

### 安装与注入

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 一键注入提示 `Python not found` | 系统没装 Python 或没加 PATH | 装 Python 3.8+（勾选 *Add to PATH*），或把便携 Python 放进 `tools\python\` |
| 提示 `No module named 'usb'` | 缺 pyusb | `python -m pip install pyusb` |
| 提示 `No module named 'Crypto'` | 缺 pycryptodome（Sony USB 认证需） | `python -m pip install pycryptodome` |
| 提示 `No module named 'libusb_package'` | 缺可选库 | `python -m pip install libusb-package`（新版已降级不强制） |
| 找不到设备（0x0D95/0x0336） | USB 驱动没装 | 从 https://zadig.akeo.ie/ 下载 Zadig 装 **libusb-win32** 驱动（控制台 [D] 有步骤）；换线/口；相机设海量存储器 |
| `dlopen FAILED (handle=0)` | 分区满 / .so 损坏 | **断电重启**清缓存→重跑一键注入；反复出现看下方"分区满" |
| `plugin: ('write', 268435471)` | 分区满 | 见下方"分区满"清理 |
| 注入过程 USB 断连 | jiritsu 切换间隙 | 脚本自动重试（3次×5s）；持续失败重启相机 |
| preflight 某项 FAIL | 体检未过 | 看提示逐项解决；实在不行跳过 preflight 直接跑 cam_run_plugin.py |

### 分区满（"dlopen FAILED / 写入 128"高频元凶）

`/tmp/jiritsu` 只有 ~4MB——日志/临时文件积累几轮就满，满后注入必失败。清理：

```bat
<python> scripts\cam_shell.py "rm -f /tmp/jiritsu/plugin*.so /tmp/jiritsu/u0*.bin /tmp/jiritsu/u1*.bin /tmp/jiritsu/m3auto_stage -rf"
```

⚠️ `libOb5.so`/`libmp5.p*`/`jiritsu_*.so` 是**系统文件不要删**；只删 `plugin*.so`/`u*.bin`/`m3auto_stage`。

### 菜单显示

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 菜单没有「拓展菜单」 | 插件未注入成功 | 断电重启 → 重跑一键注入（确认 7 个 `RESULT: dlopen OK`） |
| **第 7 类菜单消失** | **反复注入→rcv 链冲突**（tab7d 多实例互相干扰） | **断电重启 → 只跑一次一键注入**（勿反复注入） |
| 顶部图标异常/分隔线错位 | m3_tabicon 未生效 | 重启后重新注入（tabicon 在菜单实例创建时生效） |
| 某行被裁掉不可见 | 单页超 6 行溢出 | 已按 6 行/页分页；自改 NROWS 时 ≤6 行/页 |
| 「选择快门音效/LUT」弹窗打不开 | 菜单钩子 identity check 失败 | 断电重启 → 单次注入（勿叠加） |
| 触摸左右方向反 | 手势映射 | 右滑=下一页；不适在 m3_touch_cfg.c 交换 KEY_LEFT/RIGHT |
| 「快门次数」暂无数据 | 未回放照片 | 拍一张→**回放一次**→再按快门次数 |

### 快门声

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 快门没声 | 模式/音量 | 「均启用」+音量「高」+**静音快门**模式 |
| **模式已开仍完全无声（v2.6）** | Exif 触发钩懒挂载；更早在 GOT 未解析时挂钩会递归崩溃 | **v2.7d 已修**：只在 GOT 解析成真身后挂钩（不再递归）+ rcv/文本节拍持续重挂；连续 8 张实测全部播放成功、相机不重启 |
| 快门声是内置测试音 | 选曲未生效 | 「选择快门音效」选中你的文件；或 `导入自定义音效.bat` 重新导入 |
| 只响一下（连拍合并） | 1.5s 簇内去重 | 预期行为（单拍语义） |
| 「刷新音效列表」卡死 | v2.5 的 SD 扫描用 PrFILE 底层 + 手动设备锁（A7M3 上会死锁），且刷新在 UI 线程同步执行 | **v2.6 已修复**：改用原厂 Fsys 高层 API + 无卡跳过 + 刷新异步化（点击秒回，UI 不再冻结）；SD 目录请用 8.3 的 `SFX/`（旧版 `SHUTTER_SFX/` 改名为 `SFX` 即可）。根因与修复细节见 [docs/refresh_soundlist_hang_fix.md](docs/refresh_soundlist_hang_fix.md) |
| SD 卡音效不出现 | 目录/命名不对 | 必须放 SD 卡 **`SFX/`** 目录 + **8.3 短文件名**（如 `CLICK.WAV`） |

### LUT / 色彩

| 现象 | 原因 | 解决方法 |
|---|---|---|
| LUT 看不到效果 | 取景缓存机制 | **切一次「创意风格」**（切到别的值再切回）刷新取景 |
| LUT 菜单列表空 | 未导入 | `导入预置滤镜.bat`（一键 12 款）或 `导入自定义LUT.bat`（.cube 拖入） |
| SD 卡 LUT 不出现 | 目录/命名 | 必须放 SD 卡 **`LUTS/`** 目录 + **8.3 短文件名**（如 `TEAL.BIN`） |
| 恢复原厂无效 | 没刷新 | 恢复后切一次创意风格（同缓存机制） |
| LUT 颜色偏差大 | 近似转换 | 机内 Y/CbCr 非线性编码（走假设显示模型）属预期 |

### 双显 / 回放 / 其他

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 双显没出现 | 载荷被清 / 未切模式 | 重启重新注入（载荷自动重传）；**DISP 切电子水平仪** |
| **双显确认开启后仍不显示（v2.6~v2.9）** | 该功能**仍属实验**：v2.9 已修复「LR 校准表拿绝对地址比模块偏移 = 永远 miss」的根因，并定位 Level 路由槽（`vu2+0x877344`）；但 Gate1 调用点表与 Parser 记录替换还差最后两步 | ⚠️ **请保持该行「关」**（默认即关）：开启后可能把非目标记录替换掉，导致屏幕上 UI 卡住/错乱，需断电重启恢复。修复完成前勿开启 |
| 回放无对焦红框 | EXIF 无对焦数据 | **自动对焦**拍一张→回放（手动对焦无数据） |
| **红框闪一下就消失（v2.6）** | 在 `exit_pb`（实为「当前图片显示结束」）里隐藏了红框 | **v2.8 已修**：该钩子不再隐藏，改用 ViewSinglePb close 隐藏；实测红框常驻、退出回放消失。需在菜单里把「相册显示焦点位置」设为开 |
| **连续进出回放后相机死机/重启（v1.9）** | 擦除红框时写入已解除映射的旧 VSPB 帧缓冲 | **v2.9.1 已修**：擦框前校验 `/proc/self/maps` 映射可写，失效则跳过写入（`BOX hide SKIP`）；异常时可先只注入 tab7d 使用 |
| 菜单偶发消失 | 多实例冲突 | **一次注入一套、勿反复**；断电重启即原厂 |
| 想彻底还原原厂 | — | **断电重启即原厂**（纯 RAM 零残留） |
| 相机异常/疑似死机 | 极少数竞争 | 断电重启；反复出现告诉我现象 |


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
