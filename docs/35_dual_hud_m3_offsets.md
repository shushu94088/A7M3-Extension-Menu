# 35. A7M3 4.04 「水平仪+直方图双显」移植 — A7M3 侧地址/结论（离线静态分析）

> 目标：把 A7R3 项目 `refs/a7r3-ram-extension-menu` 的 dual HUD（`src/modules/a7r3_dual_hud.c` +
> `tools/gen_dual_hud_payload.py`）移植到 A7M3 4.04。本文给出 A7M3 侧所需的全部离线结论。
>
> 输入：`refs/a7m3_404_libs/`（libObj.so / viewUnified2.so / viewUnified7.so / libmpr.so /
> libBizFw.so / libInfraFsys.so，SHA-256 见 `FINGERPRINTS.txt`）与生产镜像
> `build_out/usr_prod_a7m3_v1.img`（314,572,800 B = 0x12C00000）。
> 方法：readelf/objdump（arm-linux-gnueabihf-objdump）/strings/自写 Python，全部只读。
> 复现脚本：`_staging/dualhud_syms.sh`、`dualhud_syms2.sh`、`dualhud_xref.sh`、
> `dualhud_xref2.sh`、`dualhud_gate.sh`、`dualhud_uxc_scan.py`、`dualhud_uxc_deep.py`、
> `dualhud_uxc_widgets.py`、`dualhud_rtti2.py`（输出摘要见各节）。
>
> 置信标注：**A** = ELF/字节级唯一可证；**B** = 高置信推断（需真机核对一次）；
> **C** = 推测；**「待真机确认」** = 离线无法定论，禁止当作事实使用。
> 本文全部地址为**模块内偏移**（ET_DYN 基址 0，运行时 = 模块基址 + 偏移）。

---

## 0. 一句话结论

1. **A7R3 的 `getResID`/`RecDtor` 在 A7M3 的对应符号已 1:1 落定**（A 级）：
   `libra::RecordPtr::getResID() const`（libObj `0x00823901`，GOT **`0x0126b058`**）与
   `libra::RecordPtr::~RecordPtr()`（D1，libObj `0x008238f3`，GOT **`0x0126afb4`**）。
   二者与 A7R3 一样是「14B 析构 + 紧邻 getResID」的同一编译单元布局，函数签名一致。
2. **资源常量全线同值（重大利好）**：`RES_ID_LEVEL_OUTER=0x02008029`、
   `0x0200802a`（hist 布局）、`WID_HISTOGRAM=0xc96d8ddc`、`WID_HIST_SRC_MASTER=0xd1073927`、
   `WID_ROOT_MASTER=0x984516c0` 在 A7M3 的 viewUnified2 与生产镜像里**逐一同值命中**；
   A7R3 生成的克隆 ID `0xd1153927` 在 A7M3 全库/全镜像 **0 命中**（仍是合法空闲 ID）。
3. **生产镜像内已挖到 .uxc 记录体**：`usr_prod_a7m3_v1.img` 偏移 `0x0D176000` 处的 uxc
   blob（`uxc\x07`，slot_cnt=57）的 **slot 0x29（level）/0x2A（hist）** 用 A7R3
   `gen_dual_hud_payload.py` 的同一套解析规则（`tbl/w_end/r_len @ +0x18/+0x1C/+0x20`、
   widget 表、WID@+4、60B master 描述子）**完全解析通过**，记录格式与 A7R3 兼容（A 级）。
4. `UserGetLayoutMode` GOT `viewUnified2+0x008e5a34` → `0x002a9049` 复核一致（A 级）；
   但 A7R3 的三个「LR 过滤点」（ResourceLayoutParser 返回点、Gate1、Level 路由槽）
   在 A7M3 只能给出**候选集**，需真机打点定标（见 §3、§5 探针清单）。
5. 推荐路线：**以 (a) A7R3 式记录替换为主**（素材完备度最高、原生绘制、天然帧同步），
   **(b) framebuffer 自绘作短期演示/回退**（已实测可写），(c) 混合视 (a) 的探针进度决定。

---

## 1. getResID / RecDtor：符号、GOT 槽、签名核对（要求 1）

### 1.1 dynsym 全名与函数 VA（A 级）

```
$ readelf --dyn-syms -W libObj.so | grep -E 'libra9RecordPtr|libra9ImageData'
  2088: 008238c5    12 FUNC GLOBAL DEFAULT 10 _ZN5libra9RecordPtrC1Ev
  2478: 00823901    24 FUNC GLOBAL DEFAULT 10 _ZNK5libra9RecordPtr8getResIDEv
  3285: 0081d13b    32 FUNC GLOBAL DEFAULT 10 _ZNK5libra9ImageData8getResIDEv
  3735: 008238f3    14 FUNC GLOBAL DEFAULT 10 _ZN5libra9RecordPtrD1Ev
```

| 项 | A7R3 v3.10 | A7M3 4.04 | 结论 |
|---|---|---|---|
| `getResID` 符号 | （A7R3 文档记 `getResID`） | `_ZNK5libra9RecordPtr8getResIDEv`（`libra::RecordPtr::getResID() const`） | ✅ 同名同签名 |
| `getResID` Real (Thumb) | `0x00798d31` | **`0x00823901`**（size 0x18） | ✅ 换偏移 |
| `RecDtor` 符号 | （A7R3 文档记 `RecDtor`） | `_ZN5libra9RecordPtrD1Ev`（D1 完整析构） | ✅ |
| `RecDtor` Real (Thumb) | `0x00798d23` | **`0x008238f3`**（size 0x0E） | ✅ 换偏移 |
| 布局指纹 | dtor `0x798d23`+14B = getResID `0x798d31` | dtor `0x8238f3`+14B = getResID `0x823901` | **两代二进制同一编译单元布局**，交叉印证同源 |

