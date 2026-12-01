# 38. A7R3 → A7M3 完整内容移植：真机验收报告（汇总）

> 2026-11-29 凌晨。目标：`Kevin2651486613/a7r3-ram-extension-menu` 全部内容移植到
> ILCE-7M3 4.04 纯 RAM 插件工程。本文汇总**真机实测证据链**与交付清单。
> 过程记录见 docs/32–37；红线全程遵守：零 flash、零 .text、可回滚、断电即恢复。

## 一、功能验收矩阵（10 项 + 配套）

| # | 参考仓库功能 | M3 实现 | 真机证据 | 判定 |
|---|---|---|---|---|
| 1 | 屏蔽曝光补偿波轮 | `tab7d` 行0 + `setPhysicalKeyInh(0x70d2/70d3)` | doc 31 真机验收 ✅ | **通过** |
| 2 | 水平仪+直方图同显 | `m3_dualhud`（记录替换 3 钩） | `payload ok plen=397`、3 钩身份校验安装 ✅；**显示效果待下次重启激活**（本 boot 载荷随 tmpfs 清空后未及装载） | 🟡 安装通过/显示待验 |
| 3 | 相册显示焦点位置 | `m3_pbfocus`（EXIF ring + 0x2027 + 红框） | **9 次回放全过**：`CB st=5 ours=1 fx=3000 fy=2000 → BOX show x=320 y=240 → BOX hide n=319` ×9 | **通过** |
| 4 | 菜单触摸控制 | `m3_touch_cfg` | 32 次手势注入日志（`G n=32 inj=32`）+ 三钩安装 | **通过** |
| 4b | 第 7 槽图标排版/底框 | `m3_tabicon`（坐标表补写 + 更新槽钩 + 底框修正） | 用户实测图标归位、**分隔线对准**（根因：7 大类自动切旧底框 `0x0205cb44` 五条错位竖线 → 强制 `0x020cc146`，doc 15c §3.3.2） | **通过** |
| 5 | 快门音效 4 模式 | `m3_sfx13` `sfx_should_trigger` | **拍照实战 5 张 5 声**（`SHOT ×5 → PLAY ×5 r=0`），`cfg mode=3` 跨重启持久化，连拍 1.5s 去重正常 | **通过**（机械/电子判定待 M3 静音参数）；连拍每帧升级 v2.1 真机回滚（§八），现为旧 1.5s 语义 |
| 6 | 快门音效音量 3 档 | `{2,5,7}`→`SysSetVolume` | `MGR set r=5 ->2` → `VOL lv=2 rc=0` 热更新实测 | **通过** |
| 7 | 选择快门音效 | 动态列表 + cur.txt | `MGR set r=6 ->1` → `cur -> 00_custom_shutter.adf` 实测 | **通过** |
| 8 | 试听 | `sfx_cmd` 'P' 通道 | `PLAY n=2`（无对应拍照的独立播放）实测 | **通过** |
| 9 | 刷新SD列表 | 重扫 + 原生结果弹窗 | `ACT rescan` 实测触发 ✅（弹窗显示结果） | **通过** |
| 10 | 恢复默认 | 全复位 + 配置/节点回写 | 动作链路安装 | 🟡 待你按恢复确认 |
| 配套 | WAV 机内编码 | `m3_wav2adf.h` | 宿主测试 ALL PASS（4 格式组合幅度/频率/结构/容错） | **通过** |
| 配套 | 状态持久化 | `m3cfg2.bin` | 跨重启读回 `mode=3` 实证 | **通过** |
| 配套 | 树持久化 | `tab7d v1.3` count 监控重挂 | 探针实证"引擎重建抹树"（count 7→6）并自动恢复 | **通过** |
| 配套 | mgr 取值/存值托管 | `CmnViewProcessDataMgr` vptr 换表 | `MGR get`（渲染）/`MGR set v=3 均启用` 等实测到达 | **通过** |

## 二、关键工程结论（docs/37 详）

1. **文本三路径**：行标题走 vu2 `GEN_Label::setText`，弹窗选项走 libObj `TextSprite::setString`——合成 ID 必须全部托管，否则弹窗"没有数据"。
2. **值管线**：引擎按 proc 经 `CmnViewProcessDataMgr` 门面取/存值（分发器只认 ≤0x269）→
   自定义 proc 必须换表托管（A7R3 同款方案，A7M3 实证成立）。
