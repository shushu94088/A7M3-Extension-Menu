/* m3_tab7_state3.c - tab7 状态探针 v3（保守版）
 *
 * v2 崩溃教训：
 *   1) 对“任何 root 有效且 count==6/7 的实例”都写内存 —— 可能写到只读/非 MENU 实例；
 *   2) 在快照里直接调用节点 vtable(+0x10/+0x28/+0x30) —— 参数/语义未验证，崩溃。
 *
 * v3 只做“读 + 一次受保护的写”：
 *   - maps 里记录每段的 w 权限，写之前检查 root/children/child0 全部可写；
 *   - 只对第一个可写候选实例安装一次第 7 大类（后续 count==6 才重装，上限 4 次）；
 *   - 快照只用内存读，不调用任何节点虚函数；
 *   - 继续统计 GEN_Label::setText（v1 已证明安全）；
 *   - 每 1200 帧一次心跳（最多 10 行）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF     0x8d5498u
#define PAS_SLOT_1AC   0x1acu
#define ROOT_OFF       0x181acu
#define TAB_COUNT_OFF  0x1c8u
#define TEXT_GOT       0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define MAX_INST       4
#define MAX_INSTALLS   4

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_slot = 0, g_orig = 0;
static unsigned int g_node7[10] __attribute__((aligned(4)));
static unsigned int g_children7[8] __attribute__((aligned(4)));
static unsigned int g_vu2 = 0;
static int (*g_setimg)(void *, unsigned, int) = 0;

static volatile unsigned int *g_text_slot = 0;
static void (*g_real_settext)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0;
static volatile unsigned int g_text_last = 0;

static unsigned int g_inst[MAX_INST];      /* 候选实例 */
static unsigned int g_inst_root[MAX_INST];
static unsigned int g_inst_cnt[MAX_INST];
static int g_ninst = 0;
static unsigned int g_menu_self = 0;       /* 真正安装过的 MENU 实例 */
static unsigned int g_installs = 0;
static unsigned int g_last_cnt = 0;
static unsigned int g_lines = 0;
static unsigned int g_frames = 0;
static unsigned int g_text_mark = 0;
static unsigned int g_snap[9];
static int g_snap_ok = 0;
static unsigned int g_seen0[8];
static int g_nseen0 = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7state3.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        if (p + 1 < le && mbuf[p] == ' ') {
            /* perms 形如 r-xp */
            unsigned long q = p + 1;
            if (q + 1 < le && mbuf[q + 1] == 'w') w = 1;
        }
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

/* ---------- 安装第 7 大类（写前全量校验可写） ---------- */
static int do_install(unsigned int self, unsigned int root)
{
    unsigned int children = 0, count = 0, child0 = 0, c0ch = 0;
    if (!rd_safe(root + 4, &children) || !rd_safe(root + 8, &count)) return 0;
    if (count != 6u) return 0;
    if (!in_w(root, 40u) || !in_w(children, 6u * 4u)) { Ls("not writable, skip\n"); return 0; }
    if (!rd_safe(children, &child0) || !in_w(child0, 40u)) { Ls("child0 not writable\n"); return 0; }
    if (!rd_safe(child0 + 4, &c0ch) || !in_w(c0ch, 4u)) { Ls("child0 children not writable\n"); return 0; }
    for (int i = 0; i < 10; i++) g_node7[i] = *(volatile unsigned int *)(child0 + (unsigned int)i * 4u);
    g_node7[4] = root;
    g_node7[5] = 2u;
    g_node7[6] = 1u;
    g_node7[7] = 7u;
    g_node7[8] = 7u;
    g_node7[9] = 1u;
    for (unsigned int i = 0; i < 6; i++) g_children7[i] = *(volatile unsigned int *)(children + i * 4u);
    g_children7[6] = (unsigned int)g_node7;
    *(volatile unsigned int *)(root + 4) = (unsigned int)g_children7;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8) = 7u;
    *(volatile unsigned int *)(self + TAB_COUNT_OFF) = 7u;
    __asm__ volatile("dsb" ::: "memory");
    g_installs++;
    if (g_lines++ < 80u) {
        Ls("INST"); Lkh(" self", self); Lkh(" root", root);
        Lkh(" n7", (unsigned int)g_node7);
        Lkv(" n7cnt", rd((unsigned int)g_node7 + 8u));
        Lkv(" n7sel", rd((unsigned int)g_node7 + 0x18u));
        Lkv(" n7depth", rd((unsigned int)g_node7 + 0x14u));
        Lkh(" n7ch0", rd((unsigned int)g_node7 + 4u));
        Lkv(" inst#", g_installs);
        Lnl();
    }
    if (g_vu2) {
        patch_rect(g_vu2 + 0x790db4u, 6, 533, 0, 91, 66);
        patch_rect(g_vu2 + 0x790e34u, 6, 533, 0, 91, 66);
    }
    return 1;
}

static int find_inst(unsigned int self)
{
    for (int i = 0; i < g_ninst; i++) if (g_inst[i] == self) return i;
    return -1;
}

static void note_inst(unsigned int self, unsigned int root, unsigned int cnt)
{
    if (g_ninst >= MAX_INST) return;
    g_inst[g_ninst] = self;
    g_inst_root[g_ninst] = root;
    g_inst_cnt[g_ninst] = cnt;
    g_ninst++;
    if (g_lines++ < 80u) {
        Ls("CAND"); Lkv("i", (unsigned int)(g_ninst - 1)); Lkh(" self", self);
        Lkh(" root", root); Lkv(" cnt", cnt);
        Lkv(" rootw", (unsigned int)in_w(root, 40u));
        Lnl();
    }
}

