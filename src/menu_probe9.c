/* m3_menu_probe9.c - 捕获 PAS 实例并递归读取菜单根树结构（只读） */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF   0x8d5498u
#define PAS_SLOT_1AC 0x1acu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[512];
static int nseg = 0;
static unsigned int g_slot = 0, g_orig = 0, g_done = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    m3_log_open(); lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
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
static int parse_rw(unsigned long n)
{
    int c = 0; unsigned long i = 0;
    while (i < n && c < 512) {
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
        while (p < le && mbuf[p] == ' ') p++;
        if (p + 1 < le && mbuf[p] == 'r' && mbuf[p + 1] == 'w' && e > s) {
            segs[c].start = s; segs[c].end = e; c++;
        }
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

static void walk_node(unsigned int node, int depth)
{
    unsigned int w[8];
    Ld("node depth ", (unsigned int)depth);
    Lh("node ", node);
    dump(" head", node, 8);
    unsigned int nchild = 0;
    if (rd_safe(node + 8, &nchild)) Lh("  +8", nchild);
    if (rd_safe(node + 4, &w[0])) Lh("  +4", w[0]);
    if (depth >= 3 || nchild == 0 || nchild > 40) return;
    unsigned int arr = 0;
    if (!rd_safe(node, &arr) || !arr) return;
    Lh(" children_ptr", arr);
    for (unsigned int i = 0; i < nchild && i < 12; i++) {
        unsigned int ch = 0;
        if (!rd_safe(arr + i * 4u, &ch)) break;
        Lh("  child", ch);
        if (ch) {
            dump("   child head", ch, 6);
            walk_node(ch, depth + 1);
        }
    }
}

static void capture(unsigned int this_ptr)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_rw(n);
    L("HOOK FIRED: this=");
    Lh("", this_ptr);
    dump(" head", this_ptr, 8);
    unsigned int v = 0;
    if (rd_safe(this_ptr + 0x1c8u, &v)) Lh("  +1c8(大类数)", v);
    unsigned int root = 0;
    if (rd_safe(this_ptr + 0x181acu, &root)) {
        Lh(" root(181ac)", root);
        if (root) {
            dump(" root head", root, 12);
            walk_node(root, 0);
        }
    }
    L("CAPTURE: done\n");
}

static int wrapper(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    if (!g_done) {
        g_done = 1;
        capture(a0);
        if (g_slot && g_orig) {
            *(volatile unsigned int *)g_slot = g_orig;
            __asm__ volatile("dsb" ::: "memory");
        }
    }
    return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
}

__attribute__((visibility("default")))
int m3_menu_probe9_marker(void) { return 0x4d33000a; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_menu_probe9: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) return;
    unsigned int vt = vu2 + PAS_VT_OFF;
    g_slot = vt + PAS_SLOT_1AC;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_rw(n);
    unsigned int cur = 0;
    if (!rd_safe(g_slot, &cur)) { L("slot unmapped\n"); return; }
    Lh("slot cur ", cur);
    unsigned int expect = vu2 + 0x58308du;
    if (cur != expect) { L("slot mismatch, abort\n"); return; }
    g_orig = cur;
    unsigned int mine = (unsigned int)&wrapper;
    Lh("wrapper ", mine);
    *(volatile unsigned int *)g_slot = mine;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hook installed, waiting for menu open...\n");
}