3. **取值记录**：选项/行的 0xf/0x10 必须唯一（选项=序号、行=当前值），否则引擎"值→选项"匹配失灵。
4. **树持久化**：引擎周期性重建菜单根（count 回 6）→ 必须自动重挂。
5. **`/tmp_bt` 是 tmpfs**（重启清空、且与 jiritsu 文件 API 命名空间隔离）→ 运行时载荷经相机 shell `cp` 上传。

## 三、交付清单

| 交付 | 位置 |
|---|---|
| 5 功能插件 + 载荷 | `ram_ext_m3/build/`（m3_tab7d v1.3 / m3_sfx13 / m3_touch_cfg / m3_dualhud / m3_pbfocus / dual_hud_payload.bin） |
| 共享基础 | `src/m3_sys.h / m3_log.h / m3_cfg.h / m3_draw.h / m3_wav2adf.h` |
| 载荷生成器 | `tools/gen_dual_hud_payload_m3.py`（SHA-256 双指纹 fail-closed） |
| 注入工具链 | `work-scripts/cam_prep_v2.py / cam_shell.py / inst_files.sh / 一键注入.bat` |
| 发布包 | `A7M3-Astra/release/a7m3_ext_menu_v2/`（插件+载荷+快门音+README） |
| 文档 | docs/32–38（机制简报×3、M3 逆向常量×2、移植总志、验收报告） |
| 诊断/验证工具 | `cam_state_probe / cam_pull_logs / cam_auto_verify / read_screen* / diag_*` |

## 四、复现（干净启动）

1. 断电重启相机 → USB 连接
2. 双击 `一键注入.bat`（自动：上传快门音+双显载荷 → 依序注入 5 插件）
3. MENU → 第 7 大类「拓展菜单」（2 页 10 项）
4. 红线：全程零 flash；异常拔电池即恢复原厂

## 六、新增：自定义 LUT 功能（2026-11-29 交付）

| 组件 | 状态 | 证据 |
|---|---|---|
| 菜单集成（`m3_tab7d` v1.5，12 项） | ✅ | 构建通过：「自定义 LUT」动态列表 + 「恢复原厂色彩」执行行 |
| `m3_lut.so` 写表引擎 | ✅ | 零 UND；事务写入（前像→写→读回→回滚）、原厂缓存/导出、开机重放、fail-closed |
| `gen_lut_m3.py` 转换器 | ✅ | **SELFTEST PASS**（恒等逐字节、增量预算、三表编码、尾保护） |
| 端到端干跑 | ✅ | 暖调/反相 cube → 3840B 表束（1055/1055/800、1207/1207/792 字节变化） |
| 机制简报 docs/39 | ✅ | 表格式/API 契约/缓存刷新/恢复/红线全落实 |

用法与注意见发布包 README（取景刷新需切一次「创意风格」= 原厂缓存机制；颜色为近似实验效果）。

## 七、遗留事项（不阻塞交付）

| 项 | 影响 | 处置 |
|---|---|---|
| 双显 Gate1/Parser LR 定标 | 未命中→仅水平仪（安全降级） | 下次重启后看 `tab7dual.txt` 的 `CAL miss lr=` 回填候选表 |
| Level 路由槽 | 直方图控件可能挂不上 | 真机捕获 MyLayoutGroupConverter vptr 后补第 4 钩 |
| 机械/电子快门判定 | 4 模式中机械档判定靠 eshut.txt 覆盖 | 定位 M3 静音拍摄 Backup 参数后改直读 |
| ~~快门触发点升级~~ | ~~连拍只响一声/有延迟~~ | **已实现**（§八 burst v2，0x1003 消息钩 + 45ms burst 状态机） |
| 连拍每帧快门声真机验证 | 实现已交付，等相机 USB 在线做连拍实测 | 见 §八 验证清单（单拍×3 + 连拍×1 组，查 PLAY 间隔） |
| 4K 回放变体 | HDMI 4K 回放无框 | vspb4k 槽已备常量，验证后启用 |

## 八、连拍每帧快门声升级（m3_sfx13 burst v2.1 → **真机回滚 v2.2-rollback**）

