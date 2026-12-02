A7M3 预置相机色彩风格滤镜包（12 款）— 使用说明
=========================================================

这是什么
--------
12 款预置「相机色彩风格」机内色彩表束（每款 3840B = 3 张 1280B 表：
预览 / 拍摄 AdobeRGB / 拍摄 sRGB），由 tools/gen_color_styles.py 生成，
参考富士/理光/柯达胶片与机内色彩风格的公开色彩描述、电影调色理论合成。
放入相机 /tmp/jiritsu/luts/ 后，菜单「自定义 LUT」行会自动列出，直接选择即用。

文件清单（文件名即菜单显示名）
------------------------------
01_ClassicChrome.bin   富士 Classic Chrome    低饱和、青色调阴影、暖高光、柔和对比
02_ClassicNeg.bin      富士 Classic Negative  高对比、冷阴影、品红偏移、复古感
03_Velvia.bin          富士 Velvia            高饱和、高对比、蓝天增强、绿色鲜艳
04_Provia.bin          富士 Provia            标准饱和、平衡对比、自然肤色（基准参照）
05_Astia.bin           富士 Astia             柔和肤色、低对比、暖调
06_Eterna.bin          富士 Eterna            电影感、低饱和、平滑灰阶、冷调
07_PositiveFilm.bin    理光 Positive Film     高饱和、暖调、正片反转感
08_Portra.bin          柯达 Portra            低饱和、暖肤色、柔和高光、奶油色调
09_KodakGold.bin       柯达 Gold              暖调、金黄色偏、中等饱和
10_TealOrange.bin      电影 Teal & Orange     青色阴影 + 橙色高光、电影感
11_BW_Classic.bin      黑白 Classic（红滤镜） 单色、中高对比、红滤镜效果
12_BW_HiContrast.bin   黑白 High Contrast     单色、高对比、强阴影压缩（近似暗角调性）

怎么导入（二选一）
------------------
A. 一键批量导入（推荐）：
   把本目录整个拷进便携包 luts\（或保持便携包自带的 luts\ 目录），
   双击便携包根目录的「导入预置滤镜.bat」——12 款全部上传到
   /tmp/jiritsu/luts/，随后在菜单「自定义 LUT」里直接选择。
B. 手动上传：
   用 scripts\cam_put_file.py 或 cam_shell.py 逐个把 .bin 拷到相机
   /tmp/jiritsu/luts/，菜单同样自动列出。

看效果 / 还原
-------------
选中后切一次「创意风格」（切到别的值再切回）刷新取景缓存；
菜单「恢复原厂色彩」随时一键还原（或选「关闭」）。
开机自动重放：m3cfg2 记住选择，每次注入后自动重新应用（每注应用原则，不写 Flash）。

再生成 / 调参（可复现）
-----------------------
所有风格参数就地声明在 tools/gen_color_styles.py 的 STYLES（Python dict），
全流程确定性，可复现：
  python tools/gen_color_styles.py                # 全部 12 款 + 预览报告
  python tools/gen_color_styles.py --only 3,10    # 只重新生成指定编号
  python tools/gen_color_styles.py --conservative # 用 v0 保守增量预算 (8,12,12)
  python tools/gen_color_styles.py --max-delta 24,32,32
每款的中间产物 .cube 在 cubes/（Adobe Cube 33³），可用任意 LUT 软件预览。

⚠ 重要：基线
------------
本预置包以 A7M3 4.04 真机导出的 originals.bin（tools/originals.bin）为基线
生成：预置表 = 基线 + 风格增量。换机身 / 换固件 / 基线变化时，请用你自己的
originals.bin 重新生成（--originals 你的originals.bin）。
originals.bin 可由注入后 /tmp/jiritsu/luts/originals.bin 取回
（scripts/cam_pull_originals.py 或 导入自定义LUT.bat 自动取回）。

色彩科学与合法性
----------------
- 每款风格 = 3×3 色彩矩阵（白平衡/色温色调偏移或黑白通道混合器）
  + 每通道色调曲线（gamma / 对比 S 曲线 / 黑白位 / 高光柔化）
  + 饱和度缩放 + 分调（阴影/高光 tint），依据见 preview_report.txt 第【1】节。
- 管线合法性（build log 实证）：
  gen_lut_m3 --selftest PASS；
  恒等 .cube → 与 originals.bin 逐字节一致（IDENTITY PASS）；
  每束 3840B；65B 尾逐字节不变；节点值域 [-64,63]；亮度端点保护；
  拍摄表 cap_level 边界检查（缩放档位不跳变）；失败自动回滚（m3_lut 事务）。
- 风格间差异：preview_report.txt 第【4】节 RMS 矩阵，最小风格间差 7.1/255
  （>2 即可目测区分），黑白与彩色差异 55~108/255。
- 增量预算：默认 (24,32,32)——取 r5 真机实测包络（1-8 档打包后最大变化
  亮度 24 / 色度 32；native-creative-look.md L160/L166）。黑白两款色度预算
  (24,48,48) 用于去色，**超出 r5 包络，属实验性**；如需保守
  --max-delta 24,32,32 重新生成。
- 黑白说明：3D 色彩 LUT 无空间信息，「暗角」无法实现（12 号以强阴影压缩
  近似调性）；受增量预算限制，黑白为「强去饱和单色倾向」，高饱和原色
  （如纯蓝天）仍会有残留色偏，属预期。
- 预览（preview_report.txt）基于 docs/39_lut_mechanics.md §4.2 的实验性
  Y/CbCr 显示模型，只用于风格间相对比较，不承诺与真机 ISP 逐像素一致。

验证输出
--------
preview_report.txt：12 款参数摘要+依据、表束统计（字节变化/尾不变/最大
节点移动）、标准色卡变换（输入→基线→风格，ΔRGB/ΔL/ΔS）、风格间 RMS 差异矩阵。