函数签名核对：A7R3 钩子原型 `unsigned get_res_id_fn(void *rec_ptr)`、`void *rec_dtor_fn(void *rec_ptr)`。
A7M3 侧 ABI 一致：`getResID` 为 `this`(r0)→`uint`(r0) 的 const getter；D1 析构按 ARM AAPCS 返回
`this`。**A7R3 钩子代码的 typedef 可原样沿用**（B 级：字面 ABI 未跑真机，但 dynsym 类型/相邻
布局完全一致）。

### 1.2 GOT 槽（R_ARM_JUMP_SLOT，A 级）

```
$ readelf -r -W libObj.so | grep -E 'JUMP_SLOT|GLOB_DAT' | grep -E 'RecordPtr|ImageData'
0126ae68  000cd516 R_ARM_JUMP_SLOT  0081d13b   _ZNK5libra9ImageData8getResIDEv
0126afb4  000e9716 R_ARM_JUMP_SLOT  008238f3   _ZN5libra9RecordPtrD1Ev
0126b058  0009ae16 R_ARM_JUMP_SLOT  00823901   _ZNK5libra9RecordPtr8getResIDEv
0126c4c4  00082816 R_ARM_JUMP_SLOT  008238c5   _ZN5libra9RecordPtrC1Ev
```

| 槽 | A7R3 GOT | A7M3 GOT | 运行时目标（= libObj 基址 +） |
|---|---|---|---|
| `RecordPtr::getResID` | `0x0121a5c0` | **`0x0126b058`** | `0x00823901\|1` |
| `RecordPtr::~RecordPtr` (D1) | `0x0121a51c` | **`0x0126afb4`** | `0x008238f3\|1` |
| （备用）`ImageData::getResID` | — | `0x0126ae68` | `0x0081d13b\|1` |

可写性：libObj **无 `PT_GNU_RELRO`**，`.got` 位于 RW `PT_LOAD`（见 15a §2）→ 直接写槽即可，
与 A7R3 同型（A 级）。

### 1.3 viewUnified2 侧的同名 GOT（备用钩点，A 级）

`$ readelf -r -W viewUnified2.so | grep RecordPtr`：

```
008e3844  R_ARM_JUMP_SLOT  _ZNK5libra9ImageData8getResIDEv
008e3968  R_ARM_JUMP_SLOT  _ZN5libra9RecordPtrD1Ev
008e3a30  R_ARM_JUMP_SLOT  _ZNK5libra9RecordPtr8getResIDEv
```

若实测发现布局解析部分经过 viewUnified2 的调用路径，可把钩子复制到
`viewUnified2+0x8e3a30 / 0x8e3968`（A7R3 只钩了 libObj 侧，先按 A7R3 做，打点后定）。

### 1.4 ResourceLayoutParser 调用返回点（A7R3 `LIBOBJ_PARSER_CALL_RET=0x0059feca` 的对应）

- 解析器本体在 A7M3 libObj 中**存在**（A 级，strings 证据）：
  `ux::wgtlay::ResourceLayoutParser::parseWidget(): invalid widget found. <LayoutGroupID %lu, LayoutID %lu> <UX_LOG_ERROR>`、
  `…parseValue(): undefiend value type detected.` 等（.rodata `0xE8E769`/`0xE8E59E` 附近）。
- libObj 内 `RecordPtr::getResID@plt` 共 **25 个调用点**。其中与 A7R3
  「ResourceLayoutParser: blx getResID」语义吻合的候选（函数内先
  `UXEngine::resmgr → ResourceManager::request → RecordPtr 拷贝 → getResID 与请求 ID 比对 →
  失败打 Log`）：

```
  5b560a:	f74a e632 	blx	100270 <_ZNK5libra9RecordPtr8getResIDEv@plt+0x4>
  5b560e:	42b0      	cmp	r0, r6            ← 返回点候选 1（LR=0x5b560e）
  ...
  5b5ba2:	f74a e366 	blx	100270 <...getResIDEv@plt+0x4>   ← 返回点候选 2（LR=0x5b5ba6）
```

  其余调用点分布：`0x10d88e`（GEN_Label 图像回调区）、`0x5f44c2–0x5f59ec`（Sprite/gfx 区）、
  `0x818984–0x820404`（libra::RecordPtr/ImageData 内部）。
- **结论：Parser 返回点 = 「待真机确认」**；用只读打点记录 25 个 LR 的触发频次/相位，
  命中「打开水平仪 DISP 时成对出现」的那个即定标（候选优先级 0x5b560e > 0x5b5ba6）。

---

## 2. 水平仪资源记录定位（要求 2）

### 2.1 资源 ID 常量：A7R3 与 A7M3 **同值**（A 级）

