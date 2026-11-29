/* m3_wav2adf.h - WAV → Sony ADF 编码器（移植自 a7r3-ram-extension-menu
 * src/modules/a7r3_shutter_sfx.c:466-638 encode_wav_to_adf，MIT 清洁室）
 *
 * 功能：把 PCM WAV（8/16/24bit、1/2 声道、4k..96kHz）混缩为单声道、
 * 重采样到 24000Hz，并打包成 Sony BFP/ADF 块序列：
 *   每 32 字节一块 = [lo][31 个 int8 样本]，lo = 峰值指数移位（0..8），
 *   样本按 lo 量化并钳位 ±127（hi=0 表示直接 PCM 块）。
 *
 * 纯算法、零地址依赖；除法用位移减法（u64_div_u32）避免 __aeabi_uldivmod，
 * 64 位乘法/移位 ARMv7 内联（umull），保持 freestanding 零 UND。
 *
 * 用法：
 *   unsigned enc_len;
 *   if (m3_encode_wav_to_adf(wav, wav_len, adf_buf, adf_cap, &enc_len) == 0) { ... }
 * 返回 0=成功；-1=格式不支持/损坏（调用方记日志）。
 */
#ifndef M3_WAV2ADF_H
#define M3_WAV2ADF_H

#define M3_WAV_TARGET_RATE 24000u

static unsigned short m3_rd_le16(const unsigned char *p)
{
    return (unsigned short)((unsigned)p[0] | ((unsigned)p[1] << 8));
}
static unsigned int m3_rd_le32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}
static void m3_memzero(void *p, unsigned n)
{
    unsigned char *b = (unsigned char *)p;
    unsigned i;
    for (i = 0; i < n; i++) b[i] = 0;
}

/* 逐位除法：避免 __aeabi_uldivmod/__aeabi_uidiv（裸机无 libc 约束） */
static unsigned int m3_u64_div_u32(unsigned long long num, unsigned int den)
{
    unsigned long long rem = 0;
    unsigned int q = 0;
    int bit;
    if (den == 0u) return 0u;
    for (bit = 39; bit >= 0; bit--) {
        rem = (rem << 1) | ((num >> (unsigned)bit) & 1ULL);
        if (rem >= (unsigned long long)den) {
            rem -= (unsigned long long)den;
            if (bit < 32) q |= (1u << (unsigned)bit);
        }
    }
    return q;
}

