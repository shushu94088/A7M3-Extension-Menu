/*
 * grm_blit.c —— 用 GRM 官方通道 gpermRectblit 把位图送上屏幕（目标②③ 完成）
 *
 * 完整链路：
 *   1. BitmapImpl 构造（§203 已验证）
 *   2. BitmapImpl::create（§203 已验证，ret=0）
 *   3. 生成 DMP_2D_RectBlitParams 结构
 *   4. GRM_gpermRectblit 提交
 *
 * DMP_2D_RectBlitParams 布局（§211 分析）：
 *   +0x00  void* src_bitmap           源位图
 *   +0x0C  void* dst_bitmap           目标位图
 *   +0x10  u16[2]  src_rect.xy
 *   +0x18  u16[2]  dst_rect.xy
 *   +0x20  u32     mode               必须 1 或 2
 *   +0x24  u8      flag0
 *   +0x26  u16     w0
 *   +0x28  u16     w1
 *   +0x2A  u16     w2
 *   +0x2C  u16     w3
 *   +0x2E  u16     w4
 *   +0x30  u32     v30
 *   +0x34..37 u8[4] flags
 *   +0x3C  u32     v3c
 *   +0x40  u32     v40
 *   +0x48  u32     v48
 *   +0x4C  u8      flag4c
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

typedef void* (*fn_ctor)(void* self, s16 w, s16 h, int fmt, int yuv, int sort, int start);
typedef int   (*fn_create)(void* self, u32 phys, s16 stride, void* rect);
typedef int   (*fn_lock)(void* bmp, int tmo, void** out);
typedef int   (*fn_blit)(void* a0, void* a1, void* params, void* a3);

#define PIX_SZ (256 * 1024)
static u8* g_pixels = 0;

/* DMP_2D_RectBlitParams */
static u8 g_params[128] __attribute__((aligned(8)));

static u32 g_src = 0, g_dst = 0;

/* 创建一个 64x64 fmt=4 的位图，返回对象指针 */
static u32 make_bmp(u32 base, u32 phys, int w, int h) {
    u32 obj = sc6(192, 0, 8192, 3, 0x22, -1, 0);
    if ((int)obj < 0) return 0;
    mzero((void*)obj, 8192);

    fn_ctor c = (fn_ctor)((base + 0x668014u) | 1u);
    c((void*)obj, (s16)w, (s16)h, 4, 0, 0, 0);

    u32 in = *(volatile u32*)(obj + 4);
    if (!in) return 0;
    *(volatile u16*)(in + 0x18) = (u16)w;
    *(volatile u16*)(in + 0x1A) = (u16)h;
    *(volatile u32*)(in + 0x20) = (u32)w;

    fn_create cr = (fn_create)((base + 0x66833Cu) | 1u);
    int rc = cr((void*)obj, phys, (s16)w, 0);
    if (rc != 0) return 0;
    return obj;
}

void __attribute__((constructor)) grm_blit(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmblit.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* A1/A2 前置 */
    step("A1 setVtable");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((base + 0x668804u) | 1u))(tmp); }
    step("A2 openDevmem");
    { typedef void (*fn_open)(void); ((fn_open)((base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    /* A3: 源位图（我们自己画的 64x64 红色） */
    step("A3 创建源位图 64x64 (red)");
    {
        int pm = sc6(192, 0, PIX_SZ, 3, 0x22, -1, 0);
        kv("  pixels_mmap", (u32)pm);
        if ((int)pm < 0) goto out;
        g_pixels = (u8*)pm;
    }
    mzero(g_pixels, PIX_SZ);
    g_src = make_bmp(base, (u32)g_pixels, 64, 64);
    kv("  src", g_src);
    if (!g_src) { puts_("源位图失败\n"); commit(); goto out; }
    {
        fn_lock lk = (fn_lock)((base + 0x6684BCu) | 1u);
        void* px = 0;
        int lr = lk((void*)g_src, 0, &px);
        kvd("  lock ret", lr);
        kv("  px", (u32)px);
        if (px) {
            /* ★ fmt=4 -> bypp=1（8bpp），按 u8 写，共 64*64 = 4096 字节 */
            volatile u8* p = (volatile u8*)px;
            int i;
            for (i = 0; i < 64 * 64; i++) p[i] = 0x88;
            puts_("  已填充 64x64 (u8=0x88)\n"); commit();
        }
    }

    /* A4: 目标位图（尝试用 0x22A80000 作为物理地址） */
    step("A4 创建目标位图 640x480 (phys=0x22A80000)");
    g_dst = make_bmp(base, 0x22A80000u, 640, 480);
    kv("  dst", g_dst);

    /* A5: 构造 blit 参数 */
    step("A5 构造 DMP_2D_RectBlitParams");
    mzero(g_params, 128);
    *(volatile u32*)(g_params + 0x00) = g_src;              /* 源位图 */
    *(volatile u32*)(g_params + 0x0C) = g_dst ? g_dst : g_src;  /* 目标位图 */
    *(volatile u16*)(g_params + 0x10) = 0;                  /* src x */
    *(volatile u16*)(g_params + 0x12) = 0;                  /* src y */
    *(volatile u16*)(g_params + 0x18) = 0;                  /* dst x */
    *(volatile u16*)(g_params + 0x1A) = 0;                  /* dst y */
    *(volatile u32*)(g_params + 0x20) = 1;                  /* ★ mode = 1 */
    *(volatile u8*)(g_params + 0x24) = 0;
    *(volatile u16*)(g_params + 0x26) = 64;                 /* w */
    *(volatile u16*)(g_params + 0x28) = 64;                 /* h */
    *(volatile u16*)(g_params + 0x2A) = 64;
    *(volatile u16*)(g_params + 0x2C) = 64;
    *(volatile u16*)(g_params + 0x2E) = 64;
    kv("  params", (u32)g_params);
    kv("  +0 (src)", *(volatile u32*)(g_params + 0x00));
    kv("  +12 (dst)", *(volatile u32*)(g_params + 0x0C));
    kv("  +32 (mode)", *(volatile u32*)(g_params + 0x20));

    /* A6: 调用 gpermRectblit */
    step("A6 GRM_gpermRectblit(params)");
    {
        fn_blit blit = (fn_blit)((base + 0x64EBD2u) | 1u);
        kv("  blit_addr", (u32)blit);
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  blit ret", r);
    }

    puts_("完成\n"); commit();

out:
    puts_("GRM_BLIT end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
