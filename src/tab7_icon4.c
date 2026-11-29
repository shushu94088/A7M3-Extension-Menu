/* m3_tab7_min.c - 最小 tab7：克隆第 6 大类节点，扩展 root children 到 7、count=7。
 * 先不摆图标/不改内容，只验证"第 7 个 tab 是否出现"。
 * hook PAS update(+0x1ac)，调原函数后安装一次；后续 update 直接透传。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF   0x8d5498u
#define PAS_SLOT_1AC 0x1acu
#define ROOT_OFF     0x181acu
#define TAB_COUNT_OFF 0x1c8u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_slot = 0, g_orig = 0, g_done = 0;
static unsigned int g_node7[10] __attribute__((aligned(4)));
static unsigned int g_children7[8] __attribute__((aligned(4)));
static int (*g_setimg)(void *, unsigned, int) = 0;
static unsigned int g_vu2 = 0;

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

static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static void patch_rect(unsigned int table, int idx, int x, int y, int w, int h)
{
    unsigned int a = table + (unsigned int)idx * 8u;
    if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) { L("mprotect rect fail\n"); return; }
    volatile short *p = (volatile short *)a;
    p[0] = (short)x; p[1] = (short)y; p[2] = (short)w; p[3] = (short)h;
    m3_cacheflush(a, a + 8);
    __asm__ volatile("dsb" ::: "memory");
    unsigned int w0 = (unsigned int)(unsigned short)p[0];
    unsigned int w1 = (unsigned int)(unsigned short)p[1];
    Ld("rect x ", w0); Ld("rect y ", w1);
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
}

static void install(unsigned int self)
{
    unsigned int root = 0, children = 0, count = 0;
    if (!rd_safe(self + ROOT_OFF, &root) || !root) { L("no root\n"); return; }
    if (!rd_safe(root + 4, &children) || !rd_safe(root + 8, &count)) { L("root bad\n"); return; }
    Lh("root ", root); Lh(" children ", children); Ld(" count ", count);
    if (count != 6u || !in_seg(children, 6u * 4u)) { L("count/children unexpected\n"); return; }
    unsigned int child0 = 0;
    if (!rd_safe(children, &child0) || !in_seg(child0, 40)) { L("child0 bad\n"); return; }
    for (int i = 0; i < 10; i++) g_node7[i] = *(volatile unsigned int *)(child0 + (unsigned int)i * 4u);
    g_node7[4] = root;        /* parent */
    g_node7[5] = 2u;          /* depth */
    g_node7[6] = 1u;          /* selected */
    g_node7[7] = 7u;          /* selectable */
    g_node7[8] = 7u;          /* physical */
    g_node7[9] = 1u;          /* state */
    for (unsigned int i = 0; i < 6; i++) g_children7[i] = *(volatile unsigned int *)(children + i * 4u);
    g_children7[6] = (unsigned int)g_node7;
    *(volatile unsigned int *)(root + 4) = (unsigned int)g_children7;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8) = 7u;
    *(volatile unsigned int *)(self + TAB_COUNT_OFF) = 7u;
    __asm__ volatile("dsb" ::: "memory");
    Lh("installed node7 ", (unsigned int)g_node7);
    if (g_vu2) {
        patch_rect(g_vu2 + 0x790db4u, 6, 533, 0, 91, 66);
        patch_rect(g_vu2 + 0x790e34u, 6, 533, 0, 91, 66);
        L("rect tables patched\n");
    }
    L("tab7 install done\n");
}

static int w_update(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
    if (!g_done) {
        g_done = 1;
        install(a0);
    }
    if (g_setimg) {
        g_setimg((void *)(a0 + 0x2720u), 0x0205c6bdu, 1);
        g_setimg((void *)(a0 + 0x1840u), 0x020cc117u, 1);
    }
    return rc;
}

__attribute__((visibility("default")))
int m3_tab7_min_marker(void) { return 0x4d330018; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_tab7_min: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { L("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    {
        unsigned int obj = find_base("libObj.so");
        unsigned int v = 0;
        if (obj && rd_safe(obj + 0x0126c4acu, &v) && v) {
            g_setimg = (int (*)(void *, unsigned, int))v;
            Lh("setImage fn ", v);
        }
    }
    g_slot = vu2 + PAS_VT_OFF + PAS_SLOT_1AC;
    unsigned int cur = 0;
    if (!rd_safe(g_slot, &cur)) { L("slot unmapped\n"); return; }
    Lh("slot cur ", cur);
    if (!in_seg(cur, 4)) { L("slot not mapped\n"); return; }
    g_orig = cur;
    *(volatile unsigned int *)g_slot = (unsigned int)&w_update;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hook installed, waiting for menu...\n");
}