| 常量 | A7R3 值 | A7M3 证据 | 结论 |
|---|---|---|---|
| `RES_ID_LEVEL_OUTER`（level 布局记录） | `0x02008029` | viewUnified2 `.text` 字面量 `0x184594/0x1845ac`：`29 80 00 02`（8 字节 getter `ldr r0,[pc,#0]; pop {r7,pc}` 返回 `0x02008029`）；img 中 5+ 处 | ✅ 同值 |
| hist 布局记录 | `0x0200802a` | viewUnified2 `0x183bcc/0x183be4`：`2a 80 00 02`；img 20+ 处 | ✅ 同值 |
| `WID_HISTOGRAM` | `0xc96d8ddc` | viewUnified2 10 处（`0x181da0/0x1826dc/0x183f34/0x1eaa54/0x23ab64…`）；img 3 处 | ✅ 同值 |
| `WID_HIST_SRC_MASTER` | `0xd1073927` | viewUnified2 10 处；img 3 处（含 uxc 记录内，见 2.3） | ✅ 同值 |
| `WID_ROOT_MASTER` | `0x984516c0` | libObj 7 处（`0x5b62ec/0x5b732c/0x5b7400/0x5b74dc/0x5b76e4…`，master 路由代码区）；viewUnified2 连续 10 处（`0x15fef4–0x1600c8`）；viewUnified7 10 处；img 12+ 处 | ✅ 同值 |
| `WID_NEW_MASTER`（克隆目标） | `0xd1153927` | **img 与全部库 0 命中** | ✅ 空闲，A7M3 可继续用它当克隆 ID |

字节级证据（img 扫描，`dualhud_uxc_scan.py`）：

```
  LEVEL_OUTER (0x02008029): 5+ hits, first: 0x0be4d5c4, 0x0c51aa88, 0x0c56e720 …
  HIST_OUTER  (0x0200802a): 20+ hits, first: 0x0bd005b0, 0x0bd27c64 …
  WID_HIST_SRC_MASTER (0xd1073927): 3+ hits: 0x0c60067e, 0x0d1590cc, 0x0d17887e
  WID_NEW_MASTER (0xd1153927): 0+ hits
```

### 2.2 资源文件名线索（strings 证据）

- libObj 引用资源目录：`/usr/share/app/`（strings，另见 `/usr/share/app/area_check_data.dat`）。
- viewUnified2 保留完整「静止拍摄视图」布局状态机命名（RTTI typeinfo 名，strings）：
  `LG_viewstlrec::LayoutST_NORMAL_LEVEL_LR / LayoutST_NORMAL_HISTOGRAM_LR /
  LayoutST_NORMAL_EVF_LEVEL_LR / LayoutST_NORMAL_EVF_HISTOGRAM_LR /
  LayoutST_REVIEW_HISTOGRAM / MyLayoutGroupConverter / LayoutConverterBase …`
  以及 `ViewStlrecToInstance`（viewUnified2 导出 `0x001b6005`，36B）。
  → A7M3 的静止拍摄视图（viewStlrec）确实存在 level/histogram 双布局状态，与 A7R3
  「DISP mode 4=level、5=histogram」语义对应（A 级：字符串/符号；具体 mode 编号待真机确认）。
- **但镜像里没有名为 `viewStlrec.uxc` 的文件**（大小写不敏感扫描 `stlrec` 仅命中库内日志串）。
  镜像内 238 个 `.uxc` 文件名为 `string_*.uxc`/`image_XX_YY_{ASTRA,IPSX}.uxc`/
  `color_cmn.uxc`/`style_cmn.uxc`/`lang_cmn.uxc`/`LayoutMaster_Menu.uxc`/
  `LayoutMaster_Other.uxc`/`master_{camera,normal,browser,network,other}.uxc`。
  → **A7M3 的记录所在文件名「待真机确认」**（候选：`master_camera.uxc` /
  `LayoutMaster_Other.uxc`；在真机 `/usr/share/app/` 上 `ls` + 逐文件校验 slot 0x29/0x2A
  内容即可锁定）。运行时读取路径可继续用 A7R3 约定 `/usr/share/app/<name>.uxc` 的等价形式。

### 2.3 生产镜像里的 .uxc 记录体：提取可行性 = **已证明**（A 级）

`usr_prod_a7m3_v1.img` 共 218 个 `uxc\x07` blob。用 `gen_dual_hud_payload.py` 的
`_extract_uxc_record`/`_parse_record_ptr` 同款算法逐 blob 探测，**blob `0x0D176000`
（slot_cnt=57）** 的 slot 0x29/0x2A 记录完整解析通过（`dualhud_uxc_widgets.py` 输出）：

```
=== blob 0x0d176000  magic=b'uxc\x07'  slot_cnt=57 ===
  slot=0x29 rec=0x0d178580 len=335 tbl=0x38 w_end=0x14e r_len=0x14f nwidgets=5 tail=1
      w[00] len=71 wid=0x3e08b7c1   w[01] len=61 wid=0x33540d88
      w[02] len=45 wid=0x278a4743   w[03] len=45 wid=0xa52216b1
      w[04] len=45 wid=0xce1ddaaf
  slot=0x2a rec=0x0d1786d4 len=663 tbl=0x38 w_end=0x296 r_len=0x297 nwidgets=10 tail=1
      w[00] len=45 wid=0x4de964b0
      w[01..08] len=60 wid=0xd10c3927 / 0xd10b3927 / 0xd1093927 / 0xd10a3927 /
                 0xd1083927 / 0xd1073927 / 0xd1063927 / 0xd1053927
      w[09] len=60 wid=0xd1143927
  60B widget wid=0xd1073927 hex=
      b3289a16 273907d1 00000000 00031b57 2204010e 08000000 00080000
      00001f02 80550208 00000000 08000000 008ac3b3 62020234 bcffac02 2f9ea040
```

兼容性判读（对比 `gen_dual_hud_payload.py` 的格式断言）：

