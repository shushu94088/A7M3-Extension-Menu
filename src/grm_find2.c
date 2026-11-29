/*
 * grm_find2.c —— 安全版：先读 /proc/self/maps，只扫描已映射的可读区域
 *
 * 目标：找到 im.elf 堆里现成的 BitmapImpl 对象（magic 0x00ABCDEF）
 *       —— 特别是"正在显示的那个屏幕位图"。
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

static char g_maps[MAPS_BUF] __attribute__((aligned(4)));
static int  g_hits = 0;
static u32  g_found[16];
static int  g_nfound = 0;

/* 解析十六进制 */
static u32 hexval(const char* s, const char** endp) {
    u32 v = 0;
    while (*s) {
        char c = *s;
        u32 d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = v * 16 + d;
        s++;
    }
    *endp = s;
    return v;
}

static void scan_range(u32 lo, u32 hi) {
    u32 p;
    if (hi - lo > 8u * 1024u * 1024u) return;   /* 单段上限 8MB，避免太慢 */
    for (p = (lo + 3u) & ~3u; p < hi; p += 4) {
        u32 in = *(volatile u32*)(p + 4);
        if (in < 0x04000000u || in >= 0x20000000u) continue;
        if (in & 3) continue;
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

void __attribute__((constructor)) grm_find2(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grfind2.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    kv("BMP_MAGIC", BMP_MAGIC);

    /* 读 /proc/self/maps */
    int mf = sc3(5, (int)"/proc/self/maps", 0, 0);
    kv("maps_fd", (u32)mf);
    if (mf < 0) { puts_("cannot open maps\n"); commit(); goto out; }
    int total = 0;
    while (total < MAPS_BUF - 1) {
        int n = sc3(3, mf, (int)(g_maps + total), MAPS_BUF - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    sc3(6, mf, 0, 0);
    g_maps[total] = 0;
    kvd("maps_bytes", total);

    /* 解析每一行：start-end perms offset dev inode path */
    {
        char* p = g_maps;
        int lines = 0;
        while (*p && lines < 400) {
            char* e = p;
            while (*e && *e != '\n') e++;
            char save = *e;
            *e = 0;

            /* 解析 start-end */
            const char* q = p;
            u32 start = hexval(q, &q);
            if (*q == '-') {
                q++;
                u32 end = hexval(q, &q);
                /* perms 紧跟一个空格 */
                while (*q == ' ') q++;
                int readable = (q[0] == 'r');
                int writable = (q[1] == 'w');
                if (readable && writable && start >= 0x04000000u && end <= 0x20000000u) {
                    puts_("MAP "); putx(start); puts_("-"); putx(end); puts_(" ");
                    puts_(p + (q - p));
                    puts_("\n"); commit();
                    scan_range(start, end);
                }
            }
            *e = save;
            p = (save ? e + 1 : e);
            lines++;
        }
        kvd("map_lines", lines);
    }

    kvd("total_hits", g_hits);
    {
        int i;
        puts_("found: ");
        for (i = 0; i < g_nfound; i++) { putx(g_found[i]); puts_(" "); }
        puts_("\n"); commit();
    }

out:
    puts_("GRM_FIND2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
