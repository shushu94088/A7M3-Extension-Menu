# 41. 对焦包围 + 多重曝光：探测报告 / 实现方案 / 真机验证清单

> 日期：2026-12-01 · 任务：A7M3 纯 RAM 插件「对焦包围（Focus Bracketing）」与
> 「多重曝光（Multiple Exposure）」两功能的 Phase A 只读探测 + Phase B 实现。
> 编号说明：本文件为任务书指定的「docs/41」新增文档；A7M3-Astra/docs 中另有
> 并行工作流的 `41_astra_menu_port.md`（不同时期编号撞车，以文件名区分）。
>
> 方法：全部离线静态分析（`nm -D` 导出表、`.rodata` 字符串、Thumb `ldr+add pc`
> 字面量引用反查、`.ARM.exidx` 函数定界）+ 本仓库既证钩位（docs/15a/21/26/34/36）。
> 反查脚本：`a7m3/A7M3-Astra/work-scripts/af_xref_scan.py`、`af_exidx_bounds.py`
> （对 `refs/a7m3_404_libs/` 的 libObj/libmpr 只读扫描，可复现）。

---

## 1. 结论速览

| 功能 | 探测结论 | 实现状态 |
|---|---|---|
| 对焦包围 | 对焦驱动链**候选已定位到函数级**（ActionExeFocusDrive 家族），但调用 ABI（参数/消息布局）未闭合；快门触发链**可用**（osal 消息注入，键码待实测） | **参数化接线（v2，2026-12-01）**：`m3_bracket.c` 全链时序/安全/触发 + `brk_focus_step()` 参数化可调（消息/直调双路径走 `/tmp/jiritsu/brk.cfg`，缺省=推测格式，逐项 fail-closed 校验，真机迭代调参） |
| 多重曝光 | 图像管线候选**充分**（GetStillPixelInfo/EncodeStillOnMemory/WriteStill/SdfCh::decodeJpeg/StillData PIN），缓冲描述符布局待真机探针闭合；实时帧（/dev/stream）路径已实证 | **框架 + 部分完整**：合成引擎（平均/叠加/亮部）+ FB 取帧后端 + **取景叠加预览**（flags=2 双翻转帧贴屏，逐张增量+收尾）**完整实现**；JPEG 后端 + 存卡路径留 TODO（`mxp_grab_jpeg()`） |

两功能均满足红线：纯 RAM、零 .text 补丁、fail-closed、freestanding、
ELF 冒烟 4/4 通过（ARM DYN、零 NEEDED/TEXTREL、UND 仅 `__aeabi_*`）。

---

## 2. 对焦 API 探测清单（Focus Bracketing Phase A）

### 2.1 A 级（已实证，可直接用）

| 项 | 地址/常量 | 依据 |
|---|---|---|
| 主输入队列 | `QID_MAIN 0x007a0020` | docs/21 真机实测 |
| 消息投递三件套 | GOT `osal_valloc_msg_wait 0x0126ce64` / `osal_snd_msg 0x0126d5c8` / `osal_free_msg 0x0126d2c0` | m3_remotekey v2 / keytest 真机投递有效 |
| 键消息格式 | `(键码,0,1,0)` down + `(键码,0,0,0)` up | m3_remotekey `send_key()`（docs/21 键码 0x3/0x30/0x15/0x1af/0x1ac/0x1ab 同格式） |
| 快门消息 id | `0x1003`（RecCnt 快门计数），`0x3000/0x3001`（同函数入口比较） | docs/15a §3.4 反汇编实证（`ParseRecCntInfoPinCommand` 0x9b792c 入口 `movw r3,#0x1003` 等） |
| 快门完成信号 | `MprIf::SetExifInfo` GOT `0x0126b4f4`（拍照 EXIF 回调簇） | m3_sfx13 真机 9/9 |

### 2.2 B 级（本轮静态定位到函数级，ABI 待真机闭合）★核心目标

所有地址为 **libObj.so 内偏移**（加 libObj 基址），定界依据 = 字符串 xref（`ldr rX,[pc]`+`add rX,pc`
命中 log 串）+ `.ARM.exidx` 相邻函数起点：

