/*
 * grm_blit_v2.c —— 按 docs/19 权威结构布局做单次 blit（目标②③ 正统通道）
 *
 * 与 grm_blit_once.so 的差别（依据离线反汇编 docs/19）：
 *   1. DMP_2D_RectBlitParams 布局全部修正：
 *        +0x00 src, +0x04 0(开关字节), +0x0C dst
 *        +0x10 u16 srcCropX, +0x12 u16 srcCropY
 *        +0x18 u16 dstCropX, +0x1A u16 dstCropY
 *        +0x20 alphaMode (必须 1 或 2)
 *        +0x26 srcRectX, +0x28 srcRectY, +0x2A srcRectW, +0x2C srcRectH
 *        +0x2E dstRectX
 *   2. BitmapIn 的 stride 乘子是 in+0x1A，不是 in+0x18
 *      （GetSize = w * in[0x1A]，见 slot8 反汇编）
 *   3. 先调 grm_init(0x6509A4) 确保 GRM 单例就绪，再 blit
 *   4. 只 blit 1 次 + 一次短延迟复验，避免 §218.5 的崩溃
 *   5. 像素填充用 bmp->pixels(this+0x08)，不依赖 WriteLockBits 的 out
 *      （slot19 的 out 是「字节数」，不是像素指针 —— docs/19 §4.1）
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
typedef int   (*fn_intarg)(void* p, int a);
typedef void  (*fn_void0)(void);
typedef int   (*fn_i0)(int a);

#define MAPS_BUF  (64 * 1024)
#define MAXREG    1000
#define MAX_MAGIC 96

static char g_maps[MAPS_BUF] __attribute__((aligned(8)));
typedef struct { u32 lo, hi; u8 r, w, shared; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;
static u32    g_magic[MAX_MAGIC];
static int    g_nmagic = 0;

static u8 g_params[128] __attribute__((aligned(8)));
static u32 g_base = 0;

static u32 hexval(const char* s, const char** endp) {
    u32 v = 0;
    while (*s) {
        char c = *s; u32 d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = (v << 4) | d; s++;
    }
    *endp = s;
    return v;
}

static int safe_r(u32 addr, u32 len) {
    int i;
    for (i = 0; i < g_nreg; i++)
        if (g_reg[i].r && addr >= g_reg[i].lo && (addr + len) <= g_reg[i].hi) return 1;
    return 0;
}

/* 判断指针是否落在堆（rw-p 且非共享、非文件映射）里 */
static int in_priv_heap(u32 a) {
    int i;
    for (i = 0; i < g_nreg; i++)
        if (g_reg[i].r && g_reg[i].w && !g_reg[i].shared &&
            a >= g_reg[i].lo && a < g_reg[i].hi) return 1;
    return 0;
}

/* 搜索屏幕位图：BitmapImpl{vt,in,...} 且 in->magic==0x00ABCDEF、w==640、h==480 */
static u32 find_screen_bmp(void) {
    int i, k;
    for (i = 0; i < g_nreg && g_nmagic < MAX_MAGIC; i++) {
        u32 lo = g_reg[i].lo, hi = g_reg[i].hi, p;
        if (!g_reg[i].r || !g_reg[i].w || g_reg[i].shared) continue;
        if (hi - lo < 0x1000) continue;
        if (hi - lo > 4u * 1024u * 1024u) hi = lo + 4u * 1024u * 1024u;
        for (p = (lo + 3u) & ~3u; p + 4 <= hi; p += 4) {
            if (!safe_r(p, 4)) break;
            if (*(volatile u32*)p == 0x00ABCDEFu && g_nmagic < MAX_MAGIC)
                g_magic[g_nmagic++] = p;
        }
    }
    kvd("magic_count", g_nmagic);

    for (i = 0; i < g_nreg; i++) {
        u32 lo = g_reg[i].lo, hi = g_reg[i].hi, q;
        if (!g_reg[i].r || !g_reg[i].w || g_reg[i].shared) continue;
        if (hi - lo < 0x1000) continue;
        if (hi - lo > 4u * 1024u * 1024u) hi = lo + 4u * 1024u * 1024u;
        for (q = (lo + 3u) & ~3u; q + 8 <= hi; q += 4) {
            u32 v;
            if (!safe_r(q, 8)) break;
            v = *(volatile u32*)(q + 4);
            for (k = 0; k < g_nmagic; k++) {
                if (v == g_magic[k]) {
                    u32 in = v;
                    if (!safe_r(in, 0x28)) break;
                    if (*(volatile u16*)(in + 8) == 640 && *(volatile u16*)(in + 0x0A) == 480)
                        return q;
                    break;
                }
            }
        }
    }
    return 0;
}