| 格式要素 | A7R3 断言 | A7M3 实测 | 兼容 |
|---|---|---|---|
| UXC 头 | magic `uxc\x07`、slot_cnt@+0x0C、目录@+0x10、记录=目录项×4 | 完全一致 | ✅ |
| 记录头 | `tbl@+0x18 ≥ 0x38`、`w_end@+0x1C`、`r_len@+0x20`、`total_len@+0x20` | `tbl=0x38`，三值自洽 | ✅ |
| widget 表 | `rec[tbl]=cnt`、`u16 offs[]`、widget 连续排布 | 同 | ✅ |
| master 描述子 | 60B、WID@+4 | 60B、`wid=0xd1073927@+4`，与 A7R3 同 ID | ✅ |
| 克隆改写 | 改 WID@+4、append、重排 offs、改 w_end/r_len | 算法与记录格式无需改动 | ✅ |
| 记录长度 | A7R3 补丁后 2380B | A7M3 补丁后 ≈335+62≈**397B（不同！）** | ⚠ 见对照表 |

其他含 master/widget 的区域（可能为 EVF 变体/兄弟视图，留作交叉验证）：
img `0x0C600400` blob（`0xd1073927` @ `0x0c60067e`）、`0x0D1590cc` 附近；
`WID_HISTOGRAM` 另见 img `0x0d15bc83/0x0d161381/0x0d165323`。
另一个可解析 blob `0x0D16D000`（slot_cnt=137）的 slot 0x29/0x2A 为别的视图布局
（widget ID 全不同）——**不要用错文件**。

**结论**：(1) A7M3 的水平仪/直方图记录已在生产镜像内唯一定位（blob `0x0D176000`，
slot `0x29` rec @ `0x0D178580`、slot `0x2A` rec @ `0x0D1786d4`）；
(2) 记录格式与 A7R3 兼容，`gen_dual_hud_payload.py` 的解析/克隆逻辑可直接复用，
只需改 `EXPECTED_PATCHED_LEN`（去 2380 硬断言）、记录来源（真机 uxc 或 img 提取）与
指纹白名单（A7R3 的两条 SHA-256 是 A7R3 v3.10 专用，A7M3 需换算自己的指纹）。

---

## 3. UserGetLayoutMode 等门控核对（要求 3）

### 3.1 GOT/入口（A 级，与 15a/15d 一致，本次复核）

```
$ readelf -r -W viewUnified2.so | grep UserGetLayoutMode
008e5a34  000e3116 R_ARM_JUMP_SLOT  002a9049   _ZN15ViewBaseProduct17UserGetLayoutModeEi
$ readelf --dyn-syms -W viewUnified2.so | grep UserGetLayoutMode
  3633: 002a9049    12 FUNC GLOBAL DEFAULT 10 _ZN15ViewBaseProduct17UserGetLayoutModeEi
```

| 项 | A7R3 | A7M3 | 结论 |
|---|---|---|---|
| GOT | `0x008cd0fc` | **`0x008e5a34`**（viewUnified2） | ✅ |
| Real (Thumb) | `0x0029c411` | **`0x002a9049`**（12B） | ✅ |
| 钩子签名 `int (self, int dev)` | — | dynsym `UserGetLayoutMode(int)` 一致 | ✅ |
| viewUnified7 复用槽 | — | `0x00080cbc`（JUMP_SLOT） | 备注 |

### 3.2 Gate1 返回点（A7R3 `0x001ae78c` 的对应）——候选集，**待真机确认**

viewUnified2 内 `UserGetLayoutMode@plt`（PLT `0x15eb80`）共 20+ 调用点，其中 12 个位于
ViewStlrec 区（`ViewStlrecToInstance=0x1b6005` 邻域），即 Gate1 所在视图（A 级：调用点清单）：

```
0x1b6e40  →返回点 0x1b6e44   （前置 UserGetDevice；结果做 (mode==7) 判定）
0x1b7ee2  →0x1b7ee6          （dev=2；前文 movs r5,#4 一带）
0x1b85ce  →0x1b85d2          （dev=0）
0x1b85ec  →0x1b85f0
0x1b88c0  →0x1b88c4          （前置 bl 0x1b5fdc 结果 cmp #5；本调用 dev=2，结果 cmp #2）
0x1b88f4  →0x1b88f8
0x1b8e30  →0x1b8e34          （结果做 (mode==5 || mode==6) 判定：subs r1,r0,#5; cmp r1,#1）
0x1b8e4e / 0x1b8e7c / 0x1b8ea6 / 0x1b8f76 / 0x1b8fa2
```

非 ViewStlrec 区调用点（不考虑作 Gate1）：`0x16858e/0x1685b6`（ViewFtpSettingTransfer）、
`0x174ae2/0x174b0a`（ViewObjectTracking）、`0x17a204`（ViewShootingInfoDisp）、
`0x17d478/0x17d5c8/0x17ff88` 等。

判读：`0x1b8e30` 的 `(mode-5)<=1` 谓词与「5/6 = 直方图类布局」假设吻合，
`0x1b88c0` 的 `(前置==5)&&(layoutmode==2)` 也像布局选择分支——**但 A7R3 Gate1 的确切语义
（mode==4 时改返 5 的那个调用点）离线无法唯一定位**，按 A7R3 方法用只读打点
（记录 LR/dev/mode 三元组分布，切 DISP 4 时看哪个 LR 常驻）定标。

### 3.3 Level 视图路由槽（A7R3 `VU2_LEVEL_ROUTE_SLOT=0x008602d4` / real `0x0017a0b1`）——**待定位**

