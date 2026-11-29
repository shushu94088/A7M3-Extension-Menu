/* m3_tab7_persist.c - 幂等的第 7 大类自定义页安装器
 *
 * 发现：菜单树会被系统重建（root->children/count 与条目对象都会换新），
 * 一次性安装会被冲掉。因此：
 *   - ctor 时安装一次；
 *   - hook GEN_Label::setText（渲染必经），每 128 次检查 root->count，
 *     一旦回到 6 就重新安装（每次都从当前真实的 cat0/item0 重新克隆）。
 *
 * 固定偏移：root=+0xa673dc，cat0=+0xa69c88；root->children 从当前值读取。
 * 不扫描、不调用虚函数。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define CAT0_OFF      0xa69c88u
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define TITLE_RES     0x0204e0f2u
#define CUSTOM_T_BASE  0x7f010001u   /* 条目标题 */
#define CUSTOM_G_BASE  0x7f010011u   /* 条目说明 */
#define PAGE_TITLE_ID  0x7f010010u   /* 页标题（顶部那行） */
#define CUSTOM_STR_BASE 0x7f010001u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int r, w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static unsigned int g_cat[10] __attribute__((aligned(4)));
static unsigned int g_page[10] __attribute__((aligned(4)));
static unsigned int g_page_ptrs[2] __attribute__((aligned(4)));
static unsigned int g_precs[16] __attribute__((aligned(4)));
static unsigned int g_pprops[2] __attribute__((aligned(4)));
static unsigned int g_items[3][10] __attribute__((aligned(4)));
static unsigned int g_item_ptrs[4] __attribute__((aligned(4)));
static unsigned int g_children7[8] __attribute__((aligned(4)));
static unsigned int g_recs[3][36] __attribute__((aligned(4)));
static unsigned int g_props[3][2] __attribute__((aligned(4)));

static unsigned int g_applies = 0;
static unsigned int g_lines = 0;
static unsigned int g_text_calls = 0;
static int g_rect_done = 0;
static void (*g_real_settext)(void *, unsigned) = 0;
static void (*g_settext_cstr)(void *, const char *) = 0;

static unsigned int g_state[3];
static unsigned int g_last_sel[3];
static unsigned int g_acts = 0;
static const char *g_on[3]  = { "拓展项 A 开", "拓展项 B 开", "拓展项 C 开" };
static const char *g_off[3] = { "拓展项 A 关", "拓展项 B 关", "拓展项 C 关" };
static const char *g_guides[3] = { "拓展项 A 的说明", "拓展项 B 的说明", "拓展项 C 的说明" };

