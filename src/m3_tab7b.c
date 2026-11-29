/* m3_tab7b.c - 第 7 类完整版：开关行 + 状态回读 + 持久化
 *
 * 在已验证的 m3_tab7.so 基础上补两件事（都不改原生节点）：
 *   1) 引擎改写行 selected 后，同步写回 g_state[] 与 m3cfg.bin
 *      （在 setText 钩子里做：引擎每次重画菜单必经，时机安全）
 *   2) 状态变化时调用 EV 屏蔽 API（0x70d2/0x70d3）
 *
 * 结构同 m3_tab7：自建 Tab→Page(3 行)→选项，挂 root->children[6]。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define KEYB_GOT      0x8e3e58u
#define CFG_PATH      "/tmp/jiritsu/m3cfg.bin"

#define TAB_TITLE_ID  0x7f010020u
#define ROW_T_BASE    0x7f010001u
#define ROW_G_BASE    0x7f010011u
#define STR_ON        0x0204e109u
#define STR_OFF       0x0204e0d2u
#define NROWS         3u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static void (*g_key_inh)(int, int) = 0;
static unsigned int g_state[NROWS];
static unsigned int g_logs = 0;

static unsigned int N_TAB[10] __attribute__((aligned(4)));
static unsigned int N_PAGE[10] __attribute__((aligned(4)));
static unsigned int N_ITEM[NROWS][10] __attribute__((aligned(4)));
static unsigned int N_OPT[NROWS][2][10] __attribute__((aligned(4)));

static unsigned int A_ROOT_CH[8] __attribute__((aligned(4)));
static unsigned int A_TAB_CH[2] __attribute__((aligned(4)));
static unsigned int A_PAGE_CH[NROWS] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[NROWS][2] __attribute__((aligned(4)));

static unsigned int A_R_TAB[24] __attribute__((aligned(4)));
static unsigned int A_R_PAGE[24] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[NROWS][48] __attribute__((aligned(4)));
static unsigned int A_R_OPT[NROWS][2][48] __attribute__((aligned(4)));
static unsigned int A_P_TAB[2] __attribute__((aligned(4)));
static unsigned int A_P_PAGE[2] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[NROWS][2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[NROWS][2][2] __attribute__((aligned(4)));

static const char *g_title[NROWS] = { "EV 拨盘屏蔽", "自定义快门声", "菜单触摸" };
static const char *g_guide[NROWS] = { "屏蔽EV拨盘防误触", "拍照时播放自定义音", "滑动屏幕操作菜单" };

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7b.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        int w = 0, acc = 0;
        if (p + 3 < le && mbuf[p] == ' ') { w = (mbuf[p + 2] == 'w'); acc = (mbuf[p + 3] == 'x'); }
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; segs[c].a = acc; c++; }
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
    unsigned char b[3];
    for (unsigned int i = 0; i < NROWS; i++) b[i] = (unsigned char)(g_state[i] & 1u);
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
    for (unsigned int i = 0; i < NROWS && n >= (long)(i + 1u); i++) g_state[i] = b[i] & 1u;
}

static void apply_ev(void)
{
    if (g_key_inh) { g_key_inh(0x70d2, (int)g_state[0]); g_key_inh(0x70d3, (int)g_state[0]); }
}

static void sync_row(unsigned int r)
{
    unsigned int sel = g_state[r] ? 1u : 2u;
    N_ITEM[r][6] = sel;
    N_OPT[r][0][9] = (sel == 1u) ? 2u : 1u;
    N_OPT[r][1][9] = (sel == 2u) ? 2u : 1u;
}

/* 引擎可能只改子节点 state（不改行 selected），也可能只改行 selected。
 * 这里以「子节点 state==2 的序号」为准，两种情形都能收敛：
 *   - 行 selected 与 state 不一致 → 把 selected 改写过去（引擎下次绘制用新值）
 *   - 开关状态与 g_state 不一致 → 更新 g_state + 写 cfg + apply_ev()
 * 只遍历自建 3 行，不碰任何原生节点。 */