A7R3 路由钩原型 `int (self, unsigned widget_id, unsigned *out_master_id)` 与 A7M3 的
虚接口 **`ux::wgtlay::LayoutConverter::getLayoutMasterWidgetID(unsigned int, unsigned int&)`**
（libObj `0x005bab27`，38B，导出）一一对应（A 级）：

- libObj 基类虚表（`_ZTIN2ux6wgtlay15LayoutConverterE` @ `0x012484a0`，槽区
  `0x012484dc` 起为 `getSint8/getUint8/…` 一族 ABS32 槽）；
- viewUnified2 中 **35+ 个子类虚表槽**以 `R_ARM_ABS32` 引用该基类 thunk
  （`0x00872f04 / 0x00873ed4 / 0x008741e4 / … / 0x008e3cb4` 摘录，`readelf -r` 原文）；
- `LG_viewstlrec::MyLayoutGroupConverter` 的 RTTI 名在 viewUnified2（typeinfo 名串
  va `0x640d1d`，typeinfo 指针槽 `0x8771ec-4`）——其**虚表槽地址未能离线闭合**
  （需按 15a §1.1 的重定位法或真机运行时捕获 vptr 后反推）；
- master 路由的数据线索：`WID_ROOT_MASTER` 字面量簇（viewUnified2 `0x15fef4–0x1600c8`×10、
  libObj `0x5b62ec/0x5b732c/0x5b7400/0x5b74dc/0x5b76e4`）与 `WID_HIST_SRC_MASTER` 字面量簇
  （viewUnified2 `0x181d94–0x183678`×10）紧邻布局转换代码，是路由表所在区域。

**结论**：路由钩先按「真机捕获 MyLayoutGroupConverter vptr → 查
`getLayoutMasterWidgetID` 槽位 → 校验现值」实施；离线槽位地址**待真机确认**。

---

## 4. 水平仪/直方图数据源（要求 4）

| 数据 | A7M3 符号（dynsym 全名） | 地址 | 证据/状态 |
|---|---|---|---|
| 方向/姿态事件 | `_ZN12InputService19m_orientation_eventE`（GLOB_DAT） | 数据 **libObj+`0x012eff5c`**，槽 `0x0126e264` | A 级（readelf 原文：`0126e264 R_ARM_GLOB_DAT 012eff5c`）；docs/25 §8 结论可用，roll/pitch 字段仍「待运动验证」 |
| 同族 | `m_inh_orientation`=+`0x012f000c`、`m_last_orientation_event_in_inh`=+`0x012effec`、`m_chg_orientation_in_inh`=+`0x012efef3` | 槽见 15d | A 级 |
| 数字水平仪通知 | `_ZN12InputService23startDigitalLevelNotifyEv` / `…22stopDigitalLevelNotifyEv` | libObj **`0x001139dd` / `0x00113a2d`**（各 80B） | A 级；viewUnified2 导入 GOT `0x8e4268/0x8e587c`、viewUnified7 `0x810d8/0x80d78`——原生水平仪的开关通路，**首选数据源抓手** |
| 水平仪底层 | `libdig_level.so: psm_dig_level_get_orientation_data` | 外部库 | 待真机确认（见 08_qemu-bringup-log） |
| 直方图模型 | `ModelHistogramToInstance` | libObj **`0x005bd6f5`**（36B，导出） | A 级；docs/25 §8「数据在模型层未定位」→ **本次已定位入口**，实例字段布局待真机确认 |
| 直方图视图桥 | `_ZN24CmnViewModelWrpHistogram12setHistogramEib`（`setHistogram(int,bool)`） | viewUnified2 **`0x002e7269`**（108B）；GOT `0x8e4cc8` | A 级 |
| 直方图控件 | `PAS_Histogram::cast(ux::wgtsys::Widget*)` | viewUnified2 `0x0059b619`；GOT `0x8e5838/0x8ecbec` | A 级 |
| 直方图绘制 | `_ZN13GEN_Histogram12updateSpriteEfPt`（`updateSprite(float, unsigned short*)`）等全套（ctor `0x11cbbc`、`setSize/setHistoSize/setBarColor/setMaxHeight/setTopPercentage/setBackGroundMargin`） | libObj `0x0011cd60` 起 | A 级；`unsigned short*` 参数即**直方图数组缓冲**的形状线索 |
| 其他候选 | `PAS_LevelIconNum::cast` `0x00568341`、`PAS_WaterLeveling`（`cast 0x00558fed`/`startBlink 0x0055a099`）、`PAS_IconLevelBar`（`cast 0x005b6c91`）、`GEN_IconLevelBar` 全套 | viewUnified2/libObj | 待真机确认哪个类承载「电子水平仪」图形 |

> 与 docs/25 §8 的差异更新：「PAS_Histogram 只有 cast、数据在模型层未定位」→ 现已给出
> 模型入口（`ModelHistogramToInstance`）与视图桥（`CmnViewModelWrpHistogram::setHistogram`）。

---

## 5. 三条实现路线对比与推荐（要求 5）

### (a) A7R3 式记录替换（getResID/RecDtor GOT 钩 + layout 门控 + 路由钩）

