/* host_test_wav.c - m3_wav2adf.h 宿主侧验证（WSL gcc，不涉相机）
 * 用例：16bit/44.1k 单声道、24bit/48k 双声道、8bit/8k 单声道、非法格式。
 * 校验：块结构（32B、lo∈[0..8]）、解码回放相关性（RMS 比 + 过零率近似）。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "m3_wav2adf.h"

static void put16(unsigned char *p, unsigned v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; }
static void put32(unsigned char *p, unsigned v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; p[2] = (v >> 16) & 0xff; p[3] = (v >> 24) & 0xff; }

/* 构造 WAV：PCM，双声道时把同一信号放两声道（相位差验证混缩） */
static unsigned build_wav(unsigned char *out, unsigned rate, int bits, int ch, double freq, double secs)
{
    unsigned frames = (unsigned)(rate * secs);
    unsigned bps = bits / 8;
    unsigned data_bytes = frames * ch * bps;
    unsigned pos = 0;
    memcpy(out, "RIFF", 4); put32(out + 4, 36 + data_bytes); memcpy(out + 8, "WAVE", 4);
    memcpy(out + 12, "fmt ", 4); put32(out + 16, 16);
    put16(out + 20, 1); put16(out + 22, (unsigned)ch); put32(out + 24, rate);
    put32(out + 28, rate * ch * bps); put16(out + 32, (unsigned)(ch * bps)); put16(out + 34, (unsigned)bits);
    memcpy(out + 36, "data", 4); put32(out + 40, data_bytes);
    pos = 44;
    for (unsigned i = 0; i < frames; i++) {
        double t = (double)i / rate;
        double s = sin(2.0 * 3.14159265358979 * freq * t);
        for (int c = 0; c < ch; c++) {
            if (bits == 16) {
                int v = (int)(s * 12000.0);
                put16(out + pos, (unsigned)(v & 0xffff)); pos += 2;
            } else if (bits == 24) {
                int v = (int)(s * 2000000.0);
                out[pos] = (unsigned char)(v & 0xff); out[pos + 1] = (unsigned char)((v >> 8) & 0xff);
                out[pos + 2] = (unsigned char)((v >> 16) & 0xff); pos += 3;
            } else {
                out[pos++] = (unsigned char)(128 + (int)(s * 100.0));
            }
        }
    }
    return pos;
}

static int test_case(const char *name, unsigned rate, int bits, int ch, double freq, double src_amp)
{
    unsigned char *wav = malloc(4 * 1024 * 1024);
    unsigned char *adf = malloc(256 * 1024);
    unsigned enc_len = 0;
    unsigned wav_len = build_wav(wav, rate, bits, ch, freq, 0.5);
    int rc = m3_encode_wav_to_adf(wav, wav_len, adf, 256 * 1024, &enc_len);
    printf("[%s] wav=%u rc=%d enc=%u ", name, wav_len, rc, enc_len);
    if (rc != 0 || enc_len < 64) { printf("FAIL(encode)\n"); free(wav); free(adf); return 1; }
    if ((enc_len & 31u) != 0) { printf("FAIL(alignment)\n"); free(wav); free(adf); return 1; }
    if ((enc_len >> 5) & 1u) { printf("FAIL(odd blocks)\n"); free(wav); free(adf); return 1; }

    /* 解码回放并做 RMS/过零 sanity */
    double rms_src = 0, rms_dec = 0;
    unsigned zc_src = 0, zc_dec = 0;
    int prev_s = 0, prev_d = 0;
    unsigned out_frames = (enc_len >> 5) * 31u;
    for (unsigned b = 0; b < (enc_len >> 5); b++) {
        unsigned char lo = adf[b * 32];
        if (lo > 8) { printf("FAIL(lo=%u)\n", lo); free(wav); free(adf); return 1; }
        for (unsigned i = 0; i < 31; i++) {
            int q = (signed char)adf[b * 32 + 1 + i];
            int d = q << lo;
            unsigned idx = b * 31 + i;
            /* 源参考：按目标 24k 重采样的近似（直接采原始波形，允许相位误差） */
            double t = (double)idx / 24000.0;
            int s = (int)(sin(2.0 * 3.14159265358979 * freq * t) * src_amp);
            rms_src += (double)s * s;
            rms_dec += (double)d * d;
            if (idx > 0) {
                if ((prev_s < 0 && s >= 0) || (prev_s >= 0 && s < 0)) zc_src++;
                if ((prev_d < 0 && d >= 0) || (prev_d >= 0 && d < 0)) zc_dec++;
            }
            prev_s = s; prev_d = d;
        }
    }
    rms_src = sqrt(rms_src / out_frames);
    rms_dec = sqrt(rms_dec / out_frames);
    double ratio = rms_src > 1.0 ? rms_dec / rms_src : 0;
    /* 过零率应接近（±25%）——频率保持验证 */
    double zc_ratio = zc_src > 4 ? (double)zc_dec / zc_src : 1.0;
    printf("rms_src=%.0f rms_dec=%.0f ratio=%.2f zc %u/%u=%.2f ", rms_src, rms_dec, ratio, zc_dec, zc_src, zc_ratio);
    if (ratio < 0.7 || ratio > 1.4) { printf("FAIL(rms)\n"); free(wav); free(adf); return 1; }
    if (zc_ratio < 0.75 || zc_ratio > 1.35) { printf("FAIL(zc)\n"); free(wav); free(adf); return 1; }
    printf("OK\n");
    free(wav); free(adf);
    return 0;
}

int main(void)
{
    int fail = 0;
    unsigned char junk[256];
    unsigned outn = 0;
    /* 每用例源幅度 = 格式转换到 16bit 域后的实际幅度（见 build_wav） */
    fail += test_case("16bit/44.1k/mono/440Hz", 44100, 16, 1, 440.0, 12000.0);
    fail += test_case("24bit/48k/stereo/880Hz", 48000, 24, 2, 880.0, 7812.0);
    fail += test_case("8bit/8k/mono/220Hz", 8000, 8, 1, 220.0, 25600.0);
    fail += test_case("16bit/96k/mono/1kHz", 96000, 16, 1, 1000.0, 12000.0);
    /* 非法输入 */
    memset(junk, 0, sizeof(junk));
    if (m3_encode_wav_to_adf(junk, 200, junk, 64, &outn) == 0) { printf("[junk] FAIL(should reject)\n"); fail++; }
    else printf("[junk] rejected OK\n");
    printf(fail ? "FAILURES: %d\n" : "ALL PASS\n", fail);
    return fail ? 1 : 0;
}
