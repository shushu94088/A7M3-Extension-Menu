/* m3_snd_probe.c - 只读：定位 ObjSystemSound 实例与 vtable */
#include "m3_sys.h"
#include "m3_log.h"

#define OBJ_VT_SLOT 0x012719b4u
#define OBJ_DATA_LO 0x011fd498u
#define OBJ_BSS_HI  0x0132eadcu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7snd.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

__attribute__((visibility("default")))
int m3_snd_probe_marker(void) { return 0x4d330100; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_snd: enter\n");
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    unsigned int vt = rd(g_obj + OBJ_VT_SLOT);
    Lkh("obj", g_obj); Lkh("vt", vt); Lkd("vt_off", vt - g_obj); Lnl();
    if (!vt) { Ls("vt=0\n"); return; }

    Ls("vtable slots:\n");
    for (int i = 0; i < 16; i++) {
        unsigned int fn = rd(vt + i * 4u);
        Ls("  s"); Ld2((unsigned int)i); Lkh(" +", (unsigned int)(i * 4));
        Lkh(" fn", fn); Lkd(" off", fn - g_obj); Lnl();
    }

    unsigned int lo = g_obj + OBJ_DATA_LO;
    unsigned int hi = g_obj + OBJ_BSS_HI;
    if (!in_seg(lo, 64u) || !in_seg(hi - 4u, 4u)) { Ls("range unmapped\n"); return; }
    int hits = 0;
    for (unsigned int a = lo; a + 4u <= hi; a += 4u) {
        unsigned int w = *(volatile unsigned int *)a;
        if (w == vt) { hits++; if (hits <= 4) { Ls("VTREF"); Lkh(" at", a); Lkd(" off", a - g_obj); Lnl(); } continue; }
        if (!in_seg(w, 0x40u)) continue;
        if (*(volatile unsigned int *)w != vt) continue;
        hits++;
        if (hits <= 8) {
            Ls("INST?"); Lkh(" ptr_at", a); Lkd(" ptr_off", a - g_obj);
            Lkh(" inst", w); Lkh(" w4", rd(w + 4u)); Lkh(" w8", rd(w + 8u)); Lnl();
        }
    }
    Lkd("hits", (unsigned int)hits); Lnl();
    Ls("done\n");
}
