/*
 * grm_real_blit.c —— 用找到的真实屏幕位图做 blit 目标（目标②③ 正统通道）
 *
 * §218 发现：
 *   bmp=0x00071f00  in=0x00071f88  vt=0x072bb600
 *   pix=0x0e47a000  w=640 h=480 fmt=1 stride=640 off=0x22a80000
 *   ★ 这就是 UI 正在用的屏幕位图
 *
 * 流程：
 *   1. 用 BMP_CreateFromBits 或 BitmapImpl 构造一个 64x64 的源位图（红色）
 *   2. 用找到的 bmp（0x00071f00）当 dst
 *   3. gpermRectblit(src -> dst)
 *   4. 检查 dst+8 的像素是否变化
 *
 * 注意：地址是硬编码的，但每次进程重启可能变。
 *       稳妥做法：运行时再搜一次。这里先用硬编码验证概念。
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
typedef int   (*fn_unlock)(void* bmp);
typedef int   (*fn_blit)(void* a0, void* a1, void* params, void* a3);
typedef int   (*fn_getrect)(void* bmp, void** out);

static u8 g_params[128] __attribute__((aligned(8)));
static u32 g_base = 0;
static u8* g_srcpix = 0;

/* 屏幕位图（§218 搜索得到） */
#define REAL_BMP  0x00071f00u

static u32 make_src(u32 base, u32 phys, int w, int h) {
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

static void set_params(u32 src, u32 dst, int mode, int w, int h, int dx, int dy) {
    mzero(g_params, 128);
    *(volatile u32*)(g_params + 0x00) = src;
    *(volatile u32*)(g_params + 0x0C) = dst;
    *(volatile u16*)(g_params + 0x10) = 0;
    *(volatile u16*)(g_params + 0x12) = 0;
    *(volatile u16*)(g_params + 0x18) = (u16)dx;
    *(volatile u16*)(g_params + 0x1A) = (u16)dy;
    *(volatile u32*)(g_params + 0x20) = (u32)mode;
    *(volatile u16*)(g_params + 0x26) = (u16)w;
    *(volatile u16*)(g_params + 0x28) = (u16)h;
    *(volatile u16*)(g_params + 0x2A) = (u16)w;
    *(volatile u16*)(g_params + 0x2C) = (u16)h;
    *(volatile u16*)(g_params + 0x2E) = (u16)w;
}

void __attribute__((constructor)) grm_real_blit(void) {
    g_fd = sc3(5, (int)"/tmp/grrealblit.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    g_base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", g_base);

    step("A1/A2 前置");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { typedef void (*fn_open)(void); ((fn_open)((g_base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    /* 验证 REAL_BMP 有效性 */
    step("验证屏幕位图 0x00071f00");
    {
        u32 vt = *(volatile u32*)(REAL_BMP + 0);
        u32 in = *(volatile u32*)(REAL_BMP + 4);
        kv("  vt", vt);
        kv("  in", in);
        if (!in) { puts_("  in 为空，跳过\n"); commit(); goto out; }
        kv("  in+0 (magic)", *(volatile u32*)(in + 0));
        kv("  w", *(volatile u16*)(in + 8));
        kv("  h", *(volatile u16*)(in + 0x0A));
        kv("  fmt", *(volatile u32*)(in + 0x1C));
        kv("  off", *(volatile u32*)(in + 0x24));
        kv("  pix", *(volatile u32*)(REAL_BMP + 8));

        /* 用 BMP_GetSubRectangle 验证 */
        fn_getrect gr = (fn_getrect)((g_base + 0x667C1Cu) | 1u);
        void* rect = (void*)0xDEADBEEFu;
        gr((void*)REAL_BMP, &rect);
        kv("  GetSubRectangle", (u32)rect);
        if (rect && rect != (void*)0xDEADBEEFu) {
            puts_("  rect: ");
            putd((int)(*(volatile u16*)((u32)rect + 0))); puts_(",");
            putd((int)(*(volatile u16*)((u32)rect + 2))); puts_(",");
            putd((int)(*(volatile u16*)((u32)rect + 4))); puts_(",");
            putd((int)(*(volatile u16*)((u32)rect + 6)));
            puts_("\n"); commit();
        }
    }

    /* 源位图 64x64 红色（fmt=1，16bpp） */
    step("创建源位图 64x64 fmt=1");
    {
        int m = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
        kv("  srcpix", (u32)m);
        if ((int)m < 0) goto out;
        g_srcpix = (u8*)m;
    }
    mzero(g_srcpix, 64 * 1024);
    u32 S = make_src(g_base, (u32)g_srcpix, 64, 64);
    kv("  src", S);
    if (!S) goto out;

    /* 填红色 0xF800（16bpp） */
    {
        fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
        fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
        void* px = 0;
        int r = lk((void*)S, 0, &px);
        kvd("  lock ret", r);
        kv("  px", (u32)px);
        if (px) {
            volatile u16* p = (volatile u16*)px;
            int i;
            for (i = 0; i < 64 * 64; i++) p[i] = 0xF800;
            puts_("  已填 64x64 红色\n"); commit();
        }
        ul((void*)S);
    }

    /* blit 到屏幕位图左上角 */
    step("blit(src -> 屏幕位图, mode=1, dx=0 dy=0)");
    {
        fn_blit blit = (fn_blit)((g_base + 0x64EBD2u) | 1u);
        set_params(S, REAL_BMP, 1, 64, 64, 0, 0);
        int i;
        for (i = 0; i < 300; i++) {
            int r = blit((void*)0, (void*)0, g_params, (void*)0);
            if (i == 0) kvd("  首轮 ret", r);
        }
        puts_("  已 blit 300 次\n"); commit();
    }

    /* 验证屏幕像素是否变化 */
    step("验证屏幕位图左上角像素");
    {
        u32 pix = *(volatile u32*)(REAL_BMP + 8);
        kv("  pix addr", pix);
        if (pix) {
            volatile u16* p = (volatile u16*)pix;
            puts_("  [0]="); putx(p[0]);
            puts_(" [1]="); putx(p[1]);
            puts_(" [64]="); putx(p[64]);
            puts_(" [63*640+63]="); putx(p[63 * 640 + 63]);
            puts_("\n"); commit();
            puts_(p[0] == 0xF800 ? "  ★ 左上角已是红色！\n" : "  未变\n");
            commit();
        }
    }

out:
    puts_("GRM_REALBLIT end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
