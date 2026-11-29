/* m3_tab7_both.c - 第 7 大类安装器（顶栏 + 正文两个类）
 *
 * 关键发现：
 *   PAS_MenuListTab        vtable vu2+0x8d5498, update 槽 +0x1ac, 根节点 +0x181ac
 *   PAS_ExtFlashMenuListTab vtable vu2+0x8cf2d8, update 槽 +0x1ac, 根节点 +0x183cc
 * 之前只装了前者 → 顶栏 7 个图标，正文仍是 6 类 → 第 7 页空白。
 *
 * 本插件同时 hook 两个 vtable 的 +0x1ac，按实例 vptr 判断类别，
 * 对“根节点有效且 count==6”的实例各装一份第 7 大类（克隆第 1 大类）。
 * 所有写操作前校验段可写；状态变化只读记录。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define VT_MENULIST   0x8d5498u
#define VT_EXTFLASH   0x8cf2d8u
#define SLOT_UPDATE   0x1acu
#define ROOT_OFF_BASE 0x181acu
#define ROOT_OFF_EXT  0x183ccu
#define TAB_COUNT_OFF 0x1c8u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static int (*g_setimg)(void *, unsigned, int) = 0;

static unsigned int g_slot_base = 0, g_orig_base = 0;
static unsigned int g_slot_ext = 0, g_orig_ext = 0;

static unsigned int g_node7[2][10] __attribute__((aligned(4)));
static unsigned int g_children7[2][8] __attribute__((aligned(4)));

static unsigned int g_seen[2];        /* 每类第一次看到的实例 */
static unsigned int g_seen_root[2];
static unsigned int g_seen_cnt[2];
static int g_seen_ok[2];
static int g_installed[2];
static unsigned int g_snap[2][9];
static int g_snap_ok[2];
static unsigned int g_lines = 0;
static unsigned int g_frames = 0;

/* ---------- 日志 ---------- */
static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7both.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        int w = 0;
        if (p + 1 < le && mbuf[p] == ' ' && mbuf[p + 2] == 'w') w = 1;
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

/* ---------- 安装 ---------- */
static int install7(unsigned int self, unsigned int root, int cls)
{
    unsigned int children = 0, count = 0, child0 = 0, c0ch = 0;
    if (!rd_safe(root + 4, &children) || !rd_safe(root + 8, &count)) return 0;
    if (count != 6u) return 0;
    if (!in_w(root, 40u) || !in_w(children, 6u * 4u)) { Ls("skip: not writable\n"); return 0; }
    if (!rd_safe(children, &child0) || !in_w(child0, 40u)) { Ls("skip: child0\n"); return 0; }
    if (!rd_safe(child0 + 4, &c0ch) || !in_w(c0ch, 4u)) { Ls("skip: child0 ch\n"); return 0; }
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
    if (g_lines++ < 120u) {
        Ls("INST"); Lkv("cls", (unsigned int)cls); Lkh(" self", self); Lkh(" root", root);
        Lkh(" n7", (unsigned int)n7);
        Lkv(" n7cnt", rd((unsigned int)n7 + 8u));
        Lkh(" n7ch0", rd((unsigned int)n7 + 4u));
        Lnl();
    }
    if (cls == 0) {
        patch_rect(g_vu2 + 0x790db4u, 6, 533, 0, 91, 66);
        patch_rect(g_vu2 + 0x790e34u, 6, 533, 0, 91, 66);
    }
    return 1;
}

static void snapshot(unsigned int self, unsigned int root, int cls)
{
    unsigned int s[9];
    s[0] = rd(self + TAB_COUNT_OFF);
    s[1] = rd(self + 0x1ccu);
    s[2] = rd(self + 0x1d0u);
    s[3] = rd(self + 0x1d4u);
    s[4] = rd(self + 0x1d8u);
    s[5] = rd(self + 0x1dcu);
    s[6] = rd(self + 0x1bcu) & 0xffu;
    s[7] = rd(root + 0x18u);
    s[8] = rd(root + 8u);
    int same = 0;
    if (g_snap_ok[cls]) {
        same = 1;
        for (int i = 0; i < 9; i++) if (s[i] != g_snap[cls][i]) same = 0;
    }
    if (same) return;
    for (int i = 0; i < 9; i++) g_snap[cls][i] = s[i];
    g_snap_ok[cls] = 1;
    if (g_lines++ > 200u) return;
    Ls("T"); Lkv("cls", (unsigned int)cls); Lkh("self", self); Lkh("root", root);
    Lkv("c8", s[0]); Lkv("cc", s[1]); Lkv("d0", s[2]); Lkv("d4", s[3]);
    Lkv("d8", s[4]); Lkv("dc", s[5]); Lkv("bc", s[6]); Lkv("rsel", s[7]); Lkv("rcnt", s[8]);
    Lnl();
}

