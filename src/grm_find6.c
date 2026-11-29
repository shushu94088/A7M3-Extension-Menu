/*
 * grm_find6.c —— 修正版堆搜索（O(n×m)，不是 O(n²)）
 *
 * 两遍扫描：
 *   第 1 遍：收集所有 magic (0x00ABCDEF) 出现的位置 → magic_addrs[64]
 *   第 2 遍：单次遍历，检查 q+4 是否等于某个 magic 地址
 *
 * 安全措施：
 *   - 全部边界检查用 safe_r(addr, len)
 *   - 每段大小上限 8 MB
 *   - 只扫 rw-p（跳过 rw-s 设备映射）
 *   - 跳过 < 4KB 的碎片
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

#define BMP_MAGIC   0x00ABCDEFu
#define MAPS_BUF    (64 * 1024)
#define MAXREG      256
#define MAX_MAGIC   64
#define MAX_HITS    24
#define MAX_SEG     (8u * 1024u * 1024u)

static char g_maps[MAPS_BUF] __attribute__((aligned(8)));

typedef struct { u32 lo, hi; u8 r, w, shared; } Region;
static Region g_reg[MAXREG];
static int    g_nreg = 0;

static u32 g_magic[MAX_MAGIC];
static int g_nmagic = 0;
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

/* addr..addr+len 完全落在某个可读区间内 */
static int safe_r(u32 addr, u32 len) {
    int i;
    for (i = 0; i < g_nreg; i++)
        if (g_reg[i].r && addr >= g_reg[i].lo && (addr + len) <= g_reg[i].hi) return 1;
    return 0;
}

/* 第一遍：收集 magic */
static void collect_magic(void) {
    int i;
    for (i = 0; i < g_nreg && g_nmagic < MAX_MAGIC; i++) {
        u32 lo = g_reg[i].lo, hi = g_reg[i].hi, p;
        if (!g_reg[i].r || !g_reg[i].w || g_reg[i].shared) continue;
        if (hi - lo < 0x1000) continue;
        if (hi - lo > MAX_SEG) hi = lo + MAX_SEG;
        for (p = (lo + 3u) & ~3u; p + 4 <= hi; p += 4) {
            if (!safe_r(p, 4)) break;
            if (*(volatile u32*)p == BMP_MAGIC) {
                if (g_nmagic < MAX_MAGIC) g_magic[g_nmagic++] = p;
            }
        }
    }
    kvd("magic_found", g_nmagic);
}

/* 第二遍：找一个 bmp 使 bmp+4 == magic_addr */
static void find_owners(void) {
    int i, k;
    for (i = 0; i < g_nreg && g_hits < MAX_HITS; i++) {
        u32 lo = g_reg[i].lo, hi = g_reg[i].hi, q;
        if (!g_reg[i].r || !g_reg[i].w || g_reg[i].shared) continue;
        if (hi - lo < 0x1000) continue;
        if (hi - lo > MAX_SEG) hi = lo + MAX_SEG;
        for (q = (lo + 3u) & ~3u; q + 8 <= hi; q += 4) {
            u32 v;
            if (!safe_r(q, 8)) break;
            v = *(volatile u32*)(q + 4);
            for (k = 0; k < g_nmagic; k++) {
                if (v == g_magic[k]) {
                    /* ★ 找到 BitmapImpl */
                    u32 in = v;
                    g_hits++;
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
                    break;
                }
            }
            if (g_hits >= MAX_HITS) break;
        }
    }
}

void __attribute__((constructor)) grm_find6(void) {
    g_fd = sc3(5, (int)"/tmp/grfind6.txt", 0x241, 0644);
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
                    g_reg[g_nreg].shared = (q[3] == 's');
                    g_nreg++;
                }
            }
            *e = save;
            p = (save ? e + 1 : e);
        }
        kvd("regions", g_nreg);
    }

    collect_magic();
    find_owners();
    kvd("total_hits", g_hits);

out:
    puts_("GRM_FIND6 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
