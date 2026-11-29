/* m3_self_probe.c - 只读：抓菜单控件 self 并记录状态字段 */
#include "m3_sys.h"
#include "m3_log.h"

#define VT_BASE   0x8d5498u
#define VT_EXT    0x8cf2d8u
#define SLOT      0x1acu
#define MAX_SELF  4

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_vu2 = 0;

static unsigned int g_slot_base = 0, g_orig_base = 0;
static unsigned int g_slot_ext = 0, g_orig_ext = 0;
static unsigned int g_self[MAX_SELF];
static int g_nself = 0;
static unsigned int g_sig[MAX_SELF][8];
static int g_sig_ok[MAX_SELF];
static volatile unsigned int g_lines = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7self.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
static void Lkd(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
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
        if (e > s) { segs[c].start = s; segs[c].end = e; c++; }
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
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static void observe(unsigned int self)
{
    int idx = -1;
    for (int i = 0; i < g_nself; i++) if (g_self[i] == self) { idx = i; break; }
    if (idx < 0) {
        if (g_nself >= MAX_SELF) return;
        idx = g_nself++;
        g_self[idx] = self;
        if (g_lines++ < 60u) { Ls("SELF"); Lkd("i", (unsigned int)idx); Lkh("self", self); Lnl(); }
    }
    unsigned int s[8];
    s[0] = rd(self + 0x1e0u);
    s[1] = rd(self + 0x1d4u);
    s[2] = rd(self + 0x1d8u);
    s[3] = rd(self + 0x1dcu);
    s[4] = rd(self + 0x1bcu) & 0xffu;
    s[5] = rd(self + 0x1c8u);
    s[6] = rd(self + 0x1ccu);
    s[7] = rd(self + 0x1d0u);
    if (g_sig_ok[idx]) {
        int same = 1;
        for (int i = 0; i < 8; i++) if (s[i] != g_sig[idx][i]) same = 0;
        if (same) return;
    }
    g_sig_ok[idx] = 1;
    for (int i = 0; i < 8; i++) g_sig[idx][i] = s[i];
    if (g_lines++ > 200u) return;
    Ls("ST"); Lkd("i", (unsigned int)idx);
    Lkd("e0", s[0]); Lkd("d4", s[1]); Lkd("d8", s[2]); Lkd("dc", s[3]);
    Lkd("bc", s[4]); Lkd("c8", s[5]); Lkd("cc", s[6]); Lkd("d0", s[7]);
    Lnl();
}

static int w_base(unsigned int a, unsigned int b, unsigned int c, unsigned int d)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_base)(a, b, c, d);
    observe(a);
    return rc;
}
static int w_ext(unsigned int a, unsigned int b, unsigned int c, unsigned int d)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_ext)(a, b, c, d);
    observe(a);
    return rc;
}

__attribute__((visibility("default")))
int m3_self_probe_marker(void) { return 0x4d330090; }

static void hook_slot(unsigned int slot, unsigned int fn, unsigned int *orig)
{
    unsigned int cur = rd(slot);
    Lkh("slot", slot); Lkh("cur", cur); Lnl();
    if (!in_seg(slot, 4u) || !cur) return;
    *orig = cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = fn;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("hooked\n");
}

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_self: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();
    g_slot_base = vu2 + VT_BASE + SLOT;
    g_slot_ext = vu2 + VT_EXT + SLOT;
    hook_slot(g_slot_base, (unsigned int)&w_base, &g_orig_base);
    hook_slot(g_slot_ext, (unsigned int)&w_ext, &g_orig_ext);
    Ls("ctor done\n");
}
