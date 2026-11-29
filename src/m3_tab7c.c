/* m3_tab7c.c - 第 7 类完整版（4 行）：3 个开关 + 选择快门音效（动态选项）
 *
 * 在 m3_tab7b 基础上加第 4 行：
 *   「选择快门音效」 选项 = 内置测试音 + /tmp/jiritsu/sounds/*.adf（getdents64 枚举）
 *
 * 数据：
 *   sounds/<名>.adf   音效文件（由 PC 端 cam_sound_import.py 上传）
 *   sounds/cur.txt    当前选中的文件名（插件启动时读、选中后写）
 *
 * 刷新：打开第 7 类时（setText 看到页标题）重新枚举一次，动态重建第 4 行的选项节点
 *       （节点数变化时只改 count/children，不重建节点对象以外的结构）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define KEYB_GOT      0x8e3e58u
#define CFG_PATH      "/tmp/jiritsu/m3cfg.bin"
#define SND_DIR       "/tmp/jiritsu/sounds"

#define TAB_TITLE_ID  0x7f010020u
#define ROW_T_BASE    0x7f010001u
#define ROW_G_BASE    0x7f010011u
#define SND_T_ID      0x7f010031u
#define SND_G_ID      0x7f010032u
#define STR_ON        0x0204e109u
#define STR_OFF       0x0204e0d2u
#define NROWS         4u
#define MAX_SND       16u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static void (*g_key_inh)(int, int) = 0;
static unsigned int g_state[NROWS];       /* 前 3 行是开关；第 4 行 unused */
static unsigned int g_logs = 0;

/* 第 4 行：动态音效列表 */
static char g_snames[MAX_SND][32];        /* 不带 .adf 的名字 */
static unsigned int g_nsnd = 0;
static int g_cur_snd = 0;                 /* 当前选中（-1 = 内置） */

static unsigned int N_TAB[10] __attribute__((aligned(4)));
static unsigned int N_PAGE[10] __attribute__((aligned(4)));
static unsigned int N_ITEM[NROWS][10] __attribute__((aligned(4)));
static unsigned int N_OPT[NROWS][MAX_SND][10] __attribute__((aligned(4)));

static unsigned int A_ROOT_CH[8] __attribute__((aligned(4)));
static unsigned int A_TAB_CH[2] __attribute__((aligned(4)));
static unsigned int A_PAGE_CH[NROWS] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[NROWS][MAX_SND] __attribute__((aligned(4)));

static unsigned int A_R_TAB[24] __attribute__((aligned(4)));
static unsigned int A_R_PAGE[24] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[NROWS][48] __attribute__((aligned(4)));
static unsigned int A_R_OPT[NROWS][MAX_SND][48] __attribute__((aligned(4)));
static unsigned int A_R_SND[MAX_SND][48] __attribute__((aligned(4)));
static unsigned int A_P_TAB[2] __attribute__((aligned(4)));
static unsigned int A_P_PAGE[2] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[NROWS][2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[NROWS][MAX_SND][2] __attribute__((aligned(4)));
static unsigned int A_P_SND[MAX_SND][2] __attribute__((aligned(4)));

static const char *g_title[NROWS] = { "EV 拨盘屏蔽", "自定义快门声", "菜单触摸", "选择快门音效" };
static const char *g_guide[NROWS] = { "屏蔽EV拨盘防误触", "拍照时播放自定义音", "滑动屏幕操作菜单", "从相机内存中选择音效" };

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7c4.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
static void Lc(char c) { ensure_log(); if (lfd >= 0) m3_write(lfd, &c, 1); }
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

/* ---------------- 配置 ---------------- */
static void cfg_save(void)
{
    int fd = m3_open(CFG_PATH, M3_O_WRONLY | M3_O_CREAT);
    if (fd < 0) return;
    unsigned char b[3];
    for (unsigned int i = 0; i < 3u; i++) b[i] = (unsigned char)(g_state[i] & 1u);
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
    for (unsigned int i = 0; i < 3u && n >= (long)(i + 1u); i++) g_state[i] = b[i] & 1u;
}
static void apply_ev(void)
{
    if (g_key_inh) { g_key_inh(0x70d2, (int)g_state[0]); g_key_inh(0x70d3, (int)g_state[0]); }
}

/* ---------------- 音效目录 ---------------- */
static int ends_adf(const char *n)
{
    unsigned long l = slen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 0x20) == 'a' && (n[l - 2] | 0x20) == 'd' && (n[l - 1] | 0x20) == 'f';
}

