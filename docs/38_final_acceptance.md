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
| 5 | 快门音效 4 模式 | `m3_sfx13` `sfx_should_trigger` | **拍照实战 5 张 5 声**（`SHOT ×5 → PLAY ×5 r=0`），`cfg mode=3` 跨重启持久化，连拍 1.5s 去重正常 | **通过**（机械/电子判定待 M3 静音参数） |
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
| 快门触发点升级 | 连拍只响一声/有延迟 | 找 M3 的 ParseRecCntInfoPinCommand 对应槽 |
| 4K 回放变体 | HDMI 4K 回放无框 | vspb4k 槽已备常量，验证后启用 |
