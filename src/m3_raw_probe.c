/* m3_raw_probe.c - 定位右侧 "RAW" 值文本来源 + 尝试替换为开/关
 *
 * 假设：行右侧的值文本 = 该行 children[selected]（选项节点）的 props key0 资源。
 * 做法：把每一行克隆的选项子节点换成"单选项节点"，props key0 改成自定义 ID
 *       0x7f010021+i，由 setText 钩子输出「开/关」。
 * 同时把 cat0/item0/子节点/cat5 的属性表打进日志，供定位图标 key 用。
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
#define CUSTOM_V_BASE  0x7f010021u   /* 行右侧值文本 */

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
static unsigned int g_opt[3][10] __attribute__((aligned(4)));
static unsigned int g_orecs[3][36] __attribute__((aligned(4)));
static unsigned int g_opt_props[3][2] __attribute__((aligned(4)));
static unsigned int g_crecs[24] __attribute__((aligned(4)));
static unsigned int g_cprops[2] __attribute__((aligned(4)));
static int g_dumped = 0;

static unsigned int g_applies = 0;
static unsigned int g_lines = 0;
static unsigned int g_text_calls = 0;
static int g_rect_done = 0;
static void (*g_real_settext)(void *, unsigned) = 0;
static void (*g_settext_cstr)(void *, const char *) = 0;

static unsigned int g_state[3];
static unsigned int g_acts = 0;
static const char *g_on[3]  = { "EV 拨盘屏蔽 开", "自定义快门声 开", "菜单触摸 开" };
static const char *g_off[3] = { "EV 拨盘屏蔽 关", "自定义快门声 关", "菜单触摸 关" };
static const char *g_guides[3] = { "屏蔽EV拨盘防误触", "拍照时播放自定义音", "滑动屏幕操作菜单" };

