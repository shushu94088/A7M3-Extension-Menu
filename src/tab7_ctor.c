/* m3_tab7_ctor.c - 通过节点构造函数钩子安装第 7 大类
 *
 * 背景：vtable +0x1ac 的 update 槽在注入后不再被调用（只有实例创建时一次），
 * 盲扫堆又会导致 SIGSEGV。
 *
 * 本版：hook CmnViewSettingNode 的 C1 构造 / initSettingNode 两个 PLT 槽
 * （viewUnified2+0x8e53e8 / +0x8e5194），在菜单树构造时捕获 count==6 的节点，
 * 之后在 GEN_Label::setText（渲染必经）里以很低频率检查这些节点：
 *   parent==0 且 count==6 → 就是菜单根，就地扩展出第 7 大类。
 *
 * 全程只读我们捕获的节点指针，不做任何内存扫描；写之前校验段可写。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_CTOR  0x8e53e8u
#define GOT_INIT  0x8e5194u
#define TEXT_GOT  0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define MAX_NODES 24
#define MAX_ROOTS 4

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static unsigned int g_slot[2], g_orig[2], g_real[2];
static unsigned int g_node[MAX_NODES];
static int g_nnodes = 0;
static unsigned int g_node7[MAX_ROOTS][10] __attribute__((aligned(4)));
static unsigned int g_children7[MAX_ROOTS][8] __attribute__((aligned(4)));
static int g_root_done[MAX_ROOTS];
static unsigned int g_installs = 0;
static unsigned int g_lines = 0;
static unsigned int g_text_calls = 0;
static void (*g_real_settext)(void *, unsigned) = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7ctor.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
    if (!rd_safe(children, &child0) || !in_w(child0, 40u)) { Ls("child0 bad\n"); return 0; }
    if (!rd_safe(child0 + 4, &c0ch) || !in_w(c0ch, 4u)) { Ls("child0 ch bad\n"); return 0; }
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
    g_root_done[slot] = 1;
    g_installs++;
    Ls("INST"); Lkv("slot", (unsigned int)slot); Lkh(" root", root);
    Lkh(" n7", (unsigned int)n7); Lkv(" n7cnt", rd((unsigned int)n7 + 8u)); Lnl();
    return 1;
}

static void poll_roots(void)
{
    int slot = 0;
    for (int i = 0; i < g_nnodes && slot < MAX_ROOTS; i++) {
        unsigned int n = g_node[i];
        if (!n || !in_seg(n, 40)) continue;
        unsigned int parent = 0, count = 0;
        if (!rd_safe(n + 0x10u, &parent)) continue;
        if (parent != 0u) continue;
        if (!rd_safe(n + 8u, &count) || count != 6u) continue;
        {
            unsigned int ch = 0, ch0 = 0;
            if (!rd_safe(n + 4u, &ch) || !in_w(ch, 24u)) continue;
            if (!rd_safe(ch, &ch0) || !in_seg(ch0, 40u)) continue;
            if (rd(ch0 + 0x10u) != n) continue;   /* 子节点 parent 指回自己 → 确认是根 */
        }
        if (g_root_done[slot]) { slot++; continue; }
        if (g_installs >= 6u) return;
        if (install7(n, slot)) { slot++; }
    }
}

typedef void *(*node_fn)(void *, void *, int, void *);
static void *do_hook(int idx, void *self, void *children, int count, void *props);
static void *hook0(void *a, void *b, int c, void *d) { return do_hook(0, a, b, c, d); }
static void *hook1(void *a, void *b, int c, void *d) { return do_hook(1, a, b, c, d); }

static void capture(unsigned int self, int count)
{
    if (!self || count != 6) return;
    for (int i = 0; i < g_nnodes; i++) if (g_node[i] == self) return;
    if (g_nnodes >= MAX_NODES) return;
    g_node[g_nnodes++] = self;
    if (g_lines++ < 150u) {
        Ls("CAP"); Lkv("i", (unsigned int)(g_nnodes - 1)); Lkh(" node", self);
        Lkv(" cnt", (unsigned int)count); Lkh(" ch", rd(self + 4u)); Lnl();
    }
}

static void *do_hook(int idx, void *self, void *children, int count, void *props)
{
    void *rc;
    if (g_real[idx]) {
        rc = ((node_fn)g_real[idx])(self, children, count, props);
    } else {
        rc = ((node_fn)g_orig[idx])(self, children, count, props);
        unsigned int now = *(volatile unsigned int *)g_slot[idx];
        if (now != (unsigned int)&hook0 && now != (unsigned int)&hook1 && in_seg(now, 4))
            g_real[idx] = now;
        else
            g_real[idx] = g_orig[idx];
        *(volatile unsigned int *)g_slot[idx] = (idx == 0) ? (unsigned int)&hook0 : (unsigned int)&hook1;
        if (g_lines++ < 150u) { Ls("RESOLVE"); Lkv("idx", (unsigned int)idx); Lkh(" real", g_real[idx]); Lnl(); }
    }
    capture((unsigned int)self, count);
    return rc;
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 7u) == 0u) poll_roots();
    if (g_real_settext) g_real_settext(sprite, id);
}

static void hook_got(unsigned int slot_addr, unsigned int fn, int idx)
{
    unsigned int cur = 0;
    if (!rd_safe(slot_addr, &cur) || !cur) { Ls("got unreadable\n"); return; }
    g_slot[idx] = slot_addr;
    g_orig[idx] = cur;
    mprotect_rw(slot_addr & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot_addr = fn;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    if (g_lines++ < 150u) { Ls("HOOK"); Lkv("idx", (unsigned int)idx); Lkh(" slot", slot_addr); Lkh(" cur", cur); Lnl(); }
}

__attribute__((visibility("default")))
int m3_tab7_ctor_marker(void) { return 0x4d330030; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7_ctor: enter\n");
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

    hook_got(vu2 + GOT_CTOR, (unsigned int)&hook0, 0);
    hook_got(vu2 + GOT_INIT, (unsigned int)&hook1, 1);

    patch_rect(vu2 + 0x790db4u, 6, 533, 0, 91, 66);
    patch_rect(vu2 + 0x790e34u, 6, 533, 0, 91, 66);
    Ls("ctor done\n");
}
