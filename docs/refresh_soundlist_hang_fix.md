# 「刷新音效列表」卡死：根因分析与 v2.6 修复

> 日期：2026-12-01 · 适用：A7M3（ILCE-7M3）4.04 纯 RAM 拓展菜单
> 影响版本：稳定版 **v2.5 及更早**；测试版 **v1.1 及更早**
> 修复版本：稳定版 **v2.6**；测试版 **v1.2**（`src/m3_tab7d.c`）
> 状态：**已在真机验证修复**（用户实测刷新立即返回；日志 `ACT rescan req/begin/done` 完整）

---

## 1. 现象

用户反馈：菜单 → 第 7 类「拓展菜单」→ **「刷新音效列表」按 OK 后，整个菜单/UI 冻结不动**，
长时间无响应，只能**断电重启**恢复（纯 RAM 插件，重启无残留、不损坏相机与存储卡）。

---

## 2. 根因（三条叠加）

### 2.1 稳定版用了已证伪的底层扫描 API

v2.5 的 SD 音效扫描走 PrFILE 底层 + 手动设备互斥锁：

```
do_rescan() → scan_sd_sounds() → sd_scan_dir_prfile()
  → sd_acquire()  → fsys_GetDeviceMutexId()   // 手动加锁
  → PrFILE_fsfirst() / PrFILE_fsnext()
  → fsysDep_UnlockDevice()
```

为什么当时走底层：v2.5 的 SD 目录名是 **`SHUTTER_SFX/`（11 字符）**，超过原厂
`fsys_CreatePathInfo` 的 8.3 限制，`Fsys_FindFirst` 直接拒绝，只能改用 PrFILE 底层。

而开发分支真机实测已证伪：**A7M3 上「手动设备锁 + Fsys 内部锁」会互锁死锁**。
该路径在开发分支早已废弃（改用 Fsys 高层 API），但 v2.5 发布版没有同步这个修复。

### 2.2 刷新在 UI 线程同步执行

v2.5 的刷新逻辑在 `PAS_MenuListPopup::openMenuPopup` 的钩子里直接调用
`do_rescan()`，**整个 SD 扫描跑在界面线程**。一旦底层扫描阻塞，界面线程被占死 →
菜单、按键、画面全部无响应。

### 2.3 无卡时还强制扫描 A/B/C 盘

```c
if (drives == 0u) drives = 0x7u;   // 没有任何挂载盘也强制扫 A: B: C:
```

没有 SD 卡、或 SD 卡正被 USB「海量存储器」模式占用（连着电脑刷菜单的常见场景）时，
`Fsys_GetMountDrives` 返回 0 → 代码对不存在的盘发起 `fsys_GetDriveInfoFromPath` /
PrFILE 调用 → 在错误设备上等待 → 卡死概率最高。

---

## 3. v2.6 修复方案

| # | 修改 | 说明 |
|---|---|---|
| 1 | **删除 PrFILE 底层 + 手动锁路径** | 改用原厂 `Fsys_FindFirst 0x194d9` / `Fsys_FindNext 0x19695` 高层 API（内部自锁，调用方不加锁、不碰 drv 内部状态） |
| 2 | **SD 音效目录改 8.3 的 `SFX/`** | 原厂 `fsys_CreatePathInfo` 只接受 8.3 路径段；`SFX` 3 字符合法，不再需要底层 PrFILE |
| 3 | **删除 `drives==0 → 0x7` 兜底** | 只扫 `Fsys_GetMountDrives` 实际报告的盘；无卡 = 零 IO 直接跳过 |
| 4 | **刷新异步化（核心）** | UI 线程只置请求位 `g_rescan_req=1` 并立即返回；扫描在 `osal_rcv_msg_tmo` 节拍的 rcv 线程执行（`g_rescan_busy` 单飞防重入）；完成后更新统计文本与列表 |
| 5 | **首扫也走异步** | 插件构造期不再做任何 SD IO（`g_rescan_req=1`），避免注入阶段阻塞 |
| 6 | **文件过滤** | 扫描期只接受 8.3 短名（`name_is_83()`，与 `fsys_CreatePathInfo` 同语义），长名/非法名跳过并计数（`skip83`） |