| 候选 | 地址区间（libObj+） | 线索 | 说明 |
|---|---|---|---|
| **`ActionExeFocusDrive` 处理函数** | **`0x49f12c..0x49f318`** | log 串 xref 0x49f130 + exidx | ★ 一次性对焦驱动动作执行器（对焦包围的正主） |
| `ActionExeFocusContDrive` 处理函数 | `0x49ef8c..0x49f12c` | log 串 xref 0x49ef90 | 连续对焦驱动 |
| `ActionExeFocusHold` 处理函数 | `0x49d920..0x49dab4` | log 串 xref 0x49d924 | 对焦保持 |
| `ActionExeAfRangeLimitDrive` 处理函数 | `0x49d2f0..0x49d514` | log 串 xref 0x49d2f4 | AF 范围限制驱动 |
| **`ActionExeRecordCapture` 处理函数** | **`0x5c6c68..0x5c6ca4`** | log 串 xref 0x5c6c6c | ★ 拍摄触发动作用（0x3C 小包装，疑似转发） |
| `ParseStillDataPinCommand` | `0x9b8b94..0x9b9ba0` | log 串 5 处 xref + exidx | StillData 图像数据 PIN 解析（见 §3） |

**消息转换族 `CamMsgConv::Set*ForLiro`**（libObj `.rodata` log 串实证存在，转换 MsgID→LIRO
实时侧）：`SetFocusDriveForLiro`、`SetFocusContDriveForLiro`、`SetFocusHoldForLiro`、
**`SetBktAFForLiro`**（★ 固件原生 AF 包围转换器，若参数可合成，AF 包围或可直通）、
`SetFocusInfinityForLiro`、`SetAfRangeLimitDriveForLiro`、`SetAFDriveSpeedForLiro`、
`SetDriveModeForLiro`、`SetShutDriveModeForLiro`、`SetS1AfForLiro`、`SetChangeAfMfModeForLiro` 等
→ **结论：固件内部存在完整"对焦驱动消息→LIRO"链路，复现点在消息层（合成消息投递）或
动作层（直调 ActionExeFocusDrive），两条路都可行。**

### 2.3 C 级（辅助线索，暂不接线）

- `CamUser::SequenceSyncFocusDrive`（RTTI 串 `N7CamUser22SequenceSyncFocusDriveE`，
  log 串 `SeqSyncFocusDrive) SEND MSG ERROR`）——序列化对焦驱动消息发送器；
- `viewUnified7` GLOB_DAT 菜单节点 `ContrastAF_FocusSet 0x815bc` / `PhaseAF_FocusSet 0x815c4`
  / `ViewFocusSetToInstance 0x1ae75`（AF 设置 UI，非马达）；
- `viewUnified2` 导出 `CmnViewModelWrpCameraWPHFocusDrive::setFocusWaterHousing 0x2f62f5`
  （水下壳体对焦驱动包装）；
- `libObj` 导出 `InputService::changeLancFocusStatus 0x113e35`（LANC 对焦状态）、
  `callback_convert_focus_mag`（ZV-E10 同名按键回调族）；
- `ObjStillRecorder_Init/Create/RegisterCommand 0x9b9ba9..0x9b9c05`（libObj 导出，拍摄命令注册接口）。

### 2.4 快门键码（缺口）

docs/21 只实测了导航键（0x3/0x30/0x15/0x1af/0x1ac/0x1ab）与 EV 拨盘（0x70d2），
**快门键码未实测**。候选线索：docs/08 的四代键桥 `g4_code=0xa7 (SHUTTER_S2)`；
A7M3 实际 w0 值需 `m3_afprobe` 真机按一次快门抓出（见 §5 清单 1）。
m3_bracket/m3_multiexp 的键码走配置文件，0 = 拒绝武装（fail-closed）。

---

## 3. 图像管线探测清单（Multiple Exposure Phase A）

### 3.1 A 级

| 项 | 地址/常量 | 依据 |
|---|---|---|
| 实时帧缓冲 | `/dev/stream` mmap 双帧 `0x22A80000/0x22B16000`，RGBA4444 640×480 | m3_pbfocus 真机实证（docs/36 §5.2） |
| 拍照完成信号 | `MprIf::SetExifInfo` GOT `0x0126b4f4` | m3_sfx13 真机 9/9 |
| 回放/取帧钩位 | `MprIf::PlayStillSingle` GOT `0x0126c2fc`（含 EXIF ring 注入协议） | m3_pbfocus 真机实证（docs/38 9 次回放全过） |
| EXIF ring 协议 | 4×128KB `MPR::BufferArea` 环形缓冲注入，回调 `cb_id 0x40000022/0x40000085` | docs/33 §1.3 |

