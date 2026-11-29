/* m3_t7sel.c - 单插件版：保留原生弹窗列表，只做「selected 自愈同步」
 *
 * 真机事实（tab7pop.txt）：
 *   - 按 OK 会弹原生列表（openMenuPopup 收到我们的行节点）
 *   - 列表高亮用 child.state（2=选中 / 1=未选），子节点 sel 恒为 -1
 *   - 行 sel = 1 基序号（1=开）
 *   - 选完自动关闭
 *
 * 本插件：
 *   1) openMenuPopup 原样放行（不拦列表），只记下我们的行节点
 *   2) setText 钩子（引擎重画必经点）里：若行 children 中 state==2 的序号
 *      与行 selected 不一致，就把 selected 改成它 —— 只改这一个字段
 *   3) 状态变化时调用 EV 屏蔽 API（0x70d2/0x70d3）
 *
 * 不碰 sprite、不发合成按键、不改任何原生节点、不安装 mgr 虚表。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define POPUP_GOT     0x8e4d88u
#define POPUP_REAL    0x54fefdu
#define KEYB_GOT      0x8e3e58u

#define STR_TITLE_ID 0x7f010001u
#define STR_GUIDE_ID 0x7f010011u
#define STR_ON       0x0204e109u
#define STR_OFF      0x0204e0d2u
#define CFG_PATH     "/tmp/jiritsu/m3cfg.bin"

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static void (*g_key_inh)(int, int) = 0;
static int (*g_real_popup)(void *, void *, void *) = 0;
static unsigned int g_on = 0;
static unsigned int g_logs = 0;
static volatile unsigned int g_popup_seen = 0;

static unsigned int N_ITEM[10] __attribute__((aligned(4)));
static unsigned int N_OPT[2][10] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[2] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[16] __attribute__((aligned(4)));
static unsigned int A_R_OPT[2][16] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[2][2] __attribute__((aligned(4)));

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7sel.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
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
    unsigned long nl = slen(name), i = 0;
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

static void cfg_save(void)
{
    int fd = m3_open(CFG_PATH, M3_O_WRONLY | M3_O_CREAT);
    if (fd < 0) return;
    unsigned char b[3] = { 0, 0, 0 };
    b[0] = (unsigned char)(g_on & 1u);
    m3_write(fd, b, 3);
    m3_close(fd);
}
static void cfg_load(void)
{
    int fd = m3_open(CFG_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    unsigned char b[3] = { 0, 0, 0 };
    long n = m3_read(fd, b, 3);
    m3_close(fd);
    if (n >= 1) g_on = b[0] & 1u;
}
static void apply_ev(void)
{
    if (g_key_inh) { g_key_inh(0x70d2, (int)g_on); g_key_inh(0x70d3, (int)g_on); }
}

/* 从子节点 state 读出当前选项序号（1 基）；找不到返回 0 */
static unsigned int state_to_sel(void)
{
    for (unsigned int i = 0; i < 2u; i++)
        if (N_OPT[i][9] == 2u) return i + 1u;
    return 0;
}

/* 自愈：把行 selected 对齐到子节点 state，并同步开关状态 */
static void heal(void)
{
    unsigned int want = state_to_sel();
    if (want == 0u) return;
    unsigned int cur = N_ITEM[6];
    if (cur == want) return;
    N_ITEM[6] = want;
    g_on = (want == 1u) ? 1u : 0u;
    apply_ev();
    cfg_save();
    if (g_logs++ < 40u) { Ls("HEAL"); Lkv(" from", cur); Lkv(" to", want); Lkv(" on", g_on); Lnl(); }
}

static const char *lookup(unsigned int id)
{
    if (id == STR_TITLE_ID) return "EV 拨盘屏蔽";
    if (id == STR_GUIDE_ID) return "屏蔽EV拨盘防误触";
    return 0;
}

static void settext_hook(void *sprite, unsigned id)
{
    heal();                                  /* 引擎每次重画前对齐 selected */
    const char *cs = lookup(id);
    if (cs && g_direct) { g_direct(sprite, cs); return; }
    if (g_real_st) g_real_st(sprite, id);
}

static int popup_hook(void *popup, void *info, void *node)
{
    if ((unsigned int)node == (unsigned int)&N_ITEM[0]) {
        g_popup_seen++;
        if (g_logs++ < 40u) { Ls("POPUP ours"); Lkv(" sel", N_ITEM[6]); Lkv(" n", g_popup_seen); Lnl(); }
    }
    return g_real_popup(popup, info, node);   /* 原样放行：列表照常弹出 */
}

