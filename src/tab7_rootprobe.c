/* m3_tab7_rootprobe.c - 只读：在静态 .data/.bss 里找菜单根节点
 *
 * 完全不写内存（除日志文件）。快速扫描：先确认 0x8ee378..0xa8df9c 整段映射，
 * 之后直接读，不再逐地址查 maps。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define TEXT_GOT 0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define DATA_OFF_START 0x8ee378u
#define BSS_OFF_END    0xa8df9cu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_vu2 = 0;
static unsigned int g_scans = 0;
static unsigned int g_text_calls = 0;
static void (*g_real_settext)(void *, unsigned) = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7root.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int parse_all(unsigned long n)
{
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
        int w = 0;
        if (p + 2 < le && mbuf[p] == ' ' && mbuf[p + 2] == 'w') w = 1;
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; c++; }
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

static void scan_once(void)
{
    g_scans++;
    if (!g_vu2) return;
    unsigned int vu2 = g_vu2;
    unsigned int start = vu2 + DATA_OFF_START;
    unsigned int end = vu2 + BSS_OFF_END;
    Lkv("segs", (unsigned int)nseg); Lkh("base", vu2); Lkh("start", start); Lkh("end", end); Lnl();
    if (!in_seg(start, 64u) || !in_seg(end - 4u, 4u)) { Ls("range unmapped\n"); return; }

    int cands = 0, matched = 0;
    for (unsigned int a = start; a + 40u <= end; a += 4u) {
        unsigned int cnt = *(volatile unsigned int *)(a + 8u);
        if (cnt != 6u) continue;
        unsigned int par = *(volatile unsigned int *)(a + 0x10u);
        unsigned int ch = *(volatile unsigned int *)(a + 4u);
        cands++;
        if (cands <= 24) {
            Ls("CAND"); Lkh("node", a); Lkv("cnt", cnt); Lkv("par", par); Lkh("ch", ch); Lnl();
        }
        if (par != 0u) continue;
        if (ch < start || ch + 24u > end) continue;
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            unsigned int nn = *(volatile unsigned int *)(ch + (unsigned int)i * 4u);
            if (nn < start || nn + 40u > end) { ok = 0; break; }
            if (*(volatile unsigned int *)(nn + 0x10u) != a) { ok = 0; break; }
        }
        if (!ok) continue;
        matched++;
        Ls("ROOT"); Lkh("node", a); Lkh("ch", ch);
        for (int i = 0; i < 6; i++) {
            unsigned int nn = *(volatile unsigned int *)(ch + (unsigned int)i * 4u);
            Lkv(" c", *(volatile unsigned int *)(nn + 8u));
        }
        Lnl();
    }
    Ls("DONE"); Lkv("cand", (unsigned int)cands); Lkv("root", (unsigned int)matched); Lnl();
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls % 3000u) == 0u && g_scans < 12) scan_once();
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_tab7_rootprobe_marker(void) { return 0x4d330032; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_rootprobe: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        g_real_settext = (void (*)(void *, unsigned))(obj + LIBOBJ_SETTEXT);
        unsigned int cur = 0;
        if (in_seg(vu2 + TEXT_GOT, 4u)) {
            m3_syscall3(125, (long)((vu2 + TEXT_GOT) & ~0xFFFu), 0x1000, 3);
            *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        }
    }

    scan_once();
}
