/* m3_astra_menu.c - M2「ASTRA 5 代菜单移植」演示插件（纯 RAM，只读画面）
 *
 * 目标（docs/41 §M1）：在 A7M3 原生 4 代菜单引擎上，新建第 7 个大类，用
 *   **5 代 ASTRA 固件里真实提取的菜单字串**（标题 / 选项 / 说明）渲染 2 页菜单，
 *   验证「文本层移植」通路：ASTRA 字符串 → setTextDirect → 4 代引擎原生排版。
 *
 * 与已有插件的分工：
 *   - 树骨架、文字三通路、mgr 取值托管：沿用 m3_tab7d v1.4 已真机验证的机制；
 *   - 菜单内容全部来自 astra_menu_gen.h（tools/gen_astra_menu_table.py 生成）；
 *   - 本插件不含任何执行动作：所有行都是「显示演示」，选择只改 RAM 内序号，
 *     不写任何相机设置、不写配置文件、不动 .text；
 *   - 图标/大类 7 槽的坐标表补写与 m3_tabicon.so 互补（本插件自带 rect 补写，
 *     图标资源可选由 m3_tabicon.so 提供）。
 *
 * 红线：只改 root->children/count + 自建 40B 节点树；GOT 槽安装前做身份校验
 *       （fail-closed）；不改原生页行数组；回调里不重建节点、不合成按键。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_gate.h"
#include "astra_menu_gen.h"

/* ---------------- A7M3 4.04 固定偏移（与 m3_tab7d 同一基线） ---------------- */
#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u     /* vu2: GEN_Label::setText 导入槽 */
#define LIBOBJ_TEXT_GOT   0x126d254u /* libObj: GEN_Label::setText 槽 */
#define LIBOBJ_SPR_GOT    0x126b544u /* libObj: TextSprite::setString(uint) 槽 */
#define LIBOBJ_SETTEXT        0x10dcc5u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define LIBOBJ_SPR_SETSTR     0x5f5311u
#define LIBOBJ_SPR_DIRECT     0x5f54a9u
#define OBJ_RCV_GOT   0x0126d3e4u   /* libObj: osal_rcv_msg_tmo 槽 */
#define RECT_TABLE_A  0x790db4u     /* 大类 7 槽坐标表（7×int16[4]） */
#define RECT_TABLE_B  0x790e34u

#define VU2_PLT_LO    0x157824u
#define VU2_PLT_HI    0x15fbb4u
#define OBJ_PLT_LO    0x0ffc24u
#define OBJ_PLT_HI    0x107a0cu

#define MGR_GUARD_OFF   0xa61c14u
#define MGR_INST_OFF    0xa61c18u
#define MGR_VT_OFF      0x87f720u
#define MGR_SLOT_GET    (2 + 3)
#define MGR_SLOT_GRAY1  (2 + 9)
#define MGR_SLOT_GRAY2  (2 + 11)
#define MGR_SLOT_DIS1   (2 + 13)
#define MGR_SLOT_DIS2   (2 + 14)
#define MGR_SLOT_SET    (2 + 17)
#define MGR_SLOT_EXEC   (2 + 21)

/* ---------------- 自建资源 ID（0x7f03 段，与 tab7d 的 0x7f01 段不冲突） -------- */
#define ID_TAB        0x7f030000u
#define ID_PAGE_BASE  0x7f030010u
#define ID_T_BASE     0x7f030100u   /* + r, r < 12 */
#define ID_G_BASE     0x7f030200u   /* + r, r < 12 */
#define ID_OPT_BASE   0x7f031000u   /* + r*16 + i */
#define OPT_STRIDE    16u
#define PROC_BASE     0x7f31u      /* + r，自定义 proc 号 */

#define NROWS   ASTRA_M1_NROWS
#define NPAGES  ASTRA_M1_NPAGES
#define NOPT_MAX ASTRA_M1_NOPTS_MAX
#define PAGE_ROWS_MAX 6u   /* 原生单页可视上限 */
#define LOG_PATH "/tmp/jiritsu/astra_menu.txt"

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0, g_obj = 0;
static void (*g_real_lbl)(void *, unsigned) = 0;
static void (*g_direct_lbl)(void *, const char *) = 0;
static void (*g_real_spr)(void *, unsigned) = 0;
static void (*g_direct_spr)(void *, const char *) = 0;
static int g_hooks_ok = 0;
static unsigned int g_txtcalls = 0, g_mounts = 0, g_txtmiss = 0;
/* 行当前选项（0 基）；M1 只存在 RAM，不落盘、不下发相机 */
static unsigned int g_sel[NROWS];

