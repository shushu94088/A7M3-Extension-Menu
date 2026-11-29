/* m3_tab7_nodes2.c - 只读：按真实映射段扫描静态 .data/.bss，列出节点与根
 * v1 失败原因：按 [start,end) 连续读，范围内有未映射空隙 → 踩空崩溃。
 * v2：按 maps 段（且有 r 权限）逐段扫描 + mincore 逐页预检。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define DATA_OFF_START 0x8ee378u
#define BSS_OFF_END    0xa8df9cu
#define KNOWN_CAT_OFF  0xa69c88u
#define MAX_SEG 1024

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w, x; };
static struct mrange segs[MAX_SEG];
static int nseg = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7nodes2.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
    while (i < n && c < MAX_SEG) {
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
        int r = 0, w = 0, x = 0;
        if (p + 3 < le && mbuf[p] == ' ') {
            r = (mbuf[p + 1] == 'r');
            w = (mbuf[p + 2] == 'w');
            x = (mbuf[p + 3] == 'x');
        }
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].r = r; segs[c].w = w; segs[c].x = x; c++; }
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
static int page_mapped(unsigned int a)
{
    unsigned int page = a & ~0xFFFu;
    char vec[4];
    long rc = m3_syscall3(219, (long)page, 0x1000, (long)vec);
    return rc == 0;
}

__attribute__((visibility("default")))
int m3_tab7_nodes2_marker(void) { return 0x4d330035; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_nodes2: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int vptr = rd(vu2 + KNOWN_CAT_OFF);
    Lkh("base", vu2); Lkh("node_vptr", vptr); Lkv("segs", (unsigned int)nseg); Lnl();
    if (!vptr || vptr == 0xdeadbeefu) { Ls("no node vptr\n"); return; }

    unsigned int want_start = vu2 + DATA_OFF_START;
    unsigned int want_end = vu2 + BSS_OFF_END;
    int hits = 0, roots = 0, scanned_segs = 0;

    for (int si = 0; si < nseg; si++) {
        struct mrange *sg = &segs[si];
        if (!sg->r) continue;
        if (sg->end <= want_start || sg->start >= want_end) continue;
        unsigned int s = sg->start > want_start ? sg->start : want_start;
        unsigned int e = sg->end < want_end ? sg->end : want_end;
        if (e <= s + 40u) continue;
        scanned_segs++;
        if (scanned_segs <= 12) { Ls("SEG"); Lkh("s", s); Lkh("e", e);
            Lkv("r", (unsigned int)sg->r); Lkv("w", (unsigned int)sg->w); Lnl(); }
        unsigned int a = (s + 3u) & ~3u;
        for (; a + 40u <= e; a += 4u) {
            if ((a & 0xFFFu) == 0u) {
                if (!page_mapped(a)) { a += 0xFFCu; continue; }
            }
            if (*(volatile unsigned int *)a != vptr) continue;
            hits++;
            unsigned int ch = *(volatile unsigned int *)(a + 4u);
            unsigned int cnt = *(volatile unsigned int *)(a + 8u);
            unsigned int par = *(volatile unsigned int *)(a + 0x10u);
            if (cnt == 6u && par == 0u && in_seg(ch, 24u)) {
                roots++;
                Ls("ROOT6"); Lkh("node", a); Lkh("ch", ch);
                for (int i = 0; i < 6; i++) {
                    unsigned int n = rd(ch + (unsigned int)i * 4u);
                    if (n == 0xdeadbeefu) { Lkv(" bad", (unsigned int)i); break; }
                    Lkv(" c", rd(n + 8u));
                    Lkv(" p", rd(n + 0x20u));
                }
                Lnl();
            } else if (hits <= 40) {
                Ls("N"); Lkh("node", a); Lkv("cnt", cnt); Lkh("ch", ch); Lkh("par", par); Lnl();
            }
        }
    }
    Ls("DONE"); Lkv("hits", (unsigned int)hits); Lkv("roots6", (unsigned int)roots);
    Lkv("segs", (unsigned int)scanned_segs); Lnl();
}
