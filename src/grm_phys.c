/*
 * grm_phys.c —— 用 BMP_CreateFromPhys（0x669854）创建位图
 *
 * 签名（离线反汇编确认，§196.2）：
 *   BMP_Error grm::bmp::BMP_CreateFromPhys(
 *       short int               width,          // r0
 *       short int               height,         // r1
 *       BMP_PixelFormat         format,         // r2  (==6 时返回 -4)
 *       BMP_YUVMode             yuvMode,        // r3
 *       off_t                   phys,           // S+0  ★ 物理地址
 *       short int               stride,         // S+4
 *       BMP_RectangleRecord*    rect,           // S+8  (可 NULL)
 *       void**                  out,            // S+12 ★ assert 非空
 *       BMP_PixelSortingOrder   sortingOrder,   // S+16
 *       BMP_PixelStartPosition  startPosition   // S+20
 *   );
 *
 * 内部流程：new(128) -> BitmapImpl::BitmapImpl -> BitmapImpl::create(phys, stride, rect)
 *           create 内部调 0x6d8e88(phys, size, ..., &this->space)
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

extern void* dlsym(void* h, const char* s);

/* 10 参数版本 */
typedef int (*fn_phys)(s16 w, s16 h, int fmt, int yuv,
                       u32 phys, s16 stride, void* rect,
                       void** out, int sort, int start);

typedef int (*fn_lock)(void* bmp, int tmo, void** out);
typedef int (*fn_get1)(void* bmp, void* out);

#define BUF_SZ (128 * 1024)

static u8 g_buf2[BUF_SZ] __attribute__((aligned(4096)));

void __attribute__((constructor)) grm_phys(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grgphys.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    kv("phys_fn", base + 0x669854u);

    /* 清零像素区 */
    { int i; for (i = 0; i < BUF_SZ; i++) g_buf2[i] = 0; }
    kv("buf_addr", (u32)g_buf2);

    fn_phys mk = (fn_phys)((base + 0x669854u) | 1u);

    /* --- P1: 用我们自己的缓冲区地址当"物理地址" --- */
    puts_("--- P1 CreateFromPhys(16x16 fmt=4 phys=&buf2) ---\n"); commit();
    {
        void* o = 0;
        int r = mk(16, 16, 4, 0, (u32)g_buf2, 16, 0, &o, 0, 0);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o); puts_("\n"); commit();
        if (r == 0 && o) goto got_bmp;
    }

    /* --- P2: fmt=8 (32bpp) --- */
    puts_("--- P2 fmt=8 ---\n"); commit();
    {
        void* o = 0;
        int r = mk(16, 16, 8, 0, (u32)g_buf2, 32, 0, &o, 0, 0);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o); puts_("\n"); commit();
        if (r == 0 && o) goto got_bmp;
    }

    /* --- P3: 用 framebuffer 地址 0x22A80000 --- */
    puts_("--- P3 phys=0x22A80000 (fb) ---\n"); commit();
    {
        void* o = 0;
        int r = mk(16, 16, 4, 0, 0x22A80000u, 16, 0, &o, 0, 0);
        puts_("  ret="); putd(r); puts_(" out="); putx((u32)o); puts_("\n"); commit();
        if (r == 0 && o) goto got_bmp;
    }

    puts_("所有 CreateFromPhys 尝试失败\n"); commit();
    goto out;

got_bmp:
    puts_("*** BMP_CreateFromPhys 成功 ***\n"); commit();
    {
        /* 需要拿到 bmp：重新做一次 P1 拿到指针 */
        void* bmp = 0;
        int r = mk(16, 16, 4, 0, (u32)g_buf2, 16, 0, &bmp, 0, 0);
        puts_("  final ret="); putd(r); puts_(" bmp="); putx((u32)bmp); puts_("\n"); commit();
        if (r != 0 || !bmp) goto out;

        kv("bmp+0", *(volatile u32*)((u32)bmp + 0));
        kv("bmp+4 (in)", *(volatile u32*)((u32)bmp + 4));
        kv("bmp+8 (pixels)", *(volatile u32*)((u32)bmp + 8));
        kv("bmp+0x0C (space)", *(volatile u32*)((u32)bmp + 0x0C));
        kv("bmp+0x10", *(volatile u32*)((u32)bmp + 0x10));
        {
            u32 in = *(volatile u32*)((u32)bmp + 4);
            if (in) {
                kv("in+0x08 (w)", *(volatile u32*)(in + 0x08) & 0xFFFF);
                kv("in+0x0A (h)", (*(volatile u32*)(in + 0x08) >> 16) & 0xFFFF);
                kv("in+0x1C (fmt)", *(volatile u32*)(in + 0x1C));
                kv("in+0x20 (rowBytes)", *(volatile u32*)(in + 0x20));
                kv("in+0x24 (offset/phys)", *(volatile u32*)(in + 0x24));
            }
        }

        /* WriteLockBits */
        fn_lock lock = (fn_lock)(((u32)hb & ~1u) + (0x6684BCu - 0x669690u));
        void* px = 0;
        int lr = lock(bmp, 0, &px);
        kvd("WriteLockBits ret", lr);
        kv("pixels", (u32)px);
        if (px && (u32)px > 0x04000000u) {
            volatile u16* p = (volatile u16*)px;
            int i;
            for (i = 0; i < 64; i++) p[i] = 0xF800;
            puts_("已写 64 像素 (红)\n"); commit();
        }

        /* GetPhysicalAddress */
        fn_get1 gp = (fn_get1)(((u32)hb & ~1u) + (0x667C6Eu - 0x669690u));
        void* ph = 0;
        gp(bmp, &ph);
        kv("GetPhysicalAddress", (u32)ph);
    }

out:
    puts_("GRM_PHYS end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