static void scan_sounds(void)
{
    unsigned char dbuf[2048] __attribute__((aligned(8)));
    g_nsnd = 0;
    int fd = m3_open(SND_DIR, M3_O_RDONLY);
    if (fd < 0) { Ls("snd dir open fail\n"); return; }
    for (int round = 0; round < 6 && g_nsnd < MAX_SND; round++) {
        long n = m3_getdents64(fd, dbuf, sizeof(dbuf));
        if (n <= 0) break;
        long off = 0;
        while (off < n && g_nsnd < MAX_SND) {
            unsigned int reclen = *(unsigned short *)(dbuf + off + 16);
            unsigned char dtype = dbuf[off + 18];
            const char *name = (const char *)(dbuf + off + 19);
            if (dtype == 8u && ends_adf(name) && name[0] != '.') {
                /* 去掉 .adf 后缀 */
                char *dst = g_snames[g_nsnd];
                unsigned long l = slen(name) - 4u, k = 0;
                for (; k < l && k < 31u; k++) dst[k] = name[k];
                dst[k] = 0;
                g_nsnd++;
            }
            if (!reclen) break;
            off += reclen;
        }
    }
    m3_close(fd);
    Lkv("snds", g_nsnd);
    for (unsigned int i = 0; i < g_nsnd; i++) { Ls(" '"); Ls(g_snames[i]); Ls("'"); }
    Lnl();
}

static void read_cur(void)
{
    char b[40];
    g_cur_snd = 0;
    int fd = m3_open(SND_DIR "/cur.txt", M3_O_RDONLY);
    if (fd < 0) return;
    long n = m3_read(fd, b, 39);
    m3_close(fd);
    if (n <= 0) return;
    b[n] = 0;
    while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) b[--n] = 0;
    /* 去掉 .adf */
    if (n > 4 && ends_adf(b)) b[n - 4] = 0;
    for (unsigned int i = 0; i < g_nsnd; i++)
        if (seq(b, g_snames[i])) { g_cur_snd = (int)i; break; }
}

static void write_cur(int idx)
{
    if (idx < 0 || idx >= (int)g_nsnd) return;
    char line[40];
    const char *s = g_snames[idx];
    unsigned k = 0;
    while (*s && k < 31u) line[k++] = *s++;
    line[k++] = '.'; line[k++] = 'a'; line[k++] = 'd'; line[k++] = 'f'; line[k++] = '\n';
    int fd = m3_open(SND_DIR "/cur.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd < 0) { Ls("cur write fail\n"); return; }
    m3_write(fd, line, k);
    m3_close(fd);
    Ls("cur -> '"); for (unsigned i = 0; i < k - 1u; i++) Lc(line[i]); Ls("'\n");
}

/* ---------------- 节点工具 ---------------- */
static unsigned int rec(unsigned int *arr, unsigned int i, unsigned int key, unsigned int kind, unsigned int val)
{
    arr[i * 3u] = key; arr[i * 3u + 1u] = kind; arr[i * 3u + 2u] = val;
    return i + 1u;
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
        recs[k * 3u] = key; recs[k * 3u + 1u] = kind; recs[k * 3u + 2u] = val;
    }
    out_props[0] = (unsigned int)&recs[0];
    out_props[1] = last;
    return cnt;
}
static void node_copy(unsigned int *dst, unsigned int src)
{
    for (unsigned int w = 0; w < 10u; w++) dst[w] = rd(src + w * 4u);
}

