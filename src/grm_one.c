/*
 * grm_one.c —— 只做 1 次 blit，参数由 head 字节决定，供人眼验证
 *
 * 用法：写入 /tmp_bt/grm_one.cfg 16 字节作为配置（可选）：
 *   cfg[0] = mode (1 或 2)，默认 1
 *   cfg[1] = dstCropX 低字节；cfg[2] = dstCropY
 * 若无 cfg 文件，用默认：mode=1, dst=(0,0), 矩形 64x64 全屏域
 *
 * 关键：只 blit 1 次，绝不循环（§220.6 证明非法字段会导致崩溃）。
 *
 * 源位图：64x64 fmt=4（8bpp），填 0x55 = 中灰
 * 目标：UI 真实屏幕位图（§218：w=640 h=480 off=0x22A80000）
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

extern void* dlsym(void* h, const char* s);

typedef void* (*fn_ctor)(void* self, s16 w, s16 h, int fmt, int yuv, int sort, int start);
typedef int   (*fn_create)(void* self, u32 phys, s16 stride, void* rect);
typedef int   (*fn_lock)(void* bmp, int tmo, void** out);
typedef int   (*fn_unlock)(void* bmp);
typedef int   (*fn_blit)(void* a0, void* a1, void* params, void* a3);
typedef void  (*fn_void0)(void);

#define MAPS_BUF  (64 * 1024)
#define MAXREG    1100
#define MAX_MAGIC 96

static char g_maps[MAPS_BUF] __attribute__((aligned(8)));
typedef struct { u32 lo, hi; u8 r, w, shared; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;
static u32    g_magic[MAX_MAGIC];
static int    g_nmagic = 0;

static u8 g_params[192] __attribute__((aligned(16)));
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
    { fn_ctor c = (fn_ctor)((g_base + 0x668014u) | 1u); c((void*)obj, (s16)w, (s16)h, 4, 0, 0, 0); }
    {
        u32 in = *(volatile u32*)(obj + 4);
        if (!in) return 0;
        *(volatile u16*)(in + 0x18) = (u16)w;
        *(volatile u16*)(in + 0x1A) = (u16)h;
        *(volatile u32*)(in + 0x20) = (u32)w;
    }
    {
        fn_create cr = (fn_create)((g_base + 0x66833Cu) | 1u);
        if (cr((void*)obj, phys, (s16)w, 0) != 0) return 0;
    }
    return obj;
}

#define W 64
#define H 64

void __attribute__((constructor)) grm_one(void) {
    int mode = 1, dcx = 0, dcy = 0;
    int r;
    u32 SCREEN, pix, S, sp;

    g_fd = sc3(5, (int)"/tmp/grone.txt", 0x241, 0644);
    puts_("BOOT "); putx((u32)g_fd); puts_("\n"); commit();
    if (g_fd < 0) return;

    /* 读配置（可选） */
    {
        int cf = sc3(5, (int)"/tmp_bt/grm_one.cfg", 0, 0);
        if (cf >= 0) {
            u8 c[16];
            int n = sc3(3, cf, (int)c, 16);
            sc3(6, cf, 0, 0);
            if (n >= 3) { mode = c[0]; dcx = c[1]; dcy = c[2]; }
            puts_("cfg read n="); putd(n); puts_("\n"); commit();
        }
    }
    puts_("mode="); putd(mode); puts_(" dcx="); putd(dcx); puts_(" dcy="); putd(dcy); puts_("\n"); commit();

    {
        void* hb = dlsym((void*)0, "BMP_Create");
        if (!hb) { puts_("no BMP_Create\n"); commit(); goto out; }
        g_base = ((u32)hb & ~1u) - 0x669690u;
        kv("base", g_base);
    }
    {
        int mf = sc3(5, (int)"/proc/self/maps", 0, 0);
        int total = 0;
        if (mf < 0) goto out;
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
                    u32 st = hexval(q, &q);
                    if (*q == '-') {
                        q++;
                        u32 en = hexval(q, &q);
                        while (*q == ' ') q++;
                        if (st < en) {
                            g_reg[g_nreg].lo = st; g_reg[g_nreg].hi = en;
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
        kvd("regions", g_nreg); kvd("maps_bytes", total);
    }

    { fn_void0 gi = (fn_void0)((g_base + 0x6509A4u) | 1u); gi(); }
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { fn_void0 op = (fn_void0)((g_base + 0x668820u) | 1u); op(); }

    SCREEN = find_screen_bmp();
    kv("SCREEN", SCREEN);
    if (!SCREEN) goto out;
    pix = *(volatile u32*)(SCREEN + 8);
    kv("pix", pix);

    {   /* 源位图 */
        void* pm = (void*)sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
        if ((int)pm < 0) goto out;
        mzero(pm, 64 * 1024);
        S = make_src((u32)pm, W, H);
        kv("src", S);
        if (!S) goto out;
        sp = *(volatile u32*)(S + 8);
        kv("src->pix", sp);
        {
            fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
            fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
            void* o = 0;
            lk((void*)S, 0, &o);
            if (sp) { volatile u8* p = (volatile u8*)sp; int i; for (i = 0; i < W * H; i++) p[i] = 0x55; }
            ul((void*)S);
            puts_("src pix0="); putx(sp ? ((volatile u8*)sp)[0] : 0xDEAD); puts_("\n"); commit();
        }
    }

    /* 填参数（docs/19 §0） */
    mzero(g_params, 192);
    *(volatile u32*)(g_params + 0x00) = S;
    *(volatile u32*)(g_params + 0x0C) = SCREEN;
    *(volatile u16*)(g_params + 0x18) = (u16)dcx;
    *(volatile u16*)(g_params + 0x1A) = (u16)dcy;
    *(volatile u32*)(g_params + 0x20) = (u32)mode;
    *(volatile u16*)(g_params + 0x26) = 0;
    *(volatile u16*)(g_params + 0x28) = 0;
    *(volatile u16*)(g_params + 0x2A) = W;
    *(volatile u16*)(g_params + 0x2C) = H;
    *(volatile u16*)(g_params + 0x2E) = 0;

    /* ============================================================
     * 实验顺序（关键！）：
     *   1. 先在 (0,0) 写红色标记 —— 人眼可确认坐标对齐
     *   2. 再跑 GRM blit（mode/mask 由 cfg 控制，源=64x64 中灰 0x55）
     *   3. 若 GRM 生效，红色会被中灰覆盖 → 人能看出来
     * ============================================================ */
    {
        fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
        fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
        void* o = 0;
        int r2 = lk((void*)SCREEN, 0, &o);
        kvd("dst lock ret", r2);
        kv("dst lock out", (u32)o);
        if (pix) {
            volatile u8* p = (volatile u8*)pix;
            int y, x;
            for (y = 0; y < 64; y++)
                for (x = 0; x < 64; x++)
                    *(volatile u16*)(p + y * 1280 + x * 2) = 0xF800;  /* red */
            puts_("red marker at (0,0) written\n"); commit();
        }
        ul((void*)SCREEN);
    }

    puts_("blitting ONCE...\n"); commit();
    r = ((fn_blit)((g_base + 0x64EBD2u) | 1u))((void*)0, (void*)0, g_params, (void*)0);
    kvd("blit ret", r);

    {   /* 400ms 后读回（仅供参考，§220.5 说明读回不可靠） */
        struct { int s, us; } ts;
        ts.s = 0; ts.us = 400000;
        sc3(162, (int)&ts, 0, 0);
        puts_("pix[0]="); putx(((volatile u8*)pix)[0]);
        puts_(" pix[1]="); putx(((volatile u8*)pix)[1]);
        puts_("\n"); commit();
    }

out:
    puts_("GRM_ONE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