### 3.2 B 级（导出符号/函数定界，调用 ABI 待探针闭合）

| 候选 | 地址（模块+偏移，Thumb） | 说明 |
|---|---|---|
| `MprIf::GetStillPixelInfo(EntryId)` | libmpr `0x8607a5`（`FeaIf 0x535cf5`） | ★ 静像像素信息查询（命令处理函数 `0x3ca29c..0x3ca488`，CMD_GetStillPixelInfo） |
| `MprIf::EncodeStill(RegionInfo*,T_LTM*,StillMetaAreaInfo*,JpgInfo*)` | libmpr `0x85ecdb`（`FeaCore 0x525dd9`） | JPEG 编码入口（带 SQuality 的 FeaCore 版 0x525dd9） |
| `MprIf::WriteStill(WriteStillParam*,StillInfo*,u32)` | libmpr `0x85ed3b/0x85ed19` | ★ 照片落盘 |
| `MprIf::FlushWriteStill` / `MakeWriteStillImage` | libmpr `0x85edad` / `0x85ee15`（MprLibCore `0x85a115`） | 落盘收尾 / 造图 |
| `[DCF] EncodeStillOnMemory(Sub)` | libmpr 内部（log 串实证格式 `srcVirtAddr/srcSizeX/srcSizeY → dstBufVirtAddr/dstBufSize`） | ★ 机内 JPEG 编码（内存→JPEG），多重曝光输出正主 |
| `write_still_info_dumper::find_head_and_tail(JpgInfoArea)` / `replace_vaddr` | libmpr 导出 `0x883127/0x883363` | JpgInfoArea = JPEG 首尾指针描述符 |
| `MakeJpgInfoArea/CreateJpgInfo/MmapForJpgInfo/MunmapForJpgInfo` | libObj 字符串族 | JPEG 缓冲区描述符生命周期 |
| `ParseStillDataPinCommand` | libObj `0x9b8b94..0x9b9ba0` | ★ StillData（图像数据）PIN 消息解析（`PinParserStillDataOut0`、`OSREC_NotifyStillSizeInfo <StillData/RecCntInfo>` 佐证） |
| `SdfCh::decodeJpeg/paintImage/copyImage/resizeRotate` | libBizFw `0x36911/0x366a1/0x36771/0x36841`（导出） | ★ 硬件图像处理通道：JPEG 解码/贴图/拷贝/缩放旋转（参数结构 `SDF_*_COMMAND_PARAM` 待实测） |
| `VdfCh::updateYUV/getYUVReadStart/getYuvLayout` | libBizFw 导出 | YUV 缓冲访问 |
| `FeaIf/FeaCore::DrawPixels(ColorMode)` | libmpr `0x536dd5/0x50cbf9` | 像素绘制（合成候选） |
| `PlayStill::DecStartStillDecorderFilter(...PixelBufferArea...)` | libmpr `0x3cdcc9` | 回放解码输出像素缓冲 |

### 3.3 C 级

- `libObj` 导出 `ColorImageBuffer_init 0x560ff9` / `GrayImageBuffer_init 0x5594b1` /
  `TsImageBuffer_init 0x55a131`、`libra::ImageData::getPixelFormat 0x81d061`；
- `MprIf::DrawPixelsForBitmap/ForSingle`（Mcmd 文本命令族，`GetStillPixelInfo` 亦有 Mcmd 版
  `0x87e80d` —— 可经文本命令通道间接调用）；
- `SetRemainCaptureCount 0x8670ad`、`SetEvtStillRecRemainParam`（拍摄余量）。

---

## 4. 交付物与实现方案

### 4.1 只读探针（供真机跑一轮回收日志）

**`m3_afprobe.c` → `build/m3_afprobe.so`**，日志 `/tmp/jiritsu/afprobe.txt`
1. `osal_rcv_msg_tmo` GOT 链（remotekey v2 同款链式）：输入消息普查
   （QID_MAIN w0 码 + 计数 → **快门键码实测**）+ 其它 qid (qid,w0) 普查（对焦动作队列）；
