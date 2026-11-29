/* m3_tab7_custom.c - 第 7 大类换成自建节点树（首个自定义页）
 *
 * 基础（已验证）：root = base+0xa673dc、children = base+0x8f311c、cat0 = base+0xa69c88。
 *
 * 本版：
 *   1. 读 cat0 的第 1 个子节点 item0，把它 40 字节 + 属性记录完整复制 3 份；
 *   2. 每份只把属性 key==0x00（标题）的 value 改成 TITLE_RES（原生字符串资源）；
 *   3. 自建大类节点 cat2（vptr/props 复用 cat0，children=我们的 3 个 item，count=3）；
 *   4. root->children[6] = cat2，root->count = 7。
 * 不 hook 任何东西、不扫描、不调用虚函数。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF     0xa673dcu
#define CHILDREN_OFF 0x8f311cu
#define CAT0_OFF     0xa69c88u
#define TITLE_RES    0x0204e0f2u   /* 原生字符串「自定义」 */

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_cat[10] __attribute__((aligned(4)));
static unsigned int g_items[3][10] __attribute__((aligned(4)));
static unsigned int g_item_ptrs[4] __attribute__((aligned(4)));
static unsigned int g_children7[8] __attribute__((aligned(4)));
static unsigned int g_recs[3][36] __attribute__((aligned(4)));   /* 最多 12 条 × 3 words */
static unsigned int g_props[3][2] __attribute__((aligned(4)));

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7custom.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
int m3_tab7_custom_marker(void) { return 0x4d330037; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_custom: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int root = vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cnt = rd(root + 8u);
    unsigned int cat0 = rd(ch);
    unsigned int cat0_ch = rd(cat0 + 4u);
    unsigned int item0 = rd(cat0_ch);
    Lkh("base", vu2); Lkh("root", root); Lkh("ch", ch); Lkv("cnt", cnt);
    Lkh("cat0", cat0); Lkh("item0", item0); Lnl();

    if (cnt != 6u && cnt != 7u) { Ls("bad root count\n"); return; }
    if (!in_seg(ch, 6u * 4u) || !in_seg(cat0, 40u)) { Ls("root/ch bad\n"); return; }
    if (rd(root) != rd(cat0)) { Ls("vptr mismatch\n"); return; }
    if (!in_seg(item0, 40u) || !in_w(root, 40u)) { Ls("item0/root bad\n"); return; }

    unsigned int props = rd(item0 + 0x0cu);
    unsigned int recs = rd(props);
    unsigned int last = rd(props + 4u);
    Lkh("item0.props", props); Lkh("recs", recs); Lkv("last", last); Lnl();
    if (!in_seg(recs, 12u) || last == 0u || last > 12u) { Ls("props bad\n"); return; }
    unsigned int nrec = last;          /* 实测 last = 记录条数（不是末索引） */
    Lkv("nrec", nrec); Lnl();

    /* 记录 key 清单（学习 A7M3 属性键） */
    for (unsigned int k = 0; k < nrec && k < 12u; k++) {
        Ls("REC"); Lkv("k", k);
        Lkv(" key", rd(recs + k * 12u));
        Lkv(" kind", rd(recs + k * 12u + 4u));
        Lkh(" val", rd(recs + k * 12u + 8u));
        Lnl();
    }

    for (int i = 0; i < 3; i++) {
        for (int w = 0; w < 10; w++) g_items[i][w] = *(volatile unsigned int *)(item0 + (unsigned int)w * 4u);
        g_items[i][4] = 0;               /* parent 稍后填 */
        g_items[i][7] = (unsigned int)(i + 1);
        g_items[i][8] = (unsigned int)(i + 1);
        g_items[i][6] = 0;
        for (unsigned int k = 0; k < nrec; k++) {
            unsigned int key = rd(recs + k * 12u);
            unsigned int kind = rd(recs + k * 12u + 4u);
            unsigned int val = rd(recs + k * 12u + 8u);
            if (key == 0u) val = TITLE_RES;
            g_recs[i][k * 3u] = key;
            g_recs[i][k * 3u + 1u] = kind;
            g_recs[i][k * 3u + 2u] = val;
        }
        g_props[i][0] = (unsigned int)&g_recs[i][0];
        g_props[i][1] = last;
        g_items[i][3] = (unsigned int)&g_props[i][0];
        g_items[i][4] = (unsigned int)&g_cat[0];
        g_item_ptrs[i] = (unsigned int)&g_items[i][0];
    }

    for (int w = 0; w < 10; w++) g_cat[w] = *(volatile unsigned int *)(cat0 + (unsigned int)w * 4u);
    g_cat[4] = root;                 /* parent */
    g_cat[5] = 2u;                   /* depth */
    g_cat[6] = 0u;                   /* selected */
    g_cat[7] = 7u;                   /* selectable */
    g_cat[8] = 7u;                   /* physical */
    g_cat[9] = 1u;                   /* state */
    g_cat[1] = (unsigned int)&g_item_ptrs[0];  /* children */
    g_cat[2] = 3u;                   /* count */
    g_cat[3] = rd(cat0 + 0x0cu);     /* properties 复用 cat0 */

    for (unsigned int i = 0; i < 6; i++) g_children7[i] = rd(ch + i * 4u);
    g_children7[6] = (unsigned int)&g_cat[0];

    *(volatile unsigned int *)(root + 4u) = (unsigned int)&g_children7[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8u) = 7u;
    __asm__ volatile("dsb" ::: "memory");

    patch_rect(vu2 + 0x790db4u, 6, 533, 0, 91, 66);
    patch_rect(vu2 + 0x790e34u, 6, 533, 0, 91, 66);

    Ls("INSTALLED"); Lkh("cat", (unsigned int)&g_cat[0]);
    Lkv("catcnt", rd((unsigned int)&g_cat[0] + 8u));
    Lkh("item_ptrs", (unsigned int)&g_item_ptrs[0]);
    Lkv("rootcnt", rd(root + 8u)); Lnl();
    Lh2(rd((unsigned int)&g_items[0][0]));
    Lnl();
}
