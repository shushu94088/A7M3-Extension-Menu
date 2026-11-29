# A7M3 4.04 机内 3D LUT 机制 —— 自定义 LUT 纯 RAM 插件技术简报

目标：用纯 RAM 插件（freestanding C，注入 im.elf）在运行时把用户 LUT 写入机内色彩表（取景 + 拍摄），可随时恢复原厂。本简报汇总 `a7m3/A7M3-Astra/refs/Sony_A7M3/`（Sony_A7M3 研究库）中经真机/离线验证的机制。

**出处约定**：以下 `native-3dlut.md` = `refs/Sony_A7M3/docs/native-3dlut.md`，`native_fl_runtime.md` = `refs/Sony_A7M3/research/native_fl_runtime.md`，`native-fl.md` = `refs/Sony_A7M3/docs/native-fl.md`，`native-creative-look.md` = `refs/Sony_A7M3/docs/native-creative-look.md`，`lut3d_format.py` = `refs/Sony_A7M3/research/lut3d_format.py`，`native_fl.py` = `refs/Sony_A7M3/research/native_fl.py`，`payloads/…` = `refs/Sony_A7M3/payloads/…`。凡标「待验证」者不得当作已确认事实使用。

---

## 0. 常量速查

| 常量 | 值 | 出处 |
| --- | --- | --- |
| 属性：表 0 / 1 / 2 / 3 | `0x00030004` / `0x00030005` / `0x00030006` / `0x00030007` | native-3dlut.md L51、L63-L70 |
| 每属性大小 / 属性位 | 1280 字节 / `attr == 8` | native-3dlut.md L72；native_fl_runtime.md L48-L49 |
| 三平面节点区 / 尾部 | 1215 字节（405 节点 × 3 分量 × 1 字节）/ 65 字节 | native-3dlut.md L67-L72；native_fl.py L126 |
| 逻辑形状 | 5×9×9，`i = a*81 + b*9 + c`，分量位于 `i`、`i+405`、`i+810` | native-3dlut.md L78 |
| 修正码值域 | 有符号 [−64, 63]（七位补码式） | lut3d_format.py L32；native_fl_runtime.md L88-L91 |
| 寄存器打包字长 | 405 × 小端 u32 = 1620 字节 | lut3d_format.py L24-L41；native-3dlut.md L57（0x62d368 复制 1620 字节） |
| bank 映射 | `bank = (a&1)*4 + (b&1)*2 + (c&1)`，节点数 75/60/60/48/50/40/40/32 | native-3dlut.md L84-L95；lut3d_format.py L10 |
| 寄存器目的偏移 | `0x17000`…`0x17800`（每 bank 一段） | lut3d_format.py L11-L12；native-3dlut.md L86-L95 |
| 写入调用 | `Backup_write(3, 0x30004, table)`，成功返回 **1280** | native_fl_runtime.md L54-L55 |
| 备份源表运行缓冲区偏移 | `0x10c0235` / `0x10c0769` / `0x10c0e09` / `0x10c1571` | native-3dlut.md L63-L70 |
| av-cam.bin 偏移→运行地址 | 文件偏移 + `0x635c6000` | native-3dlut.md L46 |
| av-cam.bin 散列（坐标编解码来源） | `e1b0f84e8323005a34b43de6dd0083fca712d2c654f0d9716512e0a54631bbe7` | native-3dlut.md L46；native_fl.py L26 |
| 机型 / 固件构建身份 | `ILCE-7M3`（属性 `0x3e0005`）/ `/version.txt` = `37114_13.2026020901` | payloads/a7-fl-bootstrap.c L101-L112 |
| 生成增量预算 | MAX_DELTA = 亮度 8、两色度各 12 代码单位（v0 配方，强度 0.65） | native_fl.py L29、L44；native-fl.md L44 |

---

## 1. 表与属性

### 1.1 四张表的语义

| 属性 ID | 表 | 内容（本机真机验证） | 出处 |
| --- | --- | --- | --- |
| `0x00030004` | 表 0：**预览/取景表**（三平面） | 前 1215 字节非空；普通取景选表 0 | native-3dlut.md L36、L67；native-fl.md L11 |
| `0x00030005` | 表 1：**拍摄表 Adobe RGB**（三平面） | 静态拍摄选表 1（Adobe RGB，JPEG 互操作标识 `R03`） | native-3dlut.md L36；native-creative-look.md L145；payloads/a7-fl-capture.h L5 |
| `0x00030006` | 表 2：**拍摄表 sRGB**（三平面） | 静态拍摄选表 2（sRGB） | 同上 |
| `0x00030007` | 表 3：**三组两平面表**（本机原厂全零，"备用"） | 结构已知、实际用途/消费者**待验证**；各项目均要求保持原厂 | native-3dlut.md L70、L72；native-creative-look.md L64（"第四张原厂表不变"） |

