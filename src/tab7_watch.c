/* m3_tab7_watch.c - 只读：观察我们 3 行的 selected/state 字段变化（寻找“按键事件”信号）
 * 链在现有 setText 钩子之后（调用 GOT 里的上一个钩子，保持 persist 的重装逻辑）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF 0xa673dcu
#define TEXT_GOT 0x8e5ae8u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_vu2 = 0;
static unsigned int g_prev = 0;
static unsigned int g_text_calls = 0;
static unsigned int g_lines = 0;
static int g_sig_valid = 0;
static unsigned int g_sig[16];

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7watch.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static void watch(void)
{
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cnt = rd(root + 8u);
    if (cnt != 7u || !in_seg(ch, 28u)) return;
    unsigned int cat = rd(ch + 24u);
    if (!in_seg(cat, 40u)) return;
    unsigned int items = rd(cat + 4u);
    unsigned int n = rd(cat + 8u);
    if (n == 0u || n > 8u || !in_seg(items, 4u)) return;

    unsigned int sig[16];
    int k = 0;
    sig[k++] = rd(cat + 0x18u);
    sig[k++] = rd(cat + 0x24u);
    for (unsigned int i = 0; i < n && k + 3 < 16; i++) {
        unsigned int nd = rd(items + i * 4u);
        if (!in_seg(nd, 40u)) { sig[k++] = 0xffffffffu; sig[k++] = 0xffffffffu; continue; }
        sig[k++] = rd(nd + 0x18u);
        sig[k++] = rd(nd + 0x24u);
        sig[k++] = rd(nd + 0x1cu);
    }
    if (g_sig_valid) {
        int same = 1;
        for (int i = 0; i < k; i++) if (sig[i] != g_sig[i]) same = 0;
        if (same) return;
    }
    g_sig_valid = 1;
    for (int i = 0; i < k; i++) g_sig[i] = sig[i];
    if (g_lines++ > 300u) return;
    Ls("W cat_sel"); Ld2(sig[0]); Ls(" cat_st"); Ld2(sig[1]);
    int idx = 2;
    for (unsigned int i = 0; i < n && idx + 2 < 16; i++) {
        Ls(" | i"); Ld2(i); Ls(" sel"); Ld2(sig[idx]); Ls(" st"); Ld2(sig[idx + 1]); Ls(" a"); Ld2(sig[idx + 2]);
        idx += 3;
    }
    Lnl();
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 63u) == 0u) watch();
    if (g_prev) ((void (*)(void *, unsigned))g_prev)(sprite, id);
}

__attribute__((visibility("default")))
int m3_tab7_watch_marker(void) { return 0x4d33003d; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_watch: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();
    if (!in_seg(vu2 + TEXT_GOT, 4u)) { Ls("got unmapped\n"); return; }
    g_prev = *(volatile unsigned int *)(vu2 + TEXT_GOT);
    Lkh("prev settext", g_prev); Lnl();
    mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&settext_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("watch installed\n");
}