static int w_update(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3, int cls)
{
    unsigned int self = a0;
    unsigned int vptr = rd(self);
    unsigned int root = 0;
    unsigned int root_off = (cls == 0) ? ROOT_OFF_BASE : ROOT_OFF_EXT;
    int rc = cls == 0
        ? ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_base)(a0, a1, a2, a3)
        : ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_ext)(a0, a1, a2, a3);

    if (!g_seen_ok[cls] && vptr == g_vu2 + (cls == 0 ? VT_MENULIST : VT_EXTFLASH)) {
        if (rd_safe(self + root_off, &root) && root) {
            unsigned int cnt = rd(root + 8);
            g_seen_ok[cls] = 1; g_seen[cls] = self; g_seen_root[cls] = root; g_seen_cnt[cls] = cnt;
            if (g_lines++ < 120u) {
                Ls("SEEN"); Lkv("cls", (unsigned int)cls); Lkh(" self", self);
                Lkh(" root", root); Lkv(" cnt", cnt); Lkh(" rootw?", (unsigned int)in_w(root, 40u));
                Lnl();
            }
        }
    }
    if (g_seen_ok[cls] && self == g_seen[cls]) {
        if (rd_safe(self + root_off, &root) && root) {
            if (rd(root + 8) == 6u) install7(self, root, cls);
            else if (!g_installed[cls] && rd(root + 8) == 7u) {
                g_installed[cls] = 1;
                if (g_lines++ < 120u) { Ls("ADOPT7"); Lkv("cls", (unsigned int)cls); Lkh(" root", root); Lnl(); }
            }
            snapshot(self, root, cls);
        }
    }
    if (cls == 0 && g_installed[0] && g_setimg && self == g_seen[0]) {
        g_setimg((void *)(self + 0x2720u), 0x0205c6bdu, 1);
        g_setimg((void *)(self + 0x1840u), 0x020cc117u, 1);
    }
    g_frames++;
    if (g_frames % 1500u == 0u && g_lines < 80u) {
        Ls("H"); Lkv("frames", g_frames); Lkv("b", (unsigned int)g_installed[0]);
        Lkv("e", (unsigned int)g_installed[1]);
        Lkh("rb", g_seen_root[0]); Lkh("re", g_seen_root[1]);
        Lnl();
    }
    return rc;
}

static int w_base(unsigned int a, unsigned int b, unsigned int c, unsigned int d) { return w_update(a, b, c, d, 0); }
static int w_ext(unsigned int a, unsigned int b, unsigned int c, unsigned int d) { return w_update(a, b, c, d, 1); }

__attribute__((visibility("default")))
int m3_tab7_both_marker(void) { return 0x4d330020; }

static void hook_slot(unsigned int vu2, unsigned int vt_off, unsigned int fn, unsigned int *slot_out, unsigned int *orig_out)
{
    unsigned int slot = vu2 + vt_off + SLOT_UPDATE;
    unsigned int cur = 0;
    if (!rd_safe(slot, &cur)) { Ls("slot unmapped\n"); return; }
    Lkh("slot", slot); Lkh(" cur", cur); Lnl();
    if (!in_seg(cur, 4)) { Ls("slot not mapped\n"); return; }
    *orig_out = cur;
    *slot_out = slot;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = fn;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
}

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7_both: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        unsigned int v = 0;
        if (rd_safe(obj + 0x0126c4acu, &v) && v) { g_setimg = (int (*)(void *, unsigned, int))v; }
    }

    hook_slot(vu2, VT_MENULIST, (unsigned int)&w_base, &g_slot_base, &g_orig_base);
    hook_slot(vu2, VT_EXTFLASH, (unsigned int)&w_ext, &g_slot_ext, &g_orig_ext);
    Ls("hooks done\n");
}