- **可行性：高（主路线）**
  - ✅ 两个 GOT 槽/Real/签名全部 A 级落定（§1）；无 RELRO 可直写。
  - ✅ 资源/控件 ID 全部同值（§2.1），克隆 ID 仍空闲——**A7R3 的补丁语义可整体平移**。
  - ✅ uxc 记录已在镜像内定位且格式兼容（§2.3），payload 生成器仅需参数化改造。
  - ⚠ 三个 LR 过滤点待真机定标：Parser 返回点（候选 `0x5b560e/0x5b5ba6`）、
    Gate1（12 候选）、路由槽（`getLayoutMasterWidgetID` 虚槽）。
  - ✅ 优点：原生绘制（质量/功耗/旋转适配都是原厂的）、天然帧同步、零 framebuffer 依赖、
    不碰 `.text`、可完全回滚。
  - ⚠ 风险：payload 长度与内容随 A7M3 记录变化（397B≠2380B）；Gate1 的 mode 语义
    （4/5 编号）需打点核实后才能写死。

### (b) framebuffer 叠加自绘（显存 `0x23E00000`/`0x23E96000`，RGBA4444 640×480）

- **可行性：已实测可写（docs/25 §六/§八），可作短期演示**
  - ✅ `/dev/mem` mmap 读写、像素写入回读一致、`GEN_Label::setText` 钩驱动的重绘循环已跑通。
  - ⚠ 帧同步缺口（docs/25 §八实测）：`setText` 在屏幕熄灭时几乎不触发 → 真 HUD 必须改钩
    显示提交路径（`ioctl` GOT `libObj+0x0126d604` 的提交 ioctl，编号**待真机发现**，
    A7R3 的 `0xc0048211/12` 在 A7M3 未命中）。
  - ⚠ 水平仪数据字段（roll/pitch）待倾斜验证；直方图数组指针待 `ModelHistogramToInstance`
    实例布局确认。
  - ⚠ 与原生 UI 的叠加顺序/撕裂/双缓冲切换需自己处理；旋转/回放/断电路径全要自己兜。
- 优点：不依赖资源记录、不受 uxc 文件名未知影响、见效最快、绘制代码可直接移植
  A7R3 `a7r3_draw.c`（纯算法）。

### (c) 混合

- 短期用 (b) 出「可见效果」并验证数据源（倾斜→roll/pitch 字段、直方图数组），
  同时推进 (a) 的三个定标探针；(a) 通了以后以 (a) 为准，(b) 降级为调试/回退通道。
- 亦可 (a) 承担布局、(b) 只补原生布局里没有的小元素（如数值标签）——但会引入
  双路绘制的同步成本，非必要不建议。

### 推荐

**主线 (a)，辅线 (b)。** 理由：本次离线分析把 (a) 的最大不确定性（资源 ID/记录格式是否兼容）
直接消掉了——A7M3 与 A7R3 的资源常量同值、记录格式同构，A7R3 已验证的钩子逻辑可以整体平移；
剩余风险集中在 3 个 LR 定标点，均可用**只读打点**一轮解决。(b) 的帧同步钩子反而是新的未知数。

### 下一步探针清单（全部只读优先）

1. **GOT 现值核对**（fail-closed）：按 15a §7.2 表 + 本文 §1/§3 逐槽读回，
   期望 `槽值 = 目标基址 + VA|1`；`getResID=0x126b058`、`~RecordPtr=0x126afb4`、
   `UserGetLayoutMode=0x8e5a34` 三槽先行。
2. **getResID/RecDtor LR 打点**：记录 25 个调用点 LR 分布 → 定 Parser 返回点
   （优先验证 `0x5b560e/0x5b5ba6`）。
3. **UserGetLayoutMode 打点**：记录 (dev, mode, LR) 三元组 → 在 DISP 4/5 间切换，
   定 Gate1（12 候选）并核实「4=level/5=hist」编号假设。
4. **路由槽定标**：捕获 `LG_viewstlrec::MyLayoutGroupConverter` 实例 vptr →
   反推 `getLayoutMasterWidgetID` 槽位与现值（离线可用 15a §1.1 RTTI 重定位法补做）。
5. **uxc 文件定名 + payload 生成**：真机 `ls /usr/share/app/`，按 slot 0x29/0x2A 内容比对
   §2.3 记录（或先用 img `0x0D176000` 提取物）跑改造版 `gen_dual_hud_payload.py`
   （去 2380 断言、换指纹白名单、克隆 `0xd1073927`→`0xd1153927`）。
6. **数据源验证**：倾斜相机看 `m_orientation_event`（`libObj+0x12eff5c`）字段变化；
   调 `startDigitalLevelNotify` 观察通知通路；直方图经
   `ModelHistogramToInstance`/`CmnViewModelWrpHistogram::setHistogram` 打点取数组指针。
7. （辅线 (b)）发现显示提交 ioctl 编号：`ioctl` GOT `libObj+0x0126d604` 参数打点，
   或找 A/B 帧翻转点（`0x23E00000/0x23E96000` 切换相位）。

---

## 6. 「A7R3 常量 → A7M3 常量」对照表（要求 6）

来源：`a7r3_dual_hud.c` / `gen_dual_hud_payload.py` / `FIRMWARE_OFFSETS_V310.md` 全部硬编码常量。

