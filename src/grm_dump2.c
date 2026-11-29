/*
 * grm_dump2.c —— dump 真实创建的 BitmapImpl 的 field_4 内容
 *
 * 目的：验证 bitmapGetSubRectangle(src/dst) 是否返回非 NULL
 *   BMP_GetSubRectangle(0x667C1C) 返回 field_4 + 4
 *   如果 field_4+4 的内容（即 rect 结构的 x/y）为 0，可能被判为 NULL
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
typedef int   (*fn_getrect)(void* bmp, void** out);

static u32 g_base = 0;

static void dump_in(u32 bmp, const char* tag) {
    u32 in = *(volatile u32*)(bmp + 4);
    puts_("--- "); puts_(tag); puts_(" in="); putx(in); puts_("\n"); commit();
    if (!in) { puts_("  in == NULL\n"); commit(); return; }
    {
        int i;
        for (i = 0; i < 0x34; i += 4) {
            puts_("  in+0x"); putx(i); puts_(" = "); putx(*(volatile u32*)(in + i)); puts_("\n");
        }
        commit();
    }
    /* 调用 GetSubRectangle */
    {
        fn_getrect gr = (fn_getrect)((g_base + 0x667C1Cu) | 1u);
        void* rect = 0xDEADBEEF;
        gr((void*)bmp, &rect);
        puts_("  GetSubRectangle => "); putx((u32)rect);
        puts_("  (期望 in+4 = "); putx(in + 4); puts_(")\n");
        commit();
        if (rect == (void*)(in + 4)) {
            puts_("  ✓ 非 NULL\n"); commit();
            /* dump rect 内容 */
            puts_("  rect: ");
            {
                int k;
                for (k = 0; k < 8; k += 2) {
                    puts_("u16["); putd(k / 2); puts_("]=");
                    putd((int)(*(volatile u16*)((u32)rect + k))); puts_(" ");
                }
            }
            puts_("\n"); commit();
        } else {
            puts_("  ✗ 异常\n"); commit();
        }
    }
}

void __attribute__((constructor)) grm_dump2(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmdump2.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    g_base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", g_base);

    step("A1/A2 前置");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { typedef void (*fn_open)(void); ((fn_open)((g_base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    int pm = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
    kv("pixbuf", (u32)pm);
    if ((int)pm < 0) goto out;
    mzero((void*)pm, 64 * 1024);

    step("创建 64x64 fmt=4 位图");
    u32 obj = sc6(192, 0, 8192, 3, 0x22, -1, 0);
    kv("obj", obj);
    if ((int)obj < 0) goto out;
    mzero((void*)obj, 8192);

    {
        fn_ctor c = (fn_ctor)((g_base + 0x668014u) | 1u);
        c((void*)obj, 64, 64, 4, 0, 0, 0);
    }
    dump_in(obj, "构造后（create 前）");

    {
        u32 in = *(volatile u32*)(obj + 4);
        if (in) {
            *(volatile u16*)(in + 0x18) = 64;
            *(volatile u16*)(in + 0x1A) = 64;
            *(volatile u32*)(in + 0x20) = 64;
        }
    }
    puts_("\n"); commit();

    step("调 BitmapImpl::create(phys=pixbuf, stride=64)");
    {
        fn_create cr = (fn_create)((g_base + 0x66833Cu) | 1u);
        int r = cr((void*)obj, (u32)pm, 64, 0);
        kvd("  ret", r);
    }
    dump_in(obj, "create 后");

out:
    puts_("GRM_DUMP2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
