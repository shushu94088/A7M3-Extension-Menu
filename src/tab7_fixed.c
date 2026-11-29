/* m3_tab7_fixed.c - 固定偏移扩展第 7 大类（最小改动）
 *
 * 由真机数据确定的静态布局（viewUnified2.so 基址 + 偏移）：
 *   菜单根节点   ROOT_OFF      = 0xa673dc   （doc24 实测 0x159f03dc - base 0x14f89000）
 *   children 数组 CHILDREN_OFF = 0x8f311c   （.data，首元素即第 1 大类节点）
 *   第 1 大类节点 CAT0_OFF     = 0xa69c88
 *
 * 只做：读 3 个字校验 → 克隆第 1 大类 → 换成自己的 7 项数组、count=7。
 * 不扫描、不循环、不调任何虚函数。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF     0xa673dcu
#define CHILDREN_OFF 0x8f311cu
#define CAT0_OFF     0xa69c88u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_node7[10] __attribute__((aligned(4)));
static unsigned int g_children7[8] __attribute__((aligned(4)));

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7fixed.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int in_w(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return segs[i].w;
    return 0;
}
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void patch_rect(unsigned int table, int idx, int x, int y, int w, int h)
{
    unsigned int a = table + (unsigned int)idx * 8u;
    if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) return;
    volatile short *p = (volatile short *)a;
    p[0] = (short)x; p[1] = (short)y; p[2] = (short)w; p[3] = (short)h;
    m3_cacheflush(a, a + 8);
    __asm__ volatile("dsb" ::: "memory");
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
}

__attribute__((visibility("default")))
int m3_tab7_fixed_marker(void) { return 0x4d330036; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fixed: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int root = vu2 + ROOT_OFF;
    unsigned int ch = vu2 + CHILDREN_OFF;
    unsigned int cat0 = vu2 + CAT0_OFF;
    Lkh("base", vu2); Lkh("root", root); Lkh("ch", ch); Lkh("cat0", cat0); Lnl();

    unsigned int root_vptr = rd(root);
    unsigned int root_ch = rd(root + 4u);
    unsigned int root_cnt = rd(root + 8u);
    unsigned int root_par = rd(root + 0x10u);
    unsigned int cat_vptr = rd(cat0);
    unsigned int ch0 = rd(ch);
    Lkh("root.vptr", root_vptr); Lkh("root.ch", root_ch); Lkv("root.cnt", root_cnt);
    Lkh("root.par", root_par); Lkh("cat0.vptr", cat_vptr); Lkh("ch0", ch0); Lnl();

    if (root_ch != ch || root_cnt != 6u || ch0 != cat0 || root_vptr != cat_vptr) {
        Ls("layout mismatch, abort\n");
        return;
    }
    if (!in_w(root, 40u) || !in_w(ch, 24u) || !in_w(cat0, 40u)) {
        Ls("not writable, abort\n");
        return;
    }

    for (int i = 0; i < 10; i++) g_node7[i] = *(volatile unsigned int *)(cat0 + (unsigned int)i * 4u);
    g_node7[4] = root; g_node7[5] = 2u; g_node7[6] = 1u;
    g_node7[7] = 7u; g_node7[8] = 7u; g_node7[9] = 1u;
    for (unsigned int i = 0; i < 6; i++) g_children7[i] = *(volatile unsigned int *)(ch + i * 4u);
    g_children7[6] = (unsigned int)g_node7;

    *(volatile unsigned int *)(root + 4u) = (unsigned int)g_children7;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8u) = 7u;
    __asm__ volatile("dsb" ::: "memory");

    patch_rect(vu2 + 0x790db4u, 6, 533, 0, 91, 66);
    patch_rect(vu2 + 0x790e34u, 6, 533, 0, 91, 66);

    Ls("INSTALLED"); Lkh("n7", (unsigned int)g_node7);
    Lkv("n7cnt", rd((unsigned int)g_node7 + 8u)); Lkv("rootcnt", rd(root + 8u)); Lnl();
}