四属性在本机原厂 BK4 中均 1280 字节、属性位 8；前三项非空、第四项全零；前三项 1215 字节后的 65 字节尾均为零，**不得把尾部视为可用存储**（native-3dlut.md L72）。

选表器（取自 BK4 `0x30001` 控制表）：`group = (selector>>5)&3`，`number = selector&15`；group 0、number 0–2 选三平面表，group 1、number 0–2 选两平面表，其余为空表；位 4 还参与 SD 条件（SD 关闭时未复现真实模式切换，**待验证**）（native-3dlut.md L36、L74）。

CamShadowReadBackupAll（文件偏移 `0x367a98`）调用 `Backup_nread_multi`，两组备份 ID 表在 `0x1141964`、`0x1141c18`（索引 4–7 即 `0x30004`–`0x30007`），目的地址数组在 `0x1141ec8`（native-3dlut.md L50-L51）。

### 1.2 属性内布局（1280 字节）

**表 0/1/2（三平面）**：前 1215 字节 = 3 个平面 × 405 节点，每分量 1 字节。逻辑形状 5×9×9，`i = a*81 + b*9 + c`，三个分量位于 `i`、`i+405`、`i+810`（native-3dlut.md L78；native_fl.py L86-L125 直接按此布局读写 `out[i + plane*405]`）。

位宽/符号解释（两套并存，不能混同）：
- 表 0、表 1：源字节按**有符号八位**解释（`x < 128 ? x : x-256`），本机原厂有 128–255 的值（native-3dlut.md L72；native_fl.py L79-L82）。
- 表 2：**无符号七位**存储（`x < 64 ? x : x-128` 为符号化），本机原厂有 64–127 的值（native-3dlut.md L72；native-creative-look.md L160「表 1 用有符号八位存储，表 2 用无符号七位存储」）。
- 通用修正码值域为 [−64, 63]；越界值会被 lut3d_format.py 拒绝（lut3d_format.py L32）。

尾部 65 字节（偏移 1215..1279）：原厂为零、断电/写入校验要求逐字节不变（native-3dlut.md L72；native_fl.py L126）。

**表 3（两平面）**：三组两平面表，每组 162 字节；两平面形状 9×9，第一分量置零，另两分量取自 `b*9+c`、`b*9+c+81`，沿 a 重复五次（native-3dlut.md L70、L78）。三组在 1280 字节内的具体偏移**待验证**。

### 1.3 寄存器/AV-CAM 打包格式（Create3DLUT 输出）

单节点小端 u32：`((component0&127)<<16) | ((component1&127)<<8) | (component2&127)`；405 节点按 **parity-bank 置换**排列：`bank = (a&1)*4+(b&1)*2+(c&1)`，bank 内坐标递增（native-3dlut.md L80-L95；lut3d_format.py L15-L41）：

| bank | 节点 | 输入字节偏移 | 寄存器目的偏移 |
| --- | ---: | --- | --- |
| 0 | 75 | 0x000 | 0x17000 |
| 1 | 60 | 0x12c | 0x17200 |
| 2 | 60 | 0x21c | 0x17300 |
| 3 | 48 | 0x30c | 0x17400 |
| 4 | 50 | 0x3cc | 0x17500 |
| 5 | 40 | 0x494 | 0x17600 |
| 6 | 40 | 0x534 | 0x17700 |
| 7 | 32 | 0x5d4 | 0x17800 |

Create 的 level 缩放：level 1–7 时源字节视为有符号八位、乘 level、算术右移 3；level 0/8/255 不缩放——**不能把 level 0 理解为关闭效果**（native-3dlut.md L80）。405×u16 置换表在文件偏移 `0x8a9658`（native-3dlut.md L56）。

关键固件函数（文件偏移，运行地址 + `0x635c6000`；均出自 native-3dlut.md L48-L61）：

| 偏移 | 作用 |
| --- | --- |
| `0x523894` | 原厂表选择及生成调度 |
| `0x5231fc` | Create3DLUT / Copy3DLUT（入口含 `ldr r2,[r0]`） |
| `0x522da8` | 单节点七位打包及位置置换 |
| `0x522d2c`、`0x522d68` | 色度坐标压缩/展开（输入 −2048…2048；何者为展开、何者为压缩**待验证**） |
| `0x526a90` | 静态拍摄描述符生成（native-3dlut.md L36） |
| `0x522dec` | 原厂刷新判断（只比选择字节与模式参数，不比源表内容） |
| `0x5239d4` | 状态 2 分支的刷新判断调用点（QEMU 补丁点） |
| `0x62d368` | 描述符 +0x18 使能、+0x14 指针；调用写入函数或复制 1620 字节 |
| `0x70ea4c` / `0x706e08` / `0x70e8d4` / `0x70e8fc` | 写标志开→八段复制→写标志关；基址取自对象 +4；写标志在基址 +0x15d40；bank 目的地址与复制长度选择 |