static const char *lookup_custom(unsigned int id)
{
    if (id == PAGE_TITLE_ID) return "拓展菜单";
    if (id >= CUSTOM_T_BASE && id < CUSTOM_T_BASE + 3u) {
        unsigned int i = id - CUSTOM_T_BASE;
        return g_state[i] ? g_on[i] : g_off[i];
    }
    if (id >= CUSTOM_G_BASE && id < CUSTOM_G_BASE + 3u) return g_guides[id - CUSTOM_G_BASE];
    return 0;
}

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7watch2.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static void apply(void)
{
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cnt = rd(root + 8u);
    if (ch == (unsigned int)&g_children7[0] && cnt == 7u) return;
    if (cnt != 6u && cnt != 7u) return;
    if (!in_seg(ch, 6u * 4u)) return;
    unsigned int cat0 = rd(ch);
    if (!in_seg(cat0, 40u)) return;
    unsigned int cat_ch = rd(cat0 + 4u);
    if (!in_seg(cat_ch, 4u)) return;
    unsigned int page0 = rd(cat_ch);
    if (!in_seg(page0, 40u)) return;
    unsigned int page_ch = rd(page0 + 4u);
    if (!in_seg(page_ch, 4u)) return;
    unsigned int item0 = rd(page_ch);
    if (!in_seg(item0, 40u) || !in_w(root, 40u)) return;

    /* ---- 条目属性（depth4 模板） ---- */
    unsigned int props = rd(item0 + 0x0cu);
    unsigned int recs = rd(props);
    unsigned int last = rd(props + 4u);
    if (!in_seg(recs, 12u) || last == 0u || last > 12u) return;
    unsigned int nrec = last;

    for (int i = 0; i < 3; i++) {
        for (int w = 0; w < 10; w++) g_items[i][w] = *(volatile unsigned int *)(item0 + (unsigned int)w * 4u);
        for (unsigned int k = 0; k < nrec; k++) {
            unsigned int key = rd(recs + k * 12u);
            unsigned int kind = rd(recs + k * 12u + 4u);
            unsigned int val = rd(recs + k * 12u + 8u);
            if (key == 0u) val = CUSTOM_T_BASE + (unsigned int)i;
            else if (key == 6u) val = CUSTOM_G_BASE + (unsigned int)i;
            else if (key == 14u) val = 0x7f010100u + (unsigned int)i;   /* 自定义 proc id（原生解析器忽略） */
            g_recs[i][k * 3u] = key;
            g_recs[i][k * 3u + 1u] = kind;
            g_recs[i][k * 3u + 2u] = val;
        }
        g_items[i][1] = 0u;      /* children = NULL → 叶子 */
        g_items[i][2] = 0u;      /* count = 0 */
        g_props[i][0] = (unsigned int)&g_recs[i][0];
        g_props[i][1] = last;
        g_items[i][3] = (unsigned int)&g_props[i][0];
        g_items[i][4] = (unsigned int)&g_page[0];   /* parent = 我们的页 */
        g_items[i][5] = 4u;                          /* depth */
        g_items[i][6] = 0u;
        g_items[i][7] = (unsigned int)(i + 1);
        g_items[i][8] = (unsigned int)(i + 1);
        g_items[i][9] = 1u;
        g_item_ptrs[i] = (unsigned int)&g_items[i][0];
    }

    /* ---- 页（depth3）：标题「拓展菜单」 ---- */
    unsigned int pprops = rd(page0 + 0x0cu);
    unsigned int precs = rd(pprops);
    unsigned int plast = rd(pprops + 4u);
    if (!in_seg(precs, 12u) || plast == 0u || plast > 12u) return;
    for (unsigned int k = 0; k < plast; k++) {
        unsigned int key = rd(precs + k * 12u);
        unsigned int kind = rd(precs + k * 12u + 4u);
        unsigned int val = rd(precs + k * 12u + 8u);
        if (key == 0u) val = PAGE_TITLE_ID;
        g_precs[k * 3u] = key;
        g_precs[k * 3u + 1u] = kind;
        g_precs[k * 3u + 2u] = val;
    }
    g_pprops[0] = (unsigned int)&g_precs[0];
    g_pprops[1] = plast;

    for (int w = 0; w < 10; w++) g_page[w] = *(volatile unsigned int *)(page0 + (unsigned int)w * 4u);
    g_page[1] = (unsigned int)&g_item_ptrs[0];
    g_page[2] = 3u;
    g_page[3] = (unsigned int)&g_pprops[0];
    g_page[4] = (unsigned int)&g_cat[0];
    g_page[5] = 3u;
    g_page[6] = 1u;
    g_page[7] = 1u;
    g_page[8] = 1u;
    g_page[9] = 1u;
    g_page_ptrs[0] = (unsigned int)&g_page[0];

    /* ---- 大类（depth2） ---- */
    for (int w = 0; w < 10; w++) g_cat[w] = *(volatile unsigned int *)(cat0 + (unsigned int)w * 4u);
    g_cat[1] = (unsigned int)&g_page_ptrs[0];
    g_cat[2] = 1u;
    g_cat[4] = root;
    g_cat[5] = 2u;
    g_cat[6] = 0u;
    g_cat[7] = 7u;
    g_cat[8] = 7u;
    g_cat[9] = 1u;

    for (unsigned int i = 0; i < 6; i++) g_children7[i] = rd(ch + i * 4u);
    g_children7[6] = (unsigned int)&g_cat[0];

    *(volatile unsigned int *)(root + 4u) = (unsigned int)&g_children7[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root + 8u) = 7u;
    __asm__ volatile("dsb" ::: "memory");

    if (!g_rect_done) {
        patch_rect(g_vu2 + 0x790db4u, 6, 533, 0, 91, 66);
        patch_rect(g_vu2 + 0x790e34u, 6, 533, 0, 91, 66);
        g_rect_done = 1;
    }
    g_applies++;
    if (g_lines++ < 120u) {
        Ls("APPLY"); Lkv("n", g_applies); Lkh("cat0", cat0); Lkh("page0", page0);
        Lkh("item0", item0); Lkv("nrec", nrec); Lkv("plast", plast); Lnl();
    }
}

