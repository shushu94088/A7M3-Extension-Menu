/*
 * grm_step.c —— 分步调用 BitmapImpl 的内部函数，精确定位 BMP_CreateFromPhys 的 assert
 *
 * 步骤（每步单独 commit，崩溃也能看到最后一步）：
 *   A1: 调 0x668804（setVtable，安全）
 *   A2: 调 0x668820（open /dev/mem，可能 assert）
 *   A3: 手工 operator new(128) + 调 0x668014(BitmapImpl 构造)
 *   A4: 调 0x66833c(create(off_t, short, rect))
 *   A5: 调 0x669854(BMP_CreateFromPhys 完整)
 *
 * 只做到第一个失败的步骤，避免后续崩溃。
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

/* BitmapImpl 构造：6 个参数（w, h, fmt, yuv, sort, start） */
typedef void* (*fn_ctor)(s16 w, s16 h, int fmt, int yuv, int sort, int start);
/* create(off_t, short, rect) */
typedef int (*fn_create)(void* self, u32 phys, s16 stride, void* rect);
/* 分配器 */
typedef void* (*fn_new)(u32 sz);

#define HEAP_SZ (128 * 1024)
static u8 g_pixels[HEAP_SZ] __attribute__((aligned(4096)));

void __attribute__((constructor)) grm_step(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grstep.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    { int i; for (i = 0; i < HEAP_SZ; i++) g_pixels[i] = 0; }
    kv("pixels_buf", (u32)g_pixels);

    /* --- A1: setVtable (0x668804) --- */
    step("A1 setVtable(0x668804)");
    {
        /* 需要一个 4 字节以上的临时对象 */
        static u32 tmp[8];
        typedef void (*fn_vt)(u32* obj);
        fn_vt f = (fn_vt)((base + 0x668804u) | 1u);
        f(tmp);
        kv("  tmp[0] (vtable)", tmp[0]);
        puts_("  OK\n"); commit();
    }

    /* --- A2: open /dev/mem (0x668820) --- */
    step("A2 openDevmem(0x668820)");
    {
        typedef void (*fn_open)(void);
        fn_open f = (fn_open)((base + 0x668820u) | 1u);
        f();
        puts_("  OK\n"); commit();
    }

    /* --- A3: BitmapImpl 构造 --- */
    step("A3 BitmapImpl(16,16,4,0,0,0)");
    {
        /* 用 malloc 分配 this —— 通过 libObj 的 operator new (PLT 100a54) */
        /* 简化：用 mmap 分配 */
        u32 obj = sc6(192, 0, 8192, 3, 0x22, -1, 0);
        kv("  obj", obj);
        if ((int)obj < 0) { puts_("  mmap fail\n"); commit(); goto out; }
        {
            int i; volatile u8* p = (volatile u8*)obj;
            for (i = 0; i < 8192; i++) p[i] = 0;
        }
        fn_ctor c = (fn_ctor)((base + 0x668014u) | 1u);
        void* r = c(16, 16, 4, 0, 0, 0);
        kv("  ctor ret", (u32)r);
        kv("  obj+0 (vtable)", *(volatile u32*)(obj + 0));
        kv("  obj+4 (in)", *(volatile u32*)(obj + 4));
        kv("  obj+8 (pixels)", *(volatile u32*)(obj + 8));
        kv("  obj+0x10", *(volatile u32*)(obj + 0x10));
        {
            u32 in = *(volatile u32*)(obj + 4);
            if (in) {
                kv("  in+0 (magic)", *(volatile u32*)(in + 0));
                kv("  in+8 (w,h)", *(volatile u32*)(in + 8));
                kv("  in+0x1C (fmt)", *(volatile u32*)(in + 0x1C));
                kv("  in+0x18 (stride)", *(volatile u32*)(in + 0x18) & 0xFFFF);
                kv("  in+0x1A (alignedH)", (*(volatile u32*)(in + 0x18) >> 16) & 0xFFFF);
            }
        }
        puts_("  OK\n"); commit();
    }

out:
    puts_("GRM_STEP end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
