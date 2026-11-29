/*
 * astra_show.c —— 把 ASTRA 帧显示到真机屏幕（目标④）
 *
 * 已验证（§209）：
 *   0x22A80000 = 当前显示的 framebuffer
 *   通过 /dev/stream mmap offset=0x22A80000 写入 → 屏幕变蓝（用户确认）
 *   连续重绘要足够快/久，否则被 UI 60fps 覆盖
 *
 * 本插件：
 *   1. 读 /tmp/astra.bin（640×480 RGBA4444，614400 B）
 *   2. 备份 0x22A80000 原内容到 /tmp/fb_backup.bin（回滚）
 *   3. 连续重绘 N 轮（可调），间隔写以便用户看到
 *   4. 结束时屏幕保持最后一帧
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

#define FB_W      640
#define FB_H      480
#define FB_SZ     (FB_W * FB_H * 2)
#define FB_PHYS   0x22A80000u          /* ★ 已验证 = 当前显示缓冲区 */

static u8* g_frame = 0;

static int read_file(const char* path, u8* dst, int maxlen) {
    int fd = sc3(5, (int)path, 0, 0);
    if (fd < 0) return -1;
    int total = 0;
    while (total < maxlen) {
        int n = sc3(3, fd, (int)(dst + total), maxlen - total);
        if (n <= 0) break;
        total += n;
    }
    sc3(6, fd, 0, 0);
    return total;
}

void __attribute__((constructor)) astra_show(void) {
    g_fd = sc3(5, (int)"/tmp_bt/astrashow.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    /* 1) 分配并读帧 */
    int fbm = sc6(192, 0, FB_SZ, 3, 0x22, -1, 0);
    kv("frame_mmap", (u32)fbm);
    if ((int)fbm < 0) goto out;
    g_frame = (u8*)fbm;

    int got = read_file("/tmp/astra.bin", g_frame, FB_SZ);
    kvd("frame_bytes", got);
    if (got != FB_SZ) { puts_("帧数据不完整\n"); commit(); goto out; }

    /* 2) 打开 /dev/stream */
    int fd = sc3(5, (int)"/dev/stream", 2, 0);
    kv("stream_fd", (u32)fd);
    if (fd < 0) goto out;

    /* 3) 映射 framebuffer */
    int fb = sc6(192, 0, FB_SZ, 3, 0x01, fd, (int)(FB_PHYS >> 12));
    kv("fb_mmap", (u32)fb);
    if ((int)fb < 0) { puts_("mmap 失败\n"); commit(); goto out; }
    kv("fb_addr", (u32)fb);

    /* 4) 备份原内容 */
    {
        int bfd = sc3(5, (int)"/tmp/fb_backup.bin", 0x241, 0644);
        kv("backup_fd", (u32)bfd);
        if (bfd >= 0) {
            int w = 0;
            while (w < FB_SZ) {
                int n = sc3(4, bfd, (int)(fb + w), FB_SZ - w);
                if (n <= 0) break;
                w += n;
            }
            kvd("backup_written", w);
            sc3(6, bfd, 0, 0);
        }
    }

    /* 5) 持续重绘 20 秒（压过 UI 60fps 刷新） */
    puts_(">>> 开始持续重绘 20 秒\n"); commit();
    {
        const u32* src = (const u32*)g_frame;
        volatile u32* dst = (volatile u32*)fb;
        int words = FB_SZ / 4;      /* 153600 */
        /* 用 gettimeofday 计时 */
        struct { int sec; int usec; } tv0, tv1;
        int pass = 0;
        long elapsed_ms = 0;

        sc3(78 /* gettimeofday */, (int)&tv0, 0, 0);
        while (elapsed_ms < 20000) {
            int k;
            for (k = 0; k < words; k++) dst[k] = src[k];
            pass++;
            sc3(78, (int)&tv1, 0, 0);
            elapsed_ms = (long)(tv1.sec - tv0.sec) * 1000L + (long)(tv1.usec - tv0.usec) / 1000L;
        }
        kvd("passes", pass);
        kvd("elapsed_ms", (int)elapsed_ms);
    }
    puts_(">>> 重绘完成\n"); commit();

out:
    puts_("ASTRA_SHOW end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