#define CFG_PATH "/tmp/jiritsu/m3cfg.bin"
static void cfg_save(void)
{
    extern int m3_open(const char *, int);
    int fd = m3_open(CFG_PATH, M3_O_WRONLY | M3_O_CREAT);
    if (fd < 0) return;
    unsigned char b[3];
    b[0] = (unsigned char)(g_state[0] & 1u);
    b[1] = (unsigned char)(g_state[1] & 1u);
    b[2] = (unsigned char)(g_state[2] & 1u);
    m3_write(fd, b, 3);
    m3_close(fd);
}
static void cfg_load(void)
{
    extern int m3_open(const char *, int);
    int fd = m3_open(CFG_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    unsigned char b[3] = { 0, 0, 0 };
    long n = m3_read(fd, b, 3);
    m3_close(fd);
    if (n < 3) return;
    g_state[0] = b[0] & 1u;
    g_state[1] = b[1] & 1u;
    g_state[2] = b[2] & 1u;
}

static const char *lookup_custom(unsigned int id)
{
    if (id == PAGE_TITLE_ID) return "拓展菜单";
    if (id >= CUSTOM_T_BASE && id < CUSTOM_T_BASE + 3u) {
        unsigned int i = id - CUSTOM_T_BASE;
        return g_state[i] ? g_on[i] : g_off[i];
    }
    if (id >= CUSTOM_G_BASE && id < CUSTOM_G_BASE + 3u) return g_guides[id - CUSTOM_G_BASE];
    if (id >= CUSTOM_V_BASE && id < CUSTOM_V_BASE + 3u) {
        unsigned int i = id - CUSTOM_V_BASE;
        return g_state[i] ? "开" : "关";
    }
    return 0;
}

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7raw.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static void count_plugin_maps(void)
{
    static const char key[] = "/tmp_bt/plugin";
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    int lines = 0, hits = 0;
    unsigned long i = 0;
    while (i < n) {
        unsigned long le = i;
        while (le < n && mbuf[le] != '\n') le++;
        int found = 0;
        for (unsigned long q = i; q + sizeof(key) - 1u <= le; q++) {
            unsigned long k = 0;
            while (k < sizeof(key) - 1u && mbuf[q + k] == key[k]) k++;
            if (k == sizeof(key) - 1u) { found = 1; break; }
        }
        if (found) { lines++; }
        i = le + 1;
    }
    Ls("STACK plugin_map_lines="); Ld2((unsigned int)lines);
    Ls(" (clean~3-4)\n");
    (void)hits;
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

static void dump_props(const char *tag, unsigned int node)
{
    unsigned int p = rd(node + 0x0cu);
    unsigned int r = rd(p);
    unsigned int n = rd(p + 4u);
    Ls(tag); Lkh(" node", node); Lkh(" props", p); Lkh(" recs", r); Lkv(" n", n); Lnl();
    if (!in_seg(r, 12u) || n == 0u || n > 16u) return;
    for (unsigned int k = 0; k < n; k++) {
        Ls("   "); Lkv("k", k);
        Lkv(" key", rd(r + k * 12u));
        Lkv(" kind", rd(r + k * 12u + 4u));
        Lkh(" val", rd(r + k * 12u + 8u));
        Lnl();
    }
}

static void dump_once(unsigned int root, unsigned int ch, unsigned int cat0, unsigned int item0)
{
    if (g_dumped) return;
    g_dumped = 1;
    Ls("DUMP root"); Lkh("=", root); Lkh(" ch=", ch); Lnl();
    Ls("ITEM0");
    for (int w = 0; w < 10; w++) { Lkv(" w", (unsigned int)w); Lkh("=", rd(item0 + (unsigned int)w * 4u)); }
    Lnl();
    Ls("I-SEL"); Lkv("sel", rd(item0 + 0x18u)); Lkv("selc", rd(item0 + 0x1cu));
    Lkv("idx", rd(item0 + 0x20u)); Lkv("st", rd(item0 + 0x24u)); Lnl();
    dump_props("ITEM", item0);

    unsigned int ich = rd(item0 + 4u);
    unsigned int icnt = rd(item0 + 8u);
    Ls("ICH"); Lkh("ch", ich); Lkv("cnt", icnt); Lnl();
    if (in_seg(ich, 4u) && icnt > 0u && icnt < 16u) {
        for (unsigned int c = 0; c < icnt && c < 8u; c++) {
            unsigned int cn = rd(ich + c * 4u);
            if (!in_seg(cn, 40u)) continue;
            Ls("CH"); Lkv("i", c); Lkh(" node", cn);
            Lkv(" dep", rd(cn + 0x14u)); Lkv(" sel", rd(cn + 0x18u));
            Lkv(" st", rd(cn + 0x24u)); Lnl();
            dump_props("  P", cn);
        }
    }
    dump_props("CAT0", cat0);
    if (in_seg(ch, 6u * 4u)) {
        unsigned int c5 = rd(ch + 5u * 4u);
        if (in_seg(c5, 40u)) dump_props("CAT5", c5);
    }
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
    dump_once(root, ch, cat0, item0);

    unsigned int ich = rd(item0 + 4u);
    unsigned int icnt = rd(item0 + 8u);
    unsigned int child0 = 0;
    if (in_seg(ich, 4u) && icnt > 0u) child0 = rd(ich);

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
            g_recs[i][k * 3u] = key;
            g_recs[i][k * 3u + 1u] = kind;
            g_recs[i][k * 3u + 2u] = val;
        }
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

        /* 右侧值文本来源试验：把选项子节点换成单节点，key0 -> 自定义「开/关」 */
        if (child0 && in_seg(child0, 40u)) {
            unsigned int cp = rd(child0 + 0x0cu);
            unsigned int cr = rd(cp);
            unsigned int cl = rd(cp + 4u);
            if (in_seg(cr, 12u) && cl > 0u && cl <= 12u) {
                unsigned int old0 = 0;
                for (unsigned int k = 0; k < cl; k++) {
                    unsigned int key = rd(cr + k * 12u);
                    unsigned int kind = rd(cr + k * 12u + 4u);
                    unsigned int val = rd(cr + k * 12u + 8u);
                    if (key == 0u) { old0 = val; val = CUSTOM_V_BASE + (unsigned int)i; }
                    g_orecs[i][k * 3u] = key;
                    g_orecs[i][k * 3u + 1u] = kind;
                    g_orecs[i][k * 3u + 2u] = val;
                }
                g_opt_props[i][0] = (unsigned int)&g_orecs[i][0];
                g_opt_props[i][1] = cl;
                for (int w = 0; w < 10; w++) g_opt[i][w] = *(volatile unsigned int *)(child0 + (unsigned int)w * 4u);
                g_opt[i][1] = 0u;                                   /* no children */
                g_opt[i][2] = 0u;
                g_opt[i][3] = (unsigned int)&g_opt_props[i][0];
                g_opt[i][4] = (unsigned int)&g_items[i][0];         /* parent = row */
                g_opt[i][5] = 5u;                                   /* depth */
                g_opt[i][6] = 0u;
                g_opt[i][7] = 1u;
                g_opt[i][8] = 1u;
                g_opt[i][9] = 1u;
                g_items[i][1] = (unsigned int)&g_opt[i][0];
                g_items[i][2] = 1u;
                if (g_lines++ < 200u) {
                    Ls("OPT"); Lkv("row", i); Lkh("child0", child0);
                    Lkh("oldkey0", old0); Lkh("newid", CUSTOM_V_BASE + (unsigned int)i); Lnl();
                }
            }
        }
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

    /* ---- 大类图标：把 cat0 的 key29/30/31 换成 cat5（星标）的 ---- */
    {
        unsigned int p0 = rd(cat0 + 0x0cu);
        unsigned int r0 = rd(p0);
        unsigned int n0 = rd(p0 + 4u);
        unsigned int cat5 = in_seg(ch, 6u * 4u) ? rd(ch + 5u * 4u) : 0;
        if (cat5 && in_seg(cat5, 40u) && in_seg(r0, 12u) && n0 > 0u && n0 <= 8u) {
            unsigned int p5 = rd(cat5 + 0x0cu);
            unsigned int r5 = rd(p5);
            unsigned int n5 = rd(p5 + 4u);
            if (in_seg(r5, 12u) && n5 > 0u && n5 <= 8u) {
                for (unsigned int k = 0; k < n0; k++) {
                    unsigned int key = rd(r0 + k * 12u);
                    unsigned int kind = rd(r0 + k * 12u + 4u);
                    unsigned int val = rd(r0 + k * 12u + 8u);
                    if (key == 29u || key == 30u || key == 31u) {
                        for (unsigned int q = 0; q < n5; q++) {
                            if (rd(r5 + q * 12u) == key) {
                                unsigned int nv = rd(r5 + q * 12u + 8u);
                                if (g_lines++ < 400u) { Ls("ICON"); Lkv("key", key); Lkh(" old", val); Lkh(" new", nv); Lnl(); }
                                val = nv;
                                break;
                            }
                        }
                    }
                    g_crecs[k * 3u] = key;
                    g_crecs[k * 3u + 1u] = kind;
                    g_crecs[k * 3u + 2u] = val;
                }
                g_cprops[0] = (unsigned int)&g_crecs[0];
                g_cprops[1] = n0;
                g_cat[3] = (unsigned int)&g_cprops[0];
            }
        }
    }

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
    if (g_lines++ < 400u) {
        Ls("APPLY"); Lkv("n", g_applies); Lkh("cat0", cat0); Lkh("page0", page0);
        Lkh("item0", item0); Lkv("nrec", nrec); Lkv("plast", plast); Lnl();
    }
}

static int (*g_real_popup)(void *, void *, void *) = 0;
static void (*g_key_inh)(int, int) = 0;
static int hook_popup(void *popup, void *info, void *node)
{
    for (unsigned int i = 0; i < 3u; i++) {
        if (node == (void *)&g_items[i][0]) {
            g_state[i] = g_state[i] ? 0u : 1u;
            if (i == 0u && g_key_inh) {
                g_key_inh(0x70d2, (int)g_state[0]);   /* EV 拨盘 1 */
                g_key_inh(0x70d3, (int)g_state[0]);   /* EV 拨盘 2 */
            }
            cfg_save();
            g_acts++;
            if (g_lines++ < 400u) { Ls("ACT"); Lkv("row", i); Lkv("state", g_state[i]); Lkv("n", g_acts); Lnl(); }
            return 1;   /* 不打开原生弹窗 */
        }
    }
    return g_real_popup(popup, info, node);
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 127u) == 0u) apply();
    const char *cs = lookup_custom(id);
    if (cs && g_settext_cstr) { g_settext_cstr(sprite, cs); return; }
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_menu_marker(void) { return 0x4d330055; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_raw_probe: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();
    Lkh("base", vu2); Lkv("segs", (unsigned int)nseg); Lnl();
    count_plugin_maps();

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
    {
        unsigned int slots = vu2 + 0x8e3e58u;   /* InputService::setPhysicalKeyInh */
        if (in_seg(slots, 4u)) {
            g_key_inh = (void (*)(int, int))rd(slots);
            Lkh("key_inh", (unsigned int)g_key_inh); Lnl();
        }
    }

    /* hook PAS_MenuListPopup::openMenuPopup 的 GOT（0x8e4d88，真实函数 0x54fefd） */
    {
        unsigned int slot = vu2 + 0x8e4d88u;
        if (in_seg(slot, 4u)) {
            g_real_popup = (void *)(vu2 + 0x54fefdu);
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&hook_popup;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("popup hook ok\n");
        } else {
            Ls("popup got unmapped\n");
        }
    }
    cfg_load();
    if (g_state[0] && g_key_inh) {
        g_key_inh(0x70d2, 1);
        g_key_inh(0x70d3, 1);
    }
    Ls("cfg loaded\n");
    apply();
    Ls("ctor done\n");
}