| # | A7R3 常量（出处） | A7R3 值 | A7M3 对应值 | 置信 |
|---|---|---|---|---|
| 1 | `LIBOBJ_GET_RESID_GOT` | `0x0121a5c0` | **`0x0126b058`**（`_ZNK5libra9RecordPtr8getResIDEv` JUMP_SLOT） | A |
| 2 | `LIBOBJ_REC_DTOR_GOT` | `0x0121a51c` | **`0x0126afb4`**（`_ZN5libra9RecordPtrD1Ev`） | A |
| 3 | `LIBOBJ_GET_RESID_REAL` | `0x00798d31` | **`0x00823901`**（Thumb，sz 0x18） | A |
| 4 | `LIBOBJ_REC_DTOR_REAL` | `0x00798d23` | **`0x008238f3`**（Thumb，sz 0x0E） | A |
| 5 | `LIBOBJ_PARSER_CALL_RET` | `0x0059feca` | 候选 **`0x005b560e`** / `0x005b5ba6`（25 个调用点中语义吻合者） | 待真机确认 |
| 6 | `VU2_GET_LAYOUT_MODE_GOT` | `0x008cd0fc` | **`0x008e5a34`** | A |
| 7 | `VU2_GET_LAYOUT_REAL` | `0x0029c411` | **`0x002a9049`**（Thumb，12B） | A |
| 8 | `VU2_LEVEL_ROUTE_SLOT` | `0x008602d4` | 待定位（`LG_viewstlrec::MyLayoutGroupConverter` 的 `getLayoutMasterWidgetID` 虚槽；基类 thunk libObj `0x005bab27`） | 待真机确认 |
| 9 | `VU2_LEVEL_ROUTE_REAL` | `0x0017a0b1` | 待定位（同上） | 待真机确认 |
| 10 | `VU2_GATE1_CALL_RET` | `0x001ae78c` | 12 候选（ViewStlrec 区：`0x1b6e44/0x1b7ee6/0x1b85d2/0x1b85f0/0x1b88c4/0x1b88f8/0x1b8e34/0x1b8e52/0x1b8e80/0x1b8eaa/0x1b8f7a/0x1b8fa6`） | 待真机确认 |
| 11 | `RES_ID_LEVEL_OUTER` | `0x02008029` | **`0x02008029`（同值）** | A |
| 12 | hist 布局 res id（`SLOT_HIST_OUTER`） | `0x0200802a` | **`0x0200802a`（同值）** | A |
| 13 | `WID_HISTOGRAM` | `0xc96d8ddc` | **同值** | A |
| 14 | `WID_HIST_SRC_MASTER` | `0xd1073927` | **同值**（blob 0x0d176000 slot 0x2A w[06]，60B） | A |
| 15 | `WID_NEW_MASTER` | `0xd1153927` | **同值可用**（全镜像 0 命中 = 空闲） | A |
| 16 | `WID_ROOT_MASTER` | `0x984516c0` | **同值** | A |
| 17 | `DUAL_HUD_PAYLOAD_LEN` | `2380` | **≈397**（A7M3 level rec 335B + 60B 克隆 + 2B 目录项；以生成器实算为准，**去 2380 硬断言**） | B |
| 18 | `EXPECTED_REC_LVL_SHA256` / `…HIST…` | A7R3 v3.10 专属两条 | **待生成 A7M3 自己的指纹**（从 img/真机记录算） | 待生成 |
| 19 | `DUAL_HUD_BIN_PATH` | `/tmp_bt/dual_hud_payload.bin` | 可沿用（插件侧约定） | A |
| 20 | `DUAL_HUD_BIN_MAGIC` / FNV 校验 / `DUAL_HUD_BIN_TOTAL_LEN=12+len` | `0x44554844` / fnv1a32 / 12+len | 可沿用 | A |
| 21 | `SAVED_REC_SLOTS` | `8` | 可沿用 | A |
| 22 | `UXC_MAGIC` / `slot_cnt@+0x0C` / 目录@+0x10 / rec=dir×4 | `uxc\x07` 等 | **同**（img 218 个 blob 验证） | A |
| 23 | RecordPtr 头 `tbl/w_end/r_len@+0x18/+0x1C/+0x20` | 同 | **同**（blob 0x0d176000 解析通过） | A |
| 24 | master 描述子 60B、WID@+4 | 同 | **同** | A |
| 25 | uxc 文件路径 | `/usr/share/app/viewStlrec.uxc` | 文件名**待真机确认**（img 无此名；记录体在 img `0x0D176000` blob；候选 `master_camera.uxc` 等） | 待真机确认 |
| 26 | `SLOT_LEVEL_OUTER=0x29` / `SLOT_HIST_OUTER=0x2A` | 0x29/0x2A | **同**（语义由 0x02008029/0x0200802a 锁定） | A |
| 27 | 门控模式值（`mode==4`→返 5；`dev==2`） | 4/5/2 | **待真机确认**（A7M3 调用点见 4/5/2/7 等模式值比较，编号语义需打点核实） | 待真机确认 |
| 28 | `a7r3_mod_base("/libObj.so"/"/viewUnified2.so")` | — | 可沿用（maps.txt 同型） | A |
| 29 | （参考）`PAS_MenuListTab` 等菜单类偏移 | — | 不涉及本模块 | — |

---

## 7. 证据文件与复现

| 文件（`_staging/`） | 内容 |
|---|---|
| `dualhud_syms.sh` / `dualhud_syms2.sh` | dynsym/reloc/strings 全部原始输出（§1/§2.2/§4） |
| `dualhud_xref.sh` / `dualhud_xref2.sh` / `dualhud_gate.sh` | getResID/UserGetLayoutMode 调用点反汇编（§1.4/§3.2） |
| `dualhud_uxc_scan.py` / `dualhud_uxc_deep.py` / `dualhud_uxc_widgets.py` | 镜像 uxc 扫描与记录/widget 提取（§2） |
| `dualhud_rtti2.py` | RTTI/typeinfo/虚表探测（§3.3） |
| `dualhud_out/uxc_names.txt` | 镜像内 238 个 .uxc 文件名全表 |
| `dualhud_out/uxc_blob_offsets.txt` | 218 个 uxc blob 偏移与 slot_cnt |