static void harvest(void)
{
    int changed = 0;
    for (unsigned int r = 0; r < NROWS; r++) {
        unsigned int want = 0;
        for (unsigned int i = 0; i < 2u; i++)
            if (N_OPT[r][i][9] == 2u) { want = i + 1u; break; }
        if (want == 0u) continue;
        if (N_ITEM[r][6] != want) {
            N_ITEM[r][6] = want;
            if (g_logs++ < 60u) { Ls("FIXSEL"); Lkv(" r", r); Lkv(" ->", want); Lnl(); }
        }
        unsigned int st = (want == 1u) ? 1u : 0u;
        if (g_state[r] != st) {
            g_state[r] = st;
            changed = 1;
            if (g_logs++ < 60u) { Ls("SYNC"); Lkv(" r", r); Lkv(" sel", want); Lkv(" st", st); Lnl(); }
        }
    }
    if (changed) { apply_ev(); cfg_save(); }
}

static const char *lookup(unsigned int id)
{
    if (id == TAB_TITLE_ID) return "拓展菜单";
    if (id >= ROW_T_BASE && id < ROW_T_BASE + NROWS) return g_title[id - ROW_T_BASE];
    if (id >= ROW_G_BASE && id < ROW_G_BASE + NROWS) return g_guide[id - ROW_G_BASE];
    return 0;
}
static void settext_hook(void *sprite, unsigned id)
{
    harvest();
    const char *cs = lookup(id);
    if (cs && g_direct) { g_direct(sprite, cs); return; }
    if (g_real_st) g_real_st(sprite, id);
}

static unsigned int copy_props(unsigned int src_props, unsigned int *recs, unsigned int *out_props,
                               unsigned int want0, unsigned int want6, unsigned int want_proc)
{
    unsigned int r = rd(src_props);
    unsigned int last = rd(src_props + 4u);
    if (!in_seg(r, 12u) || last > 20u) return 0;
    unsigned int cnt = last + 1u;
    for (unsigned int k = 0; k < cnt; k++) {
        unsigned int key = rd(r + k * 12u);
        unsigned int kind = rd(r + k * 12u + 4u);
        unsigned int val = rd(r + k * 12u + 8u);
        if (key == 0u && want0) val = want0;
        else if (key == 6u && want6) val = want6;
        else if (key == 0x0eu && want_proc) val = want_proc;
        recs[k * 3u] = key;
        recs[k * 3u + 1u] = kind;
        recs[k * 3u + 2u] = val;
    }
    out_props[0] = (unsigned int)&recs[0];
    out_props[1] = last;
    return cnt;
}
static void node_copy(unsigned int *dst, unsigned int src)
{
    for (unsigned int w = 0; w < 10u; w++) dst[w] = rd(src + w * 4u);
}