static int g_wvalid = 0;
static unsigned int g_wsig[16];
static void watch_activate(void)
{
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    if (rd(root + 8u) != 7u || !in_seg(ch, 28u)) return;
    unsigned int cat = rd(ch + 24u);
    if (!in_seg(cat, 40u)) return;
    unsigned int parr = rd(cat + 4u);
    if (!in_seg(parr, 4u)) return;
    unsigned int page = rd(parr);
    if (!in_seg(page, 40u)) return;
    unsigned int iarr = rd(page + 4u);
    if (!in_seg(iarr, 12u)) return;

    unsigned int sig[16]; int k = 0;
    sig[k++] = rd(cat + 0x18u);   /* cat selected */
    sig[k++] = rd(cat + 0x24u);   /* cat state */
    sig[k++] = rd(page + 0x18u);  /* page selected */
    sig[k++] = rd(page + 0x24u);  /* page state */
    for (unsigned int i = 0; i < 3u && k + 3 < 16; i++) {
        unsigned int nd = rd(iarr + i * 4u);
        if (!in_seg(nd, 40u)) { sig[k++] = 0xffffffffu; sig[k++] = 0xffffffffu; sig[k++] = 0xffffffffu; continue; }
        sig[k++] = rd(nd + 0x18u);
        sig[k++] = rd(nd + 0x24u);
        sig[k++] = rd(nd + 0x1cu);
    }
    if (g_wvalid) {
        int same = 1;
        for (int i = 0; i < k; i++) if (sig[i] != g_wsig[i]) same = 0;
        if (same) return;
    }
    g_wvalid = 1;
    for (int i = 0; i < k; i++) g_wsig[i] = sig[i];
    if (g_lines++ > 300u) return;
    Ls("W"); Lkv("cs", sig[0]); Lkv("cst", sig[1]); Lkv("ps", sig[2]); Lkv("pst", sig[3]);
    for (unsigned int i = 0; i < 3u; i++) {
        int b = 4 + (int)i * 3;
        Ls(" | i"); Ld2(i); Ls(" s"); Ld2(sig[b]); Ls(" st"); Ld2(sig[b + 1]); Ls(" a"); Ld2(sig[b + 2]);
    }
    Lnl();
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 15u) == 0u) watch_activate();
    if ((g_text_calls & 127u) == 0u) apply();
    const char *cs = lookup_custom(id);
    if (cs && g_settext_cstr) { g_settext_cstr(sprite, cs); return; }
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_tab7_watch2_marker(void) { return 0x4d330042; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_watch2: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();
    Lkh("base", vu2); Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        g_real_settext = (void (*)(void *, unsigned))(obj + LIBOBJ_SETTEXT);
        g_settext_cstr = (void (*)(void *, const char *))(obj + 0x10d26bu);
        if (in_seg(vu2 + TEXT_GOT, 4u)) {
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        }
    }
    apply();
    Ls("ctor done\n");
}
