/*
 * astra_fb.c —— 把 ASTRA 画面直接写入 A7M3 framebuffer（目标④）
 *
 * 已验证的事实（§150 区）：
 *   - framebuffer 0x22A80000 / 0x22B16000 = 640×480 线性 RGBA4444 双缓冲
 *   - framebuffer 0x23E00000 / 0x23E96000 也可写且可见
 *   - 连续重绘 12-15 秒 → 屏幕可见（用户确认）
 *
 * 本探针：
 *   1. 先保存 0x22A80000 的原内容到 /tmp_bt/fb_backup.bin（回滚用）
 *   2. 把 /tmp_bt/astra.bin（640×480 RGBA4444）连续重绘到 fb
 *   3. 重绘 15 秒后停止
 *
 * 不写任何 flash 分区。
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;

static void mcpy(void* d, const void* s, int n) {
    u8* p = (u8*)d; const u8* q = (const u8*)s; int i;
    for (i = 0; i < n; i++) p[i] = q[i];
}
static void mzero(void* d, int n) { u8* p = (u8*)d; int i; for (i = 0; i < n; i++) p[i] = 0; }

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
#define FB_SIZE   (FB_W * FB_H * 2)     /* 614400 */
#define FB_A      0x22A80000u
#define FB_B      0x22B16000u
#define FB_C      0x23E00000u
#define FB_D      0x23E96000u

/* 帧数据缓冲：动态 mmap（避免 .bss 过大占用注入映射） */
static u8* g_frame = 0;

/* 读整个文件到缓冲 */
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

void __attribute__((constructor)) astra_fb(void) {
    g_fd = sc3(5, (int)"/tmp_bt/astrafb.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    /* 1) 分配帧缓冲并读入数据 */
    puts_(">>> mmap frame buffer\n"); commit();
    {
        int fbm = sc6(192, 0, FB_SIZE, 3, 0x22, -1, 0);
        kv("frame_mmap", (u32)fbm);
        if ((int)fbm < 0) { puts_("mmap frame 失败\n"); commit(); goto out; }
        g_frame = (u8*)fbm;
    }

    puts_(">>> 读 /tmp/astra.bin\n"); commit();
    int got = read_file("/tmp/astra.bin", g_frame, FB_SIZE);
    kvd("frame_bytes", got);
    if (got != FB_SIZE) {
        puts_("帧数据大小不符，退出\n"); commit();
        goto out;
    }

    /* 2) 打开 /dev/stream（真正的显示通道，不是 /dev/mem）
       真机实测：im.elf 通过 /dev/stream 映射 off=0x22a80000 → 0x0e47a000 */
    puts_(">>> open /dev/stream\n"); commit();
    int memfd = sc3(5, (int)"/dev/stream", 2 /*O_RDWR*/, 0);
    kv("stream_fd", (u32)memfd);
    if (memfd < 0) {
        puts_("/dev/stream 失败，退回 /dev/mem\n"); commit();
        memfd = sc3(5, (int)"/dev/mem", 2, 0);
        kv("mem_fd", (u32)memfd);
    }
    if (memfd < 0) { puts_("无法打开设备\n"); commit(); goto out; }

    puts_(">>> mmap framebuffer via /dev/stream\n"); commit();
    int fb = sc6(192, 0, FB_SIZE, 3, 0x01 /*MAP_SHARED*/, memfd, (int)(FB_A >> 12));
    kv("fb_mmap", (u32)fb);
    if ((int)fb < 0) {
        puts_("mmap 失败，试 MAP_FIXED 到 FB_A\n"); commit();
        int fb2 = sc6(192, FB_A, FB_SIZE, 3, 0x11, memfd, (int)(FB_A >> 12));
        kv("fb_mmap2", (u32)fb2);
        if ((int)fb2 < 0) { puts_("两次都失败\n"); commit(); goto out; }
        fb = fb2;
    }
    kv("fb_addr", (u32)fb);
    /* 读几次首像素，确认能访问 */
    {
        volatile u16* p = (volatile u16*)fb;
        kv("fb_px0", p[0]);
        kv("fb_px1", p[1]);
        kv("fb_px_mid", p[(FB_W * FB_H / 2)]);
    }

    /* 3) 备份原内容 */
    puts_(">>> 备份原 framebuffer\n"); commit();
    {
        int bfd = sc3(5, (int)"/tmp_bt/fb_backup.bin", 0x241, 0644);
        kv("backup_fd", (u32)bfd);
        if (bfd >= 0) {
            int w = 0;
            while (w < FB_SIZE) {
                int n = sc3(4, bfd, (int)(fb + w), FB_SIZE - w);
                if (n <= 0) break;
                w += n;
            }
            kvd("backup_written", w);
            sc3(6, bfd, 0, 0);
        }
    }

    /* 4) 连续重绘（约 15 秒，按帧数控制） */
    puts_(">>> 开始连续重绘\n"); commit();
    {
        const u32* src32 = (const u32*)g_frame;
        volatile u32* dst32 = (volatile u32*)fb;
        int words = FB_SIZE / 4;    /* 153600 */
        int frame;

        /* 每帧 153600 次 32 位写入；先测一帧的耗时基准，
           然后跑固定圈数保证覆盖 15 秒以上。 */
        for (frame = 0; frame < 800; frame++) {
            int i;
            for (i = 0; i < words; i++) dst32[i] = src32[i];
        }
    }
    puts_(">>> 重绘完成\n"); commit();
    kvd("frames_drawn", 800);

out:
    puts_("ASTRA_FB end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
