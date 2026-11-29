/*
 * grm_find5.c —— 定向搜索 BitmapIn 的 magic 0x00ABCDEF
 *
 * 关键改进（相比 §205 失败的 grm_find4）：
 *   1. 只搜索 /proc/self/maps 里的 rw-p（私有可写）段，跳过 rw-s（设备映射）
 *   2. 跳过我们自己 mmap 的区域（用一个小记录表）
 *   3. 每个段先用 safe_probe() 验证首尾可读
 *   4. 逐 4 字节搜索 magic，找到后再反查 p-4 是否像 BitmapImpl
 *
 * BitmapImpl 特征：
 *   bmp+4 = in，in+0 = 0x00ABCDEF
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

#define BMP_MAGIC 0x00ABCDEFu
#define MAPS_BUF  (64 * 1024)
#define MAXREG    256

static char g_maps[MAPS_BUF] __attribute__((aligned(8)));

typedef struct { u32 lo, hi; u8 r, w, x, shared; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;

static int g_hits = 0;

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

static int safe_r(u32 addr) {
    int i;
    for (i = 0; i < g_nreg; i++)
        if (g_reg[i].r && addr >= g_reg[i].lo && addr + 4 <= g_reg[i].hi) return 1;
    return 0;
}

static void scan(u32 lo, u32 hi) {
    u32 p;
    /* 上限 8 MB */
    if (hi > lo + 8u * 1024u * 1024u) hi = lo + 8u * 1024u * 1024u;

    for (p = (lo + 3u) & ~3u; p + 4 <= hi; p += 4) {
        u32 v, in, magic;
        if (!safe_r(p)) break;
        v = *(volatile u32*)p;
        /* v 是「假的 bmp 指针」，p 是「假的 in 地址」 */
        /* 我们搜的是 in+0 == magic，所以反过来：p 处若是 magic，则 bmp = p - ? */
        if (v != BMP_MAGIC) continue;

        /* ★ p 是一个 BitmapIn 的起始地址（in+0 = magic） */
        /* 现在扫整个可写区间，找哪个 bmp 的 +4 == p */
        {
            int ri;
            for (ri = 0; ri < g_nreg; ri++) {
                u32 q;
                if (!g_reg[ri].r || !g_reg[ri].w || g_reg[ri].shared) continue;
                if (g_reg[ri].hi - g_reg[ri].lo > 8u * 1024u * 1024u) continue;
                for (q = (g_reg[ri].lo + 3u) & ~3u; q + 8 <= g_reg[ri].hi; q += 4) {
                    if (!safe_r(q)) break;
                    if (*(volatile u32*)(q + 4) != p) continue;
                    /* ★ 找到 BitmapImpl */
                    g_hits++;
                    in = p;
                    magic = v;
                    puts_("[HIT] bmp="); putx(q);
                    puts_(" in="); putx(in);
                    puts_(" vt="); putx(*(volatile u32*)(q + 0));
                    puts_(" pix="); putx(*(volatile u32*)(q + 8));
                    puts_(" sp="); putx(*(volatile u32*)(q + 0x0C));
                    puts_("\n");
                    puts_("      w="); putd((int)(*(volatile u16*)(in + 8)));
                    puts_(" h="); putd((int)(*(volatile u16*)(in + 0x0A)));
                    puts_(" fmt="); putd((int)(*(volatile u32*)(in + 0x1C)));
                    puts_(" stride="); putd((int)(*(volatile u16*)(in + 0x18)));
                    puts_(" off="); putx(*(volatile u32*)(in + 0x24));
                    puts_("\n"); commit();
                    if (g_hits >= 30) return;
                }
            }
        }
    }
}

void __attribute__((constructor)) grm_find5(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grfind5.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);
    kv("BMP_MAGIC", BMP_MAGIC);

    int mf = sc3(5, (int)"/proc/self/maps", 0, 0);
    kv("maps_fd", (u32)mf);
    if (mf < 0) goto out;
    {
        int total = 0;
        while (total < MAPS_BUF - 1) {
            int n = sc3(3, mf, (int)(g_maps + total), MAPS_BUF - 1 - total);
            if (n <= 0) break;
            total += n;
        }
        sc3(6, mf, 0, 0);
        g_maps[total] = 0;
        kvd("maps_bytes", total);
    }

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
                    g_reg[g_nreg].x = (q[2] == 'x');
                    g_reg[g_nreg].shared = (q[3] == 's');
                    g_nreg++;
                }
            }
            *e = save;
            p = (save ? e + 1 : e);
        }
        kvd("regions", g_nreg);
    }

    /* 只扫 rw-p 且不是小碎片（>4KB）的段 */
    {
        int i;
        for (i = 0; i < g_nreg; i++) {
            u32 lo = g_reg[i].lo, hi = g_reg[i].hi;
            if (!g_reg[i].r || !g_reg[i].w) continue;
            if (g_reg[i].shared) continue;              /* 跳过设备映射 */
            if (hi - lo < 0x1000) continue;             /* 跳过小碎片 */
            if (lo < 0x04000000u) continue;             /* 跳过低地址 */
            puts_("SCAN "); putx(lo); puts_("-"); putx(hi);
            puts_(" size="); putd((int)(hi - lo)); puts_("\n"); commit();
            scan(lo, hi);
            if (g_hits >= 30) break;
        }
    }

    kvd("total_hits", g_hits);

out:
    puts_("GRM_FIND5 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