---

## 2. 运行时 API

### 2.1 libbackup.so 导出（Thumb 地址，低 bit 属于可调用地址；须传重定位后的地址，不是原始偏移）

| 函数 | 地址 | 契约 | 出处 |
| --- | ---: | --- | --- |
| `Backup_get_datasize(id)` | `0x1175` | 返回属性大小，此处 1280 | native_fl_runtime.md L47 |
| `Backup_get_attribute(id)` | `0x11d5` | 返回属性位，此处恰为 8 | native_fl_runtime.md L48 |
| `Backup_read(id, output)` | `0x1205` | 返回读取字节数 | native_fl_runtime.md L49 |
| `Backup_write(subsystem, id, input)` | `0x1359` | 三参数；返回写入字节数 | native_fl_runtime.md L50 |
| `Backup_sync_subsystem(subsystem)` | `0x14f1` | 单独保存请求；**runtime 不使用** | native_fl_runtime.md L51 |
| `Backup_sync_all()` | `0x151d` | 全局保存请求；**runtime 不使用** | native_fl_runtime.md L52 |

**第 1 参数 = 3 是什么**：`Backup_write` 的第 1 参数是备份子系统号，必须等于 `id >> 16`，否则 `backup.ko` 固定长度写入器在 `0x610` 返回 −4（native_fl_runtime.md L54、L70）。`0x00030004 >> 16 == 3`，故本 LUT 的实际调用是 `Backup_write(3, 0x30004, table)`；写 `0x30005`–`0x30007` 同理（第 1 参数都是 3）。

**成功返回 1280，不是 0**（native_fl_runtime.md L54-L55）。包装层经 PLT `0xda8` 调 `backup_sync_msg`，队列 `0x3e014d`；opcode：0=大小、2=属性、3=读、8=写、14=保存子系统、15=全部保存；保存包装不回读结果槽，其返回值不能当作持久保存证据（native_fl_runtime.md L55-L58）。

`backup.ko`（散列 `2d26bbdf…`）固定长度写入器（`.text+0x167c` 入口，体 `0x5ec..0x888`）行为（native_fl_runtime.md L67-L84）：`0x610` 子系统校验；`0x650..0x654` 取子系统 `rt_down_write` 锁；`0x66c` 普通运行上下文强制只读属性；`0x80c`/`0x838` 拷贝用户/内核字节进属性存储；`0x848` 释锁；`0x85c..0x870` 属性位 8 → 释锁后触发共享回调（回调的具体消费者**待验证**）；`0x874` 返回字节数。

### 2.2 调用序列（写前备份 → 写 → 读回核对）

C 侧标准接口（payloads/a7-fl-runtime.h L8-L13）：

```c
struct a7_fl_api {
    int (*size)(uint32_t);                    /* Backup_get_datasize */
    int (*attr)(uint32_t);                    /* Backup_get_attribute */
    int (*read)(uint32_t, void *);            /* Backup_read */
    int (*write)(uint16_t, uint32_t, const void *); /* Backup_write(subsystem,id,data) */
};
```

事务序列（payloads/a7-fl-runtime.c L53-L123；native_fl_runtime.md L88-L107）：

1. `a7_fl_init`：校验两表 CRC、1215 节点有符号范围 −64..63、65 字节尾不变、精确大小/属性位、当前前像必须是「原厂或已知候选」逐字节之一；拷贝两表；**不写**。
2. `a7_fl_set` / `a7_fl_replace_candidate`：要求精确已知前像 → `api.write(3, 0x00030004, target)` → `api.read` 读回全部 1280 字节逐字节比对。**仅写入确认不算提交**。
3. 失败：立刻 `api.write(3, 0x00030004, original)` 写回完整原表并再次读回；回滚失败显式报 `A7_FL_RECOVERY`。
4. 原值重发不写（重复值短路）；原子 try-lock 防重入（`Busy`）；本地锁不能排除其他 Sony 线程在"检查与写入之间"写入（无 compare-and-swap）。
5. 运行上下文必须允许同步 backup 调用（native_fl_runtime.md L104-L107）。

