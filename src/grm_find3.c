/*
 * grm_find3.c —— 安全版 v2：
 *   1. 先完整解析 /proc/self/maps，把可读区间存成数组
 *   2. 扫描时，p 和 in 都必须落在某个可读区间内才读取
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;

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

static int  g_fd = -1;
static char g_buf[16384];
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

#define BMP_MAGIC 0x00ABCDEFu
#define MAPS_BUF  (64 * 1024)
#define MAXREG    128

static char g_maps[MAPS_BUF] __attribute__((aligned(4)));

typedef struct { u32 lo, hi; int rw; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;
static int    g_hits = 0;
static u32    g_found[16];
static int    g_nfound = 0;

static u32 hexval(const char* s, const char** endp) {
    u32 v = 0;
    while (*s) {
        char c = *s; u32 d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = v * 16 + d; s++;
    }
    *endp = s;
    return v;
}

/* 判断 addr 是否在可读区间内（且整个 4 字节都安全） */
static int in_region(u32 addr, int need_rw) {
    int i;
    for (i = 0; i < g_nreg; i++) {
        if (addr >= g_reg[i].lo && addr + 4 <= g_reg[i].hi) {
            if (!need_rw || g_reg[i].rw) return 1;
        }
    }
    return 0;
}

static void scan_region(u32 lo, u32 hi) {
    u32 p;
    for (p = (lo + 3u) & ~3u; p + 8 < hi; p += 4) {
        u32 in;

        /* ★ 先确认 p+4 和 p+8 都在可读区内（p 本身已在区内） */
        if (!in_region(p + 4, 0)) continue;

        in = *(volatile u32*)(p + 4);
        if (in < 0x04000000u || in >= 0x20000000u) continue;
        if (in & 3) continue;

        /* ★ 关键：in 也必须落在已解析的可读区内 */
        if (!in_region(in, 0)) continue;

        if (*(volatile u32*)in != BMP_MAGIC) continue;

        g_hits++;
        if (g_nfound < 16) g_found[g_nfound++] = p;
        puts_("  [HIT] bmp="); putx(p);
        puts_(" in="); putx(in);
        puts_(" vt="); putx(*(volatile u32*)(p + 0));
        puts_(" pix="); putx(*(volatile u32*)(p + 8));
        puts_(" sp="); putx(*(volatile u32*)(p + 0x0C));
        puts_("\n        w="); putd((int)(*(volatile u16*)(in + 8)));
        puts_(" h="); putd((int)(*(volatile u16*)(in + 0x0A)));
        puts_(" fmt="); putd((int)(*(volatile u32*)(in + 0x1C)));
        puts_(" stride="); putd((int)(*(volatile u16*)(in + 0x18)));
        puts_(" off="); putx(*(volatile u32*)(in + 0x24));
        puts_("\n"); commit();
        if (g_hits >= 40) return;
    }
}

void __attribute__((constructor)) grm_find3(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grfind3.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    kv("BMP_MAGIC", BMP_MAGIC);

    int mf = sc3(5, (int)"/proc/self/maps", 0, 0);
    if (mf < 0) { puts_("no maps\n"); commit(); goto out; }
    int total = 0;
    while (total < MAPS_BUF - 1) {
        int n = sc3(3, mf, (int)(g_maps + total), MAPS_BUF - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    sc3(6, mf, 0, 0);
    g_maps[total] = 0;
    kvd("maps_bytes", total);

    /* 解析所有区间 */
    {
        char* p = g_maps;
        int lines = 0;
        while (*p && lines < 500) {
            char* e = p;
            while (*e && *e != '\n') e++;
            char save = *e; *e = 0;

            const char* q = p;
            u32 start = hexval(q, &q);
            if (*q == '-') {
                q++;
                u32 end = hexval(q, &q);
                while (*q == ' ') q++;
                int r = (q[0] == 'r');
                int w = (q[1] == 'w');
                if (r && g_nreg < MAXREG) {
                    g_reg[g_nreg].lo = start;
                    g_reg[g_nreg].hi = end;
                    g_reg[g_nreg].rw = w;
                    g_nreg++;
                }
            }
            *e = save;
            p = (save ? e + 1 : e);
            lines++;
        }
        kvd("regions", g_nreg);
    }

    /* 扫描 libObj 的堆区（0x04000000..0x30000000，只在已映射区间内） */
    {
        int i;
        for (i = 0; i < g_nreg; i++) {
            u32 lo = g_reg[i].lo, hi = g_reg[i].hi;
            if (lo < 0x04000000u || lo >= 0x20000000u) continue;
            /* 跳过 libObj 自身代码/数据，只扫堆 */
            if (lo >= 0x06000000u && hi <= 0x08000000u) continue;
            puts_("SCAN "); putx(lo); puts_("-"); putx(hi);
            puts_(g_reg[i].rw ? " rw\n" : " r\n");
            commit();
            scan_region(lo, hi);
        }
    }

    kvd("total_hits", g_hits);
    puts_("found: ");
    {
        int i;
        for (i = 0; i < g_nfound; i++) { putx(g_found[i]); puts_(" "); }
    }
    puts_("\n"); commit();

out:
    puts_("GRM_FIND3 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
