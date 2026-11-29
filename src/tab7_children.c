/* m3_tab7_items.c - 只读：普查第 1 大类所有条目的节点字段与属性记录 */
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
    lfd = m3_open("/tmp/jiritsu/tab7children.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
int m3_tab7_children_marker(void) { return 0x4d33003a; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_children: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int root = vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int ncat = rd(root + 8u);
    Lkh("root", root); Lkh("ch", ch); Lkv("ncat", ncat); Lnl();
    if (!in_seg(ch, 4u)) { Ls("bad ch\n"); return; }

    unsigned int cat0 = rd(ch);
    unsigned int cat_ch = rd(cat0 + 4u);
    unsigned int n = rd(cat0 + 8u);
    Lkh("cat0", cat0); Lkh("cat_ch", cat_ch); Lkv("n", n); Lnl();
    if (!in_seg(cat_ch, 4u) || n == 0u || n > 24u) { Ls("bad cat\n"); return; }

    for (unsigned int pick = 0; pick < 3u; pick++) {
        unsigned int i = (pick == 0u) ? 3u : (pick == 1u) ? 10u : 0u;
        if (i >= n) continue;
        unsigned int it = rd(cat_ch + i * 4u);
        unsigned int ich = rd(it + 4u);
        unsigned int icnt = rd(it + 8u);
        Ls("PARENT"); Lkv("i", i); Lkh("node", it); Lkh("ch", ich); Lkv("cnt", icnt); Lnl();
        if (!in_seg(ich, 4u) || icnt == 0u || icnt > 12u) continue;
        for (unsigned int c = 0; c < icnt; c++) {
            unsigned int cn = rd(ich + c * 4u);
            if (!in_seg(cn, 40u)) { Ls("  child bad\n"); continue; }
            Ls("  CHILD"); Lkv("c", c); Lkh("node", cn);
            Lkv("cnt", rd(cn + 8u)); Lkv("depth", rd(cn + 0x14u));
            Lkv("state", rd(cn + 0x24u));
            unsigned int pr = rd(cn + 0x0cu);
            unsigned int rr = rd(pr);
            unsigned int ll = rd(pr + 4u);
            Lkh("props", pr); Lkv("last", ll); Lnl();
            if (!in_seg(rr, 12u) || ll == 0u || ll > 16u) { Ls("    props bad\n"); continue; }
            Ls("    rec:");
            for (unsigned int k = 0; k < ll; k++) {
                Ls(" "); Ld2(rd(rr + k * 12u));
                Ls(":"); Ld2(rd(rr + k * 12u + 4u));
                Ls("="); Lh2(rd(rr + k * 12u + 8u));
            }
            Lnl();
        }
    }
    Ls("done\n");
}