代码位置：`src/m3_tab7d.c`
- `sd_scan_dir_fsys()` / `sd_scan_sfx_fsys()`：Fsys 高层扫描（无手动锁、无 fallback）
- `do_rescan()`：只置请求位（UI 线程零文件 IO）
- `service_rescan()`：rcv 线程执行实际扫描
- `rcv_chain()`：每 32 tick 服务一次请求

---

## 4. 行为变化（用户可感知）

| 项 | v2.5 | v2.6 |
|---|---|---|
| 点击「刷新音效列表」 | 同步扫描，可能冻结 UI | **立即返回，不冻结** |
| 弹窗内容 | 本次扫描结果 | 显示**上次扫描统计**（如「已找到 N 个音效」）；后台扫描完成后列表/统计更新，下次打开可见 |
| 无 SD 卡 | 仍强制扫 A/B/C（高卡死风险） | 直接跳过（零 IO） |
| SD 目录 | `SHUTTER_SFX/`（11 字符，走危险底层） | **`SFX/`（8.3）** |
| 失败表现 | UI 冻结 | 仅列表不更新（日志记 rc），UI 正常 |

> 扫描在 rcv 线程执行，最坏情况只是列表晚 1~2 秒更新；**不会再占死界面线程**。

---

## 5. 真机验证证据

注入稳定版 v2.6（7 插件全部 `RESULT: dlopen OK`）后，`tab7d.txt`：

```
hook ok text_vu2 / text_obj / text_sprite / openMenuPopup
MGR installed
mounted tab7d (3 pages / 16 rows)
rcv chain on
ACT rescan begin          ← 开机首扫（rcv 线程，异步）
 fsys=0x0739c000
 SD drives=3
SD scan A:\SFX  rc=2      ← 无文件/无目录：立即返回（2=枚举完）
SD scan B:\SFX  rc=2
 SD found=0
ACT rescan done n=0
```

菜单点「刷新音效列表」：**立即返回、界面正常**（用户实测确认，2026-12-01）；
请求进入 rcv 节拍执行，日志出现 `ACT rescan req → ACT rescan begin → ACT rescan done`。

---

## 6. 升级迁移与兼容性

1. **SD 音效目录改名**（必须）：`SHUTTER_SFX/` → **`SFX/`**
   - 目录名/文件名都必须是 8.3 短名（≤8 字符名 + ≤3 字符扩展名，如 `CLICK.WAV`、`MY-SHUT.ADF`）
   - 不改名：新版**扫描不到 SD 音效**（但不会卡死）；本地音效与 USB 导入不受影响
2. **USB 连接状态下也可刷新**：现在不再强扫/死锁；但仍建议相机空载（非写卡/回放）时刷新
3. **无 SD 卡**：扫描直接跳过（`SD drives=0`），零耗时
4. **回滚**：纯 RAM 插件，断电重启即回原厂；无需任何清理操作

---

## 7. 变更文件清单（v2.6 / 测试版 v1.2）

| 文件 | 变化 |
|---|---|
| `src/m3_tab7d.c` | 重写 SD 扫描段（Fsys 高层）、异步刷新、去掉 0x7 兜底、文案改 `SFX/` |
| `plugins/m3_tab7d.so` | 重新编译：稳定版 34,128B / 测试版 38,796B（ELF 冒烟：ARM DYN、零 NEEDED·TEXTREL、UND 仅 `__aeabi_*`） |
| `README.md` | FAQ「刷新音效列表卡死」条目更新为已修复；SD 目录说明统一 `SFX/` |
| `docs/refresh_soundlist_hang_fix.md` | 本文档 |

---

## 8. 经验教训

1. **已证伪的 API 路径不能留在发布版**：开发分支废弃 PrFILE 底层后，发布版必须同步，否则老问题会复活。
2. **UI 线程禁止同步阻塞 IO**：文件系统 / 存储卡类调用一律走 rcv 节拍或后台线程，UI 线程只置请求位。
3. **fail-closed 之外还要 fail-fast**：无设备时不要「兜底强行尝试」，直接跳过更快更安全。
4. **发布说明要准确**：v2.5 的 FAQ 曾写「SD 扫描已异步化」，但实际源码里刷新仍是同步的——说明与代码不一致会误导排障。