调用地址获取方式（可直接借鉴）：从 `/proc/self/maps` 定位 `/usr/lib/libbackup.so` 的 r-xp 基址，**先 pin 前 16 字节机器码**（`0x1174`/`0x11d4`/`0x1204`/`0x1358`），再以 `base+0x1175`/`+0x11d5`/`+0x1205`/`+0x1359` 调用（payloads/a7-fl-bootstrap.c L65-L112、L135-L136）。在 im.elf 注入环境下如何取得 libbackup 基址**待验证**（可能无 procfs，需用 dlsym 或自有映射扫描）。

### 2.3 缓存刷新条件（为何"切换创意风格"才生效、r9 怎么修的）

- **病灶**：原厂刷新判断 `0x522dec` 只比较选择字节和若干模式参数，**不比较源表内容**。表 0 已生成（状态 2）时仅改源表字节，原厂刷新判断仍返回"不变"，打包输出保留旧值（native-3dlut.md L26）。真机现象：改「创意外观」后实时取景不更新，切「创意风格」后才出现变化（native-3dlut.md L30；native-creative-look.md L113）。
- **r8（失败）**：表更新后读当前风格/对比度/饱和度/锐度，按原值重发 `@M00B` 命令 38——真机冷启动验收**未通过**，同值重发不足以使原厂缓存失效（native-creative-look.md L115-L123）。
- **r9（真机验收通过）**：`payloads/a7-fl-preview-cycle.c` 在色表更新或保存后，经原厂模型队列发送**一次真实风格切换**（`temporary_style = 当前风格==1 ? 7 : 1`，请求 `@M00B` 命令 38，参数对象 id 383/386/389/392），再用**同进程定时器**安排约 300 毫秒后（`+300000000 ns`，syscall 263 取时钟）恢复原风格、对比度、饱和度、锐度（备份属性 `0x1070175`/`0x1070178`/`0x1070187`/`0x107018a`，payloads/a7-fl-preview-cycle.c L36-L45）；连续调整合并，恢复期间的新调整再排一次刷新；定时器须属当前进程（`timer[9] == getpid()`，syscall 20）；不改 AV-CAM 代码/寄存器，不写创意风格备份属性（payloads/a7-fl-preview-cycle.c L1-L4、L58-L91、L172；native-creative-look.md L95-L97）。用户冷启动验收："不用切换风格，取景已随调节更新，原风格保留"（native-creative-look.md L93）。
- **QEMU 专用消费端补丁**（未写入相机）：在 `0x5239d4` 刷新判断调用处，源 1215 字节变化时强制重新打包（native-3dlut.md L28）。**不得当作相机补丁**。
- **拍摄路径不同**：静态拍摄 Develop 构建器置 `params[1]=1`，该分支不依赖预览缓存，会重新打包当前选中的源表（native-3dlut.md L36）。故拍摄表写入无需风格切换即可生效（但仍需选表正确）。

---

## 3. 恢复机制（原厂表保存 / 识别 / 恢复）

### 3.1 原厂表保存

- PC 侧：每次写入前先落盘保存当前**完整 BK4** 与事务日志；恢复包始终保留（native-fl.md L34-L36）。
- C 侧：`a7_fl_context` 内持有 immutable `original[1280]` + CRC；安装器须把原厂文件与**机身身份、固件构建、SHA-256** 绑定（native_fl_runtime.md L91-L93）。

### 3.2 身份校验

- `/version.txt` 必须恰为 `37114_13.2026020901`；备份属性 `0x3e0005` 必须为 `ILCE-7M3`（payloads/a7-fl-bootstrap.c L101-L112）。
- 恢复模块带 `identity_guard` 回调：必须核对实际机身 + 固件构建与不可变包一致，返回 1 才允许写，其他一律拒绝（payloads/a7-fl-runtime-recovery.h L18-L21）。

### 3.3 CRC

- `a7_fl_crc`：标准 CRC-32（多项式 `0xedb88320`，取反进出），覆盖整 1280 字节（payloads/a7-fl-runtime.c L15-L21）。
- 偏好记录末尾 CRC32 覆盖字节 0..123（native_fl_runtime.md L124-L131）。
- **CRC 只防意外损坏，不认证 LUT**；身份绑定防止串包（native_fl_runtime.md L137-L139）。

### 3.4 识别（只认精确生成族，拒绝外来表）

`a7_fl_recognize(table, base_fl, expand[129], compress[513], parameters[5], …)`（payloads/a7-fl-runtime-recovery.h L29-L36；native_fl_runtime.md L200-L209）：

- 候选族有限：色度 19 个饱和度值；色调 = 19×19×19×10 = **68,590** 个（对比度、高光、阴影、褪色）组合。
- 早期拒绝 + 用当前权威 `a7_fl_adjust_lut` **重新生成完整表**并要求 1280 字节逐字节相等。形状、边界、CRC 或"近似相似"一概不够。
- 不在节点或 65 字节尾里藏水印。