> 目标：连拍从"1.5s 去重只响一声"升级为**每帧发声**（参考 ZV-E10 `zvp_sound.c` burst
> 状态机，移植蓝图 docs/40 §2d）。红线：零 .text 补丁（只写 GOT 槽）、fail-closed、
> freestanding 无 libc、断电可回滚（纯 RAM）。
>
> **⚠ v2.1 已真机回滚（2026-11-30）**：用户实测"注入就一直响（循环发声）"——
> **判据 B（id==0x1003 + GetParam(0x1003,0x29) 子消息存在）超触发**：0x1003 在
> A7M3 的 UI/系统常规流量里大量存在（并非快门专用消息，与 A7R3 语义可能不同），
> 45ms 闸被高频流量打满成 22 声/秒循环。用户要求回退："还是以前的版本正常"。
> **v2.2-rollback 交付态**：恢复 burst 改造前语义（仅 `SetExifInfo` 触发 + 1.5s
> 簇内去重，用户确认"正常"的行为）；msg 路（0x1003 钩 + 判据 A/B + 诊断）**编译期
> 整体禁用**（`m3_sfx13.c` `SFX_BURST_EXPERIMENTAL 0`，代码保留在 `#if` 内并注明
> 禁用原因与恢复条件）；GOT 槽一个不碰（回滚二进制已验证零 MSGHIT/getprm 字符串、
> text 缩回 10889）。

| 组件 | 内容 | 状态 |
|---|---|---|
| **v2.2-rollback 交付态** | 仅 `SetExifInfo` GOT `libObj+0x126b4f4` 懒挂载触发 + **1.5s 簇内去重**（burst 改造前语义，用户真机确认"正常"）；连拍合并为一声为已知限制 | ✅ 当前交付 |
| 路径 1（0x1003 消息钩） | `GetMessageId` GOT 钩 + 判据 A（LR 窗 `0x9b792c..0x9b8878`）/判据 B（`0x1003`+`GetParam(0x1003,0x29)` 子消息）——**v2.1 真机回滚，编译期禁用**（`SFX_BURST_EXPERIMENTAL 0`） | ⛔ 已禁用 |
| burst 状态机 | ZV-E10 45ms 闸 + CAS——**随 msg 路一并编译期禁用**（代码保留 `#if` 内） | ⛔ 已禁用 |
| 诊断日志（MSGHIT/WINHIT） | **随 msg 路禁用**；恢复探测时以"只打日志不发声"方式启用 | ⛔ 已禁用 |
| fail-closed 身份校验 | GetMessageId/GetParam 槽校验代码保留（恢复条件之一）；回滚态不触碰任何 GOT 槽 | ✅ 代码保留 |
| 4 模式判定 / ADF 通道 | `sfx_should_trigger` + AdfCh(0x2b) 原样沿用；PLAY 日志带 `src=`/`d=`/`n=`/`r=` | ✅ |
| 构建冒烟 | ARM DYN、零 NEEDED/TEXTREL、UND 仅 `__aeabi_*`；回滚二进制审计：零 MSGHIT/msgid/getprm 字符串，text 15197→10889 | ✅ 通过 |
| 发布 + 交付核对 | `release/a7m3_ext_menu_v2/plugins/` + 便携 zip 重建；新增 `release/verify_zip_so.py` 四处 SHA256 核对（build==release==pkg==zip），7 插件全绿（`m3_sfx13=40854946… 15792B`） | ✅ |

### v2 真机回归（"拍摄一次快门声两次甚至多次"）与 v2.1 修正（已回滚）

v2 日志实证两个根因：
1. **exif 兜底 1.5s 归属窗"到期复活"**：单次拍摄的 EXIF 回调簇跨窗（`SKIP exif-cluster×3
   → PLAY d=1500/1640/1644`，4 次回调/簇）→ 兜底每 1.5s 响一声 + msg 偶发声 = 单次多声。
   v2.1 修正为"msg 路命中过即永久静默"——该修正方向正确，但被根因 2 反噬（见下）。
2. **LR 窗疑似非真窗**：shots=20 仅 1 次 `src=msg`（判据 A 命中过稀）。v2.1 加判据 B
   （0x1003+子消息存在，无 LR 过滤）与 A 取或 + MSGHIT/WINHIT 诊断。

### v2.1 真机事故（2026-11-30）与回滚判据

- **现象**：注入后"一直响（循环发声）"（22 声/秒），用户止音（mode=0）后要求回退。
- **根因**：判据 B 超触发——**0x1003 在 A7M3 并非快门专用消息**，UI/系统常规流量大量
  携带 `0x1003`+`GetParam(0x1003,0x29)` 子消息组合（与 A7R3 的快门语义可能不同），
  45ms 闸被高频流量打满即循环发声。**v2 构想"0x1003=每帧曝光"未经密度测绘即上判据，
  是本次事故的流程错误**（docs/40 §2d 原文就要求"先只读打点确认频率再装钩"）。
