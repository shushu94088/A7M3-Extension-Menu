/*
 * fb_write2.c —— 向多个候选 framebuffer 同时写入测试图案
 *
 * 从 fb_probe 实测：
 *   0x22D31000  4096/4096 非零  px0=0xACE2  px_mid=0x2AEE  px_last=0xA8C3  ← 像真图像
 *   0x22CB1000  4096/4096 非零  px0=0xAEA0  px_mid=0xAA6E  px_last=0xA8C3  ← 像真图像
 *   0x22A80000  4096/4096 非零  px0=0x000F  全 0x000F（我之前写的）
 *
 * 策略：先备份所有候选，然后向每个写入不同的纯色，
 *       用户看到哪个颜色就能确定是哪个缓冲区。
 *
 * 颜色约定：
 *   0x22D31000 -> 纯红 0xF00F
 *   0x22CB1000 -> 纯绿 0x0F0F
 *   0x22A80000 -> 纯蓝 0x00FF
 *   0x202E0000 -> 纯黄 0xFF0F
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;

static void mcpy(void* d, const void* s, int n) {
    u8* p = (u8*)d; const u8* q = (const u8*)s; int i;
    for (i = 0; i < n; i++) p[i] = q[i];
}
static inline int sc3(int n, int a, int b, int c) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}
static inline int sc6(int n, int a, int b, int c, int d, int e, int f) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r3 __asm__("r3") = d;
    register int r4 __asm__("r4") = e;
    register int r5 __asm__("r5") = f;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}

static int  g_fd = -1;
static char g_buf[4096];
static int  g_len = 0;
static void puts_(const char* s) {
    int n = 0; while (s[n]) n++;
    if (g_len + n < (int)sizeof(g_buf) - 1) { mcpy(g_buf + g_len, s, n); g_len += n; }
}
static void putc_(char c) { if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = c; }
static void putx(u32 v) {
    int i; puts_("0x");
    for (i = 7; i >= 0; i--) { u32 d = (v >> (i * 4)) & 0xF; putc_(d < 10 ? '0' + d : 'a' + d - 10); }
}
static void putd(int v) {
    char t[16]; int i = 0, neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    if (v == 0) t[i++] = '0';
    while (v > 0) { t[i++] = '0' + (v % 10); v /= 10; }
    if (neg) t[i++] = '-';
    while (i > 0) putc_(t[--i]);
}
static void commit(void) {
    if (g_fd >= 0 && g_len > 0) sc3(4, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void kv(const char* k, u32 v) { puts_(k); puts_("="); putx(v); puts_("\n"); commit(); }
static void kvd(const char* k, int v) { puts_(k); puts_("="); putd(v); puts_("\n"); commit(); }

#define FB_W 640
#define FB_H 480
#define FB_SZ (FB_W * FB_H * 2)

static const struct { u32 phys; u16 color; const char* name; } TARGETS[] = {
    { 0x22D31000u, 0xF00Fu, "red"   },
    { 0x22CB1000u, 0x0F0Fu, "green" },
    { 0x22A80000u, 0x00FFu, "blue"  },
    { 0x202E0000u, 0xFF0Fu, "yellow"},
};

void __attribute__((constructor)) fb_write2(void) {
    g_fd = sc3(5, (int)"/tmp_bt/fbwrite2.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    int fd = sc3(5, (int)"/dev/stream", 2, 0);
    kv("stream_fd", (u32)fd);
    if (fd < 0) goto out;

    int i, pass;
    /* 连续重绘多轮，保证覆盖 UI 刷新 */
    for (pass = 0; pass < 60; pass++) {
        for (i = 0; i < (int)(sizeof(TARGETS) / sizeof(TARGETS[0])); i++) {
            int m = sc6(192, 0, FB_SZ, 3, 0x01, fd, (int)(TARGETS[i].phys >> 12));
            if ((int)m < 0) continue;
            {
                volatile u16* p = (volatile u16*)m;
                u16 c = TARGETS[i].color;
                int k;
                /* 32 位双像素写入加速 */
                u32 c2 = ((u32)c << 16) | c;
                volatile u32* p32 = (volatile u32*)m;
                int words = FB_SZ / 4;
                for (k = 0; k < words; k++) p32[k] = c2;
            }
            sc3(91, m, FB_SZ, 0);
        }
    }

    /* 写完后各缓冲区保持最后一次填充的颜色 */

out:
    puts_("FB_WRITE2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
