/* m3_tab7_scan.c - 扫描式第 7 大类安装器
 *
 * 教训：PAS_MenuListTab / PAS_ExtFlashMenuListTab 的 vtable +0x1ac 槽
 * 在当前会话里根本不会被调用（注入后 0 次命中），所以“等回调再安装”不可靠。
 *
 * 改为：直接扫描可写内存，找 vptr == 两个类 vtable 的对象，
 * 校验其根节点指针（base +0x181ac / ExtFlash +0x183cc）与 count，
 * 就地安装第 7 大类（克隆第 1 大类）。
 *
 * 触发时机：ctor 时扫一次；另外 hook GEN_Label::setText（菜单渲染必经），
 * 在第 300 / 3000 / 30000 次调用时各再扫一次（最多 3 次），覆盖“菜单后建”的情况。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define VT_MENULIST   0x8d5498u
#define VT_EXTFLASH   0x8cf2d8u
#define ROOT_OFF_BASE 0x181acu
#define ROOT_OFF_EXT  0x183ccu
#define TAB_COUNT_OFF 0x1c8u
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0, g_vt_base = 0, g_vt_ext = 0;
static int (*g_setimg)(void *, unsigned, int) = 0;
static void (*g_real_settext)(void *, unsigned) = 0;

static unsigned int g_node7[2][10] __attribute__((aligned(4)));
static unsigned int g_children7[2][8] __attribute__((aligned(4)));
static int g_installed[2];
static unsigned int g_cand_obj[8];
static int g_cand_cls[8];
static int g_ncand = 0;
static unsigned int g_install_count = 0;
static unsigned int g_lines = 0;
static volatile unsigned int g_text_calls = 0;
static int g_scans = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7scan.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int in_w(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return segs[i].w;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}
static unsigned int rd(unsigned int a)
{
    unsigned int v = 0;
    return rd_safe(a, &v) ? v : 0xdeadbeefu;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void patch_rect(unsigned int table, int idx, int x, int y, int w, int h)
{
    unsigned int a = table + (unsigned int)idx * 8u;
    if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) { Ls("mprotect rect fail\n"); return; }
    volatile short *p = (volatile short *)a;
    p[0] = (short)x; p[1] = (short)y; p[2] = (short)w; p[3] = (short)h;
    m3_cacheflush(a, a + 8);
    __asm__ volatile("dsb" ::: "memory");
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
}

static int install7(unsigned int self, unsigned int root, int cls)
{
    unsigned int children = 0, count = 0, child0 = 0, c0ch = 0;
    if (!rd_safe(root + 4, &children) || !rd_safe(root + 8, &count)) return 0;
    if (count != 6u) return 0;
    if (!in_w(root, 40u) || !in_w(children, 6u * 4u)) return 0;
    if (!rd_safe(children, &child0) || !in_w(child0, 40u)) return 0;
    if (!rd_safe(child0 + 4, &c0ch) || !in_w(c0ch, 4u)) return 0;
    unsigned int *n7 = g_node7[cls];
    unsigned int *c7 = g_children7[cls];
    for (int i = 0; i < 10; i++) n7[i] = *(volatile unsigned int *)(child0 + (unsigned int)i * 4u);
    n7[4] = root; n7[5] = 2u; n7[6] = 1u; n7[7] = 7u; n7[8] = 7u; n7[9] = 1u;
    for (unsigned int i = 0; i < 6; i++) c7[i] = *(volatile unsigned int *)(children + i * 4u);
    c7[6] = (unsigned int)n7;
    *(volatile unsigned int *)(root + 4) = (unsigned int)c7;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8) = 7u;
    *(volatile unsigned int *)(self + TAB_COUNT_OFF) = 7u;
    __asm__ volatile("dsb" ::: "memory");
    g_installed[cls] = 1;
    Ls("INST"); Lkv("cls", (unsigned int)cls); Lkh(" self", self); Lkh(" root", root);
    Lkh(" n7", (unsigned int)n7); Lkv(" n7cnt", rd((unsigned int)n7 + 8u)); Lnl();
    if (cls == 0) {
        patch_rect(g_vu2 + 0x790db4u, 6, 533, 0, 91, 66);
        patch_rect(g_vu2 + 0x790e34u, 6, 533, 0, 91, 66);
    }
    return 1;
}

/* ---------- 增量扫描（在 setText 钩子里每次扫一小块，避免卡顿） ---------- */
static int g_order[1024];
static int g_norder = 0;
static int g_scan_oi = 0;      /* 在 g_order 里的下标 */
static unsigned int g_scan_a = 0;
static int g_pass = 0;