__attribute__((unused))
static int m3_encode_wav_to_adf(const unsigned char *raw, unsigned raw_len,
                                unsigned char *out_adf, unsigned out_cap,
                                unsigned *out_bytes)
{
    unsigned pos = 12u;
    int fmt_found = 0;
    unsigned short audio_fmt = 0;
    unsigned short num_ch = 0;
    unsigned int sample_rate = 0;
    unsigned short bits_per_sample = 0;
    const unsigned char *pcm_data = 0;
    unsigned pcm_bytes = 0;
    unsigned src_frames, out_frames, max_frames, blk_cnt, blk;
    unsigned int step_q16;
    unsigned long long acc_q16 = 0;

    if (raw_len < 44u) return -1;
    if (raw[0] != 'R' || raw[1] != 'I' || raw[2] != 'F' || raw[3] != 'F') return -1;
    if (raw[8] != 'W' || raw[9] != 'A' || raw[10] != 'V' || raw[11] != 'E') return -1;

    while (pos + 8u <= raw_len) {
        unsigned int csz = m3_rd_le32(raw + pos + 4u);
        unsigned body = pos + 8u;
        unsigned next;
        if (raw[pos] == 'f' && raw[pos + 1] == 'm' &&
            raw[pos + 2] == 't' && raw[pos + 3] == ' ' &&
            csz <= raw_len - body && csz >= 16u) {
            audio_fmt = m3_rd_le16(raw + body);
            if (audio_fmt == 0xfffeu && csz >= 26u)
                audio_fmt = m3_rd_le16(raw + body + 24u);
            num_ch = m3_rd_le16(raw + body + 2u);
            sample_rate = m3_rd_le32(raw + body + 4u);
            bits_per_sample = m3_rd_le16(raw + body + 14u);
            fmt_found = 1;
        } else if (raw[pos] == 'd' && raw[pos + 1] == 'a' &&
                   raw[pos + 2] == 't' && raw[pos + 3] == 'a') {
            pcm_data = raw + body;
            pcm_bytes = (csz > raw_len - body) ? (raw_len - body) : csz;
            break;
        }
        if (csz > raw_len - body) break;
        next = body + csz + (csz & 1u);
        if (next <= pos) break;
        pos = next;
    }

    if (!fmt_found || !pcm_data || pcm_bytes == 0u ||
        audio_fmt != 1u || (num_ch != 1u && num_ch != 2u) ||
        (bits_per_sample != 8u && bits_per_sample != 16u && bits_per_sample != 24u) ||
        sample_rate < 4000u || sample_rate > 96000u) {
        return -1;
    }

    {
        unsigned bps = (bits_per_sample == 24u) ? 3u : ((bits_per_sample == 16u) ? 2u : 1u);
        unsigned stride = (unsigned)num_ch * bps;
        src_frames = (bps == 3u) ? m3_u64_div_u32((unsigned long long)pcm_bytes, stride)
                                 : (pcm_bytes >> ((bps == 2u ? 1u : 0u) + (num_ch == 2u ? 1u : 0u)));
    }
    if (src_frames < 8u) return -1;

    out_frames = m3_u64_div_u32((unsigned long long)src_frames * M3_WAV_TARGET_RATE, sample_rate);
    max_frames = (out_cap >> 6) * 62u;   /* 62 样本 / 64 字节 */
    if (out_frames > max_frames) out_frames = max_frames;
    if (out_frames < 31u) out_frames = 31u;

    blk_cnt = m3_u64_div_u32((unsigned long long)out_frames + 30ULL, 31u);
    if (blk_cnt & 1u) blk_cnt++;
    while ((blk_cnt << 5) > out_cap && blk_cnt >= 2u) blk_cnt -= 2u;
    if (blk_cnt == 0u) return -1;

    step_q16 = m3_u64_div_u32(((unsigned long long)sample_rate << 16), M3_WAV_TARGET_RATE);
    m3_memzero(out_adf, blk_cnt << 5);

    for (blk = 0; blk < blk_cnt; blk++) {
        int s[31];
        int peak = 0;
        unsigned char lo = 0u;
        unsigned char *dst = out_adf + (blk << 5);
        unsigned i;

        for (i = 0; i < 31u; i++) {
            unsigned int idx = (unsigned int)(acc_q16 >> 16);
            int v = 0;
            if (idx < src_frames) {
                unsigned int frac = (unsigned int)(acc_q16 & 0xffffu);
                unsigned int idx1 = (idx + 1u < src_frames) ? (idx + 1u) : idx;
                int s0 = 0, s1 = 0;
                unsigned bps = (bits_per_sample == 24u) ? 3u : ((bits_per_sample == 16u) ? 2u : 1u);
                unsigned stride = (unsigned)num_ch * bps;
                unsigned off0 = idx * stride;
                unsigned off1 = idx1 * stride;

                if (bits_per_sample == 24u) {
                    s0 = (int)(short)m3_rd_le16(pcm_data + off0 + 1u);
                    s1 = (int)(short)m3_rd_le16(pcm_data + off1 + 1u);
                    if (num_ch == 2u) {
                        s0 = (s0 + (int)(short)m3_rd_le16(pcm_data + off0 + 4u)) >> 1;
                        s1 = (s1 + (int)(short)m3_rd_le16(pcm_data + off1 + 4u)) >> 1;
                    }
                } else if (bits_per_sample == 16u) {
                    s0 = (int)(short)m3_rd_le16(pcm_data + off0);
                    s1 = (int)(short)m3_rd_le16(pcm_data + off1);
                    if (num_ch == 2u) {
                        s0 = (s0 + (int)(short)m3_rd_le16(pcm_data + off0 + 2u)) >> 1;
                        s1 = (s1 + (int)(short)m3_rd_le16(pcm_data + off1 + 2u)) >> 1;
                    }
                } else {
                    s0 = ((int)pcm_data[off0] - 128) << 8;
                    s1 = ((int)pcm_data[off1] - 128) << 8;
                    if (num_ch == 2u) {
                        int r0 = ((int)pcm_data[off0 + 1u] - 128) << 8;
                        int r1 = ((int)pcm_data[off1 + 1u] - 128) << 8;
                        s0 = (s0 + r0) >> 1;
                        s1 = (s1 + r1) >> 1;
                    }
                }
                v = s0 + (((s1 - s0) * (int)frac) >> 16);
            }
            s[i] = v;
            if (v < 0) v = -v;
            if (v > peak) peak = v;
            acc_q16 += (unsigned long long)step_q16;
        }

        while (lo < 8u && peak > (127 << lo)) lo++;
        dst[0] = lo;   /* hi=0 → 直接 Sony BFP PCM 块 */
        for (i = 0; i < 31u; i++) {
            int r = s[i];
            int q;
            if (lo > 0u) {
                int half = 1 << (lo - 1u);
                q = (r >= 0) ? ((r + half) >> lo) : ((r - half) >> lo);
            } else {
                q = r;
            }
            if (q > 127) q = 127;
            if (q < -127) q = -127;
            dst[1u + i] = (unsigned char)(signed char)q;
        }
    }

    *out_bytes = blk_cnt << 5;
    return 0;
}

#endif /* M3_WAV2ADF_H */
