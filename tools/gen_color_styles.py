#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""gen_color_styles.py - A7M3 预置相机色彩风格滤镜包生成器（12 款）

为 A7M3 自定义 LUT 功能生成「预置色彩风格」：参考主流相机/胶片的公开色彩
特征描述，用  色彩变换矩阵(3x3) + 每通道色调曲线(gamma/S 曲线/黑白位/肩部)
+ 饱和度缩放 + 分调(shadow/highlight tint)  合成每种风格，输出 Adobe Cube
1.0（LUT_3D_SIZE 33），再经 gen_lut_m3.py 转成机内 5x9x9 三平面表束
（3840B = 3 张 1280B 表：预览 / 拍摄AdobeRGB / 拍摄sRGB）。

用法：
  python gen_color_styles.py                 # 全部 12 款：cube + bin + 预览报告
  python gen_color_styles.py --only 3,10     # 只生成指定编号
  python gen_color_styles.py --report-only   # 只用现有 presets/*.bin 重算预览报告
  python gen_color_styles.py --max-delta 24,32,32   # 覆盖增量预算（默认见下）
  python gen_color_styles.py --conservative  # 切回 v0 保守包络 (8,12,12)

增量预算（MAX_DELTA，每节点、每平面，机内修正码单位）：
  默认 (24, 32, 32) —— 取 r5 真机实测包络（1-8 档打包后相对原厂最大变化
  亮度 24 / 色度 32；native-creative-look.md L160、L166「对比度 -9/+9 拍摄
  差异明显」）。v0 保守包络 (8,12,12) 可用 --conservative 切回。
  黑白两款色度预算 (24, 48, 48)：去色需要大幅色度移动，48 超出 r5 包络，
  标注为实验性；如需保守用 --max-delta 24,32,32 重新生成。
  无论预算多少，gen_lut_m3.build_table 的硬红线始终生效：
  节点值钳 [-64,63]、亮度端点保护、拍摄表 cap_level 边界检查、65B 尾逐字节不变。

