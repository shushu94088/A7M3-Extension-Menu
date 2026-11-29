/* m3_tab7_bss.c - 在 viewUnified2 静态 .bss/.data 里定位菜单根节点并扩展第 7 大类
 *
 * 结论：菜单树（CmnViewSettingNode）在开机时一次性构造，存放在 viewUnified2 的
 * .data/.bss 静态区（.data 0x8ee378..0xa61c10, .bss 0xa61c10..0xa8df9c），
 * 打开菜单不会重建 → 所有“等构造/等 update 回调”的钩子都失效。
 *
 * 本版只扫描这块固定映射（约 1.6MB，永不被 munmap），用指纹定位菜单根：
 *   count==6、parent==0、6 个子节点 parent 回指自己、子节点 count == 14/9/3/4/7/6。
 * 命中后就地扩展第 7 大类（写前校验可写）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define TEXT_GOT 0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define DATA_OFF_START 0x8ee378u
#define BSS_OFF_END    0xa8df9cu
#define MAX_ROOTS 3

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static unsigned int g_node7[MAX_ROOTS][10] __attribute__((aligned(4)));
static unsigned int g_children7[MAX_ROOTS][8] __attribute__((aligned(4)));
static unsigned int g_root[MAX_ROOTS];
static unsigned int g_installs = 0;
static unsigned int g_lines = 0;
static unsigned int g_scans = 0;
static unsigned int g_text_calls = 0;
static void (*g_real_settext)(void *, unsigned) = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7bss.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int in_w(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return segs[i].w;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}
static unsigned int rd(unsigned int a)
{
    unsigned int v = 0;
    return rd_safe(a, &v) ? v : 0xdeadbeefu;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void patch_rect(unsigned int table, int idx, int x, int y, int w, int h)
{
    unsigned int a = table + (unsigned int)idx * 8u;
    if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) return;
    volatile short *p = (volatile short *)a;
    p[0] = (short)x; p[1] = (short)y; p[2] = (short)w; p[3] = (short)h;
    m3_cacheflush(a, a + 8);
    __asm__ volatile("dsb" ::: "memory");
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
}

static int install7(unsigned int root, int slot)
{
    unsigned int children = 0, count = 0, child0 = 0, c0ch = 0;
    if (!rd_safe(root + 4, &children) || !rd_safe(root + 8, &count)) return 0;
    if (count != 6u) return 0;
    if (!in_w(root, 40u) || !in_w(children, 6u * 4u)) { Ls("not writable\n"); return 0; }
    if (!rd_safe(children, &child0) || !in_w(child0, 40u)) return 0;
    if (!rd_safe(child0 + 4, &c0ch) || !in_w(c0ch, 4u)) return 0;
    unsigned int *n7 = g_node7[slot];
    unsigned int *c7 = g_children7[slot];
    for (int i = 0; i < 10; i++) n7[i] = *(volatile unsigned int *)(child0 + (unsigned int)i * 4u);
    n7[4] = root; n7[5] = 2u; n7[6] = 1u; n7[7] = 7u; n7[8] = 7u; n7[9] = 1u;
    for (unsigned int i = 0; i < 6; i++) c7[i] = *(volatile unsigned int *)(children + i * 4u);
    c7[6] = (unsigned int)n7;
    *(volatile unsigned int *)(root + 4) = (unsigned int)c7;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8) = 7u;
    __asm__ volatile("dsb" ::: "memory");
    g_root[slot] = root;
    g_installs++;
    Ls("INST"); Lkv("slot", (unsigned int)slot); Lkh(" root", root);
    Lkh(" n7", (unsigned int)n7); Lkv(" n7cnt", rd((unsigned int)n7 + 8u)); Lnl();
    return 1;
}

/* 指纹：子节点 count 依次为 14/9/3/4/7/6 */
static const unsigned int g_fp[6] = { 14u, 9u, 3u, 4u, 7u, 6u };

static void find_roots(void)
{
    g_scans++;
    unsigned int start = g_vu2 + DATA_OFF_START;
    unsigned int end = g_vu2 + BSS_OFF_END;
    int found = 0;
    if (!in_seg(start, 40u)) { Ls("data range unmapped\n"); return; }
    if (end > segs[0].end) { /* 只做上界保护，实际按段检查 */ }
    for (unsigned int a = start; a + 40u <= end; a += 4u) {
        if (g_installs >= MAX_ROOTS) return;
        unsigned int cnt = 0;
        if (!rd_safe(a + 8u, &cnt) || cnt != 6u) continue;
        if (rd(a + 0x10u) != 0u) continue;                 /* parent == 0 */
        unsigned int ch = rd(a + 4u);
        if (!in_seg(ch, 24u)) continue;
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            unsigned int n = rd(ch + (unsigned int)i * 4u);
            if (!in_seg(n, 40u)) { ok = 0; break; }
            if (rd(n + 0x10u) != a) { ok = 0; break; }
            if (rd(n + 8u) != g_fp[i]) { ok = 0; break; }
        }
        if (!ok) continue;
        found++;
        if (g_lines++ < 100u) { Ls("ROOT"); Lkh(" node", a); Lkh(" ch", ch); Lkv(" n", (unsigned int)found); Lnl(); }
        if (install7(a, (g_installs < MAX_ROOTS) ? (int)g_installs : 0)) { }
        if (found >= MAX_ROOTS) return;
    }
    if (g_lines++ < 100u) { Ls("SCAN"); Lkv("n", g_scans); Lkv("found", (unsigned int)found);
        Lkh("range", start); Lkh("end", end); Lnl(); }
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls % 2000u) == 0u && g_installs == 0 && g_scans < 12) find_roots();
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_tab7_bss_marker(void) { return 0x4d330031; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7_bss: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        g_real_settext = (void (*)(void *, unsigned))(obj + LIBOBJ_SETTEXT);
        unsigned int cur = 0;
        if (rd_safe(vu2 + TEXT_GOT, &cur) && cur) {
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
        }
    }

    patch_rect(vu2 + 0x790db4u, 6, 533, 0, 91, 66);
    patch_rect(vu2 + 0x790e34u, 6, 533, 0, 91, 66);
    find_roots();
    Ls("ctor done\n");
}
