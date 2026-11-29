/*
 * grm_safe.c —— 只用「已确认地址」的 API 做安全验证
 *
 * 已确认地址（离线反汇编 + 真机符号验证）：
 *   0x669690  BMP_Create            （导出符号，dlsym 可取）
 *   0x6684BC  BMP_WriteLockBits     （vtable[19]）
 *   0x667ED8  BMP_WriteUnlockBits   （vtable[20]）
 *   0x667C1C  BMP_GetSubRectangle   （vtable[5]）
 *   0x667C6E  BMP_GetPhysicalAddress
 *   0x667C52  BMP_GetFormat
 *   0x667C60  BMP_GetRowBytes
 *   0x667C7C  BMP_GetLogicalAddress
 *
 * 验证目标：这些 API 在手工构造的伪 BitmapImpl 上能否正确工作？
 * 这能独立验证目标①的对象模型是否正确（不依赖 BMP_Create 成功）。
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
static inline int sc3(int n, int a, int b, int c) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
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

extern void* dlsym(void* h, const char* s);

typedef int (*fn_get)(void* bmp, void** out);
typedef int (*fn_get1)(void* bmp, void* out);
typedef int (*fn_lock)(void* bmp, int tmo, void** out);

/* 伪 BitmapImpl（128 字节）+ 伪 BitmapIn（52 字节） */
static u8 g_bmp[128]  __attribute__((aligned(8)));
static u8 g_in[64]    __attribute__((aligned(8)));
static u8 g_pixels[1024] __attribute__((aligned(8)));

void __attribute__((constructor)) grm_safe(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grgsafe.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* --- 构造伪对象 --- */
    {
        int i;
        for (i = 0; i < 128; i++) g_bmp[i] = 0;
        for (i = 0; i < 64; i++) g_in[i] = 0;
        for (i = 0; i < 1024; i++) g_pixels[i] = 0;
    }
    *(volatile u32*)(g_bmp + 0x00) = 0;                    /* vtable: 不用 */
    *(volatile u32*)(g_bmp + 0x04) = (u32)g_in;            /* in */
    *(volatile u32*)(g_bmp + 0x08) = (u32)g_pixels;        /* pixels */
    *(volatile u32*)(g_bmp + 0x0C) = 0;                    /* space */
    *(volatile u32*)(g_bmp + 0x10) = 0x1000;               /* sizeFlag */
    *(volatile u32*)(g_bmp + 0x1C) = 1;                    /* refcount */

    /* BitmapIn */
    *(volatile u32*)(g_in + 0x00) = 0xABEFCDEFu;           /* magic */
    *(volatile u16*)(g_in + 0x04) = 0;                     /* x */
    *(volatile u16*)(g_in + 0x06) = 0;                     /* y */
    *(volatile u16*)(g_in + 0x08) = 16;                    /* w */
    *(volatile u16*)(g_in + 0x0A) = 16;                    /* h */
    *(volatile u16*)(g_in + 0x18) = 16;                    /* stride */
    *(volatile u16*)(g_in + 0x1A) = 16;                    /* alignedHeight */
    *(volatile u32*)(g_in + 0x1C) = 4;                     /* format */
    *(volatile u32*)(g_in + 0x20) = 32;                    /* rowBytes */
    *(volatile u32*)(g_in + 0x24) = 0x12345678u;           /* offset/phys */

    kv("bmp", (u32)g_bmp);
    kv("in", (u32)g_in);
    kv("pixels", (u32)g_pixels);

    /* --- T1: BMP_GetSubRectangle --- */
    puts_("--- T1 BMP_GetSubRectangle ---\n"); commit();
    {
        void* o = 0;
        fn_get f = (fn_get)((base + 0x667C1Cu) | 1u);
        int r = f(g_bmp, &o);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o);
        puts_("  (期望 0x"); putx((u32)g_in + 4); puts_(")\n"); commit();
        if (o == (void*)((u32)g_in + 4)) { puts_("  ✓ 正确\n"); commit(); }
    }

    /* --- T2: BMP_GetPhysicalAddress --- */
    puts_("--- T2 BMP_GetPhysicalAddress ---\n"); commit();
    {
        void* o = 0;
        fn_get f = (fn_get)((base + 0x667C6Eu) | 1u);
        int r = f(g_bmp, &o);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o);
        puts_("  (期望 0x12345678)\n"); commit();
        if ((u32)o == 0x12345678u) { puts_("  ✓ 正确\n"); commit(); }
    }

    /* --- T3: BMP_GetFormat --- */
    puts_("--- T3 BMP_GetFormat ---\n"); commit();
    {
        void* o = 0;
        fn_get f = (fn_get)((base + 0x667C52u) | 1u);
        int r = f(g_bmp, &o);
        puts_("  ret="); putd(r); puts_(" out="); putd((int)(u32)o);
        puts_("  (期望 4)\n"); commit();
    }

    /* --- T4: BMP_GetRowBytes --- */
    puts_("--- T4 BMP_GetRowBytes ---\n"); commit();
    {
        void* o = 0;
        fn_get f = (fn_get)((base + 0x667C60u) | 1u);
        int r = f(g_bmp, &o);
        puts_("  ret="); putd(r); puts_(" out="); putd((int)(u32)o);
        puts_("  (期望 32)\n"); commit();
    }

    /* --- T5: BMP_GetLogicalAddress --- */
    puts_("--- T5 BMP_GetLogicalAddress ---\n"); commit();
    {
        void* o = 0;
        fn_get f = (fn_get)((base + 0x667C7Cu) | 1u);
        int r = f(g_bmp, &o);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o);
        puts_("  (期望 "); putx((u32)g_pixels); puts_(")\n"); commit();
        if (o == (void*)g_pixels) { puts_("  ✓ 正确\n"); commit(); }
    }

    /* --- T6: BMP_GetSize --- */
    puts_("--- T6 BMP_GetSize (this+0x10) ---\n"); commit();
    {
        void* o = 0;
        fn_get f = (fn_get)((base + 0x667C88u) | 1u);
        int r = f(g_bmp, &o);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o);
        puts_("  (期望 0x1000)\n"); commit();
    }

out:
    puts_("GRM_SAFE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
