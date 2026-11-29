/* m3_tab7_chain.c - 只读：打印 root/cat0/page0/item0 链条，定位 apply 失败点 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF 0xa673dcu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w; };
static struct mrange segs[1024];
static int nseg = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7chain.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Ld2(unsigned int v)
{
    if (lfd < 0) return;
    char b[12]; int i = 11;
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
}
static void Lh2(unsigned int v)
{
    if (lfd < 0) return;
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10);
}
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
static void Lnl(void) { Ls("\n"); }

static unsigned long read_all(const char *path, char *buf, unsigned long cap)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return 0;
    unsigned long total = 0; long n;
    while (total < cap && (n = m3_read(fd, buf + total, cap - total)) > 0) total += (unsigned long)n;
    m3_close(fd);
    return total;
}
static unsigned int find_base(const char *name)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    if (!n) return 0;
    unsigned long nl = m3_strlen(name), i = 0;
    while (i < n) {
        unsigned long le = i;
        while (le < n && mbuf[le] != '\n') le++;
        unsigned long q = i;
        while (q + nl <= le) {
            unsigned long k = 0;
            while (k < nl && mbuf[q + k] == name[k]) k++;
            if (k == nl) {
                unsigned int s = 0; unsigned long p = i;
                while (p < le && mbuf[p] != '-') {
                    int d = -1; char ch = mbuf[p];
                    if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                    if (d < 0) break;
                    s = (s << 4) | (unsigned int)d; p++;
                }
                return s;
            }
            q++;
        }
        i = le + 1;
    }
    return 0;
}
static void parse_maps(void)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    int c = 0; unsigned long i = 0;
    while (i < n && c < 1024) {
        unsigned long le = i;
        while (le < n && mbuf[le] != '\n') le++;
        unsigned int s = 0, e = 0; unsigned long p = i;
        while (p < le && mbuf[p] != '-') {
            int d = -1; char ch = mbuf[p];
            if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (d < 0) break;
            s = (s << 4) | (unsigned int)d; p++;
        }
        if (p < le && mbuf[p] == '-') p++;
        while (p < le && mbuf[p] != ' ') {
            int d = -1; char ch = mbuf[p];
            if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (d < 0) break;
            e = (e << 4) | (unsigned int)d; p++;
        }
        int r = 0, w = 0;
        if (p + 2 < le && mbuf[p] == ' ') { r = (mbuf[p + 1] == 'r'); w = (mbuf[p + 2] == 'w'); }
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].r = r; segs[c].w = w; c++; }
        i = le + 1;
    }
    nseg = c;
}
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}

__attribute__((visibility("default")))
int m3_tab7_chain_marker(void) { return 0x4d330040; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_chain: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int root = vu2 + ROOT_OFF;
    Lkh("root", root);
    if (!in_seg(root, 40u)) { Ls(" root unmapped\n"); return; }
    unsigned int ch = rd(root + 4u);
    unsigned int cnt = rd(root + 8u);
    Lkh(" ch", ch); Lkv("cnt", cnt); Lnl();
    if (!in_seg(ch, 4u)) { Ls(" ch bad\n"); return; }

    for (unsigned int i = 0; i < 7u && i < cnt; i++) {
        unsigned int cat = rd(ch + i * 4u);
        Ls("CAT"); Lkv("i", i); Lkh("node", cat);
        if (!in_seg(cat, 40u)) { Ls(" unmapped\n"); continue; }
        unsigned int cch = rd(cat + 4u);
        Lkv("cch", 0); Lkh("cch", cch); Lkv("n", rd(cat + 8u));
        Lkv("depth", rd(cat + 0x14u)); Lkv("state", rd(cat + 0x24u));
        Lnl();
        if (!in_seg(cch, 4u)) { Ls("  cch bad\n"); continue; }
        unsigned int page = rd(cch);
        Ls("  PAGE"); Lkh("node", page);
        if (!in_seg(page, 40u)) { Ls(" unmapped\n"); continue; }
        unsigned int pch = rd(page + 4u);
        Lkh("pch", pch); Lkv("n", rd(page + 8u));
        unsigned int item = in_seg(pch, 4u) ? rd(pch) : 0u;
        Ls(" ITEM"); Lkh("node", item);
        if (!in_seg(item, 40u)) { Ls(" unmapped\n"); continue; }
        Lkv("n", rd(item + 8u)); Lkv("depth", rd(item + 0x14u));
        unsigned int pr = rd(item + 0x0cu);
        Lkh("props", pr); Lkv("last", rd(pr + 4u));
        Lnl();
    }
    Ls("done\n");
}
