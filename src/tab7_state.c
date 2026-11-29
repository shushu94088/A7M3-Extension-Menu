/* m3_tab7_state.c - tab7 状态探针
 *
 * 目的：找出「第 7 个 tab 图标出现、但内容页空白」的原因。
 * 做法（全部纯 RAM）：
 *   1. 沿用 tab7_icon4：hook PAS_MenuListTab vtable +0x1ac（update），
 *      首次调用后安装第 7 大类节点（克隆第 1 大类）+ rect 表第 7 项 + 每帧 setImage；
 *   2. 每次 update 之后读取 PAS 实例的菜单状态字段
 *      (+0x1c8 大类数 / +0x1cc / +0x1d0 / +0x1d4 / +0x1d8 / +0x1dc /
 *       +0x1bc / +0x1c4)，状态变化时写一行日志；
 *   3. 状态变化时顺便复刻 update 内部 0x582660 的节点遍历
 *      （节点 vtable +0x10 / +0x28 / +0x30），记录每一层的返回值；
 *   4. hook viewUnified2 GOT 0x8e5ae8 = GEN_Label::setText(res)，
 *      统计两次状态变化之间的文字设置次数与最后资源号（判断行是否被填充）。
 *
 * 日志：/tmp/jiritsu/tab7state.txt（flash，持久，跨重启可读）
 */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF     0x8d5498u
#define PAS_SLOT_1AC   0x1acu
#define ROOT_OFF       0x181acu
#define TAB_COUNT_OFF  0x1c8u
#define TEXT_GOT       0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_slot = 0, g_orig = 0, g_done = 0;
static unsigned int g_node7[10] __attribute__((aligned(4)));
static unsigned int g_children7[8] __attribute__((aligned(4)));
static unsigned int g_vu2 = 0;
static int (*g_setimg)(void *, unsigned, int) = 0;

static volatile unsigned int *g_text_slot = 0;
static void (*g_real_settext)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0;
static volatile unsigned int g_text_last = 0;
static volatile unsigned int g_text_lo = 0xffffffffu;
static volatile unsigned int g_text_hi = 0;
static unsigned int g_text_calls_mark = 0;
static unsigned int g_text_last_mark = 0;
static unsigned int g_text_lo_mark = 0, g_text_hi_mark = 0;

static unsigned int g_self = 0;
static unsigned int g_snap[8];
static int g_snap_valid = 0;
static unsigned int g_lines = 0;

/* ---------- 日志 ---------- */
static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7state.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

/* ---------- maps ---------- */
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
    Lkv("rect7x", (unsigned int)(unsigned short)p[0]);
    Lkv("rect7y", (unsigned int)(unsigned short)p[1]);
    Lnl();
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
}

/* ---------- 节点 vtable 访问 ---------- */
typedef int (*nodefn)(unsigned int, unsigned int *);

static unsigned int node_call(unsigned int node, unsigned int vt_off, int *okp)
{
    unsigned int vptr = 0, fn = 0, out = 0;
    *okp = 0;
    if (!node || !in_seg(node, 40)) return 0;
    if (!rd_safe(node, &vptr) || !vptr) return 0;
    if (!rd_safe(vptr + vt_off, &fn) || !in_seg(fn, 4)) return 0;
    int ok = ((nodefn)fn)(node, &out);
    if (!ok) return 0;
    *okp = 1;
    return out;
}

static unsigned int node_child(unsigned int node, int *okp)
{
    return node_call(node, 0x28u, okp);
}

/* ---------- 安装第 7 大类 ---------- */
static void install(unsigned int self)
{
    unsigned int root = 0, children = 0, count = 0;
    if (!rd_safe(self + ROOT_OFF, &root) || !root) { Ls("no root\n"); return; }
    if (!rd_safe(root + 4, &children) || !rd_safe(root + 8, &count)) { Ls("root bad\n"); return; }
    Lkh("root", root); Lkh(" children", children); Lkv(" count", count); Lnl();
    if (count == 7u) {
        Ls("already 7 tabs, reuse node7\n");
        Lkh("node7", rd(root + 4 + 6 * 4));
        Lnl();
        return;
    }
    if (count != 6u || !in_seg(children, 6u * 4u)) { Ls("count/children unexpected\n"); return; }
    unsigned int child0 = 0;
    if (!rd_safe(children, &child0) || !in_seg(child0, 40)) { Ls("child0 bad\n"); return; }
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
    Lkh("installed node7", (unsigned int)g_node7);
    Lkv(" n7cnt", rd((unsigned int)g_node7 + 8));
    Lkv(" n7sel", rd((unsigned int)g_node7 + 0x18));
    Lkv(" n7depth", rd((unsigned int)g_node7 + 0x14));
    Lkh(" n7child0", rd((unsigned int)g_node7 + 4));
    Lnl();
    if (g_vu2) {
        patch_rect(g_vu2 + 0x790db4u, 6, 533, 0, 91, 66);
        patch_rect(g_vu2 + 0x790e34u, 6, 533, 0, 91, 66);
    }
    Ls("tab7 install done\n");
}