__attribute__((visibility("default")))
int m3_tab7b_marker(void) { return 0x4d330141; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7b: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    unsigned int obj = find_base("libObj.so");
    if (!g_vu2 || !obj) { Ls("no base\n"); return; }
    parse_maps();
    cfg_load();
    Lkv("s0", g_state[0]); Lkv("s1", g_state[1]); Lkv("s2", g_state[2]); Lnl();

    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cnt = rd(root + 8u);
    Lkh("root", root); Lkh("ch", ch); Lkv("cnt", cnt); Lnl();
    if (!in_seg(ch, 6u * 4u) || (cnt != 6u && cnt != 7u)) { Ls("root bad\n"); return; }
    if (!in_w(root, 40u)) { Ls("root readonly\n"); return; }

    unsigned int cat0 = rd(ch);
    unsigned int cch = in_seg(cat0, 40u) ? rd(cat0 + 4u) : 0;
    unsigned int page0 = in_seg(cch, 4u) ? rd(cch) : 0;
    unsigned int pch = in_seg(page0, 40u) ? rd(page0 + 4u) : 0;
    unsigned int item0 = in_seg(pch, 4u) ? rd(pch) : 0;
    if (!in_seg(cat0, 40u) || !in_seg(page0, 40u) || !in_seg(item0, 40u)) { Ls("templates bad\n"); return; }

    unsigned int ich = rd(item0 + 4u);
    unsigned int icnt = rd(item0 + 8u);
    if (!in_seg(ich, 8u) || icnt < 2u) { Ls("optcnt bad\n"); return; }
    unsigned int o0 = rd(ich), o1 = rd(ich + 4u);
    if (!in_seg(o0, 40u) || !in_seg(o1, 40u)) { Ls("opt nodes bad\n"); return; }

    for (unsigned int r = 0; r < NROWS; r++) {
        for (unsigned int i = 0; i < 2u; i++) {
            unsigned int src = (i == 0u) ? o0 : o1;
            node_copy(N_OPT[r][i], src);
            N_OPT[r][i][4] = (unsigned int)&N_ITEM[r][0];
            N_OPT[r][i][5] = 5u;
            N_OPT[r][i][7] = 1u;
            N_OPT[r][i][8] = i + 1u;
            {
                unsigned int want0 = (i == 0u) ? STR_ON : STR_OFF;
                unsigned int n = copy_props(rd(src + 0x0cu), A_R_OPT[r][i], A_P_OPT[r][i], want0, 0u, 0u);
                if (!n) { Ls("opt props bad\n"); return; }
                N_OPT[r][i][3] = (unsigned int)&A_P_OPT[r][i][0];
            }
            A_ITEM_CH[r][i] = (unsigned int)&N_OPT[r][i][0];
        }
        node_copy(N_ITEM[r], item0);
        N_ITEM[r][1] = (unsigned int)&A_ITEM_CH[r][0];
        N_ITEM[r][2] = 2u;
        N_ITEM[r][4] = (unsigned int)&N_PAGE[0];
        N_ITEM[r][5] = 4u;
        N_ITEM[r][7] = r + 1u;
        N_ITEM[r][8] = r + 1u;
        N_ITEM[r][9] = 1u;
        {
            unsigned int n = copy_props(rd(item0 + 0x0cu), A_R_ITEM[r], A_P_ITEM[r],
                                        ROW_T_BASE + r, ROW_G_BASE + r, 0x7f01u + r);
            if (!n) { Ls("item props bad\n"); return; }
            N_ITEM[r][3] = (unsigned int)&A_P_ITEM[r][0];
        }
        sync_row(r);
        A_PAGE_CH[r] = (unsigned int)&N_ITEM[r][0];
        if (g_logs++ < 30u) { Ls("ROW"); Lkv(" r", r); Lkh(" n", (unsigned int)&N_ITEM[r][0]); Lkv(" sel", N_ITEM[r][6]); Lnl(); }
    }

    node_copy(N_PAGE, page0);
    N_PAGE[1] = (unsigned int)&A_PAGE_CH[0];
    N_PAGE[2] = NROWS;
    N_PAGE[4] = (unsigned int)&N_TAB[0];
    N_PAGE[5] = 3u;
    N_PAGE[6] = 1u;
    N_PAGE[7] = 1u;
    N_PAGE[8] = 1u;
    N_PAGE[9] = 1u;
    {
        unsigned int n = copy_props(rd(page0 + 0x0cu), A_R_PAGE, A_P_PAGE, TAB_TITLE_ID, 0u, 0u);
        if (!n) { Ls("page props bad\n"); return; }
        N_PAGE[3] = (unsigned int)&A_P_PAGE[0];
    }

    node_copy(N_TAB, cat0);
    A_TAB_CH[0] = (unsigned int)&N_PAGE[0];
    N_TAB[1] = (unsigned int)&A_TAB_CH[0];
    N_TAB[2] = 1u;
    N_TAB[4] = root;
    N_TAB[5] = 2u;
    N_TAB[6] = 0u;
    N_TAB[7] = 7u;
    N_TAB[8] = 7u;
    N_TAB[9] = 1u;
    {
        unsigned int n = copy_props(rd(cat0 + 0x0cu), A_R_TAB, A_P_TAB, 0u, 0u, 0u);
        if (!n) { Ls("tab props bad\n"); return; }
        N_TAB[3] = (unsigned int)&A_P_TAB[0];
    }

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
    apply_ev();

    for (unsigned int i = 0; i < 6u; i++) A_ROOT_CH[i] = rd(ch + i * 4u);
    A_ROOT_CH[6] = (unsigned int)&N_TAB[0];
    *(volatile unsigned int *)(root + 4u) = (unsigned int)&A_ROOT_CH[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8u) = 7u;
    __asm__ volatile("dsb" ::: "memory");
    Ls("mounted tab7\nctor done\n");
}
