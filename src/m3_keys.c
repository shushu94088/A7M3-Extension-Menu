/* m3_keys.c - 主输入队列按键码统计（找快门键码用） */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_RCV   0x0126d3e4u
#define PLT_LO    0x00100000u
#define PLT_HI    0x00107a10u
#define TEXT_GOT  0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define QID_MAIN  0x007a0020u
#define MAXP 48

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_vu2 = 0;

static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0, g_lines = 0;
struct pair { unsigned int code, st, count, w1; };
static volatile struct pair g_p[MAXP];
static volatile int g_np = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7keys.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static int rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_orig_rcv(qid, msg_out, timeout);
    if (rc != 0 || !msg_out || !*msg_out) return rc;
    if ((qid & 0x00ffffffu) != QID_MAIN) return rc;
    const unsigned int *w = (const unsigned int *)*msg_out;
    unsigned int code = w[0], st = w[2], w1 = w[1];
    for (int i = 0; i < g_np; i++) {
        if (g_p[i].code == code) {
            g_p[i].count++;
            g_p[i].st = st;
            g_p[i].w1 = w1;
            return rc;
        }
    }
    if (g_np < MAXP) {
        g_p[g_np].code = code; g_p[g_np].st = st; g_p[g_np].count = 1; g_p[g_np].w1 = w1;
        g_np++;
    }
    return rc;
}

static void dump(void)
{
    if (g_np == 0 || g_lines > 120u) return;
    for (int i = 0; i < g_np; i++) {
        Ls("K"); Lkh(" code", g_p[i].code); Lkd(" cnt", g_p[i].count);
        Lkh(" st", g_p[i].st); Lkh(" w1", g_p[i].w1); Lnl();
        g_lines++;
    }
    Ls("--"); Lnl();
}

static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls % 601u) == 0u) dump();
    if (g_real_st) g_real_st(sprite, id);
}

__attribute__((visibility("default")))
int m3_keys_marker(void) { return 0x4d330130; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_keys: enter\n");
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    unsigned int slot = g_obj + GOT_RCV;
    unsigned int cur = rd(slot);
    Lkh("slot", slot); Lkh("cur", cur); Lnl();
    if (!in_seg(slot, 4u) || !cur || (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI)) { Ls("skip\n"); return; }
    g_orig_rcv = (int (*)(unsigned int, void **, int))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&rcv_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("key hook ok\n");
    if (g_vu2 && in_seg(g_vu2 + TEXT_GOT, 4u)) {
        g_real_st = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SETTEXT);
        mprotect_rw((g_vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)(g_vu2 + TEXT_GOT) = (unsigned int)&st_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("text hook ok\n");
    }
    Ls("done\n");
}