static unsigned int N_TAB[10] __attribute__((aligned(4)));
static unsigned int N_PAGE[NPAGES][10] __attribute__((aligned(4)));
static unsigned int N_ITEM[NROWS][10] __attribute__((aligned(4)));
static unsigned int N_OPT[NROWS][NOPT_MAX][10] __attribute__((aligned(4)));

static unsigned int A_ROOT_CH[8] __attribute__((aligned(4)));
static unsigned int A_TAB_CH[NPAGES] __attribute__((aligned(4)));
static unsigned int A_PAGE_CH[NPAGES][PAGE_ROWS_MAX] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[NROWS][NOPT_MAX] __attribute__((aligned(4)));

static unsigned int A_R_TAB[24] __attribute__((aligned(4)));
static unsigned int A_R_PAGE[NPAGES][24] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[NROWS][48] __attribute__((aligned(4)));
static unsigned int A_R_OPT[NROWS][NOPT_MAX][48] __attribute__((aligned(4)));
static unsigned int A_P_TAB[2] __attribute__((aligned(4)));
static unsigned int A_P_PAGE[NPAGES][2] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[NROWS][2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[NROWS][NOPT_MAX][2] __attribute__((aligned(4)));

/* ---------------- 日志 ---------------- */
static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open(LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

/* ---------------- 内存地图 ---------------- */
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
static void wr32(unsigned int a, unsigned int v)
{
    *(volatile unsigned int *)a = v;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

/* ---------------- 属性记录（克隆原生模板） ---------------- */
static unsigned int copy_props(unsigned int src_props, unsigned int *recs, unsigned int *out_props,
                               unsigned int want0, unsigned int want6, unsigned int want_proc)
{
    unsigned int r = rd(src_props);
    unsigned int last = rd(src_props + 4u);
    unsigned int cnt, k;
    if (!in_seg(r, 12u) || last > 20u) return 0;
    cnt = last + 1u;
    for (k = 0; k < cnt; k++) {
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
static int patch_prop(unsigned int *out_props, unsigned int key, unsigned int val)
{
    unsigned int r = out_props[0];
    unsigned int last = out_props[1];
    unsigned int k;
    if (!r || last > 20u) return 0;
    for (k = 0; k <= last; k++) {
        if (*(volatile unsigned int *)(r + k * 12u) == key) {
            *(volatile unsigned int *)(r + k * 12u + 8u) = val;
            return 1;
        }
    }
    return 0;
}
/* 取值记录 key 0xf/0x10 唯一化为当前选项序号（重复值是"切换失灵"根因，docs/37 §八） */
static void patch_val_recs(unsigned int *recs, unsigned int last, unsigned int val)
{
    unsigned int k;
    for (k = 0; k <= last && k < 20u; k++) {
        if (recs[k * 3u] == 0x0fu || recs[k * 3u] == 0x10u) recs[k * 3u + 2u] = val;
    }
}
static void node_copy(unsigned int *dst, unsigned int src)
{
    unsigned int w;
    for (w = 0; w < 10u; w++) dst[w] = rd(src + w * 4u);
}

/* 行 → 页 查表（M2：每页行数由生成表给出，不再假设固定 6 行） */
static unsigned int page_of_row(unsigned int r)
{
    unsigned int p = 0;
    while (p + 1u < NPAGES && r >= (unsigned int)astra_m1_page_first[p + 1u]) p++;
    return p;
}
static unsigned int row_in_page(unsigned int r)
{
    return r - (unsigned int)astra_m1_page_first[page_of_row(r)];
}

/* ---------------- 行构建（选项文本 = 5 代 ASTRA 字串） ---------------- */
static void build_row(unsigned int vptr, unsigned int r, unsigned int o0, unsigned int o1)
{
    unsigned int nopt = astra_m1_rows[r].nopt;
    unsigned int i;
    if (nopt > NOPT_MAX) nopt = NOPT_MAX;
    for (i = 0; i < nopt; i++) {
        unsigned int src = (i == 0u) ? o0 : o1;
        unsigned int spr = rd(src + 0x0cu);
        unsigned int n;
        unsigned int want0 = ID_OPT_BASE + r * OPT_STRIDE + i;
        if (!in_seg(spr, 8u)) { Ls(" tpl opt props unmapped r="); Ld2(r); Lnl(); return; }
        node_copy(N_OPT[r][i], src);
        N_OPT[r][i][4] = (unsigned int)&N_ITEM[r][0];
        N_OPT[r][i][5] = 5u;
        N_OPT[r][i][7] = 1u;
        N_OPT[r][i][8] = i + 1u;
        n = copy_props(spr, A_R_OPT[r][i], A_P_OPT[r][i], want0, 0u, 0u);
        if (!n) { Ls(" opt props bad r="); Ld2(r); Lnl(); return; }
        patch_val_recs(A_R_OPT[r][i], A_P_OPT[r][i][1], i);   /* val = 选项序号 */
        N_OPT[r][i][3] = (unsigned int)&A_P_OPT[r][i][0];
        A_ITEM_CH[r][i] = (unsigned int)&N_OPT[r][i][0];
    }
    N_ITEM[r][0] = vptr;
    N_ITEM[r][1] = (unsigned int)&A_ITEM_CH[r][0];
    N_ITEM[r][2] = nopt;
    N_ITEM[r][3] = (unsigned int)&A_P_ITEM[r][0];
    N_ITEM[r][4] = (unsigned int)&N_PAGE[page_of_row(r)][0];
    N_ITEM[r][5] = 4u;
    N_ITEM[r][6] = g_sel[r] + 1u;
    patch_val_recs(A_R_ITEM[r], A_P_ITEM[r][1], g_sel[r]);
    N_ITEM[r][7] = row_in_page(r) + 1u;
    N_ITEM[r][8] = row_in_page(r) + 1u;
    N_ITEM[r][9] = 1u;
    for (i = 0; i < nopt; i++) N_OPT[r][i][9] = (i == g_sel[r]) ? 2u : 1u;
}

static void sync_row_nodes(unsigned int r)
{
    unsigned int nopt = astra_m1_rows[r].nopt, i;
    if (nopt > NOPT_MAX) nopt = NOPT_MAX;
    N_ITEM[r][6] = g_sel[r] + 1u;
    for (i = 0; i < nopt; i++) N_OPT[r][i][9] = (i == g_sel[r]) ? 2u : 1u;
    patch_val_recs(A_R_ITEM[r], A_P_ITEM[r][1], g_sel[r]);
}

/* 引擎侧选取状态 → g_sel（只更新显示，不写任何设置） */
static void harvest(void)
{
    unsigned int r, i;
    for (r = 0; r < NROWS; r++) {
        unsigned int nopt = astra_m1_rows[r].nopt;
        int want = -1;
        if (nopt > NOPT_MAX) nopt = NOPT_MAX;
        for (i = 0; i < nopt; i++)
            if (N_OPT[r][i][9] == 2u) { want = (int)i; break; }
        if (want < 0) continue;
        if (N_ITEM[r][6] != (unsigned int)(want + 1)) N_ITEM[r][6] = (unsigned int)(want + 1);
        if (g_sel[r] != (unsigned int)want) g_sel[r] = (unsigned int)want;
    }
}

/* ---------------- 文本解析：自建 ID → 5 代 ASTRA 字串 ---------------- */
static const char *lookup(unsigned int id)
{
    unsigned int r, i;
    if (id == ID_TAB) return "ASTRA";
    if (id >= ID_PAGE_BASE && id < ID_PAGE_BASE + NPAGES) return astra_m1_pages[id - ID_PAGE_BASE];
    if (id >= ID_T_BASE && id < ID_T_BASE + NROWS) return astra_m1_rows[id - ID_T_BASE].title;
    if (id >= ID_G_BASE && id < ID_G_BASE + NROWS) return astra_m1_rows[id - ID_G_BASE].guide;
    if (id >= ID_OPT_BASE && id < ID_OPT_BASE + NROWS * OPT_STRIDE) {
        r = (id - ID_OPT_BASE) / OPT_STRIDE;
        i = (id - ID_OPT_BASE) % OPT_STRIDE;
        if (r < NROWS && i < astra_m1_rows[r].nopt) return astra_m1_rows[r].opts[i];
    }
    return 0;
}

/* ---------------- 三类接管（取值/存值/执行） ----------------
 * M1 全部为「显示演示」：get 回 RAM 序号，set 只改 RAM 序号，exec 空实现。
 * 这样原生引擎能正确显示右侧当前值，但绝不触碰相机设置。 */
static unsigned int g_mgr_vt[28];
typedef int (*mgr_get_fn)(void *, unsigned, unsigned *);
typedef int (*mgr_set_fn)(void *, unsigned, unsigned);
typedef int (*mgr_exec_fn)(void *, unsigned);
static mgr_get_fn g_real_get;
static mgr_set_fn g_real_set;
static mgr_exec_fn g_real_exec;

static int row_for_proc(unsigned int proc)
{
    if (proc >= PROC_BASE && proc < PROC_BASE + NROWS) return (int)(proc - PROC_BASE);
    return -1;
}

static int mgr_get_hook(void *self, unsigned proc, unsigned *out)
{
    int r = row_for_proc(proc);
    if (r < 0) return g_real_get ? g_real_get(self, proc, out) : 0;
    if (out) *out = g_sel[r];
    return 0;
}
static int mgr_set_hook(void *self, unsigned proc, unsigned val)
{
    int r = row_for_proc(proc);
    unsigned int nopt;
    if (r < 0) return g_real_set ? g_real_set(self, proc, val) : 0;
    nopt = astra_m1_rows[r].nopt;
    if (nopt == 0u) return 0;
    if (val >= nopt) val = nopt - 1u;
    if (g_sel[r] != val) {
        g_sel[r] = val;
        sync_row_nodes((unsigned int)r);
        Ls("SET r="); Ld2((unsigned int)r); Ls(" ->"); Ld2(val); Lnl();
    }
    return 0;
}
static int mgr_exec_hook(void *self, unsigned proc)
{
    int r = row_for_proc(proc);
    if (r < 0) return g_real_exec ? g_real_exec(self, proc) : 0;
    Ls("EXEC r="); Ld2((unsigned int)r); Ls(" (demo: no-op)\n");
    return 0;
}
static int mgr_gray_hook(void *self, unsigned proc) { (void)self; (void)proc; return 0; }
static int mgr_gray2_hook(void *self, unsigned proc, unsigned val) { (void)self; (void)proc; (void)val; return 0; }
static int mgr_dis_hook(void *self, unsigned proc) { (void)self; (void)proc; return 0; }
static int mgr_dis2_hook(void *self, unsigned proc, unsigned val) { (void)self; (void)proc; (void)val; return 0; }

static int mgr_install(void)
{
    unsigned int vptr, i;
    unsigned char guard;
    if (!in_seg(g_vu2 + MGR_INST_OFF, 4u)) { Ls("MGR inst unmap\n"); return 0; }
    guard = *(volatile unsigned char *)(g_vu2 + MGR_GUARD_OFF);
    if (!(guard & 1u)) { Ls("MGR guard!=1\n"); return 0; }
    vptr = rd(g_vu2 + MGR_INST_OFF);
    if (vptr != g_vu2 + MGR_VT_OFF) {
        Ls("MGR vptr mismatch"); Lkh(" cur", vptr); Lkh(" want", g_vu2 + MGR_VT_OFF); Lnl();
        return 0;
    }
    if (!in_seg(vptr - 8u, 30u * 4u)) { Ls("MGR vt unmap\n"); return 0; }
    for (i = 0; i < 28u; i++) g_mgr_vt[i] = rd(vptr - 8u + i * 4u);
    g_real_get = (mgr_get_fn)g_mgr_vt[MGR_SLOT_GET];
    g_real_set = (mgr_set_fn)g_mgr_vt[MGR_SLOT_SET];
    g_real_exec = (mgr_exec_fn)g_mgr_vt[MGR_SLOT_EXEC];
    g_mgr_vt[MGR_SLOT_GET] = (unsigned int)&mgr_get_hook;
    g_mgr_vt[MGR_SLOT_SET] = (unsigned int)&mgr_set_hook;
    g_mgr_vt[MGR_SLOT_EXEC] = (unsigned int)&mgr_exec_hook;
    g_mgr_vt[MGR_SLOT_GRAY1] = (unsigned int)&mgr_gray_hook;
    g_mgr_vt[MGR_SLOT_GRAY2] = (unsigned int)&mgr_gray2_hook;
    g_mgr_vt[MGR_SLOT_DIS1] = (unsigned int)&mgr_dis_hook;
    g_mgr_vt[MGR_SLOT_DIS2] = (unsigned int)&mgr_dis2_hook;
    wr32(g_vu2 + MGR_INST_OFF, (unsigned int)&g_mgr_vt[2]);
    Ls("MGR installed\n");
    return 1;
}

/* ---------------- 文本钩子 ---------------- */
#ifdef ASTRA_DIAG
static unsigned int g_diag_ids[64];
static unsigned int g_diag_cnt = 0;
static void diag_text(unsigned int id, int is_spr)
{
    unsigned int i;
    for (i = 0; i < g_diag_cnt && i < 64u; i++)
        if (g_diag_ids[i] == id) return;
    if (g_diag_cnt < 64u) {
        g_diag_ids[g_diag_cnt++] = id;
        Ls("TXTREQ id="); Lh2(id); Lkv(" spr", (unsigned int)is_spr); Lkv(" n", g_diag_cnt); Lnl();
    }
}
#endif

static void text_common(void *sprite, unsigned id, int is_spr)
{
    const char *cs;
    g_txtcalls++;
#ifdef ASTRA_DIAG
    if (id >= 0x7f030000u && id < 0x7f040000u) diag_text(id, is_spr);
#endif
    if ((g_txtcalls & 63u) == 0u) harvest();
    cs = lookup(id);
    if (!cs && id >= 0x7f030000u && id < 0x7f040000u && g_txtmiss < 16u) {
        g_txtmiss++;
        Ls("TXT miss id="); Lh2(id); Lkv(" spr", (unsigned int)is_spr); Lnl();
    }
    if (cs) {
        if (is_spr) { if (g_direct_spr) { g_direct_spr(sprite, cs); return; } }
        else { if (g_direct_lbl) { g_direct_lbl(sprite, cs); return; } }
    }
    if (is_spr) { if (g_real_spr) g_real_spr(sprite, id); }
    else { if (g_real_lbl) g_real_lbl(sprite, id); }
}
static void settext_hook(void *sprite, unsigned id) { text_common(sprite, id, 0); }
static void setstr_hook(void *sprite, unsigned id) { text_common(sprite, id, 1); }

static int hook_slot(unsigned int slot, unsigned int real, void *fn,
                     unsigned int plt_lo, unsigned int plt_hi, const char *name)
{
    unsigned int cur;
    if (!in_seg(slot, 4u) || !in_w(slot, 4u)) { Ls("slot unmap "); Ls(name); Lnl(); return 0; }
    cur = rd(slot);
    if ((cur & ~1u) != (real & ~1u) && !(cur >= plt_lo && cur < plt_hi)) {
        Ls("slot identity fail "); Ls(name); Lkh(" cur", cur); Lkh(" want", real); Lnl();
        return 0;
    }
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)fn);
    Ls("hook ok "); Ls(name); Lkh(" was", cur); Lnl();
    return 1;
}

/* 大类 7 槽坐标表补写：原厂 .rodata 只排了 6 槽（doc 15c §3.2），
 * 第 7 槽为全零 → 图标被摆到 (0,0,0,0)。补写为 {533,0,91,66}（m3_menu.c 真机验证值）。 */
static void patch_rects(void)
{
    static const unsigned int tables[2] = { RECT_TABLE_A, RECT_TABLE_B };
    int t;
    for (t = 0; t < 2; t++) {
        unsigned int a = g_vu2 + tables[t] + 6u * 8u;
        if (!in_seg(a, 8u) || !in_w(a, 8u)) continue;
        if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) continue;
        ((volatile short *)a)[0] = 533;
        ((volatile short *)a)[1] = 0;
        ((volatile short *)a)[2] = 91;
        ((volatile short *)a)[3] = 66;
        m3_cacheflush(a, a + 8u);
        __asm__ volatile("dsb" ::: "memory");
        mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
    }
}

/* ---------------- 装树 ---------------- */
static void mount_tree(void)
{
    unsigned int vptr, o0, o1, item0, page0, cat0, ch, cnt, root, p, r;
    root = g_vu2 + ROOT_OFF;
    ch = rd(root + 4u);
    cnt = rd(root + 8u);
    Lkh("root", root); Lkh("ch", ch); Lkv("cnt", cnt); Lnl();
    if (!in_seg(ch, 6u * 4u) || (cnt != 6u && cnt != 7u)) { Ls("root bad\n"); return; }
    if (!in_w(root, 40u)) { Ls("root readonly\n"); return; }

    cat0 = rd(ch);
    {
        unsigned int cch = in_seg(cat0, 40u) ? rd(cat0 + 4u) : 0;
        page0 = in_seg(cch, 4u) ? rd(cch) : 0;
        unsigned int pch = in_seg(page0, 40u) ? rd(page0 + 4u) : 0;
        item0 = in_seg(pch, 4u) ? rd(pch) : 0;
    }
    if (!in_seg(cat0, 40u) || !in_seg(page0, 40u) || !in_seg(item0, 40u)) { Ls("templates bad\n"); return; }

    {
        unsigned int ich = rd(item0 + 4u);
        unsigned int icnt = rd(item0 + 8u);
        if (!in_seg(ich, 8u) || icnt < 2u) { Ls("optcnt bad\n"); return; }
        o0 = rd(ich); o1 = rd(ich + 4u);
        if (!in_seg(o0, 40u) || !in_seg(o1, 40u)) { Ls("opt nodes bad\n"); return; }
        vptr = rd(item0);
    }

    for (r = 0; r < NROWS; r++) {
        unsigned int proc = PROC_BASE + r;
        unsigned int n = copy_props(rd(item0 + 0x0cu), A_R_ITEM[r], A_P_ITEM[r],
                                    ID_T_BASE + r, ID_G_BASE + r, proc);
        if (!n) { Ls("item props bad r="); Ld2(r); Lnl(); return; }
        N_ITEM[r][3] = (unsigned int)&A_P_ITEM[r][0];
        build_row(vptr, r, o0, o1);
        A_PAGE_CH[page_of_row(r)][row_in_page(r)] = (unsigned int)&N_ITEM[r][0];
    }

    for (p = 0; p < NPAGES; p++) {
        unsigned int nrows = astra_m1_page_nrows[p];
        unsigned int n = copy_props(rd(page0 + 0x0cu), A_R_PAGE[p], A_P_PAGE[p],
                                    ID_PAGE_BASE + p, 0u, 0u);
        if (!n) { Ls("page props bad\n"); return; }
        patch_prop(A_P_PAGE[p], 0x0bu, p + 1u);      /* 页号 */
        node_copy(N_PAGE[p], page0);
        N_PAGE[p][1] = (unsigned int)&A_PAGE_CH[p][0];
        N_PAGE[p][2] = nrows;
        N_PAGE[p][3] = (unsigned int)&A_P_PAGE[p][0];
        N_PAGE[p][4] = (unsigned int)&N_TAB[0];
        N_PAGE[p][5] = 3u;
        N_PAGE[p][6] = 1u; N_PAGE[p][7] = p + 1u; N_PAGE[p][8] = p + 1u; N_PAGE[p][9] = 1u;
        A_TAB_CH[p] = (unsigned int)&N_PAGE[p][0];
    }

#ifdef ASTRA_DIAG
    for (p = 0; p < NPAGES; p++) {
        unsigned int w;
        Ls("PAGE"); Ld2(p); Lkv("nrows", (unsigned int)astra_m1_page_nrows[p]);
        Lkv("first", (unsigned int)astra_m1_page_first[p]); Lnl();
        for (w = 0; w < 10u; w++) { Ls("  pg["); Ld2(w); Ls("]="); Lh2(N_PAGE[p][w]); Lnl(); }
        {
            unsigned int pr = rd(N_PAGE[p][3]);
            unsigned int last = rd(N_PAGE[p][3] + 4u);
            unsigned int k;
            if (in_seg(pr, 12u) && last <= 20u) {
                for (k = 0; k <= last; k++) {
                    Ls("  rec["); Ld2(k); Ls("] key="); Lh2(rd(pr + k * 12u));
                    Ls(" kind="); Lh2(rd(pr + k * 12u + 4u));
                    Ls(" val="); Lh2(rd(pr + k * 12u + 8u)); Lnl();
                }
            }
        }
    }
    for (r = 0; r < NROWS; r++) {
        Ls("ITEM"); Ld2(r); Lkv("nopt", (unsigned int)astra_m1_rows[r].nopt);
        Lkv("sel", N_ITEM[r][6]); Lkv("p7", N_ITEM[r][7]); Lkv("p8", N_ITEM[r][8]); Lnl();
    }
#endif

    node_copy(N_TAB, cat0);
    N_TAB[1] = (unsigned int)&A_TAB_CH[0];
    N_TAB[2] = NPAGES;
    N_TAB[4] = root;
    N_TAB[5] = 2u;
    N_TAB[6] = 0u; N_TAB[7] = 7u; N_TAB[8] = 7u; N_TAB[9] = 1u;
    {
        unsigned int n = copy_props(rd(cat0 + 0x0cu), A_R_TAB, A_P_TAB, 0u, 0u, 0u);
        if (!n) { Ls("tab props bad\n"); return; }
        N_TAB[3] = (unsigned int)&A_P_TAB[0];
    }

    for (unsigned int i = 0; i < 6u; i++) A_ROOT_CH[i] = rd(ch + i * 4u);
    A_ROOT_CH[6] = (unsigned int)&N_TAB[0];
    wr32(root + 4u, (unsigned int)&A_ROOT_CH[0]);
    wr32(root + 8u, 7u);
    g_mounts++;
    Ls("mounted astra menu (M2) n="); Ld2(g_mounts); Lnl();
}

/* ---------------- 菜单树重建看护 ----------------
 * 菜单树会被系统重建（root->children/count 换新），一次性安装会被冲掉；
 * 挂 libObj 的 osal_rcv_msg_tmo 槽做节拍，每 128 次检查 root->count，掉了就重装。 */
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static volatile unsigned int g_ticks = 0;

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    g_ticks++;
    if ((g_ticks & 127u) == 1u) {
        unsigned int cnt = rd(g_vu2 + ROOT_OFF + 8u);
        if (cnt != 7u) { Ls("REMOUNT cnt="); Ld2(cnt); Lnl(); mount_tree(); }
    }
    return rc;
}

static void install_rcv_chain(void)
{
    unsigned int slot = g_obj + OBJ_RCV_GOT;
    if (!in_seg(slot, 4u)) { Ls("rcv slot unmap\n"); return; }
    g_next_rcv = (int (*)(unsigned int, void **, int))rd(slot);
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)&rcv_chain);
    Ls("rcv chain on\n");
}

