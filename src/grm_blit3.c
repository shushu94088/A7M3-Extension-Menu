/*
 * grm_blit3.c —— 修正版：WriteLockBits / WriteUnlockBits 必须配对
 *
 * §214 发现：连续两次 WriteLockBits 而不 Unlock，第二次返回 px=0。
 *
 * 本探针：
 *   1. A 填 0xAA（lock + 填 + unlock）
 *   2. B 保持 0
 *   3. blit(A -> B)
 *   4. 读 B 验证是否被修改（lock + 读 + unlock）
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

static u8 g_params[128] __attribute__((aligned(8)));
static u8* g_p1 = 0;
static u8* g_p2 = 0;
static u32 g_base = 0;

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

/* 正确配对：lock -> 操作 -> unlock */
static int fill_bmp(u32 bmp, u8 val, int n) {
    fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
    fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
    void* px = 0;
    int r = lk((void*)bmp, 0, &px);
    if (r != 0) return r;
    if (px) {
        volatile u8* p = (volatile u8*)px;
        int i;
        for (i = 0; i < n; i++) p[i] = val;
    }
    ul((void*)bmp);
    return 0;
}

static u32 read_bmp_byte(u32 bmp, int idx) {
    fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
    fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
    void* px = 0;
    u32 v = 0xDEADBEEF;
    int r = lk((void*)bmp, 0, &px);
    if (r == 0 && px) {
        v = *(volatile u8*)((u32)px + idx);
    }
    ul((void*)bmp);
    return v;
}

static void set_params(u32 src, u32 dst, int mode, int w, int h) {
    mzero(g_params, 128);
    *(volatile u32*)(g_params + 0x00) = src;
    *(volatile u32*)(g_params + 0x0C) = dst ? dst : src;
    *(volatile u32*)(g_params + 0x20) = (u32)mode;
    *(volatile u16*)(g_params + 0x26) = (u16)w;
    *(volatile u16*)(g_params + 0x28) = (u16)h;
    *(volatile u16*)(g_params + 0x2A) = (u16)w;
    *(volatile u16*)(g_params + 0x2C) = (u16)h;
    *(volatile u16*)(g_params + 0x2E) = (u16)w;
}

void __attribute__((constructor)) grm_blit3(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmblit3.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    g_base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", g_base);

    step("A1/A2 前置");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { typedef void (*fn_open)(void); ((fn_open)((g_base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    { int m = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0); if ((int)m < 0) goto out; g_p1 = (u8*)m; }
    { int m = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0); if ((int)m < 0) goto out; g_p2 = (u8*)m; }
    mzero(g_p1, 64 * 1024);
    mzero(g_p2, 64 * 1024);
    kv("p1", (u32)g_p1);
    kv("p2", (u32)g_p2);

    u32 A = make_bmp(g_base, (u32)g_p1, 64, 64);
    u32 B = make_bmp(g_base, (u32)g_p2, 64, 64);
    kv("A", A);
    kv("B", B);
    if (!A || !B) goto out;

    /* 1) A 填 0xAA */
    step("填充 A = 0xAA (lock/unlock 配对)");
    {
        int r = fill_bmp(A, 0xAA, 64 * 64);
        kvd("  fill ret", r);
    }
    /* 2) 验证 A 和 B 的初值 */
    kv("A[0]", read_bmp_byte(A, 0));
    kv("A[4095]", read_bmp_byte(A, 4095));
    kv("B[0]", read_bmp_byte(B, 0));
    kv("B[4095]", read_bmp_byte(B, 4095));

    fn_blit blit = (fn_blit)((g_base + 0x64EBD2u) | 1u);

    /* 3) blit A -> B, mode=1 */
    step("blit(A -> B, mode=1)");
    set_params(A, B, 1, 64, 64);
    {
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  ret", r);
    }
    kv("B[0] 后", read_bmp_byte(B, 0));
    kv("B[1] 后", read_bmp_byte(B, 1));
    kv("B[4095] 后", read_bmp_byte(B, 4095));

    /* 4) 清空 B，用 mode=2 再试 */
    step("清空 B，blit(A -> B, mode=2)");
    fill_bmp(B, 0x00, 64 * 64);
    kv("B[0] 清空后", read_bmp_byte(B, 0));
    set_params(A, B, 2, 64, 64);
    {
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  ret", r);
    }
    kv("B[0] 后", read_bmp_byte(B, 0));
    kv("B[4095] 后", read_bmp_byte(B, 4095));

out:
    puts_("GRM_BLIT3 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