static unsigned int rec(unsigned int *arr, unsigned int i, unsigned int key, unsigned int kind, unsigned int val)
{
    arr[i * 3u] = key; arr[i * 3u + 1u] = kind; arr[i * 3u + 2u] = val;
    return i + 1u;
}
static void node_init(unsigned int *n, unsigned int vptr, unsigned int children, unsigned int count,
                      unsigned int props, unsigned int parent, unsigned int depth,
                      unsigned int idx, unsigned int state)
{
    n[0] = vptr; n[1] = children; n[2] = count; n[3] = props; n[4] = parent;
    n[5] = depth; n[6] = 0xffffffffu; n[7] = idx; n[8] = idx; n[9] = state;
}

__attribute__((visibility("default")))
int m3_t7sel_marker(void) { return 0x4d3300e1; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_t7sel: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    unsigned int obj = find_base("libObj.so");
    if (!g_vu2 || !obj) { Ls("no base\n"); return; }
    parse_maps();
    cfg_load();

    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cat0 = in_seg(ch, 4u) ? rd(ch) : 0;
    unsigned int cch = in_seg(cat0, 40u) ? rd(cat0 + 4u) : 0;
    unsigned int page0 = in_seg(cch, 4u) ? rd(cch) : 0;
    unsigned int pch = in_seg(page0, 40u) ? rd(page0 + 4u) : 0;
    unsigned int item0 = in_seg(pch, 4u) ? rd(pch) : 0;
    if (!in_seg(page0, 40u) || !in_seg(item0, 40u) || !in_w(pch, 4u)) { Ls("layout mismatch\n"); return; }
    unsigned int vptr = rd(item0);
    Lkh("vptr", vptr); Lkv("on", g_on); Lnl();

    for (unsigned int i = 0; i < 2u; i++) {
        unsigned int n = 0;
        n = rec(A_R_OPT[i], n, 0x00u, 0u, i == 0u ? STR_ON : STR_OFF);
        n = rec(A_R_OPT[i], n, 0x0bu, 1u, 0u);
        n = rec(A_R_OPT[i], n, 0x0cu, 1u, 1u);
        n = rec(A_R_OPT[i], n, 0x0fu, 1u, i);
        n = rec(A_R_OPT[i], n, 0x10u, 1u, i);
        A_P_OPT[i][0] = (unsigned int)&A_R_OPT[i][0];
        A_P_OPT[i][1] = n - 1u;
        node_init(N_OPT[i], vptr, 0u, 0u, (unsigned int)&A_P_OPT[i][0],
                  (unsigned int)&N_ITEM[0], 5u, 1u, 1u);
    }
    {
        unsigned int n = 0;
        n = rec(A_R_ITEM, n, 0x00u, 0u, STR_TITLE_ID);
        n = rec(A_R_ITEM, n, 0x06u, 0u, STR_GUIDE_ID);
        n = rec(A_R_ITEM, n, 0x0bu, 1u, 2u);
        n = rec(A_R_ITEM, n, 0x0cu, 1u, 0u);      /* 样式 0：原生二级列表 */
        n = rec(A_R_ITEM, n, 0x0eu, 1u, 0x7f01u);
        n = rec(A_R_ITEM, n, 0x20u, 1u, 0u);
        A_P_ITEM[0] = (unsigned int)&A_R_ITEM[0];
        A_P_ITEM[1] = n - 1u;
    }
    A_ITEM_CH[0] = (unsigned int)&N_OPT[0][0];
    A_ITEM_CH[1] = (unsigned int)&N_OPT[1][0];
    node_init(N_ITEM, vptr, (unsigned int)&A_ITEM_CH[0], 2u, (unsigned int)&A_P_ITEM[0], 0u, 4u, 1u, 1u);
    N_ITEM[6] = g_on ? 1u : 2u;
    N_OPT[0][9] = g_on ? 2u : 1u;
    N_OPT[1][9] = g_on ? 1u : 2u;
    Lkh("item", (unsigned int)&N_ITEM[0]); Lnl();

    g_direct = (void (*)(void *, const char *))(obj + LIBOBJ_SETTEXT_DIRECT);
    {
        unsigned int slot = g_vu2 + TEXT_GOT;
        if (in_seg(slot, 4u) && in_w(slot, 4u)) {
            g_real_st = (void (*)(void *, unsigned))rd(slot);
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        }
    }
    {
        unsigned int s = g_vu2 + KEYB_GOT;
        if (in_seg(s, 4u)) g_key_inh = (void (*)(int, int))rd(s);
    }
    {
        unsigned int slot = g_vu2 + POPUP_GOT;
        if (in_seg(slot, 4u) && in_w(slot, 4u)) {
            g_real_popup = (int (*)(void *, void *, void *))(g_vu2 + POPUP_REAL);
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&popup_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("popup observe ok\n");
        }
    }

    *(volatile unsigned int *)pch = (unsigned int)&N_ITEM[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    apply_ev();
    Ls("swap ok\nctor done\n");
}
