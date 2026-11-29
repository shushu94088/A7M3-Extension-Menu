/* m3_t7style.c - 参考项目（A7R3 a7r3_native_tab7.c）的行结构实验
 *
 * 自建开关行（严格照 DECL_TOGGLE_ITEM / DECL_OPT_REC）：
 *   行   {0,标题} {6,说明} {0xb,2} {0xc,样式} {0xe,proc} {0x20,0}
 *   选项 {0,开/关} {0xb,0} {0xc,1} {0xf,val} {0x10,val}  ×2
 *
 * 安装位置：第 1 大类第 1 页的第 1 行（page0->children[0]），
 * 这样不重启相机就能在同一屏里对比原生行与开关行。
 * 不托管 proc、不写原生节点、不做刷新。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT        0x10dcc5u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define STYLE_BIN "/tmp/jiritsu/t7style.bin"

#define STR_TITLE_ID 0x7f010001u
#define STR_GUIDE_ID 0x7f010011u
#define STR_ON       0x0204e109u
#define STR_OFF      0x0204e0d2u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0, g_obj = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static unsigned int g_style = 0;
static unsigned int g_logs = 0;

static unsigned int N_ITEM[10] __attribute__((aligned(4)));
static unsigned int N_OPT[2][10] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[2] __attribute__((aligned(4)));
static unsigned int A_OPT_PTR[2] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[16] __attribute__((aligned(4)));
static unsigned int A_R_OPT[2][16] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[2][2] __attribute__((aligned(4)));
static unsigned int A_PAGE_CH[2] __attribute__((aligned(4)));

static unsigned long m3_strlen2(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7style.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen2(s)); }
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
    unsigned long nl = m3_strlen2(name), i = 0;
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
        int w = 0;
        if (p + 2 < le && mbuf[p] == ' ') w = (mbuf[p + 2] == 'w');
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; c++; }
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

static void read_style(void)
{
    int fd = m3_open(STYLE_BIN, M3_O_RDONLY);
    if (fd < 0) return;
    unsigned char b[1] = { 0 };
    m3_read(fd, b, 1);
    m3_close(fd);
    if (b[0] <= 4u) g_style = b[0];
}

static unsigned int rec(unsigned int *arr, unsigned int i, unsigned int key, unsigned int kind, unsigned int val)
{
    arr[i * 3u] = key;
    arr[i * 3u + 1u] = kind;
    arr[i * 3u + 2u] = val;
    return i + 1u;
}

static void node_init(unsigned int *n, unsigned int vptr, unsigned int children,
                      unsigned int count, unsigned int props, unsigned int parent,
                      unsigned int depth, unsigned int idx, unsigned int state)
{
    n[0] = vptr;
    n[1] = children;
    n[2] = count;
    n[3] = props;
    n[4] = parent;
    n[5] = depth;
    n[6] = 0xffffffffu;
    n[7] = idx;
    n[8] = idx;
    n[9] = state;
}

static void build(unsigned int vptr)
{
    unsigned int i;
    for (i = 0; i < 2u; i++) {
        unsigned int n = 0;
        n = rec(A_R_OPT[i], n, 0x00u, 0u, i == 0u ? STR_ON : STR_OFF);
        n = rec(A_R_OPT[i], n, 0x0bu, 1u, 0u);
        n = rec(A_R_OPT[i], n, 0x0cu, 1u, 1u);
        n = rec(A_R_OPT[i], n, 0x0fu, 1u, i);
        n = rec(A_R_OPT[i], n, 0x10u, 1u, i);
        A_P_OPT[i][0] = (unsigned int)&A_R_OPT[i][0];
        A_P_OPT[i][1] = n - 1u;
        node_init(N_OPT[i], vptr, 0u, 0u, (unsigned int)&A_P_OPT[i][0],
                  (unsigned int)&N_ITEM[0], 5u, 1u, (i == 0u) ? 2u : 1u);
        A_OPT_PTR[i] = (unsigned int)&N_OPT[i][0];
    }
    {
        unsigned int n = 0;
        n = rec(A_R_ITEM, n, 0x00u, 0u, STR_TITLE_ID);
        n = rec(A_R_ITEM, n, 0x06u, 0u, STR_GUIDE_ID);
        n = rec(A_R_ITEM, n, 0x0bu, 1u, 2u);
        n = rec(A_R_ITEM, n, 0x0cu, 1u, g_style);
        n = rec(A_R_ITEM, n, 0x0eu, 1u, 0x7f01u);
        n = rec(A_R_ITEM, n, 0x20u, 1u, 0u);
        A_P_ITEM[0] = (unsigned int)&A_R_ITEM[0];
        A_P_ITEM[1] = n - 1u;
    }
    A_ITEM_CH[0] = (unsigned int)&N_OPT[0][0];
    A_ITEM_CH[1] = (unsigned int)&N_OPT[1][0];
    node_init(N_ITEM, vptr, (unsigned int)&A_ITEM_CH[0], 2u, (unsigned int)&A_P_ITEM[0], 0u, 4u, 1u, 1u);
}

static const char *lookup(unsigned int id)
{
    if (id == STR_TITLE_ID) return "EV 拨盘屏蔽";
    if (id == STR_GUIDE_ID) return "屏蔽EV拨盘防误触";
    return 0;
}

static void settext_hook(void *sprite, unsigned id)
{
    const char *cs = lookup(id);
    if (cs && g_direct) { g_direct(sprite, cs); return; }
    if (g_real_st) g_real_st(sprite, id);
}

__attribute__((visibility("default")))
int m3_t7style_marker(void) { return 0x4d3300b7; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_t7style: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("no base\n"); return; }
    parse_maps();
    read_style();
    Lkv("style", g_style); Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cat0 = in_seg(ch, 4u) ? rd(ch) : 0;
    unsigned int cch = in_seg(cat0, 40u) ? rd(cat0 + 4u) : 0;
    unsigned int page0 = in_seg(cch, 4u) ? rd(cch) : 0;
    unsigned int pch = in_seg(page0, 40u) ? rd(page0 + 4u) : 0;
    unsigned int item0 = in_seg(pch, 4u) ? rd(pch) : 0;
    Lkh("root", root); Lkh("cat0", cat0); Lkh("page0", page0); Lkh("item0", item0); Lnl();
    if (!in_seg(page0, 40u) || !in_seg(item0, 40u) || !in_w(pch, 4u)) { Ls("layout mismatch\n"); return; }

    unsigned int vptr = rd(item0);
    build(vptr);
    Lkh("vptr", vptr); Lkh("newitem", (unsigned int)&N_ITEM[0]); Lnl();

    /* 用 setText 钩子输出自定义标题（先装钩子，再换行） */
    g_direct = (void (*)(void *, const char *))(g_obj + LIBOBJ_SETTEXT_DIRECT);
    {
        unsigned int slot = g_vu2 + TEXT_GOT;
        unsigned int cur = rd(slot);
        (void)cur;
        if (in_seg(slot, 4u) && in_w(slot, 4u)) {
            g_real_st = (void (*)(void *, unsigned))cur;
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        } else {
            Ls("text got bad\n");
        }
    }

    if (g_logs++ < 20u) { Ls("SWAP row0 -> ours\n"); }
    *(volatile unsigned int *)pch = (unsigned int)&N_ITEM[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("ctor done\n");
}