- **回滚**：v2.2-rollback 恢复旧触发语义；msg 路编译期禁用（`#if` 保留，注明原因）。

### v2.2-rollback 复验清单（等相机窗口）

1. 断电重启 → **一键注入（全 7 件）**；
2. 单拍 ×3：**一声一响**（`SHOT d=… shots=…` + `PLAY src=exif`，簇内重复回调 `SKIP d<1500`）；
3. 确认无循环发声、无 `PLAY src=msg*`（回滚二进制根本不含该路径）；
4. 交付核对：`python release/verify_zip_so.py` 全绿（防再发"zip 带错版本"）。

### 恢复 burst 的前置探测（待探测项，见 docs/40 §2d/P-d1）

**只读 MSGHIT 密度测绘**（不发声）：采样 0x1003 命中的 LR/id/子参数分布，分出快门
子集（真窗/真 id/真子参数组合）；判据收敛后先单独放开判据 A（真窗），**判据 B 禁止单独
启用**。在此之前的任何构建不得交付用户。

**遗留**：①burst 每帧触发待上述密度测绘后重启（用户当前要的是旧正常行为，已交付）；
②菜单"试听"行无改动需求；快门次数菜单行为 m3_tab7d 侧交付（本插件不动 m3_tab7d.c）；
③docs/38 出现两个 §八（快门次数章节与本章并存，编号待整理）。

## 八、新增：机内查询快门次数（2026-11-29 交付）

菜单第 3 页第 13 行「快门次数」（proc `0x7f0d`，3 页 6+6+1 布局）：按 OK 弹窗显示累计曝光次数，
结果行样式复用 do_rescan 的原生结果弹窗/动态文本机制。

### 8.1 数据源结论

| 路线 | 结论 | 证据 |
|---|---|---|
| 1. `/setting` 独立计数文件 | **排除** | `ls -la /setting` 全量清单（cam_sh_ro.py + m3_shutprobe）：仅 `Backup.bin/.bak`(1.15MB，两轮差分已排除)、`DmmConfig.bin`(76KB 配置)、`psd.bin`(4.4MB 高熵加密)、`facedmy/facerec0-7`(人脸)、`kemco.txt`(内核 cmdline 配置)、`ulogio.bin`(日志子系统配置)、`.etools`(4KB，XOR-FF 后为 "TLOGT30CN2" 事件日志循环体，非计数)、`.hasp`(88B，HASP 许可记录)、`updater/dat4`(2B=04 04)、`updater/comp`(0B)。无 ShutterCount/ReleaseCount/actuation 命名或 4-16B 候选小文件 |
| 2. **EXIF MakerNote（采用）** | ✅ 成立 | 照片 EXIF MakerNote tag `0x9050`（CameraInfo）载荷内含 `ShutterCount`。A7M3 属 exiftool **Tag9050b** 表（"Valid from July 2015 for ILCE-…7M3…"）：**偏移 0x3A `ShutterCount` int32u LE &0xFFFFFF**（"total number of image exposures made by the camera"），**0x52 `ShutterCount2`**（ILCE-7M3 专用，Flash 未触发时有效，交叉验证用）。载荷为字节代换加密：**c=(b³) mod 249，249..255 原样**（exiftool Sony.pm `Decipher` 公式；立方映射为 Z/249 置换，256B 逆表可零依赖生成） |
| 3. /var /home /dev 维修数据 | 排除（低优先级未深挖） | `/var` 空、`/home` 不存在；SD 不在 Linux VFS（docs/29），无 POSIX 维修分区可见 |

### 8.2 验证结果

- **结构性验证（已完成）**：Tag9050b 表直接取自 exiftool 源（WSL `libimage-exiftool-perl` 的
  `/usr/share/perl5/Image/ExifTool/Sony.pm` §Tag9050b、§Decipher）；字段语义/偏移/加密公式三重对齐。
  dpreview 社区工具对 A99/A77 的 `Sony_Tag9050_0x0032..34` 小端 u24 计数与 0x3A 布局自洽。
- **真机解析链实证（2026-11-29 深夜，已完成）**：`m3_pbfocus` 在 EXIF 回调解出
  `SHUT c1=16610 c2=16610`（0x3A/0x52 双值一致 ✓）并随拍摄递增到 **16618**（拍 8 张 +8 ✓），
  `/tmp/jiritsu/m3shutter.txt` 缓存写入成功（'SHTC'+u32）。数据源闭环确认。
