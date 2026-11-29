/*
 * grm_frombits.c —— 用 BMP_CreateFromBits 包装屏幕缓冲，再 blit（目标②的正统通道）
 *
 * 发现（§212）：
 *   0x669F48 = BMP_CreateFromBits(short w, short h, fmt, yuv, void* bits, short stride, void** out)
 *   它内部调 0x668270 = BitmapImpl::create(void* bits, short stride)
 *   0x668270 的关键行为：
 *       6682c8: str r5, [r4, #8]     ← this->pixels = bits（★直接赋值）
 *       不调 factory，不建 MemorySpace
 *
 * 这是把「屏幕缓冲区」包装成位图的正确方式。
 *
 * 流程：
 *   1. mmap /dev/stream offset=0x22A80000 得到虚拟地址 vfb
 *   2. BMP_CreateFromBits(640, 480, fmt=1, yuv=0, vfb, 640, &bmp)
 *   3. 源位图：用 BMP_CreateFromBits 包装我们的 64x64 缓冲
 *   4. gpermRectblit(src, dst=bmp)
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;
typedef short s16;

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
static void step(const char* s) { puts_(">>> "); puts_(s); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

/* 7 参数版本 */
typedef int (*fn_frombits)(s16 w, s16 h, int fmt, int yuv,
                           void* bits, s16 stride, void** out);
typedef int (*fn_blit)(void* a0, void* a1, void* params, void* a3);
typedef int (*fn_lock)(void* bmp, int tmo, void** out);

#define FB_W      640
#define FB_H      480
#define FB_SZ     (FB_W * FB_H * 2)
#define FB_PHYS   0x22A80000u
#define SRC_W     64
#define SRC_H     64

static u8  g_params[128] __attribute__((aligned(8)));
static u8* g_srcbuf = 0;
static u8* g_fbbuf  = 0;

void __attribute__((constructor)) grm_frombits(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmfrombits.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    kv("FromBits_addr", base + 0x669F48u);

    /* A1/A2 */
    step("A1 setVtable");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((base + 0x668804u) | 1u))(tmp); }
    step("A2 openDevmem");
    { typedef void (*fn_open)(void); ((fn_open)((base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    /* 打开 /dev/stream */
    int sfd = sc3(5, (int)"/dev/stream", 2, 0);
    kv("stream_fd", (u32)sfd);
    if (sfd < 0) goto out;

    /* 映射屏幕缓冲 → 得到虚拟地址 */
    step("映射屏幕缓冲 0x22A80000");
    {
        int m = sc6(192, 0, FB_SZ, 3, 0x01, sfd, (int)(FB_PHYS >> 12));
        kv("  fb_vaddr", (u32)m);
        if ((int)m < 0) { puts_("  映射失败\n"); commit(); goto out; }
        g_fbbuf = (u8*)m;
    }

    /* 源缓冲 */
    step("分配源缓冲 64x64");
    {
        int m = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
        kv("  src_vaddr", (u32)m);
        if ((int)m < 0) goto out;
        g_srcbuf = (u8*)m;
    }
    mzero(g_srcbuf, 64 * 1024);

    fn_frombits mk = (fn_frombits)((base + 0x669F48u) | 1u);

    /* B1: 源位图 = 包装我们的 64x64 缓冲（fmt=1 → 16bpp RGB565/ARGB4444） */
    step("B1 CreateFromBits(src: 64x64 fmt=1 bits=srcbuf stride=128)");
    u32 src = 0;
    {
        int r = mk(SRC_W, SRC_H, 1, 0, (void*)g_srcbuf, SRC_W * 2, (void**)&src);
        kvd("  ret", r);
        kv("  src", src);
        if (r != 0 || !src) { puts_("  源位图失败\n"); commit(); goto out; }
    }
    /* 填源像素（16bpp，用 0xF800 纯红） */
    {
        fn_lock lk = (fn_lock)((base + 0x6684BCu) | 1u);
        void* px = 0;
        int lr = lk((void*)src, 0, &px);
        kvd("  src lock ret", lr);
        kv("  src px", (u32)px);
        if (px) {
            volatile u16* p = (volatile u16*)px;
            int i;
            for (i = 0; i < SRC_W * SRC_H; i++) p[i] = 0xF800;
            puts_("  已填 64x64 红色 (0xF800)\n"); commit();
        }
    }

    /* B2: 目标位图 = 包装屏幕缓冲（fmt=1 → 16bpp，正好是 RGBA4444） */
    step("B2 CreateFromBits(dst: 640x480 fmt=1 bits=fb_vaddr stride=1280)");
    u32 dst = 0;
    {
        int r = mk(FB_W, FB_H, 1, 0, (void*)g_fbbuf, FB_W * 2, (void**)&dst);
        kvd("  ret", r);
        kv("  dst", dst);
        if (r != 0 || !dst) { puts_("  目标位图失败\n"); commit(); goto out; }
        /* 验证 dst->pixels 是否等于 g_fbbuf */
        kv("  dst+8 (pixels)", *(volatile u32*)(dst + 8));
        kv("  expect    ", (u32)g_fbbuf);
        {
            u32 in = *(volatile u32*)(dst + 4);
            if (in) {
                kv("  in+0x18 (stride)", *(volatile u16*)(in + 0x18));
                kv("  in+0x1A (alignH)", *(volatile u16*)(in + 0x1A));
                kv("  in+0x1C (fmt)", *(volatile u32*)(in + 0x1C));
            }
        }
    }

    /* B3: 构造 blit 参数 */
    step("B3 构造 DMP_2D_RectBlitParams");
    mzero(g_params, 128);
    *(volatile u32*)(g_params + 0x00) = src;
    *(volatile u32*)(g_params + 0x0C) = dst;
    *(volatile u16*)(g_params + 0x10) = 0;
    *(volatile u16*)(g_params + 0x12) = 0;
    *(volatile u16*)(g_params + 0x18) = 0;
    *(volatile u16*)(g_params + 0x1A) = 0;
    *(volatile u32*)(g_params + 0x20) = 1;          /* mode = 1 */
    *(volatile u8*)(g_params + 0x24) = 0;
    *(volatile u16*)(g_params + 0x26) = SRC_W;
    *(volatile u16*)(g_params + 0x28) = SRC_H;
    *(volatile u16*)(g_params + 0x2A) = SRC_W;
    *(volatile u16*)(g_params + 0x2C) = SRC_H;
    *(volatile u16*)(g_params + 0x2E) = SRC_W;
    kv("  +0 (src)", *(volatile u32*)(g_params + 0x00));
    kv("  +12 (dst)", *(volatile u32*)(g_params + 0x0C));
    kv("  +32 (mode)", *(volatile u32*)(g_params + 0x20));

    /* B4: blit */
    step("B4 GRM_gpermRectblit");
    {
        fn_blit blit = (fn_blit)((base + 0x64EBD2u) | 1u);
        int i;
        for (i = 0; i < 200; i++) {
            int r = blit((void*)0, (void*)0, g_params, (void*)0);
            if (i == 0) kvd("  首轮 ret", r);
            if (i == 199) kvd("  末轮 ret", r);
        }
        puts_("  已 blit 200 次\n"); commit();
    }

    puts_("完成\n"); commit();

out:
    puts_("GRM_FROMBITS end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
