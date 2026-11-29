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
static unsigned int g_acts = 0;
static unsigned int g_val_sp[3];
static unsigned int g_title_sp[3];
static int g_val_n = -1;
static unsigned int g_value_lr = 0;
static unsigned int g_obj = 0;
static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static int (*g_free)(unsigned int, void *) = 0;
#define QID_MAIN 0x007a0020u
#define REFRESH_KEY 0x1ffu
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
    return 0;
}

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7menu.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static int (*g_real_popup)(void *, void *, void *) = 0;
static void (*g_key_inh)(int, int) = 0;

/* 按 props[key=0] 的标题资源识别我们的行（跨插件实例/树重建都有效） */
static int row_of_node(void *node)
{
    unsigned int n = (unsigned int)node;
    if (!in_seg(n, 40u)) return -1;
    unsigned int p = rd(n + 0x0cu);
    unsigned int r = rd(p);
    unsigned int last = rd(p + 4u);
    if (!in_seg(r, 12u) || last == 0u || last > 12u) return -1;
    for (unsigned int k = 0; k < last; k++) {
        if (rd(r + k * 12u) == 0u) {
            unsigned int v = rd(r + k * 12u + 8u);
            if (v >= CUSTOM_T_BASE && v < CUSTOM_T_BASE + 3u) return (int)(v - CUSTOM_T_BASE);
        }
    }
    return -1;
}

static void send_msg4(unsigned int w0, unsigned int w1, unsigned int w2, unsigned int w3)
{
    void *msg = 0;
    if (!g_valloc || !g_snd) return;
    if (g_valloc(QID_MAIN, &msg, 16u, 100) != 0 || !msg) return;
    unsigned int *w = (unsigned int *)msg;
    w[0] = w0; w[1] = w1; w[2] = w2; w[3] = w3;
    __asm__ volatile("dsb" ::: "memory");
    if (g_snd(QID_MAIN, msg) != 0 && g_free) g_free(QID_MAIN, msg);
}

/* 投递无害按键（0x1ff）驱动一次 UI 事件循环，不移动光标、不触发动作 */
static void send_refresh_key(void)
{
    send_msg4(REFRESH_KEY, 0u, 1u, 0u);
    send_msg4(REFRESH_KEY, 0u, 0u, 0u);
}

static int hook_popup(void *popup, void *info, void *node)
{
    int ri = row_of_node(node);
    if (ri < 0) {
        for (unsigned int i = 0; i < 3u; i++)
            if (node == (void *)&g_items[i][0]) { ri = (int)i; break; }
    }
    if (ri >= 0) {
        unsigned int i = (unsigned int)ri;
        {
            g_state[i] = g_state[i] ? 0u : 1u;
            if (i == 0u && g_key_inh) {
                g_key_inh(0x70d2, (int)g_state[0]);   /* EV 拨盘 1 */
                g_key_inh(0x70d3, (int)g_state[0]);   /* EV 拨盘 2 */
            }
            cfg_save();
            g_acts++;
            if (g_lines++ < 120u) { Ls("ACT"); Lkv("row", i); Lkv("state", g_state[i]); Lkv("n", g_acts); Lnl(); }

            /* 注意：不要在回调里直接改标签（重入卡死），也不要合成 0x1ff 按键
             * （菜单会把它当成激活键，反复开关 -> 闪烁）。刷新待用其它路径。 */
            return 1;   /* 不打开原生弹窗 */
        }
    }
    return g_real_popup(popup, info, node);
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 127u) == 0u) apply();

    /* 行右侧值文本：捕获 vu2+0x5829c7 的三次调用，并换成 开/关 */
    unsigned int lr = (unsigned int)__builtin_return_address(0);
    if (id >= CUSTOM_T_BASE && id < CUSTOM_T_BASE + 3u) g_title_sp[id - CUSTOM_T_BASE] = (unsigned int)sprite;
    if (id == PAGE_TITLE_ID) g_val_n = 0;
    if (g_val_n >= 0 && g_val_n < 3 && g_value_lr && lr == g_value_lr) {
        int i = g_val_n++;
        g_val_sp[i] = (unsigned int)sprite;
        if (g_settext_cstr) { g_settext_cstr(sprite, g_state[i] ? "开" : "关"); return; }
    }
    for (int i = 0; i < 3; i++) {
        if (g_val_sp[i] && (unsigned int)sprite == g_val_sp[i]) {
            if (g_settext_cstr) { g_settext_cstr(sprite, g_state[i] ? "开" : "关"); return; }
        }
    }

    const char *cs = lookup_custom(id);
    if (cs && g_settext_cstr) { g_settext_cstr(sprite, cs); return; }
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_menu_marker(void) { return 0x4d330044; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_menu: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
    g_value_lr = vu2 ? (vu2 + 0x5829c7u) : 0u;
    if (!vu2) { Ls("no vu2\n"); return; }
    parse_maps();
    Lkh("base", vu2); Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int obj = find_base("libObj.so");
    if (obj) {
        g_obj = obj;
        g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd(obj + 0x0126ce64u);
        g_snd = (int (*)(unsigned int, void *))rd(obj + 0x0126d5c8u);
        g_free = (int (*)(unsigned int, void *))rd(obj + 0x0126d2c0u);
        Lkh("valloc", (unsigned int)g_valloc); Lkh("snd", (unsigned int)g_snd); Lnl();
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