### 3.5 恢复

`a7_fl_restore_baseline`（启动/协调阶段，在 UI 回调安装前运行）（payloads/a7-fl-runtime-recovery.h L37-L44；native_fl_runtime.md L211-L225）：

1. 校验身份、原厂表与基表 CRC、LUT1..3 逐字节原厂、属性大小/属性位、原厂尾。
2. LUT0 原厂则不动；非原厂 LUT0 必须是生成族精确成员，否则拒绝（功能禁用，转人工）。
3. 恢复写入前**再次**校验身份、LUT1..3 与当前前像。
4. 恢复后要求精确回读；至多重试一次；**其他 LUT 永不写**。
5. 调用者必须串行化启动恢复并排除其他校准写入者（无原生 CAS）。

### 3.6 断写/失败处理

- 失败 → 写回完整原表并独立读回；`A7_FL_RECOVERY` 表示无法验证已回到先前状态（payloads/a7-fl-runtime.c L94-L123；payloads/a7-fl-capture.h L14-L19）。
- 双拍摄表：第二张写失败时恢复已确认前值；**外来数据永不覆盖，包括回滚时**（native-creative-look.md L162）。
- 三表事务预写日志 `payloads/a7-fl-worklog.h`：先持久写"下一状态"记录并回读，**然后**才允许改 LUT RAM；三表要么全部应用/回读、要么全部恢复/回读后才允许下一次 prepare；撕裂记录可识别完整记录但阻塞继续写；未知既有文件不覆盖（a7-fl-worklog.h L23-L53）。
- 双槽偏好 `/setting/A7FL0.CFG` / `A7FL1.CFG`，128 字节记录 `A7FLP001`：generation、schema、enabled、8×i32 控制值、原表 SHA-256、24 字节构建身份、候选 CRC32、记录 CRC32；取最高有效代数；代数禁止回绕（native_fl_runtime.md L109-L145）。

---

## 4. LUT 数据生成（RGB → 机内 5×9×9 三平面）

### 4.1 `lut3d_format.py`（存储打包/解包，直接可复用）

- 常量：`SHAPE=(5,9,9)`、`NODES=405`、`BANK_COUNTS=(75,60,60,48,50,40,40,32)`、`BANK_REGISTERS=(0x17000..0x17800)`（lut3d_format.py L8-L12）。
- `packed_index(a,b,c)`：parity-bank 置换，独立与固件置换表逐项比对通过（L15-L21）。
- `pack(components)`：3 个平面 × 405 个 **[−64,63] 有符号整数**（逻辑索引 `a*81+b*9+c`）→ 405 个小端 u32（1620 字节）；拒绝会静默回绕的值（L24-L41）。
- `unpack(data)`：逆变换；拒绝保留位 `0xff808080` 置位（L44-L58）。
- **定位**：它是"AV-CAM 4.04 LUT 存储"打包器（寄存器/AV-CAM 布局），**不是** RGB→相机色彩编码转换器；坐标与分量故意不带色彩空间命名（L1-L5；native-3dlut.md L82）。
- 注意：备份属性（1215 字节三平面）与寄存器打包（1620 字节 u32）是同一逻辑数据的两种布局；属性侧写入用后者前者的字节线性布局（见 §1.2），QEMU 校验与寄存器拷贝用后者。

### 4.2 `native_fl.py`（RGB 配方 → 机内表，v0 近似算法）

**坐标编解码 Codec**（native_fl.py L26-L56）：
- 129 个小端 u16 展开词（258 字节）+ 513 个压缩字节，共 771 字节；端点 `expansion[0]=compression[0]=0`、`expansion[128]=512`、`compression[512]=128`，均单调。
- `expand(v) = ±expansion[|v|]`，`compress(v) = ±compression[|v|]`（符号独立）。
- 取自 av-cam.bin：`raw[0x8a999e:0x8a9aa0] + raw[0x9b5921:0x9b5b22]`，先校验固件 SHA-256。
- 对应原厂 SD 分支的非线性色度展开/压缩；SD 转换还引用坐标 `[0,64,128,192,256]`、`[-128,-96,-64,-32,0,32,64,96,128]`（native-3dlut.md L99）。

**build_table 算法要点**（native_fl.py L69-L130，逐节点 `i=a*81+b*9+c`）：

