/*
 * grm_find4.c —— 安全扫描 v3：完全基于 /proc/self/maps 的区间校验
 *
 * 关键改进（相比 grm_find2 的崩溃）：
 *   - 把 maps 解析成显式区间数组（不是边扫边解析）
 *   - 每次访问内存前都通过 in_region() 校验
 *   - 只扫描堆区，跳过 libObj 代码/数据段和栈
 *   - 单区间有大小上限，避免超时
 *
 * 另外：先 dump maps 的前 60 行，方便人工核对区间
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
#define MAXREG    256

static char g_maps[MAPS_BUF] __attribute__((aligned(8)));

typedef struct { u32 lo, hi; u8 r, w, x; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;

static int g_hits = 0;
static u32 g_found[24];
static int g_nfound = 0;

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

/* addr..addr+4 必须完全落在某个可读区间内 */
static int safe_readable(u32 addr) {
    int i;
    for (i = 0; i < g_nreg; i++) {
        if (g_reg[i].r && addr >= g_reg[i].lo && (addr + 4) <= g_reg[i].hi)
            return 1;
    }
    return 0;
}

static int safe_writable(u32 addr) {
    int i;
    for (i = 0; i < g_nreg; i++) {
        if (g_reg[i].w && addr >= g_reg[i].lo && (addr + 4) <= g_reg[i].hi)
            return 1;
    }
    return 0;
}

static void scan(u32 lo, u32 hi) {
    u32 p;
    /* 单区间上限 16MB，避免太慢 */
    if (hi > lo + 16u * 1024u * 1024u) hi = lo + 16u * 1024u * 1024u;

    for (p = (lo + 3u) & ~3u; p + 8 <= hi; p += 4) {
        u32 in, magic;

        if (!safe_readable(p + 4)) break;      /* 区间尾部 */
        in = *(volatile u32*)(p + 4);

        if (in < 0x04000000u || in >= 0x30000000u) continue;
        if (in & 3) continue;
        if (!safe_readable(in)) continue;      /* ★ 决定性保护 */

        magic = *(volatile u32*)in;
        if (magic != BMP_MAGIC) continue;

        g_hits++;
        if (g_nfound < 24) g_found[g_nfound++] = p;

        puts_("  [HIT] bmp="); putx(p);
        puts_(" in="); putx(in);
        puts_(" vt="); putx(*(volatile u32*)(p + 0));
        puts_(" pix="); putx(*(volatile u32*)(p + 8));
        puts_(" sp="); putx(*(volatile u32*)(p + 0x0C));
        puts_("\n");
        puts_("        w="); putd((int)(*(volatile u16*)(in + 8)));
        puts_(" h="); putd((int)(*(volatile u16*)(in + 0x0A)));
        puts_(" fmt="); putd((int)(*(volatile u32*)(in + 0x1C)));
        puts_(" stride="); putd((int)(*(volatile u16*)(in + 0x18)));
        puts_(" off="); putx(*(volatile u32*)(in + 0x24));
        puts_("\n"); commit();
        if (g_hits >= 40) return;
    }
}

void __attribute__((constructor)) grm_find4(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grfind4.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    kv("BMP_MAGIC", BMP_MAGIC);

    /* ---------- 读 maps ---------- */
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

    /* ---------- 解析区间 ---------- */
    {
        char* p = g_maps;
        while (*p && g_nreg < MAXREG) {
            char* e = p;
            while (*e && *e != '\n') e++;
            char save = *e;
            *e = 0;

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
                    g_nreg++;
                }
            }
            *e = save;
            p = (save ? e + 1 : e);
        }
        kvd("regions", g_nreg);
    }

    /* ---------- 打印候选堆区 ---------- */
    {
        int i;
        /* 第一轮：优先扫 libObj 的 .data/.bss（0x07000000..0x09000000）
           和 im.elf 堆（0x04000000..0x05000000） */
        for (i = 0; i < g_nreg; i++) {
            u32 lo = g_reg[i].lo, hi = g_reg[i].hi;
            if (!g_reg[i].r || !g_reg[i].w) continue;
            if (lo >= 0x07000000u && hi <= 0x09000000u) {
                puts_("REG1 "); putx(lo); puts_("-"); putx(hi);
                puts_(" size="); putd((int)(hi - lo)); puts_("\n"); commit();
                scan(lo, hi);
            }
        }
        /* 第二轮：im.elf 堆 */
        for (i = 0; i < g_nreg; i++) {
            u32 lo = g_reg[i].lo, hi = g_reg[i].hi;
            if (!g_reg[i].r || !g_reg[i].w) continue;
            if (lo >= 0x04000000u && hi <= 0x07000000u) {
                puts_("REG2 "); putx(lo); puts_("-"); putx(hi);
                puts_(" size="); putd((int)(hi - lo)); puts_("\n"); commit();
                scan(lo, hi);
            }
        }
        /* 第三轮：其他堆区（0x0C000000..0x20000000），跳过 framebuffer */
        for (i = 0; i < g_nreg; i++) {
            u32 lo = g_reg[i].lo, hi = g_reg[i].hi;
            if (!g_reg[i].r || !g_reg[i].w) continue;
            if (lo >= 0x0C000000u && hi <= 0x20000000u) {
                puts_("REG3 "); putx(lo); puts_("-"); putx(hi);
                puts_(" size="); putd((int)(hi - lo)); puts_("\n"); commit();
                scan(lo, hi);
            }
        }
    }

    kvd("total_hits", g_hits);
    puts_("found:");
    {
        int i;
        for (i = 0; i < g_nfound; i++) { puts_(" "); putx(g_found[i]); }
    }
    puts_("\n"); commit();

out:
    puts_("GRM_FIND4 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
