/* m3_keytest.c - 合成一个无害键码，验证 sfx2 的触发链路 */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_VALLOC 0x0126ce64u
#define GOT_SND    0x0126d5c8u
#define GOT_FREE   0x0126d2c0u
#define QID_MAIN   0x007a0020u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0;
static int (*f_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*f_snd)(unsigned int, void *) = 0;
static int (*f_free)(unsigned int, void *) = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7keytest.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static int send4(unsigned int w0, unsigned int w1, unsigned int w2, unsigned int w3)
{
    void *msg = 0;
    if (!f_valloc || !f_snd) return -1;
    if (f_valloc(QID_MAIN, &msg, 16u, 100) != 0 || !msg) return -1;
    unsigned int *w = (unsigned int *)msg;
    w[0] = w0; w[1] = w1; w[2] = w2; w[3] = w3;
    __asm__ volatile("dsb" ::: "memory");
    return f_snd(QID_MAIN, msg);
}

__attribute__((visibility("default")))
int m3_keytest_marker(void) { return 0x4d330140; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_keytest: enter\n");
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    f_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd(g_obj + GOT_VALLOC);
    f_snd = (int (*)(unsigned int, void *))rd(g_obj + GOT_SND);
    f_free = (int (*)(unsigned int, void *))rd(g_obj + GOT_FREE);
    Lkh("valloc", (unsigned int)f_valloc); Lkh("snd", (unsigned int)f_snd); Lnl();
    if (!f_valloc || !f_snd) { Ls("fn missing\n"); return; }
    int rc1 = send4(0x1ffu, 0u, 1u, 0u);
    int rc2 = send4(0x1ffu, 0u, 0u, 0u);
    Ls("SENT"); Lkh(" rc1", (unsigned int)rc1); Lkh(" rc2", (unsigned int)rc2); Lnl();
    Ls("done\n");
}