1. 源解释：表 2 七位（`(64,128)`）、其他八位（`(128,256)`）；要求所有源值在 [−64,63] 内。
2. 非线性色度展开：`y = (a*64 + base0)/256`；`cb_code = (b-4)*32 + base1*3/4`（钳 ±128），cr 同；经 `codec.expand/1024` 得 cb、cr。**注意 3/4 算术右移修正与 (b-4)*32 栅格**——这是 SD 分支压缩坐标的逆。
3. 假设显示模型：Rec.709 类 Y/Cb/Cr → RGB：`rgb = (y + 1.5748·cr, y − .187324·cb − .468124·cr, y + 1.8556·cb)`；裁剪 [0,1]。
4. 施加配方（`research/fl_look.transform`）后**只取增量**（`strength·(look − clipped)`），不把 RGB 裁剪误差写进原厂校准表。
5. 逆投影：`dy = .2126·dr + .7152·dg + .0722·db`；cb/cr 增量除回 1.8556 / 1.5748 后 `codec.compress(round(…·1024))`；增量换算回源坐标：`(round(dy·256), (next_cb−cb_code)·4/3, (next_cr−cr_code)·4/3)`。
6. 限幅：每平面 MAX_DELTA = (8, 12, 12)；总值钳 [−64, 63]；亮度端点限制在原域 `lo=max(−64,−a*64)`、`hi=min(63,256−a*64)`。
7. 拍摄表（`capture_table=1/2`）：保留原厂端点偏移；并按 `cap_level_code`（level 1–7 的"有符号×level>>3 再七位截取"）检查所有档位不跨越缩放边界跳变，越界则保留原节点。
8. 尾 65 字节必须逐字节不变；`strength=0` 返回逐字节相同的原厂表。

**r5 拍摄表补充分支**（native-creative-look.md L160）：表 1 有符号八位、表 2 无符号七位 → 统一到有符号七位坐标计算 → 投影回不跨原厂缩放边界的允许区间；1–8 档打包后相对原表最大变化：亮度 24、两色度各 32。

**红线**：sRGB `.cube` 不能直接缩成 405 点烧录；SD 转换的通道、单位、传递函数与硬件插值均未测定（native-3dlut.md L99）。超出 RGB 色域的节点只加配方增量。工作色域与插值未定，桌面误差不能当真机误差（native-creative-look.md L31）。

---

## 5. 真机已验证事实 vs 未验证项

### 5.1 真机已验证

| 事实 | 出处 |
| --- | --- |
| 四属性直接读取与 BK4 快照、历史备份逐字节一致（2026-11-11 lut-snapshot） | native-3dlut.md L14 |
| FL 试用表（1115 字节变化）写入后直接读取+快照一致；诊断表恢复后回读一致 | native-fl.md L36、L50-L51 |
| 表 0 写入可改变拍摄颜色（27 字节色度诊断实验，用户见颜色变化） | native-fl.md L50 |
| r4 双拍摄表：冷启动驻留、表 0/1/2 与配置一致、表 3 原厂、FL 开关可见差异 | native-creative-look.md L149 |
| r5：对比度 −9／+9 拍摄差异明显；两张拍摄表与参数一致 | native-creative-look.md L166 |
| r9：冷启动后无需切风格，取景随调节更新、原风格保留 | native-creative-look.md L93 |
| r11：取景表 + 两张拍摄表与运行参数逐字节一致，表 3 保持原厂 | native-creative-look.md L64 |
| 真机缓存现象：改「创意外观」后取景须切「创意风格」才更新 | native-3dlut.md L30 |
| r8 同值重发不足以失效缓存（真机验收失败） | native-creative-look.md L123 |
| `Backup_write` 真机写入 + 完整回读流程可行（fl-apply/fl-restore，写失败恢复原值） | native-fl.md L34-L36 |

### 5.2 仅 QEMU/离线验证（不模拟 Sony ISP）

- 103,680 组节点打包、180 组表生成、512 组选表、8 bank 复制、8,194 组色度压缩/展开检查（native-3dlut.md L18-L22）。
- 消费端刷新条件 `NATIVE_3DLUT_FL_PREVIEW_PASSED`（源值变化即刷新、同值/尾部不刷新）（native-3dlut.md L30）。
- JPEG 拍摄选表：取景→表 0；Adobe RGB→表 1；sRGB→表 2；Develop `params[1]=1` 不依赖预览缓存（native-3dlut.md L36）。
- 离线 capture-look：表 1/2 各 1–8 档「原厂→FL→恢复」全 405 节点校验（native-3dlut.md L40）。
- FL runtime 421 项检查（原值/外来前像、部分写入、回滚失败、断写、恢复族识别等）（native_fl_runtime.md L227-L241）。

### 5.3 未验证 / 待验证（禁止当已确认）

