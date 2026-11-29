/* m3_spk_trace.c - 钩住 ObjSystemSound vtable 全部 16 槽，记录调用 */
#include "m3_sys.h"
#include "m3_log.h"

#define OBJ_VT_SLOT 0x0126f75cu
#define NSLOT 16
#define MAXLOG 40

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_vt = 0;
static unsigned int g_orig[NSLOT];
static volatile unsigned int g_calls[NSLOT];
static volatile unsigned int g_logged = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7spktrace.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static void rec(int idx, unsigned int a0, unsigned int a1, unsigned int a2)
{
    g_calls[idx]++;
    if (g_logged >= MAXLOG) return;
    g_logged++;
    Ls("CALL"); Lkd("s", (unsigned int)idx); Lkd("n", g_calls[idx]);
    Lkh(" self", a0); Lkh(" a1", a1); Lkh(" a2", a2); Lnl();
}

#define WRAP(N) \
    static int w##N(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3) \
    { \
        rec(N, a0, a1, a2); \
        return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig[N])(a0, a1, a2, a3); \
    }
WRAP(0) WRAP(1) WRAP(2) WRAP(3) WRAP(4) WRAP(5) WRAP(6) WRAP(7)
WRAP(8) WRAP(9) WRAP(10) WRAP(11) WRAP(12) WRAP(13) WRAP(14) WRAP(15)

static unsigned int g_wrappers[NSLOT];

__attribute__((visibility("default")))
int m3_spk_trace_marker(void) { return 0x4d330111; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_spktrace: enter\n");
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    g_wrappers[0] = (unsigned int)&w0; g_wrappers[1] = (unsigned int)&w1;
    g_wrappers[2] = (unsigned int)&w2; g_wrappers[3] = (unsigned int)&w3;
    g_wrappers[4] = (unsigned int)&w4; g_wrappers[5] = (unsigned int)&w5;
    g_wrappers[6] = (unsigned int)&w6; g_wrappers[7] = (unsigned int)&w7;
    g_wrappers[8] = (unsigned int)&w8; g_wrappers[9] = (unsigned int)&w9;
    g_wrappers[10] = (unsigned int)&w10; g_wrappers[11] = (unsigned int)&w11;
    g_wrappers[12] = (unsigned int)&w12; g_wrappers[13] = (unsigned int)&w13;
    g_wrappers[14] = (unsigned int)&w14; g_wrappers[15] = (unsigned int)&w15;

    g_vt = rd(g_obj + OBJ_VT_SLOT) + 8u;
    Lkh("obj", g_obj); Lkh("vt", g_vt); Lnl();
    if (!g_vt || !in_seg(g_vt, 4u * NSLOT)) { Ls("vt invalid\n"); return; }
    /* vtable 在 .data.rel.ro（只读），改权限后替换槽 */
    mprotect_rw(g_vt & ~0xFFFu, 0x2000u, 3);
    for (int i = 0; i < NSLOT; i++) {
        g_orig[i] = *(volatile unsigned int *)(g_vt + i * 4u);
        if (!g_orig[i]) continue;
        *(volatile unsigned int *)(g_vt + i * 4u) = g_wrappers[i];
    }
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("slots hooked\n");
    Ls("done\n");
}
