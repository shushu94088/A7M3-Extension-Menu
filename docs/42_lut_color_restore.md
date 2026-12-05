# 42 · LUT「恢复原厂色彩」失效：排查与修复

> 适用版本：稳定版 v2.20（2026-12-05 更新）/ 测试版 v1.78+
> 相关文件：`src/m3_lut.c`、`scripts/cam_factory_sync.py`、`tools/factory.bin`、控制台 `[2.5/4]` 步骤

## 1. 现象

- 注入 `m3_lut` 插件并应用过自定义 LUT 后，菜单点「恢复原厂色彩」**没有任何变化**；
- 重启相机后色彩仍然是 LUT 效果；
- 非固化（纯手动注入）和固化（开机自动注入）版本都会出现。

## 2. 根因

### 2.1 LUT 表存放在相机 Backup RAM

`m3_lut` 操作的是相机 Backup RAM 中的三张色彩表（ID `0x00030004/05/06`，每张 1280 B）：

| 表 | 用途 |
|---|---|
| `0x00030004` | 取景/预览 |
| `0x00030005` | 拍摄表 1 |
| `0x00030006` | 拍摄表 2 |

相机正常关机/全局保存时，Backup RAM **可能被序列化写入 flash**。因此"纯 RAM"并不等于"重启一定恢复"。

### 2.2 旧逻辑把"当前表"当成"原厂表"

旧版 `m3_lut.c` 的 `load_originals()` 直接读取**当前** Backup RAM 作为原厂基线并缓存到
`/tmp/jiritsu/luts/originals.bin`。一旦相机里已经是 LUT 表（被持久化），插件就会把
**LUT 表当作原厂表**；「恢复原厂色彩」= 把 LUT 写回去 → 表现为"恢复无效"。

### 2.3 实际证据

本次排查中 PC 侧导出的基线文件：

| 文件 | 大小 | 结论 |
|---|---|---|
| `tools/originals.bin`（2026-12-04 拉取） | 3840 B | 与 `luts/10_TealOrange.bin` **逐字节相同** → 是被污染的 LUT 表 |
| `ram_ext_m3/tools/originals.bin`（2026-11-29 早期导出） | 3840 B | 与所有 12 个预置 LUT 均不同、尾部 65 B 校验一致 → **可信原厂三表** |

## 3. 修复方案

### 3.1 可信基线 `tools/factory.bin`

- 内容：3 × 1280 B 原厂三表（sha256 `7fa456fe8acd3fd74da99c5cc6fa78d2aa98cc39bfb5f6170f74132997f6d5dc`，尾部 65 B 与工厂表一致）；
- 随包分发，由控制台在注入前上传到相机 `/tmp/jiritsu/luts/factory.bin`（该分区跨重启保留）。

### 3.2 `m3_lut.so` 行为变更

1. `load_originals()` **优先读取 `factory.bin`**：
   - 存在且大小正确（3840 B）→ 以此为原厂基线，日志 `orig from factory.bin`；
   - 不存在/损坏 → 回退旧逻辑，日志 `factory.bin absent/invalid, fallback to current tables`。
2. 「恢复原厂色彩」在可信基线下使用**强制恢复**（`force_table()`）：
   - 直接写入原厂表 → 回读校验 → 失败回滚；
   - 不再被"未知前像（preimage unknown）"拦截；
   - 日志：`LUT restore(factory) fails=0`。
3. 恢复成功后写入令牌 `R`（`/tmp/jiritsu/lut_cur.txt`），开机重放时保持原厂。

### 3.3 控制台新增 `[2.5/4]` 步骤

```
[2/4]   挂载 /tmp_bt
[2.5/4] 同步可信原厂色彩基线（上传 tools/factory.bin）
[3/4]   注入插件（逐个）
```

对应脚本：`scripts/cam_factory_sync.py`；并在 `scripts/inst_files.sh` 中先 `mkdir -p /tmp/jiritsu/luts`。

## 4. 恢复步骤

1. 使用**新包**：稳定版 `A7M3_Stable_v2.20_20261205.zip` 或测试版 v1.78+；
2. 相机正常开机、USB 连接「海量存储器」；
3. 运行控制台 `[2]`（或 `一键注入.bat`）→ 自动上传 `factory.bin` 并注入新版 `m3_lut.so`；
4. 相机菜单 → **拓展菜单 → 「恢复原厂色彩」**；
5. **切一次「创意风格」**刷新取景缓存 → 颜色恢复原厂；
6. 重启验证（令牌 `R` 生效，固化机同样保持原厂）。

固化用户：用新测试版跑一次 `一键固化.bat` 更新插件并冷启动一次；`factory.bin` 已在
`/tmp/jiritsu/luts/`，之后菜单恢复即可。

## 5. 验证方法

| 检查项 | 方法 |
|---|---|
| 插件用了可信基线 | 读 `/tmp/jiritsu/tab7lut.txt`，应出现 `orig from factory.bin` |
| 强制恢复成功 | 同日志出现 `LUT restore(factory) fails=0` |
| 颜色已恢复 | 取景与拍摄 JPEG 恢复原厂观感；菜单「自定义 LUT」选「关闭」 |
| 重启保持 | 断电重启后颜色仍为原厂（令牌 `R`） |

## 6. 已知限制

- `factory.bin` 只保证与 **A7M3 4.04** 匹配；其他固件版本不要使用。
- 此修复只能恢复**未来**的表状态；已经写入照片的 LUT 色彩无法回溯（需重拍），RAW 不受影响。
- 若 `factory.bin` 缺失（例如只注入了旧包），插件会回退旧逻辑，恢复功能仍可能失效。
- 若相机表已被其他工具改得与工厂表差异过大，强制恢复可能触发相机内部校验失败；此时应
  通过相机菜单「初始化/重置」恢复，再重新注入。

## 7. 变更文件清单（v2.20 本次更新）

| 文件 | 变更 |
|---|---|
| `src/m3_lut.c` | 优先 factory.bin；强制恢复；mkdir luts |
| `tools/factory.bin` | 新增（3840 B 可信原厂三表） |
| `scripts/cam_factory_sync.py` | 新增（上传 factory.bin） |
| `scripts/inst_files.sh` | 建 `/tmp/jiritsu/luts` 目录 |
| `A7M3稳定版控制台.bat` | 新增 `[2.5/4]` 同步步骤 |
| `plugins/m3_lut.so`、`build/m3_lut.so` | 重新构建（15,492 B，sha256 `23928bddb6333d06fd2418ec6941367c467ea0e7413396d59ef0d8c29b9d1637`） |
