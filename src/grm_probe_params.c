/*
 * grm_probe_params.c —— 系统化探测 DMP_2D_RectBlitParams 的正确取值
 *
 * 背景（docs/19）：结构布局已确定，但 v4 实测 blit ret=0 且屏幕未变。
 * 需要试出 +0x26..+0x2E 这组 rect 的正确语义。
 *
 * 设计：
 *   - 只创建 1 个源位图（64x64 fmt=4，全 0x55）
 *   - 只找 1 次屏幕位图
 *   - 依次尝试 N 种参数组合，每种之间 sleep 250ms（避免队列溢出）
 *   - 每次之后读屏幕 [0] 判断是否变成 0x55
 *   - 一旦某组生效，立刻记为 WINNER 并停止后续组合
 *
 * 安全：
 *   - 最多 8 次 blit
 *   - 每次之间 250ms
 *   - 屏幕原始像素已记录，可用 fb_restore 恢复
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
typedef void  (*fn_void0)(void);

#define MAPS_BUF  (64 * 1024)
#define MAXREG    1000
#define MAX_MAGIC 96

static char g_maps[MAPS_BUF] __attribute__((aligned(8)));
typedef struct { u32 lo, hi; u8 r, w, shared; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;
static u32    g_magic[MAX_MAGIC];
static int    g_nmagic = 0;

static u8 g_params[192] __attribute__((aligned(16)));
static u32 g_base = 0;

static void sleep_ms(int ms) {
    struct { int s, us; } ts;
    ts.s = ms / 1000; ts.us = (ms % 1000) * 1000;
    sc3(162, (int)&ts, 0, 0);
}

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

/* 参数组合描述 */
typedef struct {
    const char* name;
    u16 srcX, srcY, srcW, srcH;   /* +0x26..+0x2C */
    u16 dstX;                     /* +0x2E */
    u16 cropSX, cropSY;           /* +0x10, +0x12 */
    u16 cropDX, cropDY;           /* +0x18, +0x1A */
    u32 mode;                     /* +0x20 */
} Try;

static const Try g_tries[] = {
    /* 0: 我们原来的填法（已知无效） */
    { "A 26=0 28=0 2A=64 2C=64 2E=0 mode1",
      0, 0, 64, 64, 0, 0, 0, 0, 0, 1 },
    /* 1: 矩形当作 x,y,w,h 放到 26,28,2A,2C，但 dstX 用 64 表示 x+w 形式 */
    { "B 26=0 28=0 2A=64 2C=64 2E=64 mode1",
      0, 0, 64, 64, 64, 0, 0, 0, 0, 1 },
    /* 2: 整段填 64（不要 0） */
    { "C 26=64 28=64 2A=0 2C=0 2E=0 mode1",
      64, 64, 0, 0, 0, 0, 0, 0, 0, 1 },
    /* 3: mode=2 */
    { "D 同A但 mode=2",
      0, 0, 64, 64, 0, 0, 0, 0, 0, 2 },
    /* 4: 用 +0x10/+0x18 传尺寸（把 offset 当尺寸） */
    { "E 10=0 12=0 18=64 1A=64 其余0 mode1",
      0, 0, 0, 0, 0, 0, 0, 64, 64, 1 },
    /* 5: 两处都填 */
    { "F 10=0 12=0 18=64 1A=64 + A mode1",
      0, 0, 64, 64, 0, 0, 0, 64, 64, 1 },
    /* 6: alphaMode=1，flags30 bit8 */
    { "G A + 30=0x100",
      0, 0, 64, 64, 0, 0, 0, 0, 0, 1 },
    /* 7: dst 矩形为整屏 */
    { "H 26=0 28=0 2A=640 2C=480 2E=0 mode1",
      0, 0, 640, 480, 0, 0, 0, 0, 0, 1 },
};

#define NTRY (int)(sizeof(g_tries)/sizeof(g_tries[0]))

