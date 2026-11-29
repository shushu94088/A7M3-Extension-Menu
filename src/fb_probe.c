/*
 * fb_probe.c —— 探测 /dev/stream 的各个 offset，找出当前正在显示的缓冲区
 *
 * 真机 im.elf 的 /dev/stream 映射（从 /proc/pid/maps 实测）：
 *   08d29000-0ad29000 off=202e0000  (32 MB)
 *   0c7d1000-0c839000 off=20030000  (384 KB)
 *   0e47a000-0e510000 off=22a80000  (614400 B)  flipA
 *   0e716000-0e7ac000 off=22b16000  (614400 B)  flipB
 *   113ff000-1147f000 off=22d31000
 *   118da000-1195a000 off=22cb1000
 *   1648e000-1688e000 off=222e0000  (4 MB)
 *   16b92000-16d32000 off=226e0000
 *   168e2000-16ae2000 off=22880000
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

static const u32 CANDS[] = {
    0x202e0000u, 0x20030000u, 0x22a80000u, 0x22b16000u,
    0x22d31000u, 0x22cb1000u, 0x222e0000u, 0x226e0000u, 0x22880000u,
    0x20098000u, 0x20028000u,
};

void __attribute__((constructor)) fb_probe(void) {
    g_fd = sc3(5, (int)"/tmp_bt/fbprobe.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    int fd = sc3(5, (int)"/dev/stream", 2, 0);
    kv("stream_fd", (u32)fd);
    if (fd < 0) goto out;

    int i;
    for (i = 0; i < (int)(sizeof(CANDS) / sizeof(CANDS[0])); i++) {
        u32 phys = CANDS[i];
        int m = sc6(192, 0, FB_SZ, 3, 0x01, fd, (int)(phys >> 12));
        puts_("phys="); putx(phys);
        puts_(" mmap="); putx((u32)m);
        if ((int)m >= 0) {
            volatile u16* p = (volatile u16*)m;
            int nz = 0, k;
            for (k = 0; k < 4096; k++) {
                u32 idx = (u32)k * 37u % (u32)(FB_W * FB_H);
                if (p[idx] != 0) nz++;
            }
            puts_(" nz4096="); putd(nz);
            puts_(" px0="); putx(p[0]);
            puts_(" px_mid="); putx(p[FB_W * FB_H / 2]);
            puts_(" px_last="); putx(p[FB_W * FB_H - 1]);
            puts_("\n");
            sc3(91, m, FB_SZ, 0);
        } else {
            puts_("\n");
        }
        commit();
    }

out:
    puts_("FB_PROBE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