/* 重建第 4 行：1 个内置 + N 个音效
 * o0/o1 = 原生行 item0 的两个选项节点（模板），与第 1~3 行用法一致。 */
static void build_sound_row(unsigned int vptr, unsigned int o0, unsigned int o1)
{
    unsigned int nopt = g_nsnd + 1u;
    unsigned int i;
    if (nopt > MAX_SND) nopt = MAX_SND;
    Lkv("build_sound nopt", nopt); Lnl();

    for (i = 0; i < nopt; i++) {
        unsigned int src = (i == 0u) ? o0 : o1;
        unsigned int spr = rd(src + 0x0cu);
        if (!in_seg(spr, 8u)) { Ls(" template props unmapped\n"); continue; }
        node_copy(N_OPT[3][i], src);
        N_OPT[3][i][4] = (unsigned int)&N_ITEM[3][0];
        N_OPT[3][i][5] = 5u;
        N_OPT[3][i][7] = 1u;
        N_OPT[3][i][8] = i + 1u;
        {
            unsigned int want0 = 0x7f010100u + i;
            unsigned int n = copy_props(spr, A_R_SND[i], A_P_SND[i], want0, 0u, 0u);
            if (!n) { Ls("  copy fail i="); Ld2(i); Ls(" props="); Lh2(spr); Lnl(); continue; }
            N_OPT[3][i][3] = (unsigned int)&A_P_SND[i][0];
        }
        A_ITEM_CH[3][i] = (unsigned int)&N_OPT[3][i][0];
    }
    N_ITEM[3][0] = vptr;
    N_ITEM[3][1] = (unsigned int)&A_ITEM_CH[3][0];
    N_ITEM[3][2] = nopt;
    N_ITEM[3][3] = (unsigned int)&A_P_ITEM[3][0];
    N_ITEM[3][4] = (unsigned int)&N_PAGE[0];
    N_ITEM[3][5] = 4u;
    N_ITEM[3][6] = (unsigned int)(g_cur_snd + 1);
    N_ITEM[3][7] = 4u;
    N_ITEM[3][8] = 4u;
    N_ITEM[3][9] = 1u;
    for (i = 0; i < nopt; i++) N_OPT[3][i][9] = ((int)i == g_cur_snd) ? 2u : 1u;
    Lkv(" sndrow nopt", nopt); Lkv(" cur", (unsigned int)(g_cur_snd + 1)); Lnl();
}

static void harvest(void)
{
    int changed = 0;
    for (unsigned int r = 0; r < 3u; r++) {
        unsigned int want = 0;
        for (unsigned int i = 0; i < 2u; i++)
            if (N_OPT[r][i][9] == 2u) { want = i + 1u; break; }
        if (want == 0u) continue;
        if (N_ITEM[r][6] != want) N_ITEM[r][6] = want;
        unsigned int st = (want == 1u) ? 1u : 0u;
        if (g_state[r] != st) { g_state[r] = st; changed = 1; }
    }
    /* 第 4 行：子节点 state 变了 → 切音效 */
    {
        int want = -1;
        unsigned int nopt = N_ITEM[3][2];
        for (unsigned int i = 0; i < nopt && i < MAX_SND; i++)
            if (N_OPT[3][i][9] == 2u) { want = (int)i; break; }
        if (want >= 0 && want != g_cur_snd) {
            g_cur_snd = want;
            N_ITEM[3][6] = (unsigned int)(want + 1);
            write_cur(want);
            changed = 1;
            if (g_logs++ < 40u) { Ls("SNDSEL="); Ld2((unsigned int)want); Lnl(); }
        }
    }
    if (changed) { apply_ev(); cfg_save(); }
}