static void build_order(void)
{
    g_norder = 0;
    for (int i = 0; i < nseg; i++) if (segs[i].w) g_order[g_norder++] = i;
    /* 按起始地址降序（堆/栈通常在高端，优先扫） */
    for (int i = 1; i < g_norder; i++) {
        int v = g_order[i], j = i - 1;
        while (j >= 0 && segs[g_order[j]].start < segs[v].start) { g_order[j + 1] = g_order[j]; j--; }
        g_order[j + 1] = v;
    }
}

static void note_cand(unsigned int obj, int cls)
{
    for (int i = 0; i < g_ncand; i++) if (g_cand_obj[i] == obj) return;
    if (g_ncand >= 8) return;
    g_cand_obj[g_ncand] = obj;
    g_cand_cls[g_ncand] = cls;
    g_ncand++;
    if (g_lines++ < 150u) {
        unsigned int roff = cls ? ROOT_OFF_EXT : ROOT_OFF_BASE;
        unsigned int root = rd(obj + roff);
        Ls("VP"); Lkv("cls", (unsigned int)cls); Lkh(" obj", obj); Lkh(" root", root);
        if (root && in_seg(root, 40u)) Lkv(" cnt", rd(root + 8));
        Lnl();
    }
}

static void scan_step(unsigned int budget)
{
    if (g_pass > 20 || g_norder == 0) return;
    if (g_scan_oi >= g_norder) { g_scan_oi = 0; g_scan_a = 0; g_pass++;
        if (g_pass <= 20 && g_lines++ < 150u) { Ls("PASS"); Lkv("n", (unsigned int)g_pass); Lkv("cand", (unsigned int)g_ncand); Lnl(); }
        if (g_pass > 20) return;
    }
    struct mrange *sg = &segs[g_order[g_scan_oi]];
    unsigned int start = sg->start, end = sg->end;
    if (end <= start + 0x1840u) { g_scan_oi++; g_scan_a = 0; return; }
    unsigned int limit = end - 0x1840u;
    if (g_scan_a < start || g_scan_a >= limit) g_scan_a = start;
    unsigned int a = g_scan_a;
    unsigned int stop = a + budget;
    if (stop > limit) stop = limit;
    for (; a < stop; a += 4u) {
        unsigned int v = *(volatile unsigned int *)a;
        if (v == g_vt_base) note_cand(a, 0);
        else if (v == g_vt_ext) note_cand(a, 1);
    }
    g_scan_a = a;
    if (g_scan_a >= limit) { g_scan_oi++; g_scan_a = 0; }
}

static void poll_candidates(void)
{
    for (int i = 0; i < g_ncand; i++) {
        int cls = g_cand_cls[i];
        unsigned int obj = g_cand_obj[i];
        unsigned int roff = cls ? ROOT_OFF_EXT : ROOT_OFF_BASE;
        unsigned int root = 0;
        if (!rd_safe(obj + roff, &root) || !root || !in_seg(root, 40u)) continue;
        unsigned int cnt = rd(root + 8);
        if (cnt == 6u && g_install_count < 6u) {
            if (install7(obj, root, cls)) {
                g_install_count++;
                if (g_lines++ < 150u) { Ls("POLLINST"); Lkv("cls", (unsigned int)cls); Lkh(" obj", obj); Lkh(" root", root); Lnl(); }
            }
        } else if (cnt == 7u && !g_installed[cls]) {
            g_installed[cls] = 1;
            if (g_lines++ < 150u) { Ls("POLLSEVEN"); Lkv("cls", (unsigned int)cls); Lkh(" root", root); Lnl(); }
        }
    }
}

static void settext_hook(void *sprite, unsigned id)
{
    unsigned int c = ++g_text_calls;
    scan_step(262144u);
    if ((c & 15u) == 0u) poll_candidates();
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_tab7_scan_marker(void) { return 0x4d330021; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7_scan: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    g_vt_base = vu2 + VT_MENULIST;
    g_vt_ext = vu2 + VT_EXTFLASH;
    Lkv("segs", (unsigned int)nseg); Lkh(" vt_base", g_vt_base); Lkh(" vt_ext", g_vt_ext); Lnl();

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        g_real_settext = (void (*)(void *, unsigned))(obj + LIBOBJ_SETTEXT);
        unsigned int v = 0;
        if (rd_safe(obj + 0x0126c4acu, &v) && v) { g_setimg = (int (*)(void *, unsigned, int))v; }
        unsigned int cur = 0;
        if (rd_safe(vu2 + TEXT_GOT, &cur) && cur) {
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        }
    }

    build_order();
    Lkv("order", (unsigned int)g_norder); Lnl();
    Ls("ctor done (incremental scan in setText)\n");
}
