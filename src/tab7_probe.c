/* m3_tab7_probe.c - 只读探针：hook PAS_MenuListTab update(+0x1ac)，
 * 调原函数后 dump 实例关键字段/根节点/children/图标槽 widget 指针。
 * 日志写 /tmp/jiritsu/tab7.txt（flash 持久）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF   0x8d5498u
#define PAS_SLOT_1AC 0x1acu
#define TAB_COUNT_OFF 0x1c8u
#define TAB_BG_OFF    0x960u
#define TAB6_ICON_OFF 0x1840u
#define TAB6_BAR_OFF  0x2720u
#define ROOT_OFF      0x181acu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_slot = 0, g_orig = 0, g_done = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void L(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[12]; int i = 11; b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
}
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
        if (e > s) { segs[c].start = s; segs[c].end = e; c++; }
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
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}
static void dump(const char *tag, unsigned int a, int n)
{
    Lh(tag, a);
    for (int i = 0; i < n; i++) {
        unsigned int v;
        if (!rd_safe(a + (unsigned int)i * 4u, &v)) { L("   <unmapped>\n"); break; }
        Lh("   ", v);
    }
}

static void probe(unsigned int self)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    L("TAB7 PROBE\n");
    Lh(" self ", self);
    dump(" self head", self, 16);
    unsigned int v = 0;
    if (rd_safe(self + TAB_COUNT_OFF, &v)) Lh(" +1c8 tabcount ", v);
    if (rd_safe(self + TAB_BG_OFF, &v)) Lh(" +960 bg ", v);
    if (rd_safe(self + 0x1620u, &v)) Lh(" +1620 icon5 ", v);
    if (rd_safe(self + 0x1840u, &v)) Lh(" +1840 icon6 ", v);
    if (rd_safe(self + 0x24a0u, &v)) Lh(" +24a0 bar5 ", v);
    if (rd_safe(self + 0x2720u, &v)) Lh(" +2720 bar6 ", v);
    /* 相邻 widget 对象（GEN_Icon 等）看看结构 */
    unsigned int w = 0;
    if (rd_safe(self + 0x1840u, &w) && w) dump(" icon6 obj", w, 10);
    if (rd_safe(self + 0x2720u, &w) && w) dump(" bar6 obj", w, 10);
    unsigned int root = 0;
    if (!rd_safe(self + ROOT_OFF, &root)) { L(" no root\n"); return; }
    Lh(" root ", root);
    dump(" root head", root, 10);
    unsigned int children = 0, count = 0, props = 0;
    rd_safe(root + 4, &children); rd_safe(root + 8, &count); rd_safe(root + 0xc, &props);
    Lh(" children ", children); Ld(" count ", count); Lh(" props ", props);
    if (children) dump(" children[]", children, 8);
    for (unsigned int i = 0; i < count && i < 7; i++) {
        unsigned int ch = 0;
        if (!rd_safe(children + i * 4u, &ch)) break;
        Lh(" child ", ch);
        if (ch) dump("   head", ch, 10);
    }
    L("TAB7 PROBE done\n");
}

static int wrapper(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
    if (!g_done) {
        g_done = 1;
        probe(a0);
    }
    return rc;
}

__attribute__((visibility("default")))
int m3_tab7_probe_marker(void) { return 0x4d330015; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_tab7_probe: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) return;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    g_slot = vu2 + PAS_VT_OFF + PAS_SLOT_1AC;
    unsigned int cur = 0;
    if (!rd_safe(g_slot, &cur)) { L("slot unmapped\n"); return; }
    Lh("slot ", g_slot); Lh("cur ", cur);
    if (cur != vu2 + 0x58308du) { L("slot mismatch\n"); return; }
    g_orig = cur;
    unsigned int mine = (unsigned int)&wrapper;
    Lh("wrapper ", mine);
    *(volatile unsigned int *)g_slot = mine;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hook installed (read-only probe), waiting for menu...\n");
}