/* ---------- 状态快照 ---------- */
static void snapshot(unsigned int self)
{
    unsigned int root = 0;
    unsigned int s[8];
    s[0] = rd(self + TAB_COUNT_OFF);
    s[1] = rd(self + 0x1ccu);
    s[2] = rd(self + 0x1d0u);
    s[3] = rd(self + 0x1d4u);
    s[4] = rd(self + 0x1d8u);
    s[5] = rd(self + 0x1dcu);
    s[6] = rd(self + 0x1bcu) & 0xffu;
    if (rd_safe(self + ROOT_OFF, &root) && root) s[7] = rd(root + 0x18u);
    else s[7] = 0xffffffffu;

    int same = 1;
    if (g_snap_valid) for (int i = 0; i < 8; i++) if (s[i] != g_snap[i]) same = 0;
    if (same) return;
    for (int i = 0; i < 8; i++) g_snap[i] = s[i];
    g_snap_valid = 1;
    if (g_lines++ > 300u) return;

    ensure_log();
    if (lfd < 0) return;
    Ls("T");
    Lkv("c8", s[0]); Lkv("cc", s[1]); Lkv("d0", s[2]); Lkv("d4", s[3]);
    Lkv("d8", s[4]); Lkv("dc", s[5]); Lkv("bc", s[6]); Lkv("rsel", s[7]);
    Lkv("c4", rd(self + 0x1c4u));
    Lkv("txt", g_text_calls - g_text_calls_mark);
    Lkv(" lastid", g_text_last);
    if (g_text_lo != 0xffffffffu) { Lkh(" plo", g_text_lo); Lkh(" phi", g_text_hi); }
    Lnl();

    g_text_calls_mark = g_text_calls;

    /* 复刻 0x582660 的三层遍历 */
    if (root && in_seg(root, 40)) {
        int ok = 0;
        unsigned int v10 = node_call(root, 0x10u, &ok);
        Ls("N0"); Lkv(" v10ok", (unsigned int)ok); Lkv(" v10", v10);
        unsigned int c1 = node_child(root, &ok);
        Lkv(" c1ok", (unsigned int)ok); Lkh(" c1", c1);
        unsigned int v30 = node_call(root, 0x30u, &ok);
        Lkv(" v30ok", (unsigned int)ok); Lkv(" v30", v30);
        Lnl();
        if (c1) {
            unsigned int w10 = node_call(c1, 0x10u, &ok);
            Ls("N1"); Lkv(" v10ok", (unsigned int)ok); Lkv(" v10", w10);
            unsigned int c2 = node_child(c1, &ok);
            Lkv(" c2ok", (unsigned int)ok); Lkh(" c2", c2);
            unsigned int w30 = node_call(c1, 0x30u, &ok);
            Lkv(" v30ok", (unsigned int)ok); Lkv(" v30", w30);
            Lnl();
            if (c2) {
                unsigned int x10 = node_call(c2, 0x10u, &ok);
                Ls("N2"); Lkv(" v10ok", (unsigned int)ok); Lkv(" v10", x10);
                unsigned int c3 = node_child(c2, &ok);
                Lkv(" c3ok", (unsigned int)ok); Lkh(" c3", c3);
                unsigned int x30 = node_call(c2, 0x30u, &ok);
                Lkv(" v30ok", (unsigned int)ok); Lkv(" v30", x30);
                Lnl();
            }
        }
    }
}

/* ---------- hooks ---------- */
static void settext_hook(void *sprite, unsigned id)
{
    unsigned int p = (unsigned int)sprite;
    g_text_calls++;
    g_text_last = id;
    if (p < g_text_lo) g_text_lo = p;
    if (p > g_text_hi) g_text_hi = p;
    if (g_real_settext) g_real_settext(sprite, id);
}

static int w_update(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
    g_self = a0;
    if (!g_done) {
        g_done = 1;
        ensure_log();
        Ls("== tab7_state v1 ==\n");
        install(a0);
        g_text_calls_mark = g_text_calls;
    }
    if (g_setimg) {
        g_setimg((void *)(a0 + 0x2720u), 0x0205c6bdu, 1);
        g_setimg((void *)(a0 + 0x1840u), 0x020cc117u, 1);
    }
    snapshot(a0);
    return rc;
}

__attribute__((visibility("default")))
int m3_tab7_state_marker(void) { return 0x4d330019; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7_state: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        g_real_settext = (void (*)(void *, unsigned))(obj + LIBOBJ_SETTEXT);
        unsigned int cur = 0;
        if (rd_safe(vu2 + TEXT_GOT, &cur) && cur) {
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            g_text_slot = (volatile unsigned int *)(vu2 + TEXT_GOT);
            *g_text_slot = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            Ls("text hook ok, old="); Lh2(cur); Lnl();
        } else {
            Ls("text got unreadable\n");
        }
        unsigned int v = 0;
        if (rd_safe(obj + 0x0126c4acu, &v) && v) { g_setimg = (int (*)(void *, unsigned, int))v; }
    }

    g_slot = vu2 + PAS_VT_OFF + PAS_SLOT_1AC;
    unsigned int cur2 = 0;
    if (!rd_safe(g_slot, &cur2)) { Ls("slot unmapped\n"); return; }
    Lkh("slot cur", cur2); Lnl();
    if (!in_seg(cur2, 4)) { Ls("slot not mapped\n"); return; }
    g_orig = cur2;
    *(volatile unsigned int *)g_slot = (unsigned int)&w_update;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("hook installed, waiting for menu...\n");
}
