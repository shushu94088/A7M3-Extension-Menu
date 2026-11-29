/* m3_menu_probe6.c - 轮询扫描菜单实例（匿名 rw 段），等待菜单打开时捕获 PAS 实例 */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF 0x8d5498u
#define MGR_VT_OFF 0x87f720u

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
static void nsleep(unsigned int ms)
{
    unsigned int ts[2];
    ts[0] = ms / 1000u;
    ts[1] = (ms % 1000u) * 1000000u;
    m3_syscall2(162, (long)ts, 0);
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

/* 解析匿名（无路径）或 [stack]/[heap] 的 rw 段 */
static int parse_rw_anon(unsigned long n)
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
        int rw = (p + 1 < le && mbuf[p] == 'r' && mbuf[p + 1] == 'w');
        if (!rw || e <= s) { i = le + 1; continue; }
        /* 找路径字段（跳过 offset/dev/inode 三个字段） */
        while (p < le && mbuf[p] != ' ') p++;
        int t = 0;
        while (t < 3 && p < le) {
            while (p < le && mbuf[p] == ' ') p++;
            while (p < le && mbuf[p] != ' ') p++;
            t++;
        }
        while (p < le && mbuf[p] == ' ') p++;
        int has_path = (p < le); /* [stack]/[heap] 或文件路径 */
        /* 只保留匿名或 [stack]/[heap] */
        int keep = !has_path;
        if (has_path) {
            if (mbuf[p] == '[') {
                const char *want1 = "[stack]";
                const char *want2 = "[heap]";
                unsigned long nl1 = m3_strlen(want1), nl2 = m3_strlen(want2), q = p, k;
                if (q + nl1 <= le) {
                    k = 0; while (k < nl1 && mbuf[q + k] == want1[k]) k++;
                    if (k == nl1) keep = 1;
                }
                if (!keep && q + nl2 <= le) {
                    k = 0; while (k < nl2 && mbuf[q + k] == want2[k]) k++;
                    if (k == nl2) keep = 1;
                }
            }
        }
        if (keep) { segs[c].start = s; segs[c].end = e; c++; }
        i = le + 1;
    }
    return c;
}
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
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
int m3_menu_probe6_marker(void) { return 0x4d330007; }

__attribute__((constructor)) static void ctor(void)
{
    m3_log_open(); lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (lfd < 0) return;
    L("m3_menu_probe6: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) return;
    unsigned int pas_vt = vu2 + PAS_VT_OFF;
    Lh("PAS vt ", pas_vt);

    int found = 0;
    for (int it = 0; it < 100 && !found; it++) {
        unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
        nseg = parse_rw_anon(n);
        unsigned int hits = 0, objs = 0;
        for (int k = 0; k < nseg && !found; k++) {
            unsigned int a = segs[k].start & ~3u;
            for (; a + 4 <= segs[k].end; a += 4) {
                if (*(volatile unsigned int *)a == pas_vt) {
                    hits++;
                    unsigned int w0 = 0;
                    rd_safe(a, &w0);
                    if (w0 == pas_vt) {
                        objs++;
                        Ld("found at iter ", (unsigned int)it);
                        Lh("PAS object ", a);
                        Ld("  segs ", (unsigned int)nseg);
                        dump_safe("  head", a, 16);
                        unsigned int v = 0;
                        if (rd_safe(a + 0x1c8u, &v)) Lh("  +1c8", v);
                        if (rd_safe(a + 0x960u, &v)) Lh("  +960", v);
                        if (rd_safe(a + 0x1840u, &v)) Lh("  +1840(第7图标槽)", v);
                        unsigned int root = 0;
                        if (rd_safe(a + 0x181acu, &root)) {
                            Lh("  root(181ac)", root);
                            if (root) dump_safe("  root node", root, 8);
                        }
                        found = 1;
                        break;
                    }
                }
            }
        }
        if (!found && it % 20 == 0) {
            Ld("iter ", (unsigned int)it);
            Ld("  anon segs ", (unsigned int)nseg);
            Ld("  raw hits ", hits);
        }
        nsleep(200);
    }
    Ld("found ", (unsigned int)found);
    L("m3_menu_probe6: done\n");
    m3_log_close(); lfd = -1;
}