- 真实帧调度、ISP 显示、硬件插值、颜色空间/传递函数、通道与单位（native-3dlut.md L24、L99）。
- 真机拍摄实际使用的选择字节、刷新分支、源表更新与拍摄线程同步（native-3dlut.md L28）。
- 两个颜色空间分别实拍验收、量化色彩恢复（native-3dlut.md L42；native-creative-look.md L166）。
- 断电后 LUT 保留/还原行为（native-fl.md L13：**未验证，不能假设重启自动还原**）。
- 表 3（两平面）实际用途、三组在 1280 字节内的偏移、SD 位 4 条件语义。
- `0x522d2c`/`0x522d68` 谁展开谁压缩。
- 属性位 8 触发的共享回调的消费者。
- `Backup_write` 长期持久化与全局保存交互（见 §7）。
- im.elf 注入环境下的 libbackup 解析、线程上下文、同步调用权限。

---

## 6. 纯 RAM 插件实现清单（freestanding C 注入 im.elf + PC 端 Python）

### 6.1 PC 端 Python（Sony_A7M3 工具直接复用）

| 步骤 | 工具（可直接复用） | 说明 |
| --- | --- | --- |
| 读原厂四表 | `a7m3.py lut-snapshot`、`camera/lut_probe.py`（`IDS=(0x30004..0x30007)`、`TARGET=IDS[0]`） | 只读；核对 BK4、属性位 8、1280 字节 |
| 解/打包机内格式 | `research/lut3d_format.py`：`packed_index`/`pack`/`unpack` | 寄存器布局校验 |
| RGB→机内表 | `research/native_fl.py`：`Codec.from_firmware`、`build_table`、`cap_level_code` | 输入：原厂 1280 字节表、av-cam.bin（SHA 校验）、配方 JSON、strength |
| 离线原厂函数验证 | `research/lut3d_native.py --capture-look` | 生成 QEMU 证明（打包/生成/选表） |
| runtime 行为对照 | `research/native_fl_runtime.py` + `native_fl_runtime_harness.c` | 421 项 ABI/故障/恢复测试，作为 C 移植的验收基准 |
| 写入/恢复通道（维护接口） | `a7m3.py fl-apply / fl-restore / fl-status` | 写前落盘完整 BK4 + 事务日志；未知前像停止 |
| 配方 | `recipes/fl-inspired-v0.json`、`research/fl_look.py` | 桌面预览/拟合 |

### 6.2 C 端（freestanding，自写或移植 payloads/）

**常量**（payloads/a7-fl-runtime.h L5-L6 等）：
`A7_FL_BYTES=1280`；`A7_FL_PROPERTY=0x00030004`；`0x30005/0x30006/0x30007`；子系统 `3`；节点区 1215 / 尾 65；[−64,63]；`MAX_DELTA=(8,12,12)`；机型 `0x3e0005=="ILCE-7M3"`；构建 `37114_13.2026020901`。

**步骤 1 — API 解析（C 侧）**：取得 libbackup.so 基址后 pin 16 字节机器码（偏移 `0x1174/0x11d4/0x1204/0x1358`），以 `base+0x1175/0x11d5/0x1205/0x1359`（Thumb）填 `struct a7_fl_api`（payloads/a7-fl-bootstrap.c L98-L136 **可移植**）。im.elf 环境下基址获取方式待验证。

**步骤 2 — 切换核心（移植 `payloads/a7-fl-runtime.{c,h}`，无 OS 依赖）**：`a7_fl_init`（校验 CRC/值域/尾/前像，不写）→ `a7_fl_set`/`a7_fl_replace_candidate`（`write(3, 0x30004, target)` → 全量读回 → 失败回滚原表并再读）→ `a7_fl_read_status`。CRC-32 可自写（payloads/a7-fl-runtime.c L15-L21）。

**步骤 3 — 拍摄表（移植 `payloads/a7-fl-capture.{c,h}`）**：对 `0x30005`（Adobe RGB）与 `0x30006`（sRGB）执行 `a7_fl_capture_check` / `a7_fl_capture_set`；候选与原厂表由身份绑定的包提供；失败逐表恢复精确前像；只检查 Backup 字节，不验证 ISP（a7-fl-capture.h L5-L19）。

**步骤 4 — 取景刷新（移植 r9 思路 `payloads/a7-fl-preview-cycle.c`）**：表更新/保存后经原厂模型队列发一次真实风格切换（`@M00B` 命令 38），300 ms 后同进程定时器恢复原风格/对比度/饱和度/锐度（读属性 `0x1070175/0x1070178/0x1070187/0x107018a`）；定时器进程归属校验。**替代方案**：提示用户手动切一次创意风格（真机验证该路径有效，native-3dlut.md L30）。im.elf 环境下 TimerManager/模型队列可否安全调用**待验证**。

