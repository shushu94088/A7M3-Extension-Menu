/* m3_copy.c - 完整复刻原生行的开关：右侧值由引擎按 selected 自动显示选中项
 *
 * 真机证据（tab7watch.txt，原生「文件格式」行）：
 *   选中前： sel=1  c0.st=2 c1.st=1
 *   选中后： sel=2  c0.st=1 c1.st=2     写入点 lr=vu2+0x582dbb
 *   ⇒ 引擎管 sel 与子节点 state，右侧 = 第 sel 个选项的 key=0 标题
 *
 * 策略：不自创属性表，而是「纯复刻」——
 *   行：完整复制原生 item0 的 40 字节 + 全部 7 条属性，只把 key=0 标题换成合成 ID
 *   选项：完整复制原生选项的 40 字节 + 全部属性，只把 key=0 换成 开/关
 * 这样引擎走的完全是原生路径。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define KEYB_GOT      0x8e3e58u
#define CFG_PATH      "/tmp/jiritsu/m3cfg.bin"

#define STR_TITLE_ID 0x7f010001u
#define STR_GUIDE_ID 0x7f010011u
#define STR_ON       0x0204e109u
#define STR_OFF      0x0204e0d2u

#define MAX_OPT 8

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static void (*g_key_inh)(int, int) = 0;
static unsigned int g_on = 0;
static unsigned int g_logs = 0;
static unsigned int g_nopt = 0;

static unsigned int N_ITEM[10] __attribute__((aligned(4)));
static unsigned int N_OPT[MAX_OPT][10] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[MAX_OPT] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[48] __attribute__((aligned(4)));
static unsigned int A_R_OPT[MAX_OPT][48] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[MAX_OPT][2] __attribute__((aligned(4)));

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7copy.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

/* 复制属性表（A7M3 last = 含末索引），对 key==0 换成 want0；返回条数 */
static unsigned int copy_props(unsigned int src_props, unsigned int *recs, unsigned int *out_props,
                               unsigned int want0, unsigned int want6)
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
        recs[k * 3u] = key;
        recs[k * 3u + 1u] = kind;
        recs[k * 3u + 2u] = val;
    }
    out_props[0] = (unsigned int)&recs[0];
    out_props[1] = last;
    return cnt;
}

__attribute__((visibility("default")))
int m3_copy_marker(void) { return 0x4d330101; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_copy: enter\n");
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

    unsigned int ich = rd(item0 + 4u);
    unsigned int icnt = rd(item0 + 8u);
    Lkh("item0", item0); Lkv("optcnt", icnt); Lnl();
    if (!in_seg(ich, 4u) || icnt < 2u || icnt > MAX_OPT) { Ls("optcnt bad\n"); return; }
    g_nopt = icnt;

    /* 选项：完整复制原生选项 40 字节 + 属性，只改 key0 = 开/关 */
    for (unsigned int i = 0; i < icnt; i++) {
        unsigned int o = rd(ich + i * 4u);
        if (!in_seg(o, 40u)) { Ls("opt node bad\n"); return; }
        for (unsigned int w = 0; w < 10u; w++) N_OPT[i][w] = rd(o + w * 4u);
        N_OPT[i][4] = (unsigned int)&N_ITEM[0];
        N_OPT[i][5] = 5u;
        N_OPT[i][7] = 1u;
        N_OPT[i][8] = i + 1u;
        N_OPT[i][9] = (i == 0u) ? 2u : 1u;
        {
            unsigned int want = (N_OPT[i][0] == 0u) ? 0u : 0u;
            (void)want;
            /* 第 i 个选项：key0 → 开(i=0) / 关(i=1)；其余保持原生 */
            unsigned int k0 = (i == 0u) ? STR_ON : ((i == 1u) ? STR_OFF : 0u);
            unsigned int n = copy_props(rd(o + 0x0cu), A_R_OPT[i], A_P_OPT[i], k0, 0u);
            if (!n) { Ls("opt props bad\n"); return; }
            N_OPT[i][3] = (unsigned int)&A_P_OPT[i][0];
        }
        A_ITEM_CH[i] = (unsigned int)&N_OPT[i][0];
        if (g_logs++ < 30u) { Ls("OPT"); Lkv(" i", i); Lkh(" src", o); Lkv(" props", rd(o + 0x0cu)); Lnl(); }
    }

    /* 行：完整复制原生行 40 字节 + 属性，只改 key0/key6 */
    for (unsigned int w = 0; w < 10u; w++) N_ITEM[w] = rd(item0 + w * 4u);
    N_ITEM[1] = (unsigned int)&A_ITEM_CH[0];
    N_ITEM[2] = icnt;
    N_ITEM[4] = 0u;
    N_ITEM[5] = 4u;
    N_ITEM[6] = 1u;
    N_ITEM[7] = 1u;
    N_ITEM[8] = 1u;
    N_ITEM[9] = 1u;
    {
        unsigned int n = copy_props(rd(item0 + 0x0cu), A_R_ITEM, A_P_ITEM, STR_TITLE_ID, STR_GUIDE_ID);
        if (!n) { Ls("item props bad\n"); return; }
        N_ITEM[3] = (unsigned int)&A_P_ITEM[0];
    }

    /* 若配置为开（关），把 high-light 设为第 1 个（第 2 个）选项 */
    if (!g_on && icnt >= 2u) {
        for (unsigned int i = 0; i < icnt; i++) N_OPT[i][9] = (i == 1u) ? 2u : 1u;
        N_ITEM[6] = 2u;
    }
    if (g_logs++ < 30u) { Ls("ROW"); Lkh(" n", (unsigned int)&N_ITEM[0]); Lkv(" sel", N_ITEM[6]); Lkv(" cnt", N_ITEM[2]); Lnl(); }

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

    *(volatile unsigned int *)pch = (unsigned int)&N_ITEM[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    apply_ev();
    cfg_save();
    Ls("swap ok\nctor done\n");
}
