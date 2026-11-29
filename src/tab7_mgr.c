/* m3_tab7_mgr.c - 只记录：hook CmnViewProcessDataMgr 单例 vtable
 *
 * A7M3: vtable 地址点 viewUnified2+0x87f720，实例指针 viewUnified2+0xa61c18，
 *       guard viewUnified2+0xa61c14（同类 A7R3 布局，26 槽）。
 * 槽位（字节）: +0x0c getValue, +0x24 isGrayout, +0x2c isGrayout(val),
 *              +0x34 isDisable, +0x38 isDisable(val), +0x44 setValue, +0x54 exec
 *
 * 本版只替换 getValue/setValue/exec 三个槽，记录 proc id 后原样转发。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define MGR_GUARD_OFF 0xa61c14u
#define MGR_INST_OFF  0xa61c18u
#define MGR_VT_OFF    0x87f720u
#define VT_WORDS      28

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vt[VT_WORDS] __attribute__((aligned(4)));
static unsigned int g_vt_addr = 0;
static volatile unsigned int *g_inst_slot = 0;
static unsigned int g_orig_vptr = 0;
static unsigned int g_calls = 0;
static unsigned int g_orig_get = 0, g_orig_set = 0, g_orig_exec = 0;
static unsigned int g_logs = 0;
static int g_lines_ok(void) { return g_logs < 300u && (g_logs++, 1); }

typedef int (*fn_get)(void *, int, int *);
typedef int (*fn_set)(void *, int, int);
typedef int (*fn_exec)(void *, int);

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7mgr.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        int r = 0, w = 0;
        if (p + 2 < le && mbuf[p] == ' ') { r = (mbuf[p + 1] == 'r'); w = (mbuf[p + 2] == 'w'); }
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].r = r; segs[c].w = w; c++; }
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
static int in_w(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return segs[i].w;
    return 0;
}
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static int h_get(void *mgr, int proc, int *out)
{
    g_calls++;
    if (g_lines_ok()) { Ls("GET"); Lkv("proc", (unsigned int)proc); Lnl(); }
    return ((fn_get)g_orig_get)(mgr, proc, out);
}
static int h_set(void *mgr, int proc, int val)
{
    g_calls++;
    if (g_lines_ok()) { Ls("SET"); Lkv("proc", (unsigned int)proc); Lkv("val", (unsigned int)val); Lnl(); }
    return ((fn_set)g_orig_set)(mgr, proc, val);
}
static int h_exec(void *mgr, int proc)
{
    g_calls++;
    if (g_lines_ok()) { Ls("EXEC"); Lkv("proc", (unsigned int)proc); Lnl(); }
    return ((fn_exec)g_orig_exec)(mgr, proc);
}

__attribute__((visibility("default")))
int m3_tab7_mgr_marker(void) { return 0x4d33003c; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_mgr: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();

    unsigned int guard = vu2 + MGR_GUARD_OFF;
    unsigned int inst = vu2 + MGR_INST_OFF;
    unsigned int vt = vu2 + MGR_VT_OFF;
    Lkh("base", vu2); Lkh("guard", guard); Lkh("inst", inst); Lkh("vt", vt); Lnl();
    if (!in_seg(vt - 8u, VT_WORDS * 4u) || !in_w(inst, 4u)) { Ls("mgr not mapped\n"); return; }
    unsigned int cur = rd(inst);
    Lkh("guard_byte", rd(guard) & 0xffu); Lkh("inst_vptr", cur); Lnl();
    if (cur != vt) { Ls("inst vptr mismatch\n"); return; }

    for (int i = 0; i < VT_WORDS; i++) g_vt[i] = rd(vt - 8u + (unsigned int)i * 4u);
    g_vt_addr = (unsigned int)&g_vt[2];
    g_orig_vptr = cur;
    g_inst_slot = (volatile unsigned int *)inst;

    g_orig_get = g_vt[3];
    g_orig_set = g_vt[17];
    g_orig_exec = g_vt[21];
    Lkh("orig_get", g_orig_get); Lkh("orig_set", g_orig_set); Lkh("orig_exec", g_orig_exec); Lnl();
    g_vt[3] = (unsigned int)&h_get;
    g_vt[17] = (unsigned int)&h_set;
    g_vt[21] = (unsigned int)&h_exec;

    mprotect_rw(inst & ~0xFFFu, 0x1000u, 3);
    *g_inst_slot = g_vt_addr;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("mgr hook installed\n");
}