2. `GetMessageId` GOT 钩（fail-closed 身份校验 + 懒挂载）：全局 (LR,id) 普查 160 对
   （= docs/26 要求的 MSGHIT 密度测绘）+ 7 个重点窗口命中打点 + ObjMsg 头 8 字只读快照 12 份
   （复现消息格式用）；
3. `GetParam(id,Type)` GOT 链：窗口内 (LR,id,type) 三元组。
   窗口 = §2.2 六函数 + 既证 RecCnt 窗（0x9b792c..0x9b8878）。

**`m3_imgprobe.c` → `build/m3_imgprobe.so`**，日志 `/tmp/jiritsu/imgprobe.txt`
1. `PlayStillSingle` GOT 钩（pbfocus 既证钩位）：LR + 4 参数字 + in_seg 描述符 12 字快照
   → 解出图像缓冲虚址/长度；
2. `SetExifInfo` GOT 钩（sfx13 既证）：拍照计数 + 参数快照（时序锚点）；
3. `GetMessageId` GOT 钩：StillData 窗（0x9b8b94..0x9b9ba0）/ RecCnt 窗 / RecordCapture 窗打点；
4. 启动一次性：≥1MB RW 映射区清单（图像缓冲区候选）。

两探针全部只读（钩内只转发 + 有界日志，写入 ≤64B 小块、普查快照 ≥5s 节流，
规避 docs/21 的输入线程写闪崩溃教训）；M3_OFF 门禁 + boot_guard 熔断。

### 4.2 对焦包围 `m3_bracket.c` → `build/m3_bracket.so`

- **状态机**（rcv 链节拍，零线程）：IDLE → ARMED（对焦微调→快门 down/up）→ WAIT（≥500ms）
  → … → DONE；异常（valloc/snd 失败、键码缺失、AF 槽未武装、单张 >4s 超时）→ **ABORT 即停**；
  张数硬上限 12（配置收敛到 3/5/7/9/12）；'X' 命令随时中止。
- **快门触发**：osal 消息注入 `(键码,0,1,0)/(键码,0,0,0)`（remotekey 同款，ctor 上下文/
  rcv 钩上下文投递均已证有效）。
- **对焦微调槽 `brk_focus_step()`（v2 参数化接线，2026-12-01）**：ABI 未闭合 →
  双路径全参数可调，配置 `/tmp/jiritsu/brk.cfg`（文本 `key=value` 行，`#` 注释，
  十进制/0x 十六进制）：
  - `mode`（0=禁用拒绝开拍 / 1=消息路径 / 2=直调）、`qid`/`nw`/`w0..w7`/`pw`
    （消息路径：目标队列、字数 4..8、消息模板、参数字下标）、
    `pbase`/`dir`/`s0..s2`（驱动参数 = pbase ± s[步长档]×第几张，累计递进）、
    `fn`/`pa`/`a0..a3`（直调：libObj 偏移（Thumb 位必置）、参数字下标、参数模板）；
  - 缺省值 = 本文档推测格式（4 字动作消息 + 参数在 w1 + id 0x3001 家族（§2.1
    线索）；直调缺省 `ActionExeFocusDrive` libObj+0x49f12d）；
  - **fail-closed**：每次调用前重读 cfg 并逐项校验（mode 值域 / qid 非零 /
    字数 / 下标越界 / 消息 id 非零 / 直调入口可读且 Thumb 位 / 步长 ≤0xffff /
    dir 值域），任何一项不合法 → 返回 -1 → 异常即停不开拍；
  - 真机调参：对焦不动 → 改 `w0/pw/qid`（消息）或 `fn/pa/a*`（直调）再试，
    日志逐条打印实际投递的 qid/w0/param；`flags bit0=无AF试拍` 仅测时序。
- **配置** `/tmp/jiritsu/m3brk.cfg`（12B：'BRK1'+张数+步长+flags+键码 u32 LE）；
  **对焦 ABI 调参** `/tmp/jiritsu/brk.cfg`（见上）；
  **触发** `echo B > /tmp/jiritsu/m3brk_cmd.txt`（'X'=中止）。
- **菜单集成（已落地，见 §7）**：行「对焦包围张数」（3/5/7/9/12，proc 0x7f11）
  +「包围步长」（小/中/大，0x7f12）+「执行对焦包围」（0x7f13），
  取存值→m3brk.cfg [4]/[5]，执行钩→写 cmd 文件（与 sfx13 试听行 sfx_cmd.txt 同构，零耦合）。