static const char *lookup(unsigned int id)
{
    if (id == TAB_TITLE_ID) return "拓展菜单";
    if (id == SND_T_ID) return "选择快门音效";
    if (id == SND_G_ID) return "从相机内存中选择音效";
    if (id >= ROW_T_BASE && id < ROW_T_BASE + 3u) return g_title[id - ROW_T_BASE];
    if (id >= ROW_G_BASE && id < ROW_G_BASE + 3u) return g_guide[id - ROW_G_BASE];
    if (id >= 0x7f010100u && id < 0x7f010100u + MAX_SND) {
        unsigned int i = id - 0x7f010100u;
        if (i == 0u) return "内置测试音";
        if (i - 1u < g_nsnd) return g_snames[i - 1u];
        return "—";
    }
    return 0;
}
static void settext_hook(void *sprite, unsigned id)
{
    /* 注意：绝不能在这里重建节点（引擎正在遍历这棵树，改 count/children 会崩）。
     * 音效列表只在 ctor 里建一次；这里只做轻量的状态回读。 */
    if (id == TAB_TITLE_ID) {
        /* 只重读 cur.txt（不改节点结构） */
        read_cur();
    }
    harvest();
    const char *cs = lookup(id);
    if (cs && g_direct) { g_direct(sprite, cs); return; }
    if (g_real_st) g_real_st(sprite, id);
}

__attribute__((visibility("default")))
int m3_tab7c_marker(void) { return 0x4d330181; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7c: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    unsigned int obj = find_base("libObj.so");
    if (!g_vu2 || !obj) { Ls("no base\n"); return; }
    parse_maps();
    cfg_load();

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
    unsigned int vptr = rd(item0);

    /* 前 3 行：开关（2 个选项） */
    for (unsigned int r = 0; r < 3u; r++) {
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
        /* 状态同步 */
        unsigned int sel = g_state[r] ? 1u : 2u;
        N_ITEM[r][6] = sel;
        N_OPT[r][0][9] = (sel == 1u) ? 2u : 1u;
        N_OPT[r][1][9] = (sel == 2u) ? 2u : 1u;
        A_PAGE_CH[r] = (unsigned int)&N_ITEM[r][0];
    }

    /* 第 4 行：音效选择 */
    node_copy(N_ITEM[3], item0);
    {
        unsigned int n = copy_props(rd(item0 + 0x0cu), A_R_ITEM[3], A_P_ITEM[3], SND_T_ID, SND_G_ID, 0x7f04u);
        if (!n) { Ls("item4 props bad\n"); return; }
        N_ITEM[3][3] = (unsigned int)&A_P_ITEM[3][0];
    }
    scan_sounds();
    read_cur();
    build_sound_row(vptr, o0, o1);
    A_PAGE_CH[3] = (unsigned int)&N_ITEM[3][0];

    /* 页 */
    node_copy(N_PAGE, page0);
    N_PAGE[1] = (unsigned int)&A_PAGE_CH[0];
    N_PAGE[2] = NROWS;
    N_PAGE[4] = (unsigned int)&N_TAB[0];
    N_PAGE[5] = 3u;
    N_PAGE[6] = 1u; N_PAGE[7] = 1u; N_PAGE[8] = 1u; N_PAGE[9] = 1u;
    {
        unsigned int n = copy_props(rd(page0 + 0x0cu), A_R_PAGE, A_P_PAGE, TAB_TITLE_ID, 0u, 0u);
        if (!n) { Ls("page props bad\n"); return; }
        N_PAGE[3] = (unsigned int)&A_P_PAGE[0];
    }

    /* 大类 */
    node_copy(N_TAB, cat0);
    A_TAB_CH[0] = (unsigned int)&N_PAGE[0];
    N_TAB[1] = (unsigned int)&A_TAB_CH[0];
    N_TAB[2] = 1u;
    N_TAB[4] = root;
    N_TAB[5] = 2u;
    N_TAB[6] = 0u; N_TAB[7] = 7u; N_TAB[8] = 7u; N_TAB[9] = 1u;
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
    Ls("mounted tab7 (4 rows)\nctor done\n");
}
