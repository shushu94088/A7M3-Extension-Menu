/*
 * fb_read.c —— 读取当前 0x22A80000 的内容并统计，确认写入是否生效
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
#define FB_PHYS 0x22A80000u

void __attribute__((constructor)) fb_read(void) {
    g_fd = sc3(5, (int)"/tmp_bt/fbread.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    int fd = sc3(5, (int)"/dev/stream", 2, 0);
    kv("stream_fd", (u32)fd);
    if (fd < 0) goto out;

    int fb = sc6(192, 0, FB_SZ, 3, 0x01, fd, (int)(FB_PHYS >> 12));
    kv("fb_mmap", (u32)fb);
    if ((int)fb < 0) goto out;

    /* 统计 */
    {
        volatile u16* p = (volatile u16*)fb;
        int nz = 0, dark = 0, bright = 0, k;
        int total = FB_W * FB_H;
        for (k = 0; k < total; k += 7) {     /* 采样 1/7 */
            u16 v = p[k];
            if (v != 0) nz++;
            if ((v & 0xFFF0) == 0) dark++;
            if ((v & 0xFFF0) != 0) bright++;
        }
        kvd("sampled", total / 7);
        kvd("nonzero", nz);
        kvd("dark(RGB=0)", dark);
        kvd("bright", bright);
    }
    kv("px[0]", ((volatile u16*)fb)[0]);
    kv("px[1]", ((volatile u16*)fb)[1]);
    kv("px[100]", ((volatile u16*)fb)[100]);
    kv("px[mid]", ((volatile u16*)fb)[FB_W * FB_H / 2]);
    kv("px[mid+1000]", ((volatile u16*)fb)[FB_W * FB_H / 2 + 1000]);
    kv("px[last]", ((volatile u16*)fb)[FB_W * FB_H - 1]);

out:
    puts_("FB_READ end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
