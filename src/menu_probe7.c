/* m3_menu_probe7.c - 捕获 PAS_MenuListTab 实例：
 * 暂时替换 PAS vtable 的 +0x1ac 槽（vu2+0x8d5498+0x1ac，原函数 vu2+0x58308d），
 * 菜单创建/刷新第一次调用该槽时，r0=this 即实例指针；记录实例字段后立即还原槽位并转发原函数。
 * 只读实例内容（不修改对象），捕获后自动还原 vtable。
 */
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
static unsigned int g_vu2 = 0;

static void L(const char *s) { if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    if (lfd < 0) return;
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
static void dump_safe(const char *tag, unsigned int a, int n)
{
    Lh(tag, a);
    for (int i = 0; i < n; i++) {
        unsigned int v;
        if (!rd_safe(a + (unsigned int)i * 4u, &v)) { L("   <unmapped>\n"); break; }
        Lh("   ", v);
    }
}

static void capture(unsigned int this_ptr)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_rw(n);
    L("CAPTURE: PAS_MenuListTab this=");
    Lh("", this_ptr);
    Ld("  rw_segs ", (unsigned int)nseg);
    dump_safe("  head", this_ptr, 16);
    unsigned int v = 0;
    if (rd_safe(this_ptr + 0x1c8u, &v)) Lh("  +1c8", v);
    if (rd_safe(this_ptr + 0x1ccu, &v)) Lh("  +1cc", v);
    if (rd_safe(this_ptr + 0x960u, &v)) Lh("  +960(底框)", v);
    if (rd_safe(this_ptr + 0x1840u, &v)) Lh("  +1840(第7图标槽)", v);
    if (rd_safe(this_ptr + 0x2720u, &v)) Lh("  +2720(第7前景)", v);
    unsigned int root = 0;
    if (rd_safe(this_ptr + 0x181acu, &root)) {
        Lh("  root(181ac)", root);
        if (root) {
            unsigned int w = 0;
            if (rd_safe(root, &w)) Lh("   root[0]", w);
            if (rd_safe(root + 4, &w)) Lh("   root[1]", w);
            if (rd_safe(root + 8, &w)) Lh("   root[2]", w);
        }
    }
    L("CAPTURE: done\n");
}

static int wrapper(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    if (!g_done) {
        g_done = 1;
        capture(a0);
        /* 立即还原 vtable 槽位 */
        if (g_slot && g_orig) {
            *(volatile unsigned int *)g_slot = g_orig;
            __asm__ volatile("dsb" ::: "memory");
        }
    }
    return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
}

__attribute__((visibility("default")))
int m3_menu_probe7_marker(void) { return 0x4d330008; }

__attribute__((constructor)) static void ctor(void)
{
    m3_log_open(); lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (lfd < 0) return;
    L("m3_menu_probe7: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", g_vu2);
    if (!g_vu2) return;
    unsigned int vt = g_vu2 + PAS_VT_OFF;
    g_slot = vt + PAS_SLOT_1AC;
    Lh("vtable ", vt);
    Lh("slot1ac ", g_slot);
    unsigned int cur = 0;
    if (!read_all("/proc/self/maps", mbuf, sizeof(mbuf))) return;
    nseg = parse_rw(read_all("/proc/self/maps", mbuf, sizeof(mbuf)));
    if (!rd_safe(g_slot, &cur)) { L("slot unmapped\n"); return; }
    Lh("slot cur ", cur);
    unsigned int expect = g_vu2 + 0x58308du;
    Lh("slot expect ", expect);
    if (cur != expect) {
        L("slot mismatch, abort hook (read-only)\n");
        L("m3_menu_probe7: done (no hook)\n");
        m3_log_close(); lfd = -1;
        return;
    }
    g_orig = cur;
    unsigned int mine = (unsigned int)&wrapper;   /* Thumb 位由编译器设置 */
    Lh("wrapper ", mine);
    *(volatile unsigned int *)g_slot = mine;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hook installed, waiting for menu open...\n");
    L("m3_menu_probe7: done\n");
    m3_log_close(); lfd = -1;
}