**步骤 5 — 恢复/识别（移植 `payloads/a7-fl-runtime-recovery.{c,h}`）**：`a7_fl_recognize`（68,590+19 候选族，精确重生成比对）+ `a7_fl_restore_baseline`（身份 + LUT1..3 + 尾 + 前像再校验后恢复 LUT0，至多重试一次）。需要把 `a7_fl_adjust_lut` 生成器一并移植，或改为预生成有限候选族（PC 端生成、RAM 插件逐字节比对）。

**步骤 6 —（可选）每注应用/预写日志**：移植 `payloads/a7-fl-worklog.h` 的"先持久记录、后改 RAM"顺序；若坚持零 flash，可省持久层，改为每次冷启动由注入器重写表并核对。

**步骤 7 — 配置/持久**：零 flash 方案下不写任何 flash；开关与参数留在注入器载荷或 PC 端；如需机身持久化才使用双槽 `A7FL0.CFG/A7FL1.CFG` 128 字节记录格式（native_fl_runtime.md L112-L131）。

### 6.3 每注应用流程（建议）

```
PC: 生成候选表 (native_fl.py / lut3d_format.py)  ──校验──►  传输进 RAM
C :  init: Backup_read 四表 → 校验原厂/已知前像 → 缓存 original[1280]×4 + CRC
C :  set(ON):  前像检查 → Backup_write(3, 0x30004, preview) → readback
              → Backup_write(3, 0x30005, adobe)   → readback
              → Backup_write(3, 0x30006, srgb)     → readback
              → r9 风格切环刷新取景（或提示手动切风格）
C :  set(OFF): 逐表 Backup_write(3, id, original[id]) → readback
C :  注入器卸载/断电前: 恢复原厂并回读（保证零残留）
```

---

## 7. 风险与红线

### 7.1 `Backup_write` 是否写 flash 设置区？

**不直接写 flash，但不等于零 flash 风险**：
- `backup.ko` 固定长度写入器只把字节拷入**属性存储（RAM）**，属性位 8 释锁后触发共享回调，返回字节数（native_fl_runtime.md L67-L84）。没有 `Backup_sync_*` 就没有显式保存。
- **但**：任何无关的原厂全局保存或关机流程都可能把修改后的备份 RAM 序列化进备份文件——`Backup_sync_subsystem`（`backup.ko+0x1a3c..0x1bd8`）把子系统全部属性拷入已加载的备份文件并调 `backupfile_save_file`。"不调保存 ≠ 修改免疫持久化"（native_fl_runtime.md L188-L194）。
- 两个偏好槽无法识别所有历史保存状态；全局保存可能把中间态 LUT 落盘（native_fl_runtime.md L196-L199）。

### 7.2 对"零 flash"原则的影响与缓解

| 风险 | 缓解（每注应用/可恢复） |
| --- | --- |
| 全局保存/关机把改过的 LUT RAM 序列化 | 每次冷启动由注入器重新写入并核对（幂等）；卸载前恢复原厂；`a7_fl_recognize` + `a7_fl_restore_baseline` 在开机协调阶段把任何已知生成态表恢复原厂 |
| 断写/部分写 | 写→全量读回→失败写回原表再读（a7-fl-runtime.c）；三表事务预写日志（a7-fl-worklog.h） |
| 外来/未知前像 | 精确逐字节识别，拒绝覆盖（fail-closed，禁用功能转人工） |
| 机身串包 | 身份校验（`0x3e0005`、`/version.txt`）+ 原表 SHA-256/构建绑定 |
| 取景不刷新 | r9 风格切环（不写任何风格属性/AV-CAM 内存） |
| 表 3 / 其他 LUT 被误写 | 硬编码只碰 `0x30004`–`0x30006`；恢复模块永不写其他 LUT |

### 7.3 红线

1. **不调用 `Backup_sync_subsystem` / `Backup_sync_all`**（native_fl_runtime.md L51-L52、L188）。
2. **不写创意风格备份属性、不改 AV-CAM 代码或寄存器**（payloads/a7-fl-preview-cycle.c L1-L4）；`0x5239d4` 消费端补丁仅限 QEMU（native-3dlut.md L28）。
3. **未知前像不覆盖**，恢复失败显式上报，不"盲写"（native-fl.md L36）。
4. **表 3（0x30007）保持原厂**；65 字节尾逐字节不变（native-3dlut.md L72）。
5. `Backup_write` 成功返回 **1280**；仅确认不提交，必须读回核对（native_fl_runtime.md L54-L55、L95-L97）。
6. 同值不重复写；写入需互斥（本地 try-lock 不排除其他线程，须自行串行化）（native_fl_runtime.md L99-L104）。
7. 离线/QEMU 通过 ≠ 真机验收；断电行为未验证前不得宣称可持久（native-fl.md L13；native-3dlut.md L24）。
