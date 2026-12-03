"""make_test_cubes.py - 生成测试用 .cube 与合成 originals.bin（干跑验证）"""
import struct
from pathlib import Path

TOOLS = Path(__file__).resolve().parent

# 暖调 cube：R 提亮、B 压暗（33³ 线性插值网格，红最快）
def write_cube(path, fn, size=5):
    lines = ['TITLE "test-warm"', f'LUT_3D_SIZE {size}', 'DOMAIN_MIN 0.0 0.0 0.0',
             'DOMAIN_MAX 1.0 1.0 1.0', '']
    for b in range(size):
        for g in range(size):
            for r in range(size):     # 红最快
                rgb = fn(r / (size - 1), g / (size - 1), b / (size - 1))
                lines.append('%.6f %.6f %.6f' % rgb)
    path.write_text('\n'.join(lines) + '\n')
    print('wrote', path)


warm = lambda r, g, b: (min(1.0, r * 1.25 + 0.03), g * 1.02, b * 0.82)
invert = lambda r, g, b: (1 - r, 1 - g, 1 - b)

write_cube(TOOLS / 'test_warm.cube', warm)
write_cube(TOOLS / 'test_invert.cube', invert)

# 合成 originals.bin（3×1280，域内值，尾 65B 零）— 仅用于干跑；真机用 m3_lut 导出件
NODES = 1215
for t in range(3):
    pass
bundle = bytearray()
for t in range(3):
    wrapmask = 127 if t == 2 else 255
    tb = bytearray()
    for i in range(NODES):
        v = ((i * 7) % 128) - 64
        if i < 405:
            a = i // 81
            lo, hi = max(-64, -a * 64), min(63, 256 - a * 64)
            v = min(hi, max(lo, v))
        tb.append(v & wrapmask)
    tb += bytes(1280 - NODES)
    bundle += tb
(TOOLS / 'synthetic_originals.bin').write_bytes(bytes(bundle))
print('wrote synthetic_originals.bin (3x1280, dry-run only)')
