/*
 * grm_blit_once.c —— 单次 blit 到真实屏幕位图（避免队列溢出）
 *
 * §218 发现：
 *   屏幕位图 = 0x00071F00（w=640 h=480 fmt=1 stride=640 off=0x22A80000 pix=0x0E47A000）
 *   首次 blit ret=0 成功，但连续 300 次导致 SIGABRT（队列溢出/资源耗尽）
 *
 * 本版：
 *   1. 运行时搜索屏幕位图（不硬编码地址，提高稳定性）
 *   2. 只 blit 少量次数（先 1 次，再 5 次）
 *   3. 每次之间用 nanosleep 等待
 *   4. 验证屏幕像素变化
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

#define MAPS_BUF  (32 * 1024)
#define MAXREG    192
#define MAX_MAGIC 64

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

/* 搜索屏幕位图：w==640 && h==480 && off 落在 0x22A80000 */
static u32 find_screen_bmp(void) {
    int i, k;
    /* 第一遍：收集 magic */
    for (i = 0; i < g_nreg && g_nmagic < MAX_MAGIC; i++) {
        u32 lo = g_reg[i].lo, hi = g_reg[i].hi, p;
        if (!g_reg[i].r || !g_reg[i].w || g_reg[i].shared) continue;
        if (hi - lo < 0x1000) continue;
        if (hi - lo > 4u * 1024u * 1024u) hi = lo + 4u * 1024u * 1024u;
        for (p = (lo + 3u) & ~3u; p + 4 <= hi; p += 4) {
            if (!safe_r(p, 4)) break;
            if (*(volatile u32*)p == 0x00ABCDEFu) {
                if (g_nmagic < MAX_MAGIC) g_magic[g_nmagic++] = p;
            }
        }
    }
    kvd("magic_count", g_nmagic);

    /* 第二遍：找 bmp 使 bmp+4 == magic，且 in+8 的 w/h 匹配 */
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
                    if (*(volatile u16*)(in + 8) == 640 && *(volatile u16*)(in + 0x0A) == 480) {
                        return q;
                    }
                    break;
                }
            }
        }
    }
    return 0;
}

void __attribute__((constructor)) grm_blit_once(void) {
    g_fd = sc3(5, (int)"/tmp/grblitonce.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    g_base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", g_base);

    step("A1/A2 前置");
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { typedef void (*fn_open)(void); ((fn_open)((g_base + 0x668820u) | 1u))(); }
    puts_("  OK\n"); commit();

    /* 找屏幕位图 */
    step("搜索屏幕位图 (640x480)");
    {
        int mf = sc3(5, (int)"/proc/self/maps", 0, 0);
        if (mf < 0) { puts_("  无法读 maps\n"); commit(); goto out; }
        int total = 0;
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
                *e = save;
                p = (save ? e + 1 : e);
            }
        }
        kvd("regions", g_nreg);
    }

    u32 SCREEN = find_screen_bmp();
    kv("SCREEN_BMP", SCREEN);
    if (!SCREEN) { puts_("  未找到屏幕位图\n"); commit(); goto out; }
    {
        u32 in = *(volatile u32*)(SCREEN + 4);
        kv("  pix", *(volatile u32*)(SCREEN + 8));
        kv("  off", *(volatile u32*)(in + 0x24));
    }

    /* 源位图 64x64 红色 */
    step("创建源位图 64x64 fmt=1 (红色)");
    {
        int pm = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
        kv("  srcpix", (u32)pm);
        if ((int)pm < 0) goto out;
        mzero((void*)pm, 64 * 1024);

        u32 obj = sc6(192, 0, 8192, 3, 0x22, -1, 0);
        kv("  srcobj", obj);
        if ((int)obj < 0) goto out;
        mzero((void*)obj, 8192);

        {
            fn_ctor c = (fn_ctor)((g_base + 0x668014u) | 1u);
            c((void*)obj, 64, 64, 4, 0, 0, 0);
        }
        {
            u32 in = *(volatile u32*)(obj + 4);
            *(volatile u16*)(in + 0x18) = 64;
            *(volatile u16*)(in + 0x1A) = 64;
            *(volatile u32*)(in + 0x20) = 64;
        }
        {
            fn_create cr = (fn_create)((g_base + 0x66833Cu) | 1u);
            int r = cr((void*)obj, (u32)pm, 64, 0);
            kvd("  create ret", r);
            if (r != 0) goto out;
        }
        {
            fn_lock lk = (fn_lock)((g_base + 0x6684BCu) | 1u);
            fn_unlock ul = (fn_unlock)((g_base + 0x667ED8u) | 1u);
            void* px = 0;
            lk((void*)obj, 0, &px);
            if (px) {
                volatile u8* p = (volatile u8*)px;
                int i;
                for (i = 0; i < 64 * 64; i++) p[i] = 0x55;
            }
            ul((void*)obj);
            puts_("  已填 0x55\n"); commit();
        }

        /* 只 blit 一次 */
        step("blit 1 次");
        mzero(g_params, 128);
        *(volatile u32*)(g_params + 0x00) = obj;
        *(volatile u32*)(g_params + 0x0C) = SCREEN;
        *(volatile u16*)(g_params + 0x18) = 0;
        *(volatile u16*)(g_params + 0x1A) = 0;
        *(volatile u32*)(g_params + 0x20) = 1;
        *(volatile u16*)(g_params + 0x26) = 64;
        *(volatile u16*)(g_params + 0x28) = 64;
        *(volatile u16*)(g_params + 0x2A) = 64;
        *(volatile u16*)(g_params + 0x2C) = 64;
        *(volatile u16*)(g_params + 0x2E) = 64;

        {
            fn_blit blit = (fn_blit)((g_base + 0x64EBD2u) | 1u);
            int r = blit((void*)0, (void*)0, g_params, (void*)0);
            kvd("  blit ret", r);
        }

        /* 验证屏幕像素 */
        step("验证屏幕像素");
        {
            u32 pix = *(volatile u32*)(SCREEN + 8);
            kv("  pix addr", pix);
            if (pix) {
                volatile u8* p = (volatile u8*)pix;
                puts_("  [0]="); putx(p[0]);
                puts_(" [1]="); putx(p[1]);
                puts_(" [63]="); putx(p[63]);
                puts_(" [64]="); putx(p[64]);
                puts_(" [63*1280+63]="); putx(p[63 * 1280 + 63]);
                puts_("\n"); commit();
                puts_(p[0] == 0x55 ? "  ★ 屏幕像素已变！\n" : "  (未变)\n");
                commit();
            }
        }
    }

out:
    puts_("GRM_BLITONCE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