static u32 make_src(u32 phys, int w, int h) {
    u32 obj = (u32)sc6(192, 0, 8192, 3, 0x22, -1, 0);
    if ((int)obj < 0) return 0;
    mzero((void*)obj, 8192);
    {
        fn_ctor c = (fn_ctor)((g_base + 0x668014u) | 1u);
        c((void*)obj, (s16)w, (s16)h, 4, 0, 0, 0);
    }
    {
        u32 in = *(volatile u32*)(obj + 4);
        if (!in) return 0;
        /* docs/19 §5：+0x18 = stride, +0x1A = alignedHeight（GetSize 用它当乘子）*/
        *(volatile u16*)(in + 0x18) = (u16)w;
        *(volatile u16*)(in + 0x1A) = (u16)h;
        *(volatile u32*)(in + 0x20) = (u32)w;
    }
    {
        fn_create cr = (fn_create)((g_base + 0x66833Cu) | 1u);
        int rc = cr((void*)obj, phys, (s16)w, 0);
        kvd("  create ret", rc);
        if (rc != 0) return 0;
    }
    return obj;
}

/* 按 docs/19 §0 填参数 */
static void set_params(u32 src, u32 dst, int mode, int w, int h, int dx, int dy) {
    mzero(g_params, 128);
    *(volatile u32*)(g_params + 0x00) = src;      /* src */
    /* +0x04 = 0 （开关字节，必须清零）*/
    *(volatile u32*)(g_params + 0x0C) = dst;      /* dst */
    *(volatile u16*)(g_params + 0x10) = 0;        /* srcCropX */
    *(volatile u16*)(g_params + 0x12) = 0;        /* srcCropY */
    *(volatile u16*)(g_params + 0x18) = (u16)dx;  /* dstCropX */
    *(volatile u16*)(g_params + 0x1A) = (u16)dy;  /* dstCropY */
    *(volatile u32*)(g_params + 0x20) = (u32)mode;/* alphaMode: 1 或 2 */
    /* +0x24 = 0 */
    *(volatile u16*)(g_params + 0x26) = 0;                    /* srcRectX */
    *(volatile u16*)(g_params + 0x28) = 0;                    /* srcRectY */
    *(volatile u16*)(g_params + 0x2A) = (u16)w;               /* srcRectW */
    *(volatile u16*)(g_params + 0x2C) = (u16)h;               /* srcRectH */
    *(volatile u16*)(g_params + 0x2E) = 0;                    /* dstRectX */
    /* +0x30 flags30 = 0, +0x34..+0x37 = 0, +0x3C/+0x40/+0x48/+0x4C = 0 */
}

