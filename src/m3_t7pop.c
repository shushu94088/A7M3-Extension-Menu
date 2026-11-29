/* m3_t7pop.c - 接管 PAS_MenuListPopup::openMenuPopup（只记录，不动作）
 *
 * 文档 24 已验证：openMenuPopup 的 GOT 槽在 viewUnified2+0x8e4d88，
 * 真实函数 = viewUnified2 + 0x54fefd，第 3 个参数是被按下的 CmnViewSettingNode*。
 *
 * 本插件不装任何树、不改任何节点，只做两件事：
 *   1. 在 GOT 上挂一层"旁观"包装：记录 node、selected、count，以及前几个 child 的 state；
 *   2. 记录 openMenuPopup 的调用返回点（lr），用于确认调用链。
 * 记录完立即原样转发给真实函数，行为与原生完全一致。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define POPUP_GOT    0x8e4d88u
#define POPUP_REAL   0x54fefdu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static int (*g_real_popup)(void *, void *, void *) = 0;
static unsigned int g_logs = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7pop.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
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
    unsigned long nl = slen(name), i = 0;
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
        int w = 0;
        if (p + 2 < le && mbuf[p] == ' ') w = (mbuf[p + 2] == 'w');
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; c++; }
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

static void dump_node(const char *tag, unsigned int n)
{
    Ls(tag); Lkh(" n", n); Lkv(" cnt", rd(n + 8u)); Lkv(" sel", rd(n + 0x18u));
    Lkv(" idx", rd(n + 0x20u)); Lkv(" st", rd(n + 0x24u)); Lnl();
    unsigned int ch = rd(n + 4u);
    if (!in_seg(ch, 4u)) return;
    for (unsigned int i = 0; i < rd(n + 8u) && i < 4u; i++) {
        unsigned int c = rd(ch + i * 4u);
        Ls("   ch"); Lkv(" i", i); Lkh(" p", c); Lkv(" st", in_seg(c, 40u) ? rd(c + 0x24u) : 0);
        Lkv(" sel", in_seg(c, 40u) ? rd(c + 0x18u) : 0); Lnl();
    }
}

static int popup_hook(void *popup, void *info, void *node)
{
    unsigned int lr = (unsigned int)__builtin_return_address(0);
    if (g_logs < 40u) {
        g_logs++;
        Ls("POP"); Lkh(" lr", lr - g_vu2); Lkh(" popup", (unsigned int)popup);
        Lkh(" info", (unsigned int)info); Lkh(" node", (unsigned int)node); Lnl();
        if (node && in_seg((unsigned int)node, 40u)) dump_node("   NODE", (unsigned int)node);
    }
    return g_real_popup(popup, info, node);
}

__attribute__((visibility("default")))
int m3_t7pop_marker(void) { return 0x4d3300d1; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_t7pop: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int slot = g_vu2 + POPUP_GOT;
    unsigned int cur = rd(slot);
    Lkh("slot", slot); Lkh("cur", cur); Lkv("off", cur - g_vu2); Lnl();
    if (!in_seg(slot, 4u) || !in_w(slot, 4u)) { Ls("slot not writable\n"); return; }

    /* 真实函数可能还没被解析（PLT stub）→ 直接用固定地址 0x54fefd */
    g_real_popup = (int (*)(void *, void *, void *))(g_vu2 + POPUP_REAL);
    if (cur == g_vu2 + POPUP_REAL) { Ls("slot already resolved\n"); }

    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&popup_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("popup hook ok\n");
}
