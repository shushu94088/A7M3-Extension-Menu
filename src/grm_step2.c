/*
 * grm_step2.c —— 修正版：正确传 this 给 BitmapImpl 构造函数
 *
 * 关键修正（§199）：
 *   0x668014 = BitmapImpl::BitmapImpl(this, w, h, fmt, yuv, sort, start)
 *                              ^^^^  C++ 成员函数，第一参数是 this
 *
 * 步骤：
 *   A1: setVtable — 已验证安全
 *   A2: open /dev/mem — 已验证安全
 *   A3: BitmapImpl 构造（正确传 this）
 *   A4: BitmapImpl::create(off_t, short, rect)
 *   A5: BMP_CreateFromPhys 完整流程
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
static void mzero(void* d, int n) {
    u8* p = (u8*)d; int i;
    for (i = 0; i < n; i++) p[i] = 0;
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

/* ★ 修正：第一个参数是 this */
typedef void* (*fn_ctor)(void* self, s16 w, s16 h, int fmt, int yuv, int sort, int start);
typedef int   (*fn_create)(void* self, u32 phys, s16 stride, void* rect);
typedef int   (*fn_phys)(s16 w, s16 h, int fmt, int yuv,
                         u32 phys, s16 stride, void* rect,
                         void** out, int sort, int start);
typedef int   (*fn_lock)(void* bmp, int tmo, void** out);
typedef int   (*fn_get1)(void* bmp, void* out);

#define PIX_SZ (128 * 1024)
static u8 g_pixels[PIX_SZ] __attribute__((aligned(4096)));

void __attribute__((constructor)) grm_step2(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grstep2.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    mzero(g_pixels, PIX_SZ);
    kv("pixels_buf", (u32)g_pixels);

    /* --- A1: setVtable --- */
    step("A1 setVtable");
    {
        static u32 tmp[8];
        typedef void (*fn_vt)(u32* obj);
        ((fn_vt)((base + 0x668804u) | 1u))(tmp);
        kv("  vtable", tmp[0]);
        puts_("  OK\n"); commit();
    }

    /* --- A2: open /dev/mem --- */
    step("A2 openDevmem");
    {
        typedef void (*fn_open)(void);
        ((fn_open)((base + 0x668820u) | 1u))();
        puts_("  OK\n"); commit();
    }

    /* --- A3: BitmapImpl 构造（★ 正确传 this） --- */
    step("A3 BitmapImpl(this,16,16,4,0,0,0)");
    {
        u32 obj = sc6(192, 0, 8192, 3, 0x22, -1, 0);
        kv("  obj", obj);
        if ((int)obj < 0) { puts_("  mmap fail\n"); commit(); goto out; }
        mzero((void*)obj, 8192);

        fn_ctor c = (fn_ctor)((base + 0x668014u) | 1u);
        void* r = c((void*)obj, 16, 16, 4, 0, 0, 0);
        kv("  ctor ret", (u32)r);
        kv("  obj+0 (vtable)", *(volatile u32*)(obj + 0));
        kv("  obj+4 (in)", *(volatile u32*)(obj + 4));
        kv("  obj+8 (pixels)", *(volatile u32*)(obj + 8));
        kv("  obj+0x0C (space)", *(volatile u32*)(obj + 0x0C));
        kv("  obj+0x10", *(volatile u32*)(obj + 0x10));
        {
            u32 in = *(volatile u32*)(obj + 4);
            if (in) {
                kv("  in+0 (magic)", *(volatile u32*)(in + 0));
                kv("  in+8 (w/h)", *(volatile u32*)(in + 8));
                kv("  in+0x18 (stride/alignH)", *(volatile u32*)(in + 0x18));
                kv("  in+0x1C (fmt)", *(volatile u32*)(in + 0x1C));
                kv("  in+0x24 (off)", *(volatile u32*)(in + 0x24));
            }
        }
        puts_("  *** BitmapImpl 构造成功 ***\n"); commit();

        /* --- A4: BitmapImpl::create(off_t, short, rect) --- */
        step("A4 create(phys=&g_pixels, stride=16, rect=NULL)");
        {
            fn_create cr = (fn_create)((base + 0x66833Cu) | 1u);
            int rc = cr((void*)obj, (u32)g_pixels, 16, 0);
            kvd("  create ret", rc);
            if (rc == 0) {
                kv("  obj+8 (pixels)", *(volatile u32*)(obj + 8));
                kv("  obj+0x0C (space)", *(volatile u32*)(obj + 0x0C));
                puts_("  *** create 成功 ***\n"); commit();

                /* --- 取像素并写 --- */
                fn_lock lk = (fn_lock)((base + 0x6684BCu) | 1u);
                void* px = 0;
                int lr = lk((void*)obj, 0, &px);
                kvd("  WriteLockBits ret", lr);
                kv("  pixels", (u32)px);
                if (px && (u32)px > 0x04000000u) {
                    volatile u16* p = (volatile u16*)px;
                    int i;
                    for (i = 0; i < 64; i++) p[i] = 0xF800;
                    puts_("  已写 64 像素(红)\n"); commit();
                }
                fn_get1 gp = (fn_get1)((base + 0x667C6Eu) | 1u);
                void* ph = 0;
                gp((void*)obj, &ph);
                kv("  GetPhysicalAddress", (u32)ph);
            }
        }
    }

out:
    puts_("GRM_STEP2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
