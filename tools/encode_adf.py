#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""encode_adf.py - 纯 Python 的 WAV→ADF 编码 + 默认点击音合成（本项目原创实现）

ADF 格式（A7M3）：每 32 字节一块 = [lo][31 个 int8 样本]，24000Hz 单声道。
- lo: 该块左移位数（每块自适应峰值归一化）
本文件同时提供 synthesize_click_adf()：本地合成一个"咔"声并编码，
用于首次使用时自动生成 custom_shutter.adf（不需要随包分发音频样本）。
"""
import math
import struct


def _parse_wav_mono16(raw):
    assert raw[0:4] == b'RIFF' and raw[8:12] == b'WAVE', 'not a RIFF/WAVE file'
    pos = 12
    fmt = None
    pcm = None
    while pos + 8 <= len(raw):
        cid = raw[pos:pos + 4]
        sz = struct.unpack_from('<I', raw, pos + 4)[0]
        body = pos + 8
        if cid == b'fmt ':
            af, ch, sr = struct.unpack_from('<HHI', raw, body)
            bits = struct.unpack_from('<H', raw, body + 14)[0]
            fmt = (af, ch, sr, bits)
        elif cid == b'data':
            pcm = raw[body:body + sz]
            break
        pos = body + sz + (sz & 1)
    if not fmt or not pcm:
        raise ValueError('WAV missing fmt/data chunk')
    af, ch, sr, bits = fmt
    if af != 1 or bits != 16:
        raise ValueError('only PCM16 supported')
    n = len(pcm) // (2 * ch)
    samples = struct.unpack_from('<%dh' % (n * ch), pcm, 0)
    if ch == 1:
        mono = list(samples)
    else:
        mono = [sum(samples[i * ch:(i + 1) * ch]) // ch for i in range(n)]
    return sr, mono


def _resample(samples, sr, target=24000):
    n = len(samples)
    if sr == target:
        return list(samples)
    step_q16 = (sr << 16) // target
    total = (n * target) // sr
    acc = 0
    out = []
    for _ in range(total):
        idx = acc >> 16
        frac = acc & 0xFFFF
        if idx < n:
            s0 = samples[idx]
            s1 = samples[idx + 1] if idx + 1 < n else s0
            v = s0 + (((s1 - s0) * frac) >> 16)
        else:
            v = 0
        out.append(v)
        acc += step_q16
    return out


def samples_to_adf(pcm16, sr=24000):
    """int16 样本 → ADF 字节流（每块 32B：1B shift + 31×int8）"""
    out = _resample(pcm16, sr, 24000)
    blocks = (len(out) + 30) // 31
    blob = bytearray(blocks * 32)
    for b in range(blocks):
        seg = out[b * 31:(b + 1) * 31]
        seg = seg + [0] * (31 - len(seg))
        peak = max(abs(x) for x in seg)
        lo = 0
        while lo < 8 and peak > (127 << lo):
            lo += 1
        blob[b * 32] = lo
        for i, x in enumerate(seg):
            if lo > 0:
                half = 1 << (lo - 1)
                q = ((x + half) >> lo) if x >= 0 else ((x - half) >> lo)
            else:
                q = x
            q = max(-127, min(127, q))
            blob[b * 32 + 1 + i] = q & 0xFF
    return bytes(blob)


def wav_bytes_to_adf(raw):
    sr, mono = _parse_wav_mono16(raw)
    return samples_to_adf(mono, sr)


def synthesize_click_pcm(sr=24000, ms=110):
    """本地合成一个清脆"咔"声（原创：指数衰减正弦 + 极短噪声瞬态），不涉及任何第三方音频。"""
    n = int(sr * ms / 1000.0)
    out = []
    seed = 12345
    for i in range(n):
        t = i / float(sr)
        env = math.exp(-t / 0.012)
        tone = math.sin(2.0 * math.pi * 1700.0 * t) * 0.55
        tone += math.sin(2.0 * math.pi * 2900.0 * t) * 0.25
        # 极短噪声瞬态（前 3ms）
        noise = 0.0
        if i < int(sr * 0.003):
            seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
            noise = ((seed >> 16) / 32768.0 - 1.0) * 0.35 * math.exp(-t / 0.002)
        v = (tone + noise) * env
        out.append(int(max(-1.0, min(1.0, v)) * 30000))
    # 末尾 5ms 淡出，避免爆音
    fade = int(sr * 0.005)
    for k in range(min(fade, n)):
        out[n - 1 - k] = int(out[n - 1 - k] * (k / float(fade)))
    return out


def click_adf(ms=110):
    """默认点击音 → ADF 字节流"""
    return samples_to_adf(synthesize_click_pcm(24000, ms), 24000)


if __name__ == '__main__':
    import sys
    import os
    if len(sys.argv) >= 3 and sys.argv[1] == '--wav':
        out = os.path.splitext(sys.argv[2])[0] + '.adf'
        open(out, 'wb').write(wav_bytes_to_adf(open(sys.argv[2], 'rb').read()))
        print('written', out)
    else:
        out = sys.argv[1] if len(sys.argv) > 1 else 'custom_shutter.adf'
        data = click_adf()
        open(out, 'wb').write(data)
        print('generated default click:', out, len(data), 'bytes')