static void fill_params(const Try* t, u32 src, u32 dst) {
    mzero(g_params, 192);
    *(volatile u32*)(g_params + 0x00) = src;
    *(volatile u32*)(g_params + 0x0C) = dst;
    *(volatile u16*)(g_params + 0x10) = t->cropSX;
    *(volatile u16*)(g_params + 0x12) = t->cropSY;
    *(volatile u16*)(g_params + 0x18) = t->cropDX;
    *(volatile u16*)(g_params + 0x1A) = t->cropDY;
    *(volatile u32*)(g_params + 0x20) = t->mode;
    *(volatile u16*)(g_params + 0x26) = t->srcX;
    *(volatile u16*)(g_params + 0x28) = t->srcY;
    *(volatile u16*)(g_params + 0x2A) = t->srcW;
    *(volatile u16*)(g_params + 0x2C) = t->srcH;
    *(volatile u16*)(g_params + 0x2E) = t->dstX;
}

void __attribute__((constructor)) grm_probe_params(void) {
    g_fd = sc3(5, (int)"/tmp/grprobe.txt", 0x241, 0644);
    puts_("BOOT "); putx((u32)g_fd); puts_("\n"); commit();
    if (g_fd < 0) return;

    {
        void* hb = dlsym((void*)0, "BMP_Create");
        if (!hb) { puts_("no BMP_Create\n"); commit(); goto out; }
        g_base = ((u32)hb & ~1u) - 0x669690u;
        kv("libobj_base", g_base);
    }

    /* maps */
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
    puts_("init ok\n"); commit();

    u32 SCREEN = find_screen_bmp();
    kv("SCREEN", SCREEN);
    if (!SCREEN) goto out;
    u32 pix = *(volatile u32*)(SCREEN + 8);
    kv("screen pix", pix);
    if (!pix) goto out;
    puts_("screen[0] before="); putx(((volatile u8*)pix)[0]); puts_("\n"); commit();

    /* 源位图 */
    u32 S = 0;
    {
        void* pm = (void*)sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
        if ((int)pm < 0) goto out;
        mzero(pm, 64 * 1024);
        S = make_src((u32)pm, 64, 64);
        kv("src", S);
        if (!S) goto out;
        {
            fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
            fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
            void* o = 0;
            u32 sp = *(volatile u32*)(S + 8);
            lk((void*)S, 0, &o);
            if (sp) { volatile u8* p = (volatile u8*)sp; int i; for (i = 0; i < 4096; i++) p[i] = 0x55; }
            ul((void*)S);
            kv("src pix0", sp ? ((volatile u8*)sp)[0] : 0xDEAD);
        }
    }

    fn_blit blit = (fn_blit)((g_base + 0x64EBD2u) | 1u);
    int winner = -1;
    int i;
    for (i = 0; i < NTRY; i++) {
        int r;
        u8 v;
        puts_("--- try "); putd(i); puts_(": "); puts_(g_tries[i].name); puts_("\n"); commit();
        fill_params(&g_tries[i], S, SCREEN);
        r = blit((void*)0, (void*)0, g_params, (void*)0);
        kvd("  ret", r);
        sleep_ms(250);
        v = ((volatile u8*)pix)[0];
        puts_("  screen[0]="); putx(v);
        puts_("\n"); commit();
        if (v == 0x55) {
            puts_("  *** WINNER ***\n"); commit();
            winner = i;
            break;
        }
    }

    kvd("winner", winner);
    /* 最终再看一次屏幕 */
    {
        u8 a = ((volatile u8*)pix)[0];
        u8 b = ((volatile u8*)pix)[1];
        u8 c = ((volatile u8*)pix)[63 * 64 + 63];
        puts_("final screen[0]="); putx(a);
        puts_(" [1]="); putx(b);
        puts_(" [63*64+63]="); putx(c);
        puts_("\n"); commit();
    }

out:
    puts_("GRM_PROBE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