void __attribute__((constructor)) grm_blit_v2(void) {
    g_fd = sc3(5, (int)"/tmp/grblitv4.txt", 0x241, 0644);
    puts_("BOOT "); putx((u32)g_fd); puts_("\n"); commit();
    if (g_fd < 0) return;

    {
        void* hb = dlsym((void*)0, "BMP_Create");
        if (!hb) { puts_("no BMP_Create\n"); commit(); goto out; }
        g_base = ((u32)hb & ~1u) - 0x669690u;
        kv("libobj_base", g_base);
    }

    step("读取 maps");
    {
        int mf = sc3(5, (int)"/proc/self/maps", 0, 0);
        int total = 0;
        if (mf < 0) { puts_("  无法读 maps\n"); commit(); goto out; }
        while (total < MAPS_BUF - 1) {
            int n = sc3(3, mf, (int)(g_maps + total), MAPS_BUF - 1 - total);
            if (n <= 0) break;
            total += n;
        }
        sc3(6, mf, 0, 0);
        g_maps[total] = 0;
        {
            char* p = g_maps;
            while (*p && g_nreg < MAXREG) {
                char* e = p;
                while (*e && *e != '\n') e++;
                char save = *e; *e = 0;
                {
                    const char* q = p;
                    u32 start = hexval(q, &q);
                    if (*q == '-') {
                        q++;
                        u32 end = hexval(q, &q);
                        while (*q == ' ') q++;
                        if (start < end) {
                            g_reg[g_nreg].lo = start;
                            g_reg[g_nreg].hi = end;
                            g_reg[g_nreg].r = (q[0] == 'r');
                            g_reg[g_nreg].w = (q[1] == 'w');
                            g_reg[g_nreg].shared = (q[3] == 's');
                            g_nreg++;
                        }
                    }
                }
                *e = save;
                p = (save ? e + 1 : e);
            }
        }
        kvd("regions", g_nreg);
        kvd("maps_bytes", total);
        if (total >= MAPS_BUF - 1)
            puts_("  !! maps TRUNCATED\n");
        commit();
    }

    /* grm_init（幂等，已初始化则立即返回）*/
    step("GRM init");
    { fn_void0 gi = (fn_void0)((g_base + 0x6509A4u) | 1u); gi(); puts_("  ok\n"); commit(); }

    /* A1/A2 前置（与 grm_blit_once 一致）*/
    step("A1/A2 前置");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { fn_void0 op = (fn_void0)((g_base + 0x668820u) | 1u); op(); }
    puts_("  ok\n"); commit();

    /* 找屏幕位图 */
    step("搜索屏幕位图 640x480");
    u32 SCREEN = find_screen_bmp();
    kv("SCREEN_BMP", SCREEN);
    if (!SCREEN) { puts_("  未找到\n"); commit(); goto out; }
    {
        u32 vt = *(volatile u32*)(SCREEN + 0);
        u32 in = *(volatile u32*)(SCREEN + 4);
        u32 pix = *(volatile u32*)(SCREEN + 8);
        kv("  vt", vt);
        kv("  in", in);
        kv("  pix", pix);
        kv("  in+0 magic", *(volatile u32*)in);
        kv("  fmt", *(volatile u32*)(in + 0x1C));
        kv("  rowBytes", *(volatile u32*)(in + 0x20));
        kv("  off(phys)", *(volatile u32*)(in + 0x24));
        if (!pix) { puts_("  pix 为空\n"); commit(); goto out; }
        /* 完整 dump BitmapIn（0x34 字节），定位 rowBytes=0 的原因 */
        {
            int i;
            puts_("  BitmapIn dump:\n");
            for (i = 0; i < 0x34; i += 4) {
                puts_("    +"); putx((u32)i); puts_(" = "); putx(*(volatile u32*)(in + i));
                puts_("\n"); commit();
            }
        }
        /* 记录原始像素，用于回滚验证 */
        kv("  orig[0]", *(volatile u16*)pix);
        kv("  orig[last]", *(volatile u16*)(pix + 639u * 2u + 479u * 1280u));
    }

    /* 源位图 64x64 fmt=4（8bpp），物理缓冲 64*64=4096 > 1024 */
    step("建源位图 64x64 fmt=4");
    u32 S = 0;
    {
        void* pm = (void*)sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
        kv("  srcpix", (u32)pm);
        if ((int)pm < 0) goto out;
        mzero(pm, 64 * 1024);
        S = make_src((u32)pm, 64, 64);
        kv("  src obj", S);
        if (!S) goto out;
        kv("  src->pix", *(volatile u32*)(S + 8));
        {
            u32 sin = *(volatile u32*)(S + 4);
            kv("  src in", sin);
            kv("  src in+18", *(volatile u16*)(sin + 0x18));
            kv("  src in+1A", *(volatile u16*)(sin + 0x1A));
            kv("  src in+1C fmt", *(volatile u32*)(sin + 0x1C));
            kv("  src in+20 rowBytes", *(volatile u32*)(sin + 0x20));
            kv("  src in+24 phys", *(volatile u32*)(sin + 0x24));
        }
        /* ★ create() 会重新分配/接管内存，像素必须在 create 之后写。
         *   实测：create 之前写的 0x55 被覆盖成了 0xa8。 */
        {
            fn_lock   lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
            fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
            void* px = 0;
            u32 sp = *(volatile u32*)(S + 8);
            int r = lk((void*)S, 0, &px);
            kvd("  lock ret", r);
            kv("  lock out(bytes)", (u32)px);
            kv("  src->pix", sp);
            if (sp) {
                volatile u8* p = (volatile u8*)sp;
                int i;
                for (i = 0; i < 64 * 64; i++) p[i] = 0x55;
                puts_("  wrote 0x55 x4096\n"); commit();
            }
            ul((void*)S);
            if (sp) {
                volatile u8* p = (volatile u8*)sp;
                puts_("  after: pix[0]="); putx(p[0]);
                puts_(" [1]="); putx(p[1]);
                puts_(" [4095]="); putx(p[4095]);
                puts_("\n"); commit();
            }
        }
    }

    /* 单次 blit */
    step("gpermRectblit x1 (mode=1, dx=0, dy=0)");
    {
        fn_blit blit = (fn_blit)((g_base + 0x64EBD2u) | 1u);
        set_params(S, SCREEN, 1, 64, 64, 0, 0);
        int r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  blit ret", r);
    }

    /* 立即读回 */
    step("读回屏幕像素");
    {
        u32 pix = *(volatile u32*)(SCREEN + 8);
        volatile u8* p = (volatile u8*)pix;
        puts_("  [0]="); putx(p[0]);
        puts_(" [1]="); putx(p[1]);
        puts_(" [2]="); putx(p[2]);
        puts_(" [3]="); putx(p[3]);
        puts_("\n"); commit();
        puts_("  [63*64+63]="); putx(p[63 * 64 + 63]);
        puts_(" [64*64]="); putx(p[64 * 64]);
        puts_("\n"); commit();
        puts_(p[0] == 0x55 ? "  ★ 屏幕像素已变(单次)!\n" : "  单次未变，等 400ms 再看\n");
        commit();
    }

    /* 等待后复验一次（命令可能异步）*/
    {
        struct { int s, us; } ts;
        ts.s = 0; ts.us = 400000;
        sc3(162, (int)&ts, 0, 0);       /* nanosleep */
        step("400ms 后复验");
        u32 pix = *(volatile u32*)(SCREEN + 8);
        volatile u8* p = (volatile u8*)pix;
        puts_("  [0]="); putx(p[0]);
        puts_(" [1]="); putx(p[1]);
        puts_("\n"); commit();
        puts_(p[0] == 0x55 ? "  ★ 屏幕像素已变(400ms)!\n" : "  仍未变\n");
        commit();
    }

out:
    puts_("GRM_BLITV2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