### 4.3 多重曝光 `m3_multiexp.c` → `build/m3_multiexp.so`

- **合成引擎（完整实现）**：帧序列 → u16 RGB 累加器（N≤8 不溢出）→ 模式合成：
  `平均 = ∑/N`、`叠加 = 饱和累加`、`亮部 = 逐像素 max`；输出 RGB888。
- **帧来源**：
  - `BACKEND_FB`（已实现）：`/dev/stream` 双帧 mmap（pbfocus 既证）按张取帧——
    源帧只读，链路可全程真机演示。**取景叠加预览（2026-12-01）**：flags bit1=2
    时每张取帧后把当前部分合成贴回双翻转帧（0x22A80000/0x22B16000，写双帧防闪），
    收尾贴最终合成；FB 后端源=屏，预览会回馈到后续取帧（演示特性），干净合成
    关 bit1 走落盘。
  - `BACKEND_JPEG`（TODO）：SetExifInfo 时序 + GetStillPixelInfo/PlayStillSingle 描述符
    或 SdfCh::decodeJpeg 取拍摄像素；输出 EncodeStillOnMemory + WriteStill/FlushWriteStill 存卡。
- **输出**：`/tmp/jiritsu/m3mxp_out.bin`（16B 头 'MXO1'+w/h/mode/n + RGB888）；
  可选 flags bit1 预览贴回双帧、bit0 张间按快门（键码 0 则拒绝）、bit2 落盘。
- **安全**：源只读（原图零改动 = 合成失败安全回退天然成立）；静态缓冲 = 内存硬上限
  （累加 640×480×3×2B + 输出/亮部各 640×480×3B ≈ 3.7MB bss）；张数上限 8；张间 ≥500ms；
  任何一步失败 → ABORT 且不产生半成品输出文件。
- **菜单集成（已落地）**：行「多重曝光模式」（平均/叠加/亮部，proc 0x7f14）
  +「曝光张数」（2/3/4/6/8，0x7f15）+「执行多重曝光」（0x7f16）→ m3mxp.cfg / m3mxp_cmd.txt。

### 4.4 构建与冒烟

`build_afprobe.sh` / `build_imgprobe.sh` / `build_bracket.sh` / `build_multiexp.sh`
（arm-linux-gnueabihf-gcc，-ffreestanding -fno-builtin -nostdlib -shared）。

| 产物 | text | data | bss | 冒烟 |
|---|---|---|---|---|
| m3_afprobe.so | 9,433 | 156 | 273,036 | ✅ ARM DYN / 无 NEEDED·TEXTREL / UND 仅 __aeabi_* |
| m3_imgprobe.so | 8,091 | 156 | 271,860 | ✅ 同上 |
| m3_bracket.so | 7,032 | 156 | 270,404 | ✅ 同上 |
| m3_multiexp.so | 8,504 | 194 | 3,956,804 | ✅ 同上（bss=固定合成缓冲=内存硬上限） |

---

## 5. 真机验证清单（按序执行）

1. **快门键码实测**：注入 `m3_afprobe.so` → 按一次快门 → 读 `/tmp/jiritsu/afprobe.txt`
   的 `KEY new w0=0x…` 行 → 记为 `M3_SHUTTER_KEY`（若无新码 → 快门不走 0x007a0020，
   转 RecordCapture 消息复现路）。
2. **对焦消息测绘**：MF/DMF 下手动拧对焦环 + AF 半按，回收 afprobe 日志：
   重点看 `MSG w=1(FDRIVE)/w=2(FCONT)/w=3(FHOLD)/w=4(AFRNG)` 命中的 `id=` 与
   `DUMP m0..m7`（消息布局）；对焦动作队列看 `Q new q=0x…`。
3. **拍摄链测绘**：拍 3 张（单张/连拍/回放各一），回收 imgprobe 日志：
   `SHOT n=`（SetExifInfo 计数对齐）、`PLAY a/b/c/d`（缓冲描述符）、`DESC … m0..m11`
   （虚址/长度）、`MSG w=1(STILLD)` 的 `id=` 分布、`MAPRW`（大缓冲区候选）。
4. **无AF试拍（时序联调）**：写 m3brk.cfg（flags=1，键码=步骤 1 实测值）→
   菜单「执行对焦包围」或 `echo B > /tmp/jiritsu/m3brk_cmd.txt` → 确认拍 N 张、
   张间 ≥500ms、日志 `BRK shot i/N`；`echo X` 验证中途可停。