- **拍 1 张 +1 单步复核**：由上条连续递增（16610→16618）覆盖，等效成立。

### 8.3 实现位置

| 组件 | 位置 | 说明 |
|---|---|---|
| 菜单行 | `src/m3_tab7d.c` 第 12 行（v1.4，NROWS=13） | proc `0x7f0d`、opt_kind 7（结果+确定）、`ID_CNT 0x7f010062` 动态文本、`do_shutter_query()` 读缓存格式化「快门次数: N」；popup_hook/mgr_exec_hook 双路径幂等；缓存缺失→「暂无快门数据」（fail-closed） |
| 计数提取 | `src/m3_pbfocus.c` `parse_sony_count_exif()` | 复用 EXIF ring 回调（`feacore_send_cb_hook`）：TIFF→EXIF IFD→MakerNote→0x9050→立方逆表解密→0x3A u32 LE&0xFFFFFF（合理性闸 1..5×10⁷）；0x52 交叉值记日志。真机 `SHUT c1=16610 c2=16610 → 16618` 实证 |
| 缓存契约 | `/tmp/jiritsu/m3shutter.txt` | 8B：`'S','H','T','C'` + u32 LE；m3_pbfocus 写、m3_tab7d 读（各自 fail-closed） |
| 数据源探针 | `src/m3_shutprobe.c`（不随发布） | /setting 全量清点、SD DCIM 拉取（PrFILE+fsysDepTNtfs 双族）、SetExifInfo 懒钩 MakerNote 标签转储 |

红线遵守：纯 RAM、零 .text 补丁、零 flash 写入；解析/读取任一步失败即跳过不缓存不显示。

### 8.4 真机首轮反馈修正（2026-11-30）：分页溢出裁行

- **现象**：用户「看不到快门次数」。首轮 13 项按 6+7 分页，第 2 页第 7 行（快门次数）
  超出**原生单页可视上限 6 行**被裁掉不可见。
- **修正**：`m3_tab7d.c` 改 **3 页 6+6+1**（PAGE_ROWS=6、NPAGES=3；页=r/6、页内序号=r%6+1；
  A_TAB_CH/N_PAGE/A_PAGE_CH/A_R_PAGE/A_P_PAGE 扩到 3 页）。行序不变，快门次数仍在末页。
- **文本链路核对（结论：闭环，无需改）**：行标题 ID_T_BASE+12 与弹窗动态文本 ID_CNT 均在
  `lookup()` 覆盖内；三条文本钩（vu2 `GEN_Label::setText` / libObj `setText` /
  `TextSprite::setString`）全部托管；`popup_hook` 放行 `g_real_popup` 前先 `do_shutter_query()`
  填充 g_cnt_txt（与实证工作的第 8 行 do_rescan→ID_SCAN 同构）。
- 构建冒烟：ARM DYN、零 NEEDED/TEXTREL/UND。
- **教训**：原生单页行数上限 6 是硬约束（6+6 已验、6+7 裁行）；新增行分页必须 ≤6/页。

## 九、补记：SD 卡快门声导入（2026-11-30 交付）

> **⚠️ 2026-12-01 更新（本节 PrFILE 路线已废弃）**：真机实证 PrFILE 底层调用会死锁
> （设备互斥锁/状态指针问题，无论哪个线程）。扫描与取出已全部改走 **Fsys 高层 API**
> （`Fsys_FindFirst/FindNext` 枚举 + `Fsys_Open/Read/Close` 读取，内部自锁、调用方
> 不加锁），目录名改 8.3：`SFX/`（音效）+ `LUTS/`（LUT）；SD 文件名也须 8.3 短名
> （扫描期过滤，只列可读条目）。下方 9.1/9.2 仅作历史记录保留，不再是现行实现。

用户把 `.wav`/`.adf` 放 SD 卡 `SHUTTER_SFX/` 目录 → 菜单「刷新音效列表」扫描 → 与
`/tmp/jiritsu/sounds/` 合并到同一列表（SD 条目显示名带 `[SD]` 来源标注）→ 选曲 →
SD `.wav` 机内编码 / `.adf` 直通 → 既有 ADF 管线播放。

### 9.1 SD 扫描/取出（libInfraFsys 底层，A7M3 4.04 偏移）