/* ---------------- ctor ---------------- */
__attribute__((visibility("default")))
int m3_astra_menu_marker(void) { return 0x4d334153; }

__attribute__((constructor)) static void ctor(void)
{
    M3_GATE_ENTER();
    ensure_log();
    Ls("m3_astra_menu M2: enter\n");
#ifdef ASTRA_DIAG
    Ls("DIAG build\n");
#endif
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }

    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("no base\n"); return; }
    parse_maps();
    Lkh("vu2", g_vu2); Lkh("obj", g_obj); Lkv("segs", (unsigned int)nseg); Lnl();

    g_real_lbl = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SETTEXT);
    g_direct_lbl = (void (*)(void *, const char *))(g_obj + LIBOBJ_SETTEXT_DIRECT);
    g_real_spr = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SPR_SETSTR);
    g_direct_spr = (void (*)(void *, const char *))(g_obj + LIBOBJ_SPR_DIRECT);

    g_hooks_ok = 0;
    g_hooks_ok += hook_slot(g_vu2 + TEXT_GOT, g_obj + LIBOBJ_SETTEXT, (void *)&settext_hook,
                            g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_vu2");
    g_hooks_ok += hook_slot(g_obj + LIBOBJ_TEXT_GOT, g_obj + LIBOBJ_SETTEXT, (void *)&settext_hook,
                            g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_obj");
    g_hooks_ok += hook_slot(g_obj + LIBOBJ_SPR_GOT, g_obj + LIBOBJ_SPR_SETSTR, (void *)&setstr_hook,
                            g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_sprite");
    Ls("text hooks="); Ld2((unsigned int)g_hooks_ok); Ls("/3\n");

    patch_rects();
    mgr_install();
    mount_tree();
    install_rcv_chain();
    Ls("ctor done\n");
}