5. **对焦包围闭环**（依赖步骤 2 结果校准 `/tmp/jiritsu/brk.cfg`）：MF 下清
   m3brk.cfg flags bit0，按步骤 2 的 DUMP 校准 `w0/pw/qid`（或直调 `fn/pa/a*`），
   菜单选 3 张 →「执行对焦包围」→ 快门自动拍 3 张，逐张对焦距离应递进
   （实拍景深验证）；对焦不动 = ABI 参数不对 → 调 brk.cfg 重试（日志有逐条
   投递参数），仍不动则回退 flags bit0 无AF模式保时序。
6. **多重曝光 FB 后端**：菜单选模式+张数 →「执行多重曝光」（或 `echo M …`）→
   拍 N 张 → 合成显示（flags=2 取景叠加预览：逐张增量贴屏 + 收尾合成；
   flags=4 取 `/tmp/jiritsu/m3mxp_out.bin`，PC 转 PNG 目检三模式差异）。
7. **门禁回归**：放 `M3_OFF` 后注入 → 两插件日志仅一行 `GATE OFF`；boot_guard 连续
   崩溃 2 次应熔断（'x' 锁存）。
8. **组合稳定性**：与 m3_tab7d/m3_sfx13/m3_pbfocus/m3_lut 全量同注，各插件钩链互不
   递归（rcv/GetMessageId 链转发保底），拍照/回放/菜单回归一遍。

## 6. 已知限制与风险

- `brk_focus_step()` 已参数化接线但 **ABI 默认值仍是推测**：真机对焦不动属预期，
  按 §5 步骤 5 调 `/tmp/jiritsu/brk.cfg` 迭代；校准前 m3brk.cfg `flags bit0=无AF试拍`
  （默认）只测时序。`mxp_grab_jpeg()` 为显式 TODO 槽：JPEG 后端拒绝运行
  （fail-closed，无半吊子行为）；
- `ActionExeFocusDrive` 直调（路径 B）若 ABI 判断错误有崩溃风险 → 必须先探针后接线，
  优先走消息复现（路径 A，天然只读快照驱动）；
- 输入线程钩（rcv 链）内日志必须保持小块/节流（docs/21 教训），探针已按此实现；
- m3_multiexp 的 FB 后端合成的是实时帧（演示/链路验证），与真"拍摄 JPEG 合成"
  的画质差异属预期，待 JPEG 后端闭合。

## 7. 菜单集成（m3_tab7d.c，2026-12-01 已落地）

新增 6 行（22 项拆 6+6+6+4 四页）。proc 号 0x7f11~0x7f16——任务书预留的
0x7f0e~0x7f10 已被构图比例遮罩 3 行（aspect）占用，顺延取号：

| 行 | 内容 | proc | 值接口 |
|---|---|---|---|
| [16] | 对焦包围张数（3/5/7/9/12） | 0x7f11 | m3cfg2[14] → m3brk.cfg[4] |
| [17] | 包围步长（小/中/大） | 0x7f12 | m3cfg2[15] → m3brk.cfg[5] |
| [18] | 执行对焦包围 | 0x7f13 | 写 m3brk_cmd.txt='B' |
| [19] | 多重曝光模式（平均/叠加/亮部） | 0x7f14 | m3cfg2[16] → m3mxp.cfg[4] |
| [20] | 曝光张数（2/3/4/6/8） | 0x7f15 | m3cfg2[17] → m3mxp.cfg[5] |
| [21] | 执行多重曝光 | 0x7f16 | 写 m3mxp_cmd.txt='M' |

- **配置持久化**：m3cfg2 v2.2 扩展字段 [14..17]（`m3_cfg.h`：写 18B、读兼容
  12/14B 旧文件）；值变化由 tab7d 读-改-写插件 cfg（只动 [4]/[5]，快门键码/flags
  等字节保留），执行行写 cmd 文件（sfx_cmd.txt 同构，零符号耦合）。
- 重启回写：tab7d 启动时把持久化的菜单值回写 m3brk.cfg / m3mxp.cfg；
  两插件与 tab7d 零符号耦合，可独立注入/独立调参（brk.cfg 走 shell）。
- 执行行按 OK 即触发（popup 拦截 + mgr exec 双通道，试听行同构）。
