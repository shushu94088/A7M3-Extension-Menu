/*
 * grm_step3.c —— 绕过 configure，手工填充 stride/alignedHeight 后调 create
 *
 * 真机验证（§201）：
 *   BitmapImpl 构造成功：obj=0x0419b000, in=0x1aac4b08
 *   in+0x00 = 0x00ABCDEF (magic)
 *   in+0x08 = 0x00100010 (w=16, h=16)
 *   in+0x18 = 0 (stride)  ← 缺失
 *   in+0x1A = 0 (alignedHeight) ← 缺失
 *   in+0x1C = 4 (format)
 *
 * 方案：手工写入
 *   *(u16*)(in+0x18) = 16
 *   *(u16*)(in+0x1A) = 16
 * 然后 create(phys, 16, NULL) 时 size = 16*16*1 = 256
 *
 * 注意：bypp 由 format_to_bypp(fmt=4) 算出 = 1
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
typedef int   (*fn_get1)(void* bmp, void* out);

#define PIX_SZ (256 * 1024)
static u8 g_pixels[PIX_SZ] __attribute__((aligned(4096)));

static u32 g_obj = 0;
static u32 g_in = 0;

static void dump_bmp(const char* tag) {
    puts_("--- "); puts_(tag); puts_(" ---\n");
    kv("  obj+0 (vtable)", *(volatile u32*)(g_obj + 0x00));
    kv("  obj+4 (in)", *(volatile u32*)(g_obj + 0x04));
    kv("  obj+8 (pixels)", *(volatile u32*)(g_obj + 0x08));
    kv("  obj+0xC (space)", *(volatile u32*)(g_obj + 0x0C));
    kv("  obj+0x10", *(volatile u32*)(g_obj + 0x10));
    if (g_in) {
        kv("  in+0x00 (magic)", *(volatile u32*)(g_in + 0x00));
        kv("  in+0x08 (w/h)", *(volatile u32*)(g_in + 0x08));
        kv("  in+0x18 (stride)", *(volatile u16*)(g_in + 0x18));
        kv("  in+0x1A (alignH)", *(volatile u16*)(g_in + 0x1A));
        kv("  in+0x1C (fmt)", *(volatile u32*)(g_in + 0x1C));
        kv("  in+0x20 (rowBytes)", *(volatile u32*)(g_in + 0x20));
        kv("  in+0x24 (offset)", *(volatile u32*)(g_in + 0x24));
    }
    commit();
}

void __attribute__((constructor)) grm_step3(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grstep3.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    mzero(g_pixels, PIX_SZ);
    kv("pixels_buf", (u32)g_pixels);

    /* --- A1/A2 前置 --- */
    step("A1 setVtable");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((base + 0x668804u) | 1u))(tmp); }
    step("A2 openDevmem");
    { typedef void (*fn_open)(void); ((fn_open)((base + 0x668820u) | 1u))(); }
    puts_("  前置 OK\n"); commit();

    /* --- A3: 构造（用 64x64 让 size 超过 1024 门槛） --- */
    step("A3 BitmapImpl(this,64,64,4,0,0,0)");
    g_obj = sc6(192, 0, 8192, 3, 0x22, -1, 0);
    kv("  obj", g_obj);
    if ((int)g_obj < 0) goto out;
    mzero((void*)g_obj, 8192);
    {
        fn_ctor c = (fn_ctor)((base + 0x668014u) | 1u);
        c((void*)g_obj, 64, 64, 4, 0, 0, 0);
    }
    g_in = *(volatile u32*)(g_obj + 4);
    kv("  in", g_in);
    dump_bmp("构造后");

    /* --- A4: 手工填充 stride / alignedHeight --- */
    step("A4 手工填充 in->stride=64 / in->alignedHeight=64");
    {
        /* stride = max(width, 8) = 64 ; alignedHeight = align_up(h, 8) = 64 */
        *(volatile u16*)(g_in + 0x18) = 64;
        *(volatile u16*)(g_in + 0x1A) = 64;
        /* rowBytes: bypp(fmt=4) = 1 → rowBytes = stride * bypp = 64 */
        *(volatile u32*)(g_in + 0x20) = 64;
        /* size = 64 * 64 * 1 = 4096 > 1024 ✓ */
    }
    dump_bmp("手工填充后");

    /* --- A5: create --- */
    step("A5 create(phys=&g_pixels, stride=64, rect=NULL)");
    {
        fn_create cr = (fn_create)((base + 0x66833Cu) | 1u);
        int rc = cr((void*)g_obj, (u32)g_pixels, 64, 0);
        kvd("  create ret", rc);
        dump_bmp("create 后");

        if (rc == 0) {
            puts_("  *** create 成功 ***\n"); commit();

            fn_lock lk = (fn_lock)((base + 0x6684BCu) | 1u);
            void* px = 0;
            int lr = lk((void*)g_obj, 0, &px);
            kvd("  WriteLockBits ret", lr);
            kv("  pixels", (u32)px);
            if (px && (u32)px > 0x04000000u) {
                volatile u16* p = (volatile u16*)px;
                int i;
                for (i = 0; i < 64; i++) p[i] = 0xF800;
                puts_("  已写 64 像素(红) 到像素缓冲\n"); commit();
            }

            fn_get1 gp = (fn_get1)((base + 0x667C6Eu) | 1u);
            void* ph = 0;
            gp((void*)g_obj, &ph);
            kv("  GetPhysicalAddress", (u32)ph);
        }
    }

out:
    puts_("GRM_STEP3 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