> 合规声明：全部结论来自对本地官方固件库/镜像的**只读**静态分析；未连接相机、未写入任何
> 设备。任何钩子实施前必须通过 §5 探针清单第 1 项的 fail-closed 核对，并遵守
> 「零 flash 写入、零 .text 修改」红线。

---

## 附录：2026-12-01 真机 LR 打点结果（m3_dualprobe，只读）

运行时基址：libObj=0x0606d000，viewUnified2=0x14f89000。

### ResourceLayoutParser 返回点（原「待确认」）→ **已确认**

- 实测 getResID 调用点 LR = `0x0662260f` = **libObj + 0x5b560f**
- 即 docs 候选 **`LIBOBJ_PARSER_CALL_RET = 0x005b560e`** 命中（LR = call 后地址，+1 Thumb）
- 该点返回的资源 id 样本：`0x02036002 / 0x0200c017 / 0x02008016 / 0x0207c00c / 0x02032018 / 0x02032004 / 0x0207c02d / 0x0207c035`

### Gate1 返回点（原「12 候选待确认」）→ **缩小到 2 个**

实测 GetLayoutMode（vu2+0x8e5a34 GOT）调用点 LR（相对 vu2 基址）：

| LR 偏移 | 次数 | 入参 dev | 备注 |
|---|---|---|---|
| `0x1b8f7b` | 8 | 0 | **命中 docs 候选 0x1b8f7a** |
| `0x1b8fa7` | 8 | 0 | **命中 docs 候选 0x1b8fa6** |
| `0x1bc5b7` | 95 | 0 | 高频，ViewStlrec 区 |
| `0x1bc5d5` | 95 | 0 | 高频，ViewStlrec 区 |
| `0x1b9111` | 12 | 0 | ViewStlrec 区 |
| `0x1f6e85` | 3 | 2 | mode=2 专用 |
| `0x1f7c5f` | 3 | 2 | mode=2 专用 |
| `0x1f83ad` | 9 | 2 | mode=2 专用 |
| `0x1fa615` | 4 | 2 | mode=2 专用 |

另有 0x1b8e35/0x1b8e81/0x1b8f7b/0x1b8fa7/0x1b9191/0x1b9392f/0x1b44c1d/0x1b44105/0x1b52cdf/0x1b5ca19 等 dev=0 调用点（n=3~135）。

### 仍未定位

- **Level 视图路由槽**：`getLayoutMasterWidgetID` 虚槽（运行时 vtable 实例地址）——需要下一轮只读 RTTI/vtable 扫描探针。
- Gate1 的两个候选（0x1b8f7a / 0x1b8fa6）需反汇编确认哪个是 layoutmode==4/5 判定分支的调用点。

> 探针：`a7m3/ram_ext_m3/src/m3_dualprobe.c`（只读；钩 getResID / GetLayoutMode GOT，记录 LR+返回值；命令 R/D 走 `/tmp/jiritsu/dualprobe_cmd.txt`）。

### Level 路由槽（原「待定位」）→ **已定位（静态+真机交叉验证）**

静态反解 viewUnified2.so（RTTI/vtable + 重定位表）结果：

- 类 **`LG_viewstlrec::MyLayoutGroupConverter`**（拍摄视图布局转换器）：
  - typeinfo @ 文件 VA `0x8771e8`
  - **vtable @ 文件 VA `0x8771d0` → 运行时 `vu2 + 0x8771d0`**
  - **槽位 index 93**（基类 `ux::wgtlay::LayoutConverter::getLayoutMasterWidgetID` 在
    LayoutGroupConverter vtable 中的固定序号，已用 5 个同类子类交叉验证：
    beautyeffect / ftpsettingtransfer / artfilter / caution / dummyblack 均为 idx=93）
  - **路由槽 VA = `vu2 + 0x877344`**，重定位 `R_ARM_ABS32 → libObj+0x5bab27`
- 真机 route 探针（`m3_routeprobe`）验证：
  - 5 处候选槽运行时值均为 `libObj+0x5bab27`（MATCH_GLMWID）
  - 工厂捕获到实例：`LG_viewsinglepb::MyLayoutGroupConverter` vt=`vu2+0x878528`、
    `LG_viewsettingmenu::MyLayoutGroupConverter` vt=`vu2+0x878b50`（类名经静态 RTTI 解码确认）
- 全量 `getLayoutMasterWidgetID` ABS32 重定位槽（20 处）：
  `0x872f04 / 0x873ed4 / 0x8741e4 / 0x8745bc / 0x875604 / 0x87590c / 0x875ce4 /
   0x87603c / 0x876424 / 0x87674c / 0x876d34 / 0x877344 / 0x87869c / 0x8794c4 /
   0x8799f4 / 0x879db4 / 0x87a0c4 / 0x87a3cc / 0x87a6f4 / 0x87acc4`
  （即 20 个 LayoutGroupConverter 子类共用一个基类 thunk，Level 槽为 `0x877344`）

**下一步实现**：在 `dualhud` 里对 `vu2+0x877344` 装载 trampoline——
调原 thunk 后，仅当处于 Level 视图（Gate1）时把返回的 master widget id 换成直方图
widget id（需再用一轮探针确认 level/hist 两个 widget id 的数值映射）。