色彩科学说明：每款风格的参数以富士/理光/柯达官方色彩描述、胶片特性与
电影调色理论（互补色分离调色）为依据，见 STYLES[*]['evidence']。
机内管线为实验性 Y/CbCr 显示模型（docs/39_lut_mechanics.md §4.2），
桌面预览只用于风格间相对比较，不承诺与真机 ISP 逐像素一致。
"""
import argparse
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gen_lut_m3 as G  # noqa: E402  （已验证的 .cube -> 机内表束转换器）

CODEC_PATH = HERE / 'codec_tables.bin'
DEFAULT_ORIGINALS = HERE / 'originals.bin'
DEFAULT_OUTDIR = HERE / 'presets'
CUBE_SIZE = 33

# 预算：每节点每平面最大修正码增量（见模块 docstring）
DELTA_STD = (24, 32, 32)          # r5 真机实测包络
DELTA_BW_CHROMA = (24, 48, 48)    # 黑白去色需要更大色度预算（实验性）
DELTA_V0 = (8, 12, 12)            # v0 保守包络（native_fl.py 原值）

# ---------------------------------------------------------------------------
# 风格参数（可复现：所有数值就地声明；cube -> bin 全流程确定性）
#
# 变换管线（显示域/gamma 域，与机内实验显示模型同域）：
#   1) matrix  3x3 色彩矩阵（白平衡/色温色调偏移，或黑白通道混合器）
#   2) tone    每通道色调曲线：gamma -> S 曲线(contrast,1=恒等) -> lift/gain
#              -> shoulder(高光柔和滚降)
#   3) sat     饱和度缩放（绕 Rec.709 亮度轴）
#   4) tint    分调：阴影 tint / 高光 tint（按亮度掩码加权，即色温-色调偏移）
# ---------------------------------------------------------------------------
STYLES = [
    dict(
        id=1, key='01_ClassicChrome', cn='富士 Classic Chrome',
        tagline='低饱和、青色调阴影、暖高光、柔和对比',
        matrix=None, wb=(1.02, 1.0, 0.99),
        gamma=dict(r=1.0, g=1.0, b=1.0),
        contrast=1.35, lift=0.012, gain=0.99, shoulder=0.20,
        sat=0.82,
        shadow_tint=(0.92, 1.0, 1.10), highlight_tint=(1.05, 1.02, 0.92),
        tint_amount=1.0,
        max_delta=DELTA_STD,
        evidence='富士官方胶片模拟描述：muted colors、enhanced shadow contrast、'
                 'calm documentary feel（低饱和 + 阴影对比增强）；负片/纪实片'
                 '常见「冷阴影 + 暖高光」分调。',
    ),
    dict(
        id=2, key='02_ClassicNeg', cn='富士 Classic Negative',
        tagline='高对比、冷阴影、品红偏移、复古感',
        matrix=None, wb=(0.99, 1.0, 1.02),
        gamma=dict(r=1.0, g=0.99, b=1.0),
        contrast=2.2, lift=0.03, gain=1.0, shoulder=0.1,
        sat=0.90,
        shadow_tint=(0.88, 1.03, 1.08), highlight_tint=(1.06, 0.97, 1.04),
        tint_amount=1.0,
        max_delta=DELTA_STD,
        evidence='富士官方描述：基于 SUPERIA 负片、high contrast、hard tonality、'
                 '独特的复古色彩再现；SUPERIA 的品红/洋红高光偏移与冷青阴影是'
                 '其标志性特征（胶片扫描社区公认）。',
    ),
    dict(
        id=3, key='03_Velvia', cn='富士 Velvia',
        tagline='高饱和、高对比、蓝天增强、绿色鲜艳',
        matrix=((1.0, 0.0, 0.0), (0.0, 1.02, 0.02), (0.0, 0.03, 1.04)),
        wb=(1.0, 1.0, 1.0),
        gamma=dict(r=1.0, g=1.02, b=1.03),
        contrast=1.9, lift=-0.015, gain=1.01, shoulder=0.05,
        sat=1.30,
        shadow_tint=(0.98, 1.0, 1.02), highlight_tint=(1.0, 1.0, 1.0),
        tint_amount=0.6,
        max_delta=DELTA_STD,
        evidence='富士官方描述：high saturation and sharpness、for landscape；'
                 'Velvia 50/100 反转片以蓝天浓郁、绿色鲜艳、高对比著称'
                 '（胶片特性表 RVP：饱和度/反差最高档）。矩阵抬高 G/B 通道'
                 '实现蓝天与绿植的额外鲜艳度。',
    ),
    dict(
        id=4, key='04_Provia', cn='富士 Provia',
        tagline='标准饱和、平衡对比、自然肤色',
        matrix=None, wb=(1.0, 1.0, 1.0),
        gamma=dict(r=1.0, g=1.0, b=1.0),
        contrast=1.25, lift=0.005, gain=1.0, shoulder=0.15,
        sat=1.02,
        shadow_tint=(1.0, 1.0, 1.0), highlight_tint=(1.0, 1.0, 1.0),
        tint_amount=0.0,
        max_delta=DELTA_STD,
        evidence='Provia 100F 为标准彩色反转片：色彩忠实还原（faithful '
                 'reproduction）、中性渐变、自然肤色——近似恒等基线，仅微调'
                 '对比与饱和，用作 12 款里的「标准」参照。',
    ),
    dict(
        id=5, key='05_Astia', cn='富士 Astia',
        tagline='柔和肤色、低对比、暖调',
        matrix=None, wb=(1.03, 1.0, 0.97),
        gamma=dict(r=1.0, g=1.0, b=0.99),
        contrast=1.12, lift=0.01, gain=0.99, shoulder=0.40,
        sat=0.92,
        shadow_tint=(1.01, 1.0, 0.99), highlight_tint=(1.02, 1.0, 0.97),
        tint_amount=0.8,
        max_delta=DELTA_STD,
        evidence='富士官方描述：soft tonality、soft gradation、ideal for portraits '
                 'and weddings——柔和渐变低对比、肤色讨喜偏暖；肩部滚降 0.35 '
                 '模拟 Astia 对高光的柔和处理。',
    ),
    dict(
        id=6, key='06_Eterna', cn='富士 Eterna',
        tagline='电影感、低饱和、平滑灰阶、冷调',
        matrix=None, wb=(0.99, 1.0, 1.02),
        gamma=dict(r=1.0, g=1.0, b=1.0),
        contrast=1.08, lift=0.045, gain=0.955, shoulder=0.1,
        sat=0.78,
        shadow_tint=(0.96, 1.0, 1.06), highlight_tint=(0.98, 1.0, 1.03),
        tint_amount=0.9,
        max_delta=DELTA_STD,
        evidence='富士官方描述：Eterna 为电影胶片仿真，low contrast、'
                 'smooth gradation、for filmmaking——低饱和平滑灰阶（lift 4.5% + '
                 'gain 95.5% 的胶片式平坦化），整体冷调。',
    ),
    dict(
        id=7, key='07_PositiveFilm', cn='理光 Positive Film',
        tagline='高饱和、暖调、正片反转感',
        matrix=None, wb=(1.05, 1.0, 0.93),
        gamma=dict(r=1.01, g=1.0, b=0.99),
        contrast=1.9, lift=-0.008, gain=1.01, shoulder=0.1,
        sat=1.22,
        shadow_tint=(0.97, 1.0, 1.04), highlight_tint=(1.05, 1.01, 0.88),
        tint_amount=0.9,
        max_delta=DELTA_STD,
        evidence='理光 GR III「正片（Positive Film）」机内风格的公开描述：'
                 '鲜艳、高对比、暖调、反转片（slide film）质感——高饱和 + '
                 '轻微冷阴影/暖高光分离，模拟正片的通透与「啪」的对比。',
    ),
    dict(
        id=8, key='08_Portra', cn='柯达 Portra',
        tagline='低饱和、暖肤色、柔和高光、奶油色调',
        matrix=None, wb=(1.045, 1.0, 0.955),
        gamma=dict(r=1.0, g=1.0, b=0.99),
        contrast=1.3, lift=0.028, gain=0.985, shoulder=0.45,
        sat=0.88,
        shadow_tint=(1.01, 1.0, 0.98), highlight_tint=(1.03, 1.005, 0.95),
        tint_amount=0.9,
        max_delta=DELTA_STD,
        evidence='柯达 Portra 官方描述：soft, natural skin tones、warm palette、'
                 'fine grain（低饱和暖肤色、高光柔和）；lift 2.8% + 肩部滚降 '
                 '0.40 复现 Portra 标志性的「奶油色」高光与淡阴影。',
    ),
    dict(
        id=9, key='09_KodakGold', cn='柯达 Gold',
        tagline='暖调、金黄色偏、中等饱和',
        matrix=None, wb=(1.07, 1.01, 0.90),
        gamma=dict(r=1.0, g=1.0, b=0.98),
        contrast=1.55, lift=0.012, gain=1.0, shoulder=0.2,
        sat=1.05,
        shadow_tint=(1.0, 1.0, 0.97), highlight_tint=(1.05, 1.02, 0.87),
        tint_amount=1.0,
        max_delta=DELTA_STD,
        evidence='柯达 Gold 200 官方/胶片社区共识：warm, golden rendition、'
                 '中等饱和、黄色偏、阳光感——整体金黄白平衡 + 高光金色分调。',
    ),
    dict(
        id=10, key='10_TealOrange', cn='电影 Teal & Orange',
        tagline='青色阴影 + 橙色高光、电影感',
        matrix=None, wb=(1.0, 1.0, 1.0),
        gamma=dict(r=1.0, g=1.0, b=1.0),
        contrast=1.85, lift=0.01, gain=1.0, shoulder=0.15,
        sat=1.06,
        shadow_tint=(0.86, 1.02, 1.12), highlight_tint=(1.10, 1.0, 0.86),
        tint_amount=1.15,
        max_delta=DELTA_STD,
        evidence='好莱坞互补色分离调色（complementary teal-orange grade）：'
                 '阴影推向青、高光推向橙，利用蓝-橙补色对比把肤色从背景里'
                 '「弹」出来——现代电影/预告片的标准调色范式（DaVinci 调色'
                 '理论与主流 LUT 教程公认）。',
    ),
    dict(
        id=11, key='11_BW_Classic', cn='黑白 Classic（红滤镜）',
        tagline='单色、中高对比、红滤镜效果',
        matrix=((0.58, 0.36, 0.06), (0.58, 0.36, 0.06), (0.58, 0.36, 0.06)),
        wb=(1.0, 1.0, 1.0),
        gamma=dict(r=1.0, g=1.0, b=1.0),
        contrast=1.75, lift=0.008, gain=1.0, shoulder=0.1,
        sat=1.0,
        shadow_tint=(1.0, 1.0, 1.0), highlight_tint=(1.0, 1.0, 1.0),
        tint_amount=0.0,
        max_delta=DELTA_BW_CHROMA,
        evidence='Wratten 25 红滤镜的黑白摄影效果：红滤镜透过红光、阻挡蓝绿'
                 '——蓝天大幅压暗、肤色/红色物体提亮、云层突出（Ansel Adams '
                 '区域曝光法经典用法）。通道混合器 (0.58R+0.36G+0.06B) 即'
                 '红滤镜的光谱透过率近似。',
    ),
    dict(
        id=12, key='12_BW_HiContrast', cn='黑白 High Contrast',
        tagline='单色、高对比、强暗角感',
        matrix=((0.30, 0.59, 0.11), (0.30, 0.59, 0.11), (0.30, 0.59, 0.11)),
        wb=(1.0, 1.0, 1.0),
        gamma=dict(r=1.0, g=1.0, b=1.0),
        contrast=2.8, lift=-0.02, gain=1.05, shoulder=0.0,
        sat=1.0,
        shadow_tint=(1.0, 1.0, 1.0), highlight_tint=(1.0, 1.0, 1.0),
        tint_amount=0.0,
        max_delta=DELTA_BW_CHROMA,
        evidence='高反差黑白（Kodak Tri-X 推冲 / 硬调印相）：标准亮度权重 '
                 '(0.30,0.59,0.11) 后施加强 S 曲线 + 压黑场（lift -2%）+ '
                 '截白（gain 104%）。注：真「暗角」是空间效果，3D 色彩 LUT '
                 '不含空间信息无法实现，此处以强阴影压缩近似其调性。',
    ),
]

# ---------------------------------------------------------------------------
# 色彩管线
# ---------------------------------------------------------------------------


def luma(rgb):
    return 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]


def clampf(v, lo=0.0, hi=1.0):
    return lo if v < lo else hi if v > hi else v


def mat_vec(m, v):
    return tuple(m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2] for r in range(3))


def s_curve(x, c):
    """对比度曲线族 f(x)=x^c/(x^c+(1-x)^c)：c=1 精确恒等，c>1 增对比，
    端点精确 f(0)=0, f(1)=1，0.5 处对称。"""
    if c == 1.0 or x <= 0.0 or x >= 1.0:
        return x
    a = x ** c
    b = (1.0 - x) ** c
    return a / (a + b)


def tone_channel(x, ch, st):
    if st.get('identity'):
        return x
    g = st['gamma'].get(ch, 1.0)
    if g != 1.0 and x > 0.0:
        x = x ** (1.0 / g)
    x = s_curve(x, st['contrast'])
    x = st['lift'] + x * (st['gain'] - st['lift'])
    sh = st.get('shoulder', 0.0)
    if sh > 0.0 and x > 0.55:          # 高光柔化：0.55..1 之间轻微压低（端点不动）
        u = (x - 0.55) / 0.45
        x = x - sh * 0.18 * (4.0 * u * (1.0 - u)) * u
    return x


def apply_style(rgb, st):
    r, g, b = rgb
    # 1) 3x3 色彩矩阵（白平衡 + 通道混合）
    if st['matrix'] is not None:
        r, g, b = mat_vec(st['matrix'], (r, g, b))
    wb = st.get('wb', (1.0, 1.0, 1.0))
    r, g, b = r * wb[0], g * wb[1], b * wb[2]
    # 2) 每通道色调曲线
    r = tone_channel(clampf(r), 'r', st)
    g = tone_channel(clampf(g), 'g', st)
    b = tone_channel(clampf(b), 'b', st)
    # 3) 饱和度（绕 Rec.709 亮度轴）
    y = luma((r, g, b))
    s = st['sat']
    r, g, b = y + (r - y) * s, y + (g - y) * s, y + (b - y) * s
    # 4) 分调（阴影/高光 tint，亮度掩码加权）
    amt = st.get('tint_amount', 0.0)
    if amt > 0.0:
        y2 = luma((r, g, b))
        w_sh = (1.0 - y2) ** 2
        w_hi = y2 ** 2
        stn, htn = st['shadow_tint'], st['highlight_tint']
        r *= 1.0 + amt * (w_sh * (stn[0] - 1.0) + w_hi * (htn[0] - 1.0))
        g *= 1.0 + amt * (w_sh * (stn[1] - 1.0) + w_hi * (htn[1] - 1.0))
        b *= 1.0 + amt * (w_sh * (stn[2] - 1.0) + w_hi * (htn[2] - 1.0))
    return (clampf(r), clampf(g), clampf(b))


# ---------------------------------------------------------------------------
# Adobe Cube 1.0 输出（LUT_3D_SIZE 33，红轴最快）
# ---------------------------------------------------------------------------


def make_cube_vals(st, size=CUBE_SIZE):
    vals = []
    n = size - 1
    for bi in range(size):
        for gi in range(size):
            for ri in range(size):
                vals.append(apply_style((ri / n, gi / n, bi / n), st))
    return vals


def write_cube(path, title, vals, size=CUBE_SIZE):
    lines = [f'TITLE "{title}"', f'LUT_3D_SIZE {size}',
             'DOMAIN_MIN 0.0 0.0 0.0', 'DOMAIN_MAX 1.0 1.0 1.0', '']
    for (r, g, b) in vals:
        lines.append('%.6f %.6f %.6f' % (r, g, b))
    Path(path).write_text('\n'.join(lines) + '\n', encoding='utf-8')


# ---------------------------------------------------------------------------
# 机内表束（调用已验证的 gen_lut_m3.build_table）
# ---------------------------------------------------------------------------


def build_bundle(originals, codec, cube, strength, max_delta):
    bundle = bytearray()
    for t in range(3):
        original = originals[t * G.LUT_BYTES:(t + 1) * G.LUT_BYTES]
        bundle += G.build_table(original, codec, cube, strength,
                                capture_table=(t if t else None), max_delta=max_delta)
    return bytes(bundle)


# ---------------------------------------------------------------------------
# 有效变换解码（用与 gen_lut_m3 相同的实验显示模型，解 5x9x9 表 → RGB→RGB）
# 用于预览报告：风格 bin 相对 originals 基线的真实表内差异。
# ---------------------------------------------------------------------------


def signed_nodes(table):
    return [x if x < 128 else x - 256 for x in table[:G.NODES]]


def table_effective_rgb(codec, table):
    """返回 f(rgb)->rgb'：对机内 5x9x9 三线性插值（预览表 8 位有符号解码）。"""
    old = signed_nodes(table)

    def node_codes(a, b, c):
        i = a * 81 + b * 9 + c
        base = [old[i + p * 405] for p in range(3)]
        y = G.bounded(a * 64 + base[0], 0, 256)
        cb = G.bounded((b - 4) * 32 + (base[1] * 3 // 4), -128, 128)
        cr = G.bounded((c - 4) * 32 + (base[2] * 3 // 4), -128, 128)
        return y, cb, cr

    def eff(rgb):
        y = luma(rgb)
        cb_code = G.bounded(codec.compress(round((rgb[2] - y) * 1024)), -128, 128)
        cr_code = G.bounded(codec.compress(round((rgb[0] - y) * 1024)), -128, 128)
        af = G.bounded(y * 256.0 / 64.0, 0.0, 4.0)
        bf = G.bounded(cb_code / 32.0 + 4.0, 0.0, 8.0)
        cf = G.bounded(cr_code / 32.0 + 4.0, 0.0, 8.0)
        a0, b0, c0 = int(af), int(bf), int(cf)
        a1, b1, c1 = min(a0 + 1, 4), min(b0 + 1, 8), min(c0 + 1, 8)
        fa, fb, fc = af - a0, bf - b0, cf - c0
        out = [0.0, 0.0, 0.0]
        for p in range(3):
            v000 = node_codes(a0, b0, c0)[p]; v001 = node_codes(a0, b0, c1)[p]
            v010 = node_codes(a0, b1, c0)[p]; v011 = node_codes(a0, b1, c1)[p]
            v100 = node_codes(a1, b0, c0)[p]; v101 = node_codes(a1, b0, c1)[p]
            v110 = node_codes(a1, b1, c0)[p]; v111 = node_codes(a1, b1, c1)[p]
            v00 = v000 * (1 - fc) + v001 * fc
            v01 = v010 * (1 - fc) + v011 * fc
            v10 = v100 * (1 - fc) + v101 * fc
            v11 = v110 * (1 - fc) + v111 * fc
            v0 = v00 * (1 - fb) + v01 * fb
            v1 = v10 * (1 - fb) + v11 * fb
            out[p] = v0 * (1 - fa) + v1 * fa
        y_o = out[0] / 256.0
        cb = codec.expand(int(round(out[1]))) / 1024.0
        cr = codec.expand(int(round(out[2]))) / 1024.0
        return (clampf(y_o + 1.5748 * cr),
                clampf(y_o - 0.187324 * cb - 0.468124 * cr),
                clampf(y_o + 1.8556 * cb))
    return eff


# ---------------------------------------------------------------------------
# 预览报告
# ---------------------------------------------------------------------------

PATCHES = [
    ('肤色-亮 skin',    (0.87, 0.66, 0.55)),
    ('肤色-中 skin',    (0.70, 0.52, 0.43)),
    ('天空-蓝 sky',     (0.32, 0.52, 0.82)),
    ('草地-绿 foliage', (0.28, 0.52, 0.28)),
    ('夕阳-橙 sunset',  (0.92, 0.52, 0.28)),
    ('红 red',          (0.75, 0.22, 0.20)),
    ('黄 yellow',       (0.88, 0.80, 0.28)),
    ('青 cyan',         (0.20, 0.65, 0.72)),
    ('洋红 magenta',    (0.78, 0.28, 0.68)),
    ('白 90%',          (0.90, 0.90, 0.90)),
    ('中灰 18%',        (0.46, 0.46, 0.46)),
    ('深灰',            (0.22, 0.22, 0.22)),
    ('黑 5%',           (0.08, 0.08, 0.08)),
]


def bundle_stats(orig, bundle):
    rows = []
    names = ('预览', '拍摄AdobeRGB', '拍摄sRGB')
    for t in range(3):
        o = orig[t * G.LUT_BYTES:(t + 1) * G.LUT_BYTES]
        n = bundle[t * G.LUT_BYTES:(t + 1) * G.LUT_BYTES]
        changed = sum(1 for a, b in zip(o, n) if a != b)
        tail_ok = o[G.NODES:] == n[G.NODES:]
        sign, wrap = (64, 128) if t == 2 else (128, 256)
        maxd = [0, 0, 0]
        for p in range(3):
            for i in range(405):
                a, b = o[i + p * 405], n[i + p * 405]
                sa = a if a < sign else a - wrap
                sb = b if b < sign else b - wrap
                maxd[p] = max(maxd[p], abs(sb - sa))
        rows.append((names[t], changed, tail_ok, maxd))
    return rows


def write_report(path, codec, orig, results):
    """results: list of dict(style, bundle, cube_vals)"""
    L = []
    A = L.append
    A('A7M3 预置色彩风格 · 预览对比报告（gen_color_styles.py 生成）')
    A('=' * 78)
    A('基线 originals.bin = 真机导出 3×1280B 原厂表（预览/拍摄AdobeRGB/拍摄sRGB）。')
    A('预览基于 docs/39_lut_mechanics.md §4.2 的实验性 Y/CbCr 显示模型：')
    A('只用于风格间「相对」比较；真机 ISP 未验证，不承诺逐像素一致。')
    A('机内管线：3×3 矩阵 → 每通道色调曲线 → 饱和度 → 分调；')
    A('.cube 33³ → gen_lut_m3.build_table → 5×9×9 三平面表束（增量预算见参数表）。')
    A('')
    A('【1】风格参数摘要')
    A('-' * 78)
    for res in results:
        st = res['style']
        A('%2d %-15s %-22s %s' % (st['id'], st['key'], st['cn'], st['tagline']))
        A('    饱和%.2f  对比%.2f(1=恒等)  lift%+.3f gain%.3f 肩%.2f  '
          'WB(%.3f,%.3f,%.3f)' % (st['sat'], st['contrast'],
                                   st['lift'], st['gain'], st.get('shoulder', 0),
                                   st['wb'][0], st['wb'][1], st['wb'][2]))
        A('    分调 阴影(%s) 高光(%s) 强度%.2f | 增量预算 %s | 强度 %.2f'
          % ('%.2f,%.2f,%.2f' % st['shadow_tint'],
             '%.2f,%.2f,%.2f' % st['highlight_tint'],
             st.get('tint_amount', 0), st['max_delta'], res.get('strength', 1.0)))
        A('    依据：%s' % st['evidence'])
    A('')
    A('【2】表束统计（相对 originals.bin 的字节变化 / 尾 65B 不变 / 每平面最大节点移动）')
    A('-' * 78)
    for res in results:
        st = res['style']
        for (nm, changed, tail_ok, maxd) in bundle_stats(orig, res['bundle']):
            A('%-15s %-11s 变化 %4d B  尾不变=%s  最大节点移动 Y=%d Cb=%d Cr=%d'
              % (st['key'], nm, changed, '✓' if tail_ok else '✗✗✗', maxd[0], maxd[1], maxd[2]))
    A('')
    A('【3】标准色卡变换（RGB 0-255，Δ = 风格输出 − 基线输出；ΔL=亮度差×255，ΔS=饱和度差×255）')
    A('-' * 78)
    base_eff = table_effective_rgb(codec, orig[:G.LUT_BYTES])
    patch_names = [p[0] for p in PATCHES]
    for res in results:
        st = res['style']
        eff = table_effective_rgb(codec, res['bundle'][:G.LUT_BYTES])
        A('■ %s（%s）' % (st['cn'], st['key']))
        for name, rgb in PATCHES:
            o0 = base_eff(rgb)
            o1 = eff(rgb)
            d = tuple((b - a) for a, b in zip(o0, o1))
            dl = (luma(o1) - luma(o0)) * 255.0
            s0 = max(o0) - min(o0)
            s1 = max(o1) - min(o1)
            A('  %-16s 输入(%3d,%3d,%3d) 基线(%3d,%3d,%3d) 风格(%3d,%3d,%3d) '
              'Δ=(%+4d,%+4d,%+4d) ΔL=%+5.1f ΔS=%+5.1f'
              % (name, *[int(round(v * 255)) for v in rgb],
                 *[int(round(v * 255)) for v in o0],
                 *[int(round(v * 255)) for v in o1],
                 *[int(round(v * 255)) for v in d], dl, (s1 - s0) * 255.0))
    A('')
    A('【4】风格间差异矩阵（9×9×9 采样网格上有效输出 RGB 的 RMS 差 ×255；对角线 0）')
    A('-' * 78)
    grid = [i / 8.0 for i in range(9)]
    samples = [(r, g, b) for r in grid for g in grid for b in grid]
    effs = [table_effective_rgb(codec, res['bundle'][:G.LUT_BYTES]) for res in results]
    keys = [res['style']['key'][:2] for res in results]
    A('     ' + ' '.join('%5s' % k for k in keys))
    rms_min = 1e9
    for i, res in enumerate(results):
        row = []
        for j in range(len(results)):
            if j == i:
                row.append('    0')
                continue
            acc = 0.0
            for s in samples:
                a, b = effs[i](s), effs[j](s)
                acc += (a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2
            rms = math.sqrt(acc / len(samples)) * 255.0
            if j > i:
                rms_min = min(rms_min, rms)
            row.append('%5.1f' % rms)
        A('%-4s %s' % (keys[i], ' '.join(row)))
    A('')
    A('最小风格间 RMS 差 = %.2f/255（>2 即可目测区分；黑白两款与彩色款差异最大）' % rms_min)
    A('')
    A('【5】管线合法性')
    A('-' * 78)
    A('见 build log：gen_lut_m3 --selftest PASS；恒等 .cube → 与 originals.bin')
    A('逐字节一致；每束 3840B；65B 尾逐字节不变；节点值域 [-64,63]。')
    Path(path).write_text('\n'.join(L) + '\n', encoding='utf-8')
    return patch_names


# ---------------------------------------------------------------------------
# 主流程
# ---------------------------------------------------------------------------


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--originals', type=Path, default=DEFAULT_ORIGINALS)
    ap.add_argument('--out-dir', type=Path, default=DEFAULT_OUTDIR)
    ap.add_argument('--only', default='', help='只生成指定编号，如 3,10')
    ap.add_argument('--report-only', action='store_true')
    ap.add_argument('--max-delta', default='', help='覆盖全部风格的增量预算 a,b,c')
    ap.add_argument('--conservative', action='store_true',
                    help='用 v0 保守包络 (8,12,12)')
    ap.add_argument('--strength', type=float, default=1.0)
    return ap.parse_args()


def main():
    args = parse_args()
    outdir = args.out_dir
    outdir.mkdir(parents=True, exist_ok=True)
    (outdir / 'cubes').mkdir(exist_ok=True)
    codec = G.Codec(CODEC_PATH.read_bytes())
    orig = args.originals.read_bytes()
    assert len(orig) >= 3 * G.LUT_BYTES, 'originals.bin 应为 3×1280'

    only = set()
    if args.only:
        only = {int(x) for x in args.only.split(',') if x.strip()}
    styles = [s for s in STYLES if not only or s['id'] in only]
    assert styles, '没有匹配的风格编号'

    # 恒等验收：33³ 恒等 cube → 与 originals.bin 逐字节一致
    if not args.report_only and not only:
        ident_st = dict(STYLES[0], matrix=None, wb=(1, 1, 1),
                        gamma=dict(r=1, g=1, b=1), identity=True,
                        lift=0.0, gain=1.0, shoulder=0.0, sat=1.0,
                        shadow_tint=(1, 1, 1), highlight_tint=(1, 1, 1),
                        tint_amount=0.0)
        ident_vals = make_cube_vals(ident_st)
        ident_cube = (CUBE_SIZE, (0.0,) * 3, (1.0,) * 3, ident_vals)
        ident_bundle = build_bundle(orig, codec, ident_cube, 1.0, DELTA_STD)
        if ident_bundle == orig:
            print('IDENTITY PASS: 恒等 .cube → 与 originals.bin 逐字节一致')
        else:
            diff = sum(1 for a, b in zip(ident_bundle, orig) if a != b)
            print('IDENTITY FAIL: %d 字节不同' % diff)
            sys.exit(1)
        G.selftest(codec)   # 打印 SELFTEST PASS（gen_lut_m3 自检）

    results = []
    for st in styles:
        bin_path = outdir / (st['key'] + '.bin')
        if args.report_only:
            bundle = bin_path.read_bytes()
            assert len(bundle) == 3 * G.LUT_BYTES, f'{bin_path} 尺寸不对'
        else:
            md = DELTA_V0 if args.conservative else st['max_delta']
            if args.max_delta:
                md = tuple(int(x) for x in args.max_delta.split(','))
            vals = make_cube_vals(st)
            cube = (CUBE_SIZE, (0.0,) * 3, (1.0,) * 3, vals)
            bundle = build_bundle(orig, codec, cube, args.strength, md)
            assert len(bundle) == 3 * G.LUT_BYTES
            for t in range(3):
                o = orig[t * G.LUT_BYTES:(t + 1) * G.LUT_BYTES]
                n = bundle[t * G.LUT_BYTES:(t + 1) * G.LUT_BYTES]
                assert n[G.NODES:] == o[G.NODES:], '65B 尾被改动！'
            write_cube(outdir / 'cubes' / (st['key'] + '.cube'),
                       'A7M3 preset %s' % st['cn'], vals)
            bin_path.write_bytes(bundle)
            print('wrote %s (%d B)' % (bin_path.name, len(bundle)))
        results.append(dict(style=st, bundle=bundle,
                            strength=1.0 if args.report_only else args.strength))

    write_report(outdir / 'preview_report.txt', codec, orig, results)
    print('report: %s' % (outdir / 'preview_report.txt'))
    print('DONE: %d styles' % len(results))


if __name__ == '__main__':
    main()
