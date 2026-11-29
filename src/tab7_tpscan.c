/* m3_tp_scan.c - 只读：在 libObj 静态可写段里找 touched 回调指针 */
#include "m3_sys.h"
#include "m3_log.h"

#define LIBOBJ_DATA_START 0x11fd498u
#define LIBOBJ_BSS_END    0x132eadcu
#define CB_TP_RAW         0x114161u   /* InputService::callback_tp_raw (thumb) */
#define CB_TP             0x116d29u
#define CB_PANEL          0x116a19u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7tpscan.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

__attribute__((visibility("default")))
int m3_tp_scan_marker(void) { return 0x4d330050; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tp_scan: enter\n");
    unsigned int obj = find_base("libObj.so");
    if (!obj) { Ls("no libObj\n"); return; }
    parse_maps();
    unsigned int start = obj + LIBOBJ_DATA_START;
    unsigned int end = obj + LIBOBJ_BSS_END;
    Lkh("obj", obj); Lkh("start", start); Lkh("end", end); Lkv("segs", (unsigned int)nseg); Lnl();
    if (!in_seg(start, 64u) || !in_seg(end - 4u, 4u)) { Ls("range unmapped\n"); return; }

    unsigned int targets[3] = { obj + CB_TP_RAW, obj + CB_TP, obj + CB_PANEL };
    const char *names[3] = { "raw", "tp", "panel" };
    int total = 0;
    for (int t = 0; t < 3; t++) {
        int hits = 0;
        for (unsigned int a = start; a + 4u <= end; a += 4u) {
            if (*(volatile unsigned int *)a != targets[t]) continue;
            hits++;
            if (hits <= 6) {
                Ls("HIT"); Ls(" "); Ls(names[t]); Lkh(" addr", a);
                Lkv(" off", a - obj);
                if (a >= start + 4u) Lkh(" prev", *(volatile unsigned int *)(a - 4u));
                if (a + 8u <= end) Lkh(" next", *(volatile unsigned int *)(a + 4u));
                Lnl();
            }
        }
        Ls("CNT"); Ls(" "); Ls(names[t]); Lkv(" hits", (unsigned int)hits); Lnl();
        total += hits;
    }
    Lkv("total", (unsigned int)total); Lnl();
    Ls("done\n");
}
