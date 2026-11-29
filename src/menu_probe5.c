/* m3_menu_probe5.c - 稳健版菜单实例探针（越界保护 + 首字校验）*/
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF 0x8d5498u
#define MGR_VT_OFF 0x87f720u
#define MGR_SLOT_OFF 0xa61c18u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[512];
static int nseg = 0;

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
static int seg_of(unsigned int a) { for (int i = 0; i < nseg; i++) if (a >= segs[i].start && a < segs[i].end) return i; return -1; }
static int in_seg(unsigned int a, unsigned int len)
{
    if (!len) return 0;
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a;
    return 1;
}
static void dump_safe(const char *tag, unsigned int a, int n)
{
    Lh(tag, a);
    for (int i = 0; i < n; i++) {
        unsigned int v;
        if (!rd_safe(a + (unsigned int)i * 4u, &v)) { L("   <unmapped>\n"); break; }
        Lh("   ", v);
    }
}

__attribute__((visibility("default")))
int m3_menu_probe5_marker(void) { return 0x4d330006; }

__attribute__((constructor)) static void ctor(void)
{
    m3_log_open(); lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (lfd < 0) return;
    L("m3_menu_probe5: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) return;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_rw(n);
    Ld("rw segs ", (unsigned int)nseg);
    unsigned int pas_vt = vu2 + PAS_VT_OFF, mgr_vt = vu2 + MGR_VT_OFF;
    Lh("PAS vt ", pas_vt); Lh("MGR vt ", mgr_vt);

    /* MGR 已知槽位结构 */
    {
        unsigned int slot = vu2 + MGR_SLOT_OFF;
        dump_safe("MGR slot area", slot - 8u, 6);
    }

    /* 扫描 */
    unsigned int hits[32];
    int nh = 0; unsigned long scanned = 0;
    for (int k = 0; k < nseg && nh < 32; k++) {
        unsigned int a = segs[k].start & ~3u;
        for (; a + 4 <= segs[k].end && nh < 32; a += 4) {
            scanned += 4;
            if (*(volatile unsigned int *)a == pas_vt) hits[nh++] = a;
        }
    }
    Ld("PAS raw hits ", (unsigned int)nh);
    Ld("scanned bytes ", (unsigned int)scanned);
    int objects = 0, stacks = 0;
    for (int i = 0; i < nh; i++) {
        unsigned int w0 = 0;
        rd_safe(hits[i], &w0);
        if (w0 != pas_vt) { stacks++; continue; }
        objects++;
        Lh("PAS object ", hits[i]);
        Ld("  seg ", (unsigned int)seg_of(hits[i]));
        dump_safe("  head", hits[i], 16);
        unsigned int v = 0;
        if (rd_safe(hits[i] + 0x1c8u, &v)) { Lh("  +1c8", v); }
        if (rd_safe(hits[i] + 0x1ccu, &v)) { Lh("  +1cc", v); }
        if (rd_safe(hits[i] + 0x960u, &v)) { Lh("  +960", v); }
        if (rd_safe(hits[i] + 0x1840u, &v)) { Lh("  +1840(第7图标槽)", v); }
        unsigned int root = 0;
        if (rd_safe(hits[i] + 0x181acu, &root)) {
            Lh("  root(181ac)", root);
            if (root) dump_safe("  root node", root, 8);
        }
    }
    Ld("PAS objects ", (unsigned int)objects);
    Ld("PAS stack copies ", (unsigned int)stacks);

    nh = 0; scanned = 0;
    for (int k = 0; k < nseg && nh < 32; k++) {
        unsigned int a = segs[k].start & ~3u;
        for (; a + 4 <= segs[k].end && nh < 32; a += 4) {
            scanned += 4;
            if (*(volatile unsigned int *)a == mgr_vt) hits[nh++] = a;
        }
    }
    Ld("MGR raw hits ", (unsigned int)nh);
    objects = 0; stacks = 0;
    for (int i = 0; i < nh; i++) {
        unsigned int w0 = 0;
        rd_safe(hits[i], &w0);
        if (w0 != mgr_vt) { stacks++; continue; }
        objects++;
        Lh("MGR object ", hits[i]);
        dump_safe("  head", hits[i], 8);
    }
    Ld("MGR objects ", (unsigned int)objects);
    Ld("MGR stack copies ", (unsigned int)stacks);

    L("m3_menu_probe5: done\n");
    m3_log_close(); lfd = -1;
}