原厂 `Fsys_FindFirst` 拒绝 8.3 以外目录名（`SHUTTER_SFX` 11 字符，docs/34 §4.5）→
绕开高层 API 直接走 PrFILE 底层（A7R3 `a7r3_shutter_sfx.c` 同路线）：

| API | 偏移（libInfraFsys，docs/29 §3.1 实测） | 用途 |
|---|---|---|
| `Fsys_GetMountDrives` | `0x17dd1` | 盘符位掩码（0 → 回退 0x7） |
| `fsys_GetDriveInfoFromPath` | `0x16b51` | `"X:\"` → drv 结构 |
| `fsys_GetDeviceMutexId` / `fsysDep_UnlockDevice` | `0x16a71` / `0x24dfd` | 设备互斥锁（成对加/解） |
| `PrFILE_fsfirst` / `PrFILE_fsnext` | `0x203a1` / `0x20595` | `X:\SHUTTER_SFX\*` 长名枚举（find_info 0x900B ≥ 0x828B） |
| `fsysDepTNtfs_fsfirst/fsnext` | `0x2a599` / `0x2a7b1` | exFAT 兜底枚举（m3_shutprobe 真机实证） |
| `fsysDep_SetContext` + `pf2_fopen/fread/fclose` | `0x24f11` / `0x2ca7d`/`0x2cb29`/`0x2c8f1` | FAT 文件取出 |
| `fsysDepTNtfs_fopen/fread/fclose` | `0x2a1d1`/`0x2a9d1`/`0x2a221` | exFAT 文件取出兜底 |

安全语义（`acquire_drive` 移植 + fail-closed）：设备互斥锁成对；状态指针
`*(drv+0x135c)` 可读且 `&0x140` 错误位 → 拒绝该盘；`/dev/nflash` 设备名 → 跳过
（内置 flash 非 SD）；扫描前清 `drv+0x254`（PrFILE 1 条目缓存，防换卡重扫脏回放，
a7r3:1060）；`libInfraFsys` 未映射 / get_drv 失败 / 文件读 0 字节 → 静默跳过，
本地音效列表与既有播放不受影响（无卡可用）。

### 9.2 选曲契约（cur.txt 令牌扩展，向后兼容）

- `builtin` = 内置合成测试音（原样）；
- `<文件名>` = `/tmp/jiritsu/sounds/<文件名>`（旧格式，原样）；
- `sd:<盘符>:<文件名>` = SD 卡 `<盘符>:\SHUTTER_SFX\<文件名>`（新）。
  播放侧 `m3_sfx13.load_adf` 解析该令牌经 pf2/TNtfs 只读取出原始字节 → RIFF 头
  判定 → `m3_encode_wav_to_adf` 机内编码（.wav）或原始 ADF 块直通（.adf）→ 复用
  既有 DMM/ADF 注册与播放管线。SD 取出失败安全回退 `custom_shutter.adf`。

### 9.3 菜单与列表

- 行 8 文案更正：「刷新SD卡音效列表」→「刷新音效列表」（原名不准确——本地目录同样在扫），
  行说明补「支持SD卡 SHUTTER_SFX/ 目录」；
- `do_rescan` = 本地 getdents64 枚举 + SD `PrFILE` 枚举合并（`g_snames` 显示名 +
  `g_stok` cur.txt 令牌分列）；
- 行 6 选项恒建满 17 槽（A7R3「静态槽表 + isDisableVal 空槽隐藏」同款）：`mgr_dis2_hook`
  对 `val > g_nsnd` 置 disable 引擎不画空槽，扫描后音效数变化无需重建节点（doc 31 红线：
  回调里不改 count/children）。

### 9.4 红线与构建

纯 RAM、零 .text、freestanding、fail-closed 全保持：SD 代码全部为插件内逻辑 +
libInfraFsys 已加载符号的偏移直调，不新增 UND。构建冒烟（`build_sfx13.sh` +
`build_tab7d.sh` + 全量 readelf 复核）：ARM DYN、零 NEEDED/TEXTREL、UND 仅
`__aeabi_*`（m3_sfx13：`__aeabi_uidivmod`；m3_tab7d：零 UND）——**通过**。
打包：build → `release/a7m3_ext_menu_v2/plugins/` + 便携包 `plugins/` 同步，便携
zip 重建后 `release/verify_zip_so.py` 四处 SHA256 门禁（build==release==pkg==zip）。
