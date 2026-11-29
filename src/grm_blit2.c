/*
 * grm_blit2.c —— 改进版 blit 测试
 *
 * §211 已有：src/dst 都是 BitmapImpl，blit ret=0，但画面异常。
 * 分析：dst 用 BitmapImpl::create(phys=0x22A80000) 会调 factory 接管内存，语义错。
 *
 * 本次尝试：
 *   V1: dst = src 自己（自 blit，测试 blit 机制本身是否工作）
 *   V2: dst = 一个独立的小位图（64x64 到 64x64）
 *   V3: 用 mode=2
 *   V4: 检查 blit 后 dst 的像素是否真的被修改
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

static u8 g_params[128] __attribute__((aligned(8)));
static u8* g_p1 = 0;
static u8* g_p2 = 0;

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

static void set_params(u32 src, u32 dst, int mode, int w, int h) {
    mzero(g_params, 128);
    *(volatile u32*)(g_params + 0x00) = src;
    *(volatile u32*)(g_params + 0x0C) = dst ? dst : src;
    *(volatile u16*)(g_params + 0x10) = 0;
    *(volatile u16*)(g_params + 0x12) = 0;
    *(volatile u16*)(g_params + 0x18) = 0;
    *(volatile u16*)(g_params + 0x1A) = 0;
    *(volatile u32*)(g_params + 0x20) = (u32)mode;
    *(volatile u8*)(g_params + 0x24) = 0;
    *(volatile u16*)(g_params + 0x26) = (u16)w;
    *(volatile u16*)(g_params + 0x28) = (u16)h;
    *(volatile u16*)(g_params + 0x2A) = (u16)w;
    *(volatile u16*)(g_params + 0x2C) = (u16)h;
    *(volatile u16*)(g_params + 0x2E) = (u16)w;
}

/* 检查像素缓冲区若干采样点 */
static void dump_px(const char* tag, u32 bmp, u32 base) {
    fn_lock lk = (fn_lock)((base + 0x6684BCu) | 1u);
    void* px = 0;
    lk((void*)bmp, 0, &px);
    puts_(tag); puts_(" px="); putx((u32)px);
    if (px) {
        volatile u8* p = (volatile u8*)px;
        puts_("  [0]="); putx(p[0]);
        puts_(" [1]="); putx(p[1]);
        puts_(" [64]="); putx(p[64]);
        puts_(" [4095]="); putx(p[4095]);
    }
    puts_("\n"); commit();
}

void __attribute__((constructor)) grm_blit2(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmblit2.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    step("A1/A2 前置");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((base + 0x668804u) | 1u))(tmp); }
    { typedef void (*fn_open)(void); ((fn_open)((base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    /* 两个独立的 64x64 缓冲 */
    { int m = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0); kv("p1", (u32)m); if ((int)m < 0) goto out; g_p1 = (u8*)m; }
    { int m = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0); kv("p2", (u32)m); if ((int)m < 0) goto out; g_p2 = (u8*)m; }
    mzero(g_p1, 64 * 1024);
    mzero(g_p2, 64 * 1024);

    u32 A = make_bmp(base, (u32)g_p1, 64, 64);
    u32 B = make_bmp(base, (u32)g_p2, 64, 64);
    kv("A", A);
    kv("B", B);
    if (!A || !B) { puts_("位图创建失败\n"); commit(); goto out; }

    /* A 填 0xAA，B 保持 0 */
    {
        fn_lock lk = (fn_lock)((base + 0x6684BCu) | 1u);
        void* px = 0;
        lk((void*)A, 0, &px);
        if (px) {
            volatile u8* p = (volatile u8*)px;
            int i;
            for (i = 0; i < 64 * 64; i++) p[i] = 0xAA;
            puts_("A 填充 0xAA\n"); commit();
        }
    }
    dump_px("A 填充后", A, base);
    dump_px("B 填充前", B, base);

    fn_blit blit = (fn_blit)((base + 0x64EBD2u) | 1u);

    /* V1: A -> B, mode=1 */
    step("V1 blit(A -> B, mode=1)");
    set_params(A, B, 1, 64, 64);
    {
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  ret", r);
    }
    dump_px("B 在 V1 后", B, base);

    /* V2: A -> B, mode=2 */
    step("V2 blit(A -> B, mode=2)");
    mzero(g_p2, 64 * 1024);
    set_params(A, B, 2, 64, 64);
    {
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  ret", r);
    }
    dump_px("B 在 V2 后", B, base);

    /* V3: A -> A（自 blit），mode=1 */
    step("V3 blit(A -> A, mode=1)");
    set_params(A, A, 1, 64, 64);
    {
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  ret", r);
    }

out:
    puts_("GRM_BLIT2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
