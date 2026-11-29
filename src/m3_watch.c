/* m3_watch.c - 纯只读：记录「原生行弹窗选完后，引擎把结果写到哪个字段」
 *
 * 不替换任何节点、不改任何字段、不装 mgr。
 * 只做：
 *   1) openMenuPopup 旁路观察：记录被打开的行节点指针与其前后快照
 *   2) setText 旁路观察：每次被调用时，把目标行节点及其子节点的关键字段快照一次
 *      （只在字段变化时写日志，避免刷屏）
 *
 * 目标：找出「用户选中后引擎写到哪」——行 selected? 子 state? 别的?
 */
#include "m3_sys.h"
#include "m3_log.h"

#define POPUP_GOT     0x8e4d88u
#define POPUP_REAL    0x54fefdu
#define TEXT_GOT      0x8e5ae8u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static int (*g_real_popup)(void *, void *, void *) = 0;
static unsigned int g_logs = 0;
static unsigned int g_target = 0;          /* 最近一次 openMenuPopup 的节点 */
static unsigned int g_last_sig = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7watch.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        int w = 0, acc = 0;
        if (p + 3 < le && mbuf[p] == ' ') { w = (mbuf[p + 2] == 'w'); acc = (mbuf[p + 3] == 'x'); }
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; segs[c].a = acc; c++; }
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
static int in_x(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return segs[i].a;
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

/* 对目标节点做完整快照（只看“结构类”字段，避免读越界） */
static unsigned int snapshot(const char *tag, unsigned int n, unsigned int lr)
{
    if (!n || !in_seg(n, 40u)) return 0;
    unsigned int sig = (rd(n + 0x18u) & 0xffu)
                     | ((rd(n + 0x20u) & 0xffu) << 8)
                     | ((rd(n + 0x24u) & 0xffu) << 16);
    unsigned int ch = rd(n + 4u);
    unsigned int cnt = rd(n + 8u);
    for (unsigned int i = 0; i < cnt && i < 4u; i++) {
        if (!in_seg(ch, 4u)) break;
        unsigned int c = rd(ch + i * 4u);
        if (!in_seg(c, 40u)) break;
        sig ^= (rd(c + 0x24u) & 0xffu) << (24 + i * 4u);
    }
    if (sig == g_last_sig) return sig;
    g_last_sig = sig;
    if (g_logs++ > 120u) return sig;
    Ls(tag); Lkh(" n", n); Lkh(" lr", lr - g_vu2);
    Lkv(" sel", rd(n + 0x18u)); Lkv(" idx", rd(n + 0x20u)); Lkv(" st", rd(n + 0x24u));
    Lkv(" cnt", cnt); Lnl();
    for (unsigned int i = 0; i < cnt && i < 4u; i++) {
        if (!in_seg(ch, 4u)) break;
        unsigned int c = rd(ch + i * 4u);
        if (!in_seg(c, 40u)) break;
        Ls("   c"); Lkv(" i", i); Lkh(" p", c);
        Lkv(" sel", rd(c + 0x18u)); Lkv(" st", rd(c + 0x24u));
        Lkv(" idx", rd(c + 0x20u)); Lkh(" props", rd(c + 0x0cu)); Lnl();
    }
    return sig;
}

static int popup_hook(void *popup, void *info, void *node)
{
    unsigned int lr = (unsigned int)__builtin_return_address(0);
    unsigned int n = (unsigned int)node;
    g_target = n;
    g_last_sig = 0;
    Ls("POPUP"); Lkh(" lr", lr - g_vu2); Lkh(" node", n);
    if (in_seg(n, 40u)) { Lkv(" cnt", rd(n + 8u)); Lkv(" sel", rd(n + 0x18u)); }
    Lnl();
    if (in_seg(n, 40u)) snapshot("  PRE", n, lr);
    return g_real_popup(popup, info, node);
}

static void settext_hook(void *sprite, unsigned id)
{
    unsigned int lr = (unsigned int)__builtin_return_address(0);
    if (g_target) snapshot("POST", g_target, lr);
    if (g_real_st) g_real_st(sprite, id);
}

__attribute__((visibility("default")))
int m3_watch_marker(void) { return 0x4d3300f1; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_watch: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_vu2) { Ls("no vu2\n"); return; }
    parse_maps();
    Lkv("segs", (unsigned int)nseg); Lnl();

    {
        unsigned int slot = g_vu2 + TEXT_GOT;
        if (in_seg(slot, 4u) && in_w(slot, 4u)) {
            g_real_st = (void (*)(void *, unsigned))rd(slot);
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text watch ok\n");
        }
    }
    {
        unsigned int slot = g_vu2 + POPUP_GOT;
        if (in_seg(slot, 4u) && in_w(slot, 4u)) {
            g_real_popup = (int (*)(void *, void *, void *))(g_vu2 + POPUP_REAL);
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&popup_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("popup watch ok\n");
        }
    }
    (void)in_x;
    Ls("ctor done\n");
}
