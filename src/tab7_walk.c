/* m3_tab7_walk.c - 只读：沿已知静态节点走到菜单根
 * 依据 docs/15c：.data 0x8f5bb8 -> .bss 0xa6dfa4（页节点）
 *                .data 0x8f311c -> .bss 0xa69c88（大类节点）
 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7walk.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int parse_all(unsigned long n)
{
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
        int w = 0;
        if (p + 2 < le && mbuf[p] == ' ' && mbuf[p + 2] == 'w') w = 1;
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; c++; }
        i = le + 1;
    }
    return c;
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

static void dump_node(const char *tag, unsigned int a)
{
    Ls(tag); Lkh(" node", a);
    if (!in_seg(a, 40u)) { Ls(" unmapped\n"); return; }
    Lkh(" vptr", rd(a));
    Lkh(" ch", rd(a + 4));
    Lkv(" cnt", rd(a + 8));
    Lkh(" props", rd(a + 0x0c));
    Lkh(" parent", rd(a + 0x10));
    Lkv(" depth", rd(a + 0x14));
    Lkv(" sel", rd(a + 0x18));
    Lkv(" selbl", rd(a + 0x1c));
    Lkv(" phys", rd(a + 0x20));
    Lkv(" state", rd(a + 0x24));
    Lnl();
}

static void walk(const char *tag, unsigned int a)
{
    for (int i = 0; i < 4 && a && in_seg(a, 40u); i++) {
        dump_node(tag, a);
        unsigned int p = rd(a + 0x10);
        if (p == a) break;
        a = p;
    }
}

__attribute__((visibility("default")))
int m3_tab7_walk_marker(void) { return 0x4d330033; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_walk: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    Lkv("segs", (unsigned int)nseg); Lkh("base", vu2); Lnl();

    unsigned int p_page = rd(vu2 + 0x8f5bb8u);
    unsigned int p_cat  = rd(vu2 + 0x8f311cu);
    Lkh("data8f5bb8", p_page); Lkh("data8f311c", p_cat); Lnl();

    unsigned int page = vu2 + 0xa6dfa4u;
    unsigned int cat  = vu2 + 0xa69c88u;
    dump_node("PAGE", page);
    dump_node("CAT", cat);
    walk("CATUP", cat);
    if (p_page) dump_node("PPAGE", p_page);
    if (p_cat) walk("PCATUP", p_cat);
    Ls("done\n");
}
