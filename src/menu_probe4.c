/* m3_menu_probe4.c - 读取菜单实例候选字段（只读） */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF 0x8d5498u
#define MGR_VT_OFF 0x87f720u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[512];

static void L(const char *s) { if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[12]; int i = 11; b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
}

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
static int parse_rw(unsigned long n)
{
    int c = 0; unsigned long i = 0;
    while (i < n && c < 512) {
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
        while (p < le && mbuf[p] == ' ') p++;
        if (p + 1 < le && mbuf[p] == 'r' && mbuf[p + 1] == 'w' && e > s) {
            segs[c].start = s; segs[c].end = e; c++;
        }
        i = le + 1;
    }
    return c;
}
static int seg_of(unsigned int addr)
{
    for (int i = 0; i < 512; i++)
        if (segs[i].end && addr >= segs[i].start && addr < segs[i].end) return i;
    return -1;
}
static int scan_pat(unsigned int pat, unsigned int *hits, int max)
{
    int c = 0;
    for (int k = 0; k < 512 && segs[k].end && c < max; k++) {
        unsigned int a = segs[k].start & ~3u;
        for (; a + 4 <= segs[k].end && c < max; a += 4)
            if (*(volatile unsigned int *)a == pat) hits[c++] = a;
    }
    return c;
}
static void dump(unsigned int addr, int n)
{
    Lh("dump @ ", addr);
    for (int i = 0; i < n; i++) Lh("   ", *(volatile unsigned int *)(addr + (unsigned int)i * 4u));
}

__attribute__((visibility("default")))
int m3_menu_probe4_marker(void) { return 0x4d330005; }

__attribute__((constructor)) static void ctor(void)
{
    m3_log_open();
    lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (lfd < 0) return;
    L("m3_menu_probe4: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) return;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    parse_rw(n);
    Ld("rw segs ", (unsigned int)parse_rw(n));

    unsigned int pas_vt = vu2 + PAS_VT_OFF, mgr_vt = vu2 + MGR_VT_OFF;
    Lh("PAS vt ", pas_vt); Lh("MGR vt ", mgr_vt);

    unsigned int hits[16];
    int nh = scan_pat(pas_vt, hits, 8);
    Ld("PAS hits ", (unsigned int)nh);
    for (int i = 0; i < nh; i++) {
        unsigned int h = hits[i];
        int sg = seg_of(h);
        Lh("PAS cand ", h);
        Ld("  seg ", (unsigned int)sg);
        if (sg >= 0) { Lh("  seg_start ", segs[sg].start); Lh("  seg_end ", segs[sg].end); }
        dump(h, 8);
        Lh("  +1c8", *(volatile unsigned int *)(h + 0x1c8u));
        Lh("  +1cc", *(volatile unsigned int *)(h + 0x1ccu));
        Lh("  +960", *(volatile unsigned int *)(h + 0x960u));
        Lh("  +1840", *(volatile unsigned int *)(h + 0x1840u));
        unsigned int root = *(volatile unsigned int *)(h + 0x181acu);
        Lh("  root(181ac)", root);
        if (root) dump(root, 6);
    }

    nh = scan_pat(mgr_vt, hits, 8);
    Ld("MGR hits ", (unsigned int)nh);
    for (int i = 0; i < nh; i++) {
        Lh("MGR cand ", hits[i]);
        Ld("  seg ", (unsigned int)seg_of(hits[i]));
        dump(hits[i], 6);
    }
    L("m3_menu_probe4: done\n");
    m3_log_close(); lfd = -1;
}
