/*
 * grm_flush.c —— GRM blit + grm_res() 冲刷队列
 *
 * ★ 关键发现（§222）：
 *   grm_init 只构造了队列对象，**没有**创建消费线程。
 *   真正把队列里的命令推给 GPERM 硬件的是导出的 **grm_res()**（0x650C40）：
 *
 *   grm_res():
 *       650c42  movs r0,#3 ; movs r1,#0 ; bl 0x650852   ; 阶段 0
 *       650c74  movs r0,#3 ; movs r1,#1 ; bl 0x650852   ; 阶段 1
 *       650c7e  bl 0x64E638(queue, 0)                   ; ★ 弹出一条 cmd
 *       650c96  movs r1,#2 ; bl 0x650852                ; 阶段 2
 *       650c9e  bl 0x6BD2BC                             ;   GPERM 提交
 *       650caa  bl 0x74CDF0
 *       650cb6  bl 0x650874
 *       650cbe  bl 0x64E638(queue, 1)                   ; ★ 再弹一条
 *       650cca  movs r1,#6 ; bl 0x650852                ; 阶段 6
 *
 *   也就是说：**gpermRectblit 只入队，必须再调用 grm_res() 才会真正提交。**
 *   之前所有测试都只调了 gpermRectblit，从没调 grm_res —— 这就是根因！
 *
 * 本版：
 *   1. grm_init
 *   2. 找屏幕位图、建源位图（64x64 fmt=4 全 0x55）
 *   3. gpermRectblit 一次
 *   4. **grm_res() 冲刷**                         ← 新增
 *   5. 读目标像素 + 写可见标记（≤7 秒，避免看门狗）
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
            if (*(volatile u32*)p == 0x00ABCDEFu && g_nmagic < MAX_MAGIC) g_magic[g_nmagic++] = p;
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
                    if (*(volatile u16*)(in + 8) == 640 && *(volatile u16*)(in + 0x0A) == 480) return q;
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
#define TX 320
#define TY 200

void __attribute__((constructor)) grm_flush(void) {
    int mode = 1;
    u32 SCREEN, pix, S, sp;
    struct { int s, us; } ts;

    g_fd = sc3(5, (int)"/tmp/grflush.txt", 0x241, 0644);
    puts_("BOOT "); putx((u32)g_fd); puts_("\n"); commit();
    if (g_fd < 0) return;

    {
        int cf = sc3(5, (int)"/tmp_bt/grm_one.cfg", 0, 0);
        if (cf >= 0) { u8 c[16]; int n = sc3(3, cf, (int)c, 16); sc3(6, cf, 0, 0); if (n >= 1) mode = c[0]; }
    }
    kvd("mode", mode);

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
        kvd("regions", g_nreg);
    }

    { fn_void0 f = (fn_void0)((g_base + 0x6509A4u) | 1u); f(); puts_("grm_init ok\n"); commit(); }
    { static u32 tmp[8]; typedef void (*fn_vt)(u32*); ((fn_vt)((g_base + 0x668804u) | 1u))(tmp); }
    { fn_void0 f = (fn_void0)((g_base + 0x668820u) | 1u); f(); }

    SCREEN = find_screen_bmp();
    kv("SCREEN", SCREEN);
    if (!SCREEN) goto out;
    pix = *(volatile u32*)(SCREEN + 8);
    kv("pix", pix);
    if (!pix) goto out;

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
            if (sp) { volatile u8* p = (volatile u8*)sp; int k; for (k = 0; k < W * H; k++) p[k] = 0x55; }
            ul((void*)S);
            puts_("src[0]="); putx(sp ? ((volatile u8*)sp)[0] : 0xDEAD); puts_("\n"); commit();
        }
    }

    mzero(g_params, 192);
    *(volatile u32*)(g_params + 0x00) = S;
    *(volatile u32*)(g_params + 0x0C) = SCREEN;
    *(volatile u16*)(g_params + 0x18) = (u16)TX;
    *(volatile u16*)(g_params + 0x1A) = (u16)TY;
    *(volatile u32*)(g_params + 0x20) = (u32)mode;
    *(volatile u16*)(g_params + 0x26) = 0;
    *(volatile u16*)(g_params + 0x28) = 0;
    *(volatile u16*)(g_params + 0x2A) = W;
    *(volatile u16*)(g_params + 0x2C) = H;
    *(volatile u16*)(g_params + 0x2E) = 0;

    {
        u32 off = (u32)TY * 1280u + (u32)TX * 2u;
        volatile u8* p = (volatile u8*)pix;
        puts_("before: dst[0]="); putx(p[off]); puts_(" dst[1]="); putx(p[off+1]); puts_("\n"); commit();
    }

    puts_(">>> gpermRectblit\n"); commit();
    kvd("  ret", ((fn_blit)((g_base + 0x64EBD2u) | 1u))((void*)0, (void*)0, g_params, (void*)0));

    /* ★★★ 关键：冲刷队列 ★★★ */
    puts_(">>> grm_res() FLUSH\n"); commit();
    { fn_void0 fr = (fn_void0)((g_base + 0x650C40u) | 1u); fr(); }
    puts_("  flush done\n"); commit();

    ts.s = 0; ts.us = 300000; sc3(162, (int)&ts, 0, 0);

    {
        u32 off = (u32)TY * 1280u + (u32)TX * 2u;
        volatile u8* p = (volatile u8*)pix;
        puts_("after : dst[0]="); putx(p[off]); puts_(" dst[1]="); putx(p[off+1]);
        puts_(" [63*1280+63*2]="); putx(p[off + 63*1280 + 126]);
        puts_("\n"); commit();
        if (p[off] == 0x55 && p[off+1] == 0x55)
            puts_("  *** GRM BLIT WORKED! ***\n");
        else
            puts_("  still not written\n");
        commit();
    }

    /* 最后：持续 6 秒画一个「GRM 目标区域」的框，方便人眼定位 */
    puts_(">>> hold 6s frame\n"); commit();
    {
        volatile u8* p = (volatile u8*)pix;
        int n;
        for (n = 0; n < 150; n++) {
            int x, y;
            for (y = TY - 2; y < TY + H + 2; y++)
                for (x = TX - 2; x < TX + W + 2; x++)
                    *(volatile u16*)(p + y * 1280 + x * 2) =
                        (x < TX || x >= TX + W || y < TY || y >= TY + H) ? 0xFFE0 : 0x07E0;
            ts.s = 0; ts.us = 40000;
            sc3(162, (int)&ts, 0, 0);
        }
    }

out:
    puts_("GRM_FLUSH end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}