/* ---------- 状态快照（只读） ---------- */
static void snapshot(unsigned int self)
{
    unsigned int root = 0;
    unsigned int s[9];
    s[0] = rd(self + TAB_COUNT_OFF);
    s[1] = rd(self + 0x1ccu);
    s[2] = rd(self + 0x1d0u);
    s[3] = rd(self + 0x1d4u);
    s[4] = rd(self + 0x1d8u);
    s[5] = rd(self + 0x1dcu);
    s[6] = rd(self + 0x1bcu) & 0xffu;
    if (rd_safe(self + ROOT_OFF, &root) && root) { s[7] = rd(root + 0x18u); s[8] = rd(root + 8u); }
    else { s[7] = 0xffffffffu; s[8] = 0xffffffffu; }

    int same = 0;
    if (g_snap_ok) {
        same = 1;
        for (int i = 0; i < 9; i++) if (s[i] != g_snap[i]) same = 0;
    }
    if (same) return;
    for (int i = 0; i < 9; i++) g_snap[i] = s[i];
    g_snap_ok = 1;
    g_last_cnt = s[8];
    if (g_lines++ > 160u) return;

    ensure_log();
    if (lfd < 0) return;
    Ls("T"); Lkh(" self", self); Lkh(" root", root);
    Lkv("c8", s[0]); Lkv("cc", s[1]); Lkv("d0", s[2]); Lkv("d4", s[3]);
    Lkv("d8", s[4]); Lkv("dc", s[5]); Lkv("bc", s[6]); Lkv("rsel", s[7]);
    Lkv("rcnt", s[8]); Lkv("c4", rd(self + 0x1c4u));
    Lkv("txt", g_text_calls - g_text_mark);
    Lkv("lastid", g_text_last);
    Lnl();
    g_text_mark = g_text_calls;

    if (root && in_seg(root, 40)) {
        unsigned int ch = rd(root + 4);
        Ls("K root"); Lkv(" vptr", rd(root));
        Lkv(" count", rd(root + 8));
        Lkv(" sel", rd(root + 0x18));
        Lkv(" depth", rd(root + 0x14));
        Lkv(" ch", ch);
        Lnl();
        if (in_seg(ch, 8u * 4u)) {
            Ls("K ch");
            for (int i = 0; i < 8; i++) { Ls(" "); Lh2(rd(ch + (unsigned int)i * 4u)); }
            Lnl();
        }
        if (in_seg(ch, 8u * 4u)) {
            for (int i = 0; i < 8; i++) {
                unsigned int n = rd(ch + (unsigned int)i * 4u);
                if (!n || !in_seg(n, 40)) continue;
                Ls("K n"); Lkv("i", (unsigned int)i);
                Lkv(" count", rd(n + 8));
                Lkv(" sel", rd(n + 0x18));
                Lkv(" depth", rd(n + 0x14));
                Lkv(" phys", rd(n + 0x20));
                Lkv(" state", rd(n + 0x24));
                Lkh(" ch", rd(n + 4));
                Lnl();
            }
        }
    }
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    g_text_last = id;
    if (g_real_settext) g_real_settext(sprite, id);
}

static int w_update(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
    unsigned int self = a0;
    unsigned int root = 0, cnt = 0;
    int have_root = rd_safe(self + ROOT_OFF, &root) && root && rd_safe(root + 8, &cnt);

    if (!have_root) {
        int seen = 0;
        for (int i = 0; i < g_nseen0; i++) if (g_seen0[i] == self) seen = 1;
        if (!seen && g_nseen0 < 8) {
            g_seen0[g_nseen0++] = self;
            if (g_lines++ < 80u) { Ls("SELF0"); Lkh(" self", self); Lkv(" n", (unsigned int)g_nseen0); Lnl(); }
        }
    }

    if (g_menu_self == 0) {
        if (have_root && (cnt == 6u || cnt == 7u)) {
            if (find_inst(self) < 0) note_inst(self, root, cnt);
            if (in_w(root, 40u) && g_installs < MAX_INSTALLS) {
                if (cnt == 6u) {
                    if (do_install(self, root)) g_menu_self = self;
                } else {
                    g_menu_self = self;   /* 已经是 7，说明之前装过 */
                    if (g_lines++ < 80u) { Ls("ADOPT"); Lkh(" self", self); Lkh(" root", root); Lnl(); }
                }
            }
        }
    } else if (self == g_menu_self && have_root) {
        /* 节点树被重建时 count 会掉回 6，重装（有上限） */
        if (cnt == 6u && g_installs < MAX_INSTALLS) do_install(self, root);
    }

    if (g_menu_self && self == g_menu_self) {
        if (g_setimg) {
            g_setimg((void *)(self + 0x2720u), 0x0205c6bdu, 1);
            g_setimg((void *)(self + 0x1840u), 0x020cc117u, 1);
        }
        snapshot(self);
    }

    g_frames++;
    if (g_frames % 1200u == 0u && g_lines < 60u) {
        ensure_log();
        Ls("H"); Lkv("frames", g_frames); Lkv("inst", (unsigned int)g_ninst);
        Lkv("install", g_installs); Lkv("txt", g_text_calls);
        Lkh("menu", g_menu_self); Lkv("rcnt", g_last_cnt);
        Lnl();
    }
    return rc;
}

__attribute__((visibility("default")))
int m3_tab7_state_marker(void) { return 0x4d33001b; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7_state3: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    Lkv("segs", (unsigned int)nseg); Lnl();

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
            Ls("text hook ok, old="); Lh2(cur); Lnl();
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
