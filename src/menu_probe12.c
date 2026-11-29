/* m3_menu_probe10.c - 捕获菜单根树（修正布局：vtable@0, count@8, children@0xc，读取不限 rw）*/
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF   0x8d5498u
#define PAS_SLOT_1AC 0x1acu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_slot = 0, g_orig = 0, g_done = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    m3_log_open(); lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
}
static void L(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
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
/* 解析所有映射段（读用，不限制权限） */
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
        if (e > s) { segs[c].start = s; segs[c].end = e; c++; }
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
static void dump(const char *tag, unsigned int a, int n)
{
    Lh(tag, a);
    for (int i = 0; i < n; i++) {
        unsigned int v;
        if (!rd_safe(a + (unsigned int)i * 4u, &v)) { L("   <unmapped>\n"); break; }
        Lh("   ", v);
    }
}

static void dump_str(const char *tag, unsigned int a, int max)
{
    Lh(tag, a);
    char buf[64];
    int n = 0;
    for (int i = 0; i < max; i++) {
        unsigned int v;
        if (!rd_safe(a + (unsigned int)i, &v)) break;
        char c = (char)(v & 0xFF);
        buf[n++] = (c >= 32 && c < 127) ? c : '.';
    }
    buf[n] = '\n';
    if (lfd >= 0) m3_write(lfd, buf, (unsigned long)n + 1);
}

static void capture(unsigned int this_ptr)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    L("HOOK FIRED: this=");
    Lh("", this_ptr);
    dump(" inst head", this_ptr, 8);
    unsigned int v = 0;
    if (rd_safe(this_ptr + 0x1c8u, &v)) Lh("  +1c8(大类数)", v);
    unsigned int root = 0;
    if (!rd_safe(this_ptr + 0x181acu, &root)) { L("no root\n"); return; }
    Lh(" root(181ac)", root);
    dump(" root head", root, 24);
    unsigned int cnt = 0, arr = 0;
    rd_safe(root + 8, &cnt);
    rd_safe(root + 0xc, &arr);
    Ld(" root count ", cnt);
    Lh(" root arr ", arr);
    if (!arr) { L("no arr\n"); return; }
    dump(" arr words", arr, 32);
    for (int i = 0; i < 8; i++) {
        unsigned int w = 0;
        if (!rd_safe(arr + (unsigned int)i * 4u, &w)) break;
        if (w) dump_str(" str@", w, 40);
    }
    /* 尝试把 arr 里的指针当节点读 */
    for (int i = 0; i < 8; i++) {
        unsigned int w = 0, w2 = 0;
        if (!rd_safe(arr + (unsigned int)i * 4u, &w)) break;
        if (!w) continue;
        if (rd_safe(w, &w2)) {
            Lh(" cand ", w);
            dump("  head", w, 6);
        }
    }
    L("CAPTURE: done\n");
}

static int wrapper(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    if (!g_done) {
        g_done = 1;
        capture(a0);
        if (g_slot && g_orig) {
            *(volatile unsigned int *)g_slot = g_orig;
            __asm__ volatile("dsb" ::: "memory");
        }
    }
    return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
}

__attribute__((visibility("default")))
int m3_menu_probe12_marker(void) { return 0x4d33000b; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_menu_probe12: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) return;
    unsigned int vt = vu2 + PAS_VT_OFF;
    g_slot = vt + PAS_SLOT_1AC;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    unsigned int cur = 0;
    if (!rd_safe(g_slot, &cur)) { L("slot unmapped\n"); return; }
    Lh("slot cur ", cur);
    if (cur != vu2 + 0x58308du) { L("slot mismatch, abort\n"); return; }
    g_orig = cur;
    unsigned int mine = (unsigned int)&wrapper;
    Lh("wrapper ", mine);
    *(volatile unsigned int *)g_slot = mine;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hook installed, waiting for menu open...\n");
}
