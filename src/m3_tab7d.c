/* m3_tab7d.c - 第 7 类「拓展菜单」完整版（4 页 22 项，6+6+6+4，对齐 a7r3-ram-extension-menu）
 *
 * 第 1 页（6 项）：
 *   [0] 屏蔽曝光补偿波轮   开/关            proc 0x7f01
 *   [1] 水平仪与直方图同显 开/关            proc 0x7f02
 *   [2] 相册显示焦点位置   开/关            proc 0x7f03
 *   [3] 菜单触摸控制       开/关            proc 0x7f0a
 *   [4] 快门自定义音效     关闭/机械/电子/均 proc 0x7f04
 *   [5] 快门音效音量       低/中/高          proc 0x7f05
 * 第 2 页（6 项）：
 *   [6] 选择快门音效       内置+音效列表     proc 0x7f07
 *   [7] 试听当前快门音效   执行              proc 0x7f06
 *   [8] 刷新音效列表       执行+结果弹窗     proc 0x7f08（本地 /tmp/jiritsu/sounds + SD 卡 SFX/）
 *   [9] 恢复全部默认设置   执行              proc 0x7f09
 *   [10] 自定义 LUT        关闭+LUT 列表     proc 0x7f0b
 *   [11] 恢复原厂色彩      执行              proc 0x7f0c
 * 第 3 页（6 项）：
 *   [12] 快门次数          查询+结果弹窗     proc 0x7f0d（缓存 /tmp/jiritsu/m3shutter.txt，m3_pbfocus 写入）
 *   [13] 构图比例遮罩      关闭+12 档比例    proc 0x7f0e
 *   [14] 遮罩浓度          4 档              proc 0x7f0f
 *   [15] 构图辅助线        无/框/框+三分     proc 0x7f10
 * 第 4 页（4 项）：
 *
 * 分页教训（2026-11-30 真机）：原生单页可视上限 6 行，6+7 分页时第 2 页第 7 行被
 * 裁掉不可见（用户"看不到快门次数"）→ 必须每页 ≤6 行，22 项拆 6+6+6+4 四页。
 *
 * 机制（全部沿用已真机验证的 m3_tab7b/c 路线）：
 *   - 自建 40B 节点树（Tab→Page→Item→Option），只改 root->children/count，原生 6 类零改动；
 *   - 文字：GEN_Label::setText GOT 钩子 → setTextDirect，合成 ID 0x7f01xxxx；
 *   - 选择行：原生弹窗 + harvest() 状态回读（子节点 state==2 的序号）；
 *   - 执行行（试听/恢复默认）：PAS_MenuListPopup::openMenuPopup GOT 钩子拦截并抑制弹窗；
 *     刷新行：拦截后重扫、更新结果文本、放行原生弹窗显示结果（同 A7R3 的结果弹窗）；
 *   - 状态持久化：/tmp/jiritsu/m3cfg2.bin（18B v2.2）+ 回写旧 m3cfg.bin（兼容旧插件）。
 *
 * 红线（doc 31 §八）：不动原生页行数组；不按 sprite 改写标签；回调里不重建节点；
 * 不合成按键；属性记录逐字复制原生模板（含 last/count 语义）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_cfg.h"

#define ROOT_OFF      0xa673dcu
/* 文本路径 ×3（docs/37 §八教训：行标题与弹窗选项走不同 GOT，缺一则弹窗“没有数据”） */
#define TEXT_GOT      0x8e5ae8u     /* vu2 导入 GEN_Label::setText（行标题路径） */
#define LIBOBJ_TEXT_GOT   0x126d254u /* libObj 内部 GEN_Label::setText */
#define LIBOBJ_SPR_GOT    0x126b544u /* TextSprite::setString(uint)（=A7R3 合成文字钩点） */
#define LIBOBJ_SETTEXT        0x10dcc5u  /* GEN_Label::setText 真身 */
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu  /* GEN_Label::setTextDirect */
#define LIBOBJ_SPR_SETSTR     0x5f5311u  /* TextSprite::setString(uint) 真身 */
#define LIBOBJ_SPR_DIRECT     0x5f54a9u  /* TextSprite::setString(const char*) */
#define KEYB_GOT      0x8e3e58u
#define POPUP_GOT     0x8e4d88u
#define POPUP_REAL    0x54fefdu     /* PAS_MenuListPopup::openMenuPopup（Thumb 位已含） */
/* .plt 区间（readelf -S 实测，用于 JUMP_SLOT 身份校验：已解析=真身|1，未解析=PLT 桩） */
#define VU2_PLT_LO    0x157824u
#define VU2_PLT_HI    0x15fbb4u
#define OBJ_PLT_LO    0x0ffc24u
#define OBJ_PLT_HI    0x107a0cu

#define SND_DIR       "/tmp/jiritsu/sounds"
#define SFX_CMD_PATH  "/tmp/jiritsu/sfx_cmd.txt"

#define ID_TAB        0x7f010020u
#define ID_T_BASE     0x7f010001u   /* 行标题 r=0..21 */
#define ID_G_BASE     0x7f010071u   /* 行说明 r=0..21（v2.2 移位：0x11+r 会撞 ID_TAB） */
#define ID_SFXM_BASE  0x7f010031u   /* 快门音效模式 0..3 */
#define ID_VOL_BASE   0x7f010041u   /* 音量 0..2 */
#define ID_EXEC       0x7f010051u
#define ID_OK         0x7f010052u
#define ID_SCAN       0x7f010061u   /* 扫描结果（动态） */
#define ID_CNT        0x7f010062u   /* 快门次数结果（动态） */
#define ID_SND_BASE   0x7f010100u   /* 音效名 i（0=内置） */
#define ID_LUT_BASE   0x7f010200u   /* LUT 名 i（0=关闭） */
#define ID_ASP_BASE   0x7f010280u   /* 比例档 i（0=关闭，1..12 档） */
#define ID_AST_BASE   0x7f0102c0u   /* 遮罩浓度 i（0..3） */
#define ID_AGD_BASE   0x7f0102d0u   /* 构图辅助线 i（0..2） */
#define ID_BRKN_BASE  0x7f010300u   /* 对焦包围张数 i（0..4 = 3/5/7/9/12 张） */
#define ID_BRKS_BASE  0x7f010310u   /* 包围步长 i（0..2 = 小/中/大） */
#define ID_MXPM_BASE  0x7f010320u   /* 多重曝光模式 i（0..2 = 平均/叠加/亮部） */
#define ID_MXPN_BASE  0x7f010330u   /* 曝光张数 i（0..4 = 2/3/4/6/8 张） */
#define STR_ON        0x0204e109u
#define STR_OFF       0x0204e0d2u

#define NROWS         16u
#define PAGE_ROWS     6u        /* 原生单页可视上限 6 行（6+7 溢出裁行真机实证） */
#define NPAGES        4u        /* 22 项拆 6+6+6+4 */
#define MAX_PAGE_ROWS 6u
#define MAX_SND       16u
#define MAX_OPTS      (MAX_SND + 1u)
#define MAX_LUT       16u
#define LUT_DIR       "/tmp/jiritsu/luts"
#define LUT_CMD_PATH  "/tmp/jiritsu/lut_cmd.txt"

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0, g_obj = 0;
static void (*g_real_lbl)(void *, unsigned) = 0;        /* GEN_Label::setText */
static void (*g_direct_lbl)(void *, const char *) = 0;  /* GEN_Label::setTextDirect */
static void (*g_real_spr)(void *, unsigned) = 0;        /* TextSprite::setString(uint) */
static void (*g_direct_spr)(void *, const char *) = 0;  /* TextSprite::setString(char*) */
static void (*g_key_inh)(int, int) = 0;
static int (*g_real_popup)(void *, void *, unsigned) = 0;
static int g_popup_hooked = 0;
static unsigned int g_logs = 0;
static unsigned int g_txtmiss = 0;   /* 未映射合成 ID 采样计数 */

/* 每行当前选中的选项（0 基）；行 0..3 开关、4 模式、5 音量、6 音效 */
static unsigned int g_sel[NROWS];
static struct m3_cfg g_cfg;

/* 第 6 行动态音效列表（本地 /tmp/jiritsu/sounds + SD 卡 SFX/ 合并） */
static char g_snames[MAX_SND][32];        /* 显示名（SD 条目带 "[SD] " 前缀标注来源） */
static char g_stok[MAX_SND][48];          /* cur.txt 令牌（SD 条目 = "sd:<盘符>:<文件名>"） */
static unsigned char g_ssd[MAX_SND];      /* 1 = SD 卡来源 */
static unsigned int g_nsnd = 0;
static unsigned int g_nsd = 0;            /* 其中 SD 条目数 */

/* 第 8 行扫描结果文本 */
static char g_scan_txt[64];
static unsigned int g_scan_len = 0;

/* 第 12 行快门次数结果文本（数据源 /tmp/jiritsu/m3shutter.txt，m3_pbfocus 缓存） */
#define SHUTTER_CACHE "/tmp/jiritsu/m3shutter.txt"
static char g_cnt_txt[40];

static unsigned int N_TAB[10] __attribute__((aligned(4)));
static unsigned int N_PAGE[NPAGES][10] __attribute__((aligned(4)));
static unsigned int N_ITEM[NROWS][10] __attribute__((aligned(4)));
static unsigned int N_OPT[NROWS][MAX_OPTS][10] __attribute__((aligned(4)));

static unsigned int A_ROOT_CH[8] __attribute__((aligned(4)));
static unsigned int A_TAB_CH[NPAGES] __attribute__((aligned(4)));
static unsigned int A_PAGE_CH[NPAGES][MAX_PAGE_ROWS] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[NROWS][MAX_OPTS] __attribute__((aligned(4)));

static unsigned int A_R_TAB[24] __attribute__((aligned(4)));
static unsigned int A_R_PAGE[NPAGES][24] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[NROWS][48] __attribute__((aligned(4)));
static unsigned int A_R_OPT[NROWS][MAX_OPTS][48] __attribute__((aligned(4)));
static unsigned int A_P_TAB[2] __attribute__((aligned(4)));
static unsigned int A_P_PAGE[NPAGES][2] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[NROWS][2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[NROWS][MAX_OPTS][2] __attribute__((aligned(4)));

/* 各行选项数：开关×4 / 4 模式 / 3 音量 / 动态音效(ctor 改) / 执行 / 结果+确定 / 执行 /
 * 动态 LUT(ctor 改) / 执行 / 结果+确定 / 13 比例 / 4 浓度 / 3 辅助线 / 5 张数 / 3 步长 /
 * 执行 / 3 模式 / 5 张数 / 执行 */
static unsigned int g_nopts[NROWS] = { 2, 2, 2, 2, 4, 3, 2, 1, 2, 1, 2, 1, 2, 3 };

static const char *g_title[NROWS] = {
    "屏蔽曝光补偿波轮", "水平仪与直方图同显", "相册显示焦点位置", "菜单触摸控制",
    "快门自定义音效", "快门音效音量", "选择快门音效", "试听当前快门音效",
    "刷新音效列表", "恢复全部默认设置",
    "自定义 LUT", "恢复原厂色彩",
    "快门次数", "构图比例遮罩", "遮罩浓度", "构图辅助线",
    "构图辅助线"
};
static const char *g_guide[NROWS] = {
    "将曝光补偿拨盘输入固定为0防误触", "电子水平仪模式下同步显示实时直方图",
    "回放照片时叠加标注对焦点位置", "支持触摸操作菜单大类翻页与弹窗",
    "设置自定义快门音的触发模式", "调节自定义快门音播放音量",
    "选择内置或内存卡中的快门音效", "立即试听当前选择的快门音效",
    "重扫音效列表（SD: SFX/ 目录）", "将所有增强开关与音效恢复默认",
    "选择机内色彩 LUT（关闭或自定义表）", "写回原厂色彩表",
    "按OK查看快门累计次数", "12档画幅参考遮罩辅助构图",
    "遮幅压暗浓度", "构图框线与三分法辅助线",
    "构图框线与三分法辅助线"
};
static const char *g_sfxmode_txt[4] = { "关闭", "机械快门启用", "电子快门启用", "均启用" };
static const char *g_vol_txt[3] = { "低", "中", "高" };
static const char *g_asp_txt[13] = {
    "关闭", "17:6", "65:24", "2.39:1", "2.35:1", "21:9",
    "16:9", "3:2", "7:6", "5:4", "1:1", "4:5", "9:16"
};
static const char *g_ast_txt[4] = { "仅框线", "45%压暗", "75%压暗", "纯黑遮幅" };
static const char *g_agd_txt[3] = { "无", "构图框", "框+三分线" };
static const char *g_brkn_txt[5] = { "3 张", "5 张", "7 张", "9 张", "12 张" };
static const char *g_brks_txt[3] = { "小", "中", "大" };
static const char *g_mxm_txt[3] = { "平均", "叠加", "亮部" };
static const char *g_mxn_txt[5] = { "2 张", "3 张", "4 张", "6 张", "8 张" };
/* 张数档 → 实际值（m3brk.cfg[4] / m3mxp.cfg[5]） */
static const unsigned int g_brk_counts[5] = { 3u, 5u, 7u, 9u, 12u };
static const unsigned int g_mxp_counts[5] = { 2u, 3u, 4u, 6u, 8u };

/* 第 10 行：动态 LUT 列表（本地 /tmp/jiritsu/luts + SD 卡 LUTS/ 合并） */
static char g_lnames[MAX_LUT][32];        /* 显示名（SD 条目带 "[SD] " 前缀标注来源） */
static char g_ltok[MAX_LUT][48];          /* 命令令牌（SD 条目 = "sd:<盘符>:<文件名>"，与音效 cur.txt 同约定） */
static unsigned char g_lsd[MAX_LUT];      /* 1 = SD 卡来源 */
static unsigned int g_nluts = 0;
static unsigned int g_lnsd = 0;           /* 其中 SD 条目数 */

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void memz(void *p, unsigned long n) { unsigned char *b = (unsigned char *)p; while (n--) *b++ = 0; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7d.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void wr32(unsigned int a, unsigned int v)
{
    *(volatile unsigned int *)a = v;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

/* ---------------- 配置 <-> 行状态 ---------------- */
static void cfg_from_sel(void)
{
    g_cfg.b[M3_CFGIDX_EV] = (g_sel[0] == 0u) ? 1u : 0u;
    g_cfg.b[M3_CFGIDX_DUAL] = (g_sel[1] == 0u) ? 1u : 0u;
    g_cfg.b[M3_CFGIDX_PBFOCUS] = (g_sel[2] == 0u) ? 1u : 0u;
    g_cfg.b[M3_CFGIDX_TOUCH] = (g_sel[3] == 0u) ? 1u : 0u;
    g_cfg.b[M3_CFGIDX_SFXMODE] = (unsigned char)(g_sel[4] & 3u);
    g_cfg.b[M3_CFGIDX_VOL] = (unsigned char)(g_sel[5] % 3u);
    g_cfg.b[M3_CFGIDX_LUT] = (unsigned char)(g_sel[10] % 17u);
    g_cfg.b[M3_CFGIDX_ASPECT] = (unsigned char)(g_sel[13] % 13u);
    g_cfg.b[M3_CFGIDX_ASTYLE] = (unsigned char)(g_sel[14] % 4u);
    g_cfg.b[M3_CFGIDX_AGUIDE] = (unsigned char)(g_sel[15] % 3u);
    g_cfg.b[M3_CFGIDX_BRKN] = (unsigned char)(g_sel[16] % 5u);
    g_cfg.b[M3_CFGIDX_BRKS] = (unsigned char)(g_sel[17] % 3u);
    g_cfg.b[M3_CFGIDX_MXPM] = (unsigned char)(g_sel[19] % 3u);
    g_cfg.b[M3_CFGIDX_MXPN] = (unsigned char)(g_sel[20] % 5u);
}
static void sel_from_cfg(void)
{
    g_sel[0] = g_cfg.b[M3_CFGIDX_EV] ? 0u : 1u;
    g_sel[1] = g_cfg.b[M3_CFGIDX_DUAL] ? 0u : 1u;
    g_sel[2] = g_cfg.b[M3_CFGIDX_PBFOCUS] ? 0u : 1u;
    g_sel[3] = g_cfg.b[M3_CFGIDX_TOUCH] ? 0u : 1u;
    g_sel[4] = g_cfg.b[M3_CFGIDX_SFXMODE] & 3u;
    g_sel[5] = g_cfg.b[M3_CFGIDX_VOL] % 3u;
    g_sel[10] = g_cfg.b[M3_CFGIDX_LUT] % 17u;
    g_sel[13] = g_cfg.b[M3_CFGIDX_ASPECT] % 13u;
    g_sel[14] = g_cfg.b[M3_CFGIDX_ASTYLE] % 4u;
    g_sel[15] = g_cfg.b[M3_CFGIDX_AGUIDE] % 3u;
    g_sel[16] = g_cfg.b[M3_CFGIDX_BRKN] % 5u;
    g_sel[17] = g_cfg.b[M3_CFGIDX_BRKS] % 3u;
    g_sel[19] = g_cfg.b[M3_CFGIDX_MXPM] % 3u;
    g_sel[20] = g_cfg.b[M3_CFGIDX_MXPN] % 5u;
}
static void apply_ev(void)
{
    if (g_key_inh) {
        g_key_inh(0x70d2, (g_sel[0] == 0u) ? 1 : 0);
        g_key_inh(0x70d3, (g_sel[0] == 0u) ? 1 : 0);
    }
}

/* ---------------- 音效目录 ---------------- */
static int ends_adf(const char *n)
{
    unsigned long l = slen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 0x20) == 'a' && (n[l - 2] | 0x20) == 'd' && (n[l - 1] | 0x20) == 'f';
}
static int ends_wav(const char *n)
{
    unsigned long l = slen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 0x20) == 'w' && (n[l - 2] | 0x20) == 'a' && (n[l - 1] | 0x20) == 'v';
}

static void scan_sounds(void)
{
    unsigned char dbuf[2048] __attribute__((aligned(8)));
    g_nsnd = 0;
    g_nsd = 0;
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
            if (dtype == 8u && (ends_adf(name) || ends_wav(name)) && name[0] != '.') {
                /* 显示名存 g_snames（含扩展名，与参考仓库一致；.wav 由 sfx13 机内编码）；
                 * cur.txt 令牌存 g_stok（本地 = 文件名，与旧格式兼容） */
                char *dst = g_snames[g_nsnd];
                unsigned long l = slen(name), k = 0;
                for (; k < l && k < 31u; k++) dst[k] = name[k];
                dst[k] = 0;
                {
                    char *tok = g_stok[g_nsnd];
                    unsigned long j = 0;
                    for (; j < l && j < 47u; j++) tok[j] = name[j];
                    tok[j] = 0;
                }
                g_ssd[g_nsnd] = 0;
                g_nsnd++;
            }
            if (!reclen) break;
            off += reclen;
        }
    }
    m3_close(fd);
    Lkv("snds", g_nsnd); Lnl();
}

/* ---------------- SD 卡扫描（Fsys 高层 API：Fsys_FindFirst/FindNext） ----------------
 * 契约（libObj 调用点 + libInfraFsys 反汇编实证 2026-12-01；偏移 docs/29 §3.1）：
 *   int Fsys_FindFirst(const char *path, unsigned char attr, void *find_info);
 *   int Fsys_FindNext(void *find_info);   // 0=有条目；非 0=结束/出错（2=枚举完）
 *   find_info >=0x828B：[0]=文件名指针(LFN)、[0x08]=大小、[0x26]=属性（0x10=目录）。
 *   path = "X:\目录\通配符"（'/' 亦可，内部归一为 '\'）；通配 '*' 只许在最后一段。
 *   fsys_CreatePathInfo 强制每段 8.3（名字 <=8、扩展名 <=3）——SHUTTER_SFX（11 字符）
 *   正是被它拒掉的 → 目录名改 SFX/（音效）+ LUTS/（LUT）。
 *   SD 文件名同样须 8.3 才能被 Fsys_Open 读取 → 扫描期即过滤（只列可读条目）。
 * 锁：高层 API 内部完成 GetDeviceMutexId/Lock/Unlock，调用方不加锁、不碰 drv 内部
 * 状态（PrFILE 底层手动锁 = 死锁根因，本模块彻底不调用 PrFILE_*）。
 * fail-closed：任一步失败静默跳过该盘，不影响本地音效/LUT 列表。 */
typedef unsigned int (*m3_mount_fn)(void);
typedef int (*m3_ffind_fn)(const char *, unsigned char, void *);   /* path, attr, find_info */
typedef int (*m3_fnext_fn)(void *);                                 /* find_info */

#define FSYS_GET_MOUNT     0x00017dd1u
#define FSYS_FINDFIRST     0x000194d9u   /* Fsys_FindFirst（Thumb 位已含） */
#define FSYS_FINDNEXT      0x00019695u   /* Fsys_FindNext */

static unsigned int g_fsys = 0;
static int g_fsys_tried = 0;
static unsigned char g_find_info[0x900] __attribute__((aligned(8)));

/* 8.3 短名判定（fsys_CreatePathInfo 同语义：名字第 9 字符处即拒绝）。
 * 非 8.3 名 Fsys_Open 读不了 → 扫描期过滤，只列可读条目（fail-closed）。 */
static int name_is_83(const char *n)
{
    unsigned long i = 0, l = slen(n), dot = 0;
    if (l < 3u || l > 12u) return 0;
    for (; i < l; i++) {
        char c = n[i];
        if (c == '.') { if (dot) return 0; dot = i; continue; }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return (dot >= 1u && dot <= 8u && (l - dot) >= 2u && (l - dot) <= 4u) ? 1 : 0;
}

static int sd_fsys_ok(void)
{
    if (g_fsys) return 1;
    if (g_fsys_tried) return 0;
    g_fsys_tried = 1;
    g_fsys = find_base("libInfraFsys.so");
    Lkh("fsys", g_fsys); Lnl();
    return g_fsys != 0u;
}

static int ends_bin(const char *n)
{
    unsigned long l = slen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 0x20) == 'b' && (n[l - 2] | 0x20) == 'i' && (n[l - 1] | 0x20) == 'n';
}

/* 追加一个 SD 条目：显示名 "[SD] name"、令牌 "sd:<盘符>:<文件名>"（cur.txt/lut_cmd 同约定）。
 * kind 0=音效表（g_snames/g_stok/g_ssd） 1=LUT 表（g_lnames/g_ltok/g_lsd）。 */
static void sd_add_entry(int kind, char drive, const char *fn)
{
    unsigned long k = 0, i = 0;
    char *dsp, *tok;
    if (kind == 0) { dsp = g_snames[g_nsnd]; tok = g_stok[g_nsnd]; }
    else           { dsp = g_lnames[g_nluts]; tok = g_ltok[g_nluts]; }
    dsp[k++] = '['; dsp[k++] = 'S'; dsp[k++] = 'D'; dsp[k++] = ']'; dsp[k++] = ' ';
    for (i = 0; fn[i] && k < 31u; i++) dsp[k++] = fn[i];
    dsp[k] = 0;
    k = 0;
    tok[k++] = 's'; tok[k++] = 'd'; tok[k++] = ':';
    tok[k++] = drive; tok[k++] = ':';
    for (i = 0; fn[i] && k < 47u; i++) tok[k++] = fn[i];
    tok[k] = 0;
    if (kind == 0) { g_ssd[g_nsnd] = 1; g_nsnd++; g_nsd++; }
    else           { g_lsd[g_nluts] = 1; g_nluts++; g_lnsd++; }
}

/* 扫一个盘的一个目录（Fsys_FindFirst/FindNext，8.3 目录名 + '*' 通配）。
 * kind 0=SFX/（.wav/.adf → 音效表） 1=LUTS/（.bin → LUT 表，跳过 originals）。
 * 只列 8.3 短名条目（Fsys_Open 可读的才进列表）；其余跳过并计数记日志。 */
static void sd_scan_dir_fsys(char drive, const char *subdir, int kind)
{
    char pat[40];
    int p = 0, rc;
    unsigned int skip = 0;
    pat[p++] = drive; pat[p++] = ':'; pat[p++] = '\\';
    { unsigned i = 0; while (subdir[i] && p + 4 < (int)sizeof(pat)) pat[p++] = subdir[i++]; }
    pat[p++] = '\\'; pat[p++] = '*'; pat[p] = 0;
    memz(g_find_info, sizeof(g_find_info));
    rc = ((m3_ffind_fn)(g_fsys + FSYS_FINDFIRST))(pat, 0x80u, g_find_info);
    Ls(kind ? "SD lut scan " : "SD scan "); Lc(drive); Ls(":\\"); Ls(subdir);
    Lkv(" rc", (unsigned int)(rc < 0 ? -rc : rc)); Lnl();
    while (rc == 0) {
        const char *fn = 0;
        unsigned char fat_attr = g_find_info[0x26];   /* find_info[0x26]：0x10 = 目录 */
        if (in_seg((unsigned int)g_find_info, 4u))
            fn = *(const char *const *)g_find_info;
        if (fn && in_seg((unsigned int)fn, 1u) && fn[0] != '.' && !(fat_attr & 0x10u)) {
            int hit;
            if (kind == 0) hit = (ends_wav(fn) || ends_adf(fn)) && g_nsnd < MAX_SND;
            else hit = ends_bin(fn) && !(fn[0] == 'o' && fn[1] == 'r' && fn[2] == 'i') &&
                       g_nluts < MAX_LUT;
            if (hit) {
                if (name_is_83(fn)) sd_add_entry(kind, drive, fn);
                else skip++;
            }
        }
        if ((kind == 0 && g_nsnd >= MAX_SND) || (kind == 1 && g_nluts >= MAX_LUT)) break;
        rc = ((m3_fnext_fn)(g_fsys + FSYS_FINDNEXT))(g_find_info);   /* 2=枚举完 */
    }
    if (skip) Lkv(" skip83", skip);
    Lnl();
}

/* SD 音效刷新入口：Fsys_GetMountDrives 位掩码 → 逐盘扫 SFX/。
 * SD 段整体重建（先摘上次 SD 条目、本地恒前）→ 重复调用幂等。 */
static void sd_scan_sfx_fsys(void)
{
    unsigned int drives = 0u;
    int i;
    if (g_nsd && g_nsnd >= g_nsd) g_nsnd -= g_nsd;
    g_nsd = 0;
    if (!sd_fsys_ok()) { Ls("SD scan skip (no fsys)\n"); return; }
    drives = ((m3_mount_fn)(g_fsys + FSYS_GET_MOUNT))();
    Lkv("SD drives", drives); Lnl();
    if (drives == 0u) drives = 0x7u;
    for (i = 0; i < 26 && g_nsnd < MAX_SND; i++) {
        if (!(drives & (1u << (unsigned)i))) continue;
        sd_scan_dir_fsys((char)('A' + i), "SFX", 0);
    }
    Lkv("SD found", g_nsd); Lnl();
}

/* LUT 目录：tmp/jiritsu/luts 下的 .bin 表（原厂 1280B 格式，PC 端 tools/gen_lut_m3.py 生成）。
 * 双源合并：本地 /tmp/jiritsu/luts 的 .bin 先入（索引 0..），SD 卡 LUTS 的 .bin 由
 * sd_scan_luts_fsys 追加（本地恒前，SD 恒后——保证 cfg 序号→本地映射的旧重放仍 fail-closed）。
 * 令牌 g_ltok：本地 = 文件名（旧格式兼容），SD = "sd:<盘符>:<文件名>"。 */
static void scan_luts(void)
{
    unsigned char dbuf[2048] __attribute__((aligned(8)));
    g_nluts = 0;
    g_lnsd = 0;
    int fd = m3_open(LUT_DIR, M3_O_RDONLY);
    if (fd < 0) { Ls("lut dir absent\n"); return; }
    for (int round = 0; round < 4 && g_nluts < MAX_LUT; round++) {
        long n = m3_getdents64(fd, dbuf, sizeof(dbuf));
        if (n <= 0) break;
        long off = 0;
        while (off < n && g_nluts < MAX_LUT) {
            unsigned int reclen = *(unsigned short *)(dbuf + off + 16);
            unsigned char dtype = dbuf[off + 18];
            const char *name = (const char *)(dbuf + off + 19);
            if (dtype == 8u && ends_bin(name) && name[0] != '.' &&
                !(name[0] == 'o' && name[1] == 'r' && name[2] == 'i')) { /* 跳过 originals.bin，与 m3_lut 重放同序 */
                char *dst = g_lnames[g_nluts];
                unsigned long l = slen(name), k = 0;
                for (; k < l && k < 31u; k++) dst[k] = name[k];
                dst[k] = 0;
                {   /* 本地令牌 = 文件名（m3_lut do_apply_name 直读 luts/<名>） */
                    char *tok = g_ltok[g_nluts];
                    unsigned long j = 0;
                    for (; j < l && j < 47u; j++) tok[j] = name[j];
                    tok[j] = 0;
                }
                g_lsd[g_nluts] = 0;
                g_nluts++;
            }
            if (!reclen) break;
            off += reclen;
        }
    }
    m3_close(fd);
    Lkv("luts", g_nluts); Lnl();
}

/* SD LUT 刷新入口：Fsys_GetMountDrives 位掩码 → 逐盘扫 LUTS/（与 sd_scan_sfx_fsys
 * 同款高层 API、同节拍）；SD 段整体重建，重复调用幂等；失败静默跳过（fail-closed）。 */
static void sd_scan_luts_fsys(void)
{
    unsigned int drives = 0u;
    int i;
    if (g_lnsd && g_nluts >= g_lnsd) g_nluts -= g_lnsd;
    g_lnsd = 0;
    if (!sd_fsys_ok()) { Ls("SD lut scan skip (no fsys)\n"); return; }
    drives = ((m3_mount_fn)(g_fsys + FSYS_GET_MOUNT))();
    if (drives == 0u) drives = 0x7u;
    for (i = 0; i < 26 && g_nluts < MAX_LUT; i++) {
        if (!(drives & (1u << (unsigned)i))) continue;
        sd_scan_dir_fsys((char)('A' + i), "LUTS", 1);
    }
    Lkv("SD luts found", g_lnsd); Lnl();
}

static void set_scan_text(unsigned int n, int popup)
{
    /* "已找到 N 个音效(SD M)"（ASCII 数字 + 中文固定串，避免 libc） */
    char *p = g_scan_txt;
    const char *a = popup ? "刷新成功!找到 " : "已找到 ";
    const char *b = " 个音效";
    unsigned int v = n, rev = 0, cnt = 0;
    while (*a) *p++ = *a++;
    if (!v) { *p++ = '0'; }
    else {
        while (v) { rev = rev * 10 + (v % 10); v /= 10; cnt++; }
        while (cnt--) { *p++ = (char)('0' + (rev % 10)); rev /= 10; }
    }
    while (*b) *p++ = *b++;
    if (g_nsd) {
        const char *c = "(SD ";
        v = g_nsd; rev = 0; cnt = 0;
        while (*c) *p++ = *c++;
        while (v) { rev = rev * 10 + (v % 10); v /= 10; cnt++; }
        while (cnt--) { *p++ = (char)('0' + (rev % 10)); rev /= 10; }
        *p++ = ')';
    }
    *p = 0;
    g_scan_len = (unsigned int)(p - g_scan_txt);
    (void)g_scan_len;
}

static void read_cur(void)
{
    char b[56];
    g_sel[6] = 0;
    int fd = m3_open(SND_DIR "/cur.txt", M3_O_RDONLY);
    if (fd < 0) return;
    long n = m3_read(fd, b, 55);
    m3_close(fd);
    if (n <= 0) return;
    b[n] = 0;
    while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) b[--n] = 0;
    if (seq(b, "builtin")) { g_sel[6] = 0; return; }
    for (unsigned int i = 0; i < g_nsnd; i++)
        if (seq(b, g_stok[i])) { g_sel[6] = i + 1u; break; }
    /* 旧格式容错：去掉 .adf 后缀再配一次（历史 cur.txt 可能是裸名） */
    if (g_sel[6] == 0u && n > 4 && ends_adf(b)) {
        b[n - 4] = 0;
        for (unsigned int i = 0; i < g_nsnd; i++) {
            char t[52]; unsigned long l = slen(g_stok[i]), k = 0;
            for (; k < l && k < 47u; k++) t[k] = g_stok[i][k];
            t[k] = 0;
            if (l > 4 && t[l - 4] == '.') t[l - 4] = 0;
            if (seq(b, t)) { g_sel[6] = i + 1u; break; }
        }
    }
}

static void write_cur(unsigned int idx)
{
    char line[56];
    unsigned k = 0;
    if (idx == 0u) {
        const char *s = "builtin\n";
        while (*s) line[k++] = *s++;
    } else if (idx <= g_nsnd) {
        /* SD 条目写令牌 "sd:<盘符>:<文件名>"，本地条目写文件名（旧格式兼容） */
        const char *s = g_stok[idx - 1u];
        while (*s && k < 53u) line[k++] = *s++;
        line[k++] = '\n';
    } else return;
    int fd = m3_open(SND_DIR "/cur.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd < 0) { Ls("cur write fail\n"); return; }
    m3_write(fd, line, k);
    m3_close(fd);
    Ls("cur -> "); for (unsigned i = 0; i < k - 1u; i++) Lc(line[i]); Lnl();
}

/* ---------------- 节点工具 ---------------- */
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
/* 在已复制的属性里改某个 key 的值（如 0xb 页号）；返回 1=改到 */
static int patch_prop(unsigned int *out_props, unsigned int key, unsigned int val)
{
    unsigned int r = out_props[0];
    unsigned int last = out_props[1];
    if (!r || last > 20u) return 0;
    for (unsigned int k = 0; k <= last; k++) {
        if (*(volatile unsigned int *)(r + k * 12u) == key) {
            *(volatile unsigned int *)(r + k * 12u + 8u) = val;
            return 1;
        }
    }
    return 0;
}
/* 选项取值唯一化：key 0xf/0x10 → 选项序号（克隆模板的重复值是"切换失灵"根因，docs/37 §八） */
static void patch_val_recs(unsigned int *recs, unsigned int last, unsigned int val)
{
    for (unsigned int k = 0; k <= last && k < 20u; k++) {
        if (recs[k * 3u] == 0x0fu || recs[k * 3u] == 0x10u) recs[k * 3u + 2u] = val;
    }
}
static void node_copy(unsigned int *dst, unsigned int src)
{
    for (unsigned int w = 0; w < 10u; w++) dst[w] = rd(src + w * 4u);
}

/* ---------------- 行构建 ----------------
 * opt_kind: 0=开/关(原生串) 1=模式标签 2=音量标签 3=动态音效名 4=执行 5=结果+确定
 *           6=LUT 名 7=快门结果+确定 8=比例档 9=遮罩浓度 10=辅助线
 *           11-14=保留 */
static void build_row(unsigned int vptr, unsigned int r, unsigned int o0, unsigned int o1,
                      unsigned int opt_kind, unsigned int proc)
{
    unsigned int nopt = g_nopts[r];
    unsigned int i;
    for (i = 0; i < nopt; i++) {
        unsigned int src = (i == 0u) ? o0 : o1;
        unsigned int spr = rd(src + 0x0cu);
        unsigned int want0 = 0;
        if (!in_seg(spr, 8u)) { Ls(" tpl props unmapped r="); Ld2(r); Lnl(); return; }
        switch (opt_kind) {
        case 0: want0 = (i == 0u) ? STR_ON : STR_OFF; break;
        case 1: want0 = ID_SFXM_BASE + i; break;
        case 2: want0 = ID_VOL_BASE + i; break;
        case 3: want0 = ID_SND_BASE + i; break;
        case 4: want0 = ID_EXEC; break;
        case 5: want0 = (i == 0u) ? ID_SCAN : ID_OK; break;
        case 6: want0 = ID_LUT_BASE + i; break;
        case 7: want0 = (i == 0u) ? ID_CNT : ID_OK; break;
        case 8: want0 = ID_ASP_BASE + i; break;
        case 9: want0 = ID_AST_BASE + i; break;
        case 10: want0 = ID_AGD_BASE + i; break;
        case 11: want0 = ID_BRKN_BASE + i; break;
        case 12: want0 = ID_BRKS_BASE + i; break;
        case 13: want0 = ID_MXPM_BASE + i; break;
        case 14: want0 = ID_MXPN_BASE + i; break;
        default: break;
        }
        node_copy(N_OPT[r][i], src);
        N_OPT[r][i][4] = (unsigned int)&N_ITEM[r][0];
        N_OPT[r][i][5] = 5u;
        N_OPT[r][i][7] = 1u;
        N_OPT[r][i][8] = i + 1u;
        {
            unsigned int n = copy_props(spr, A_R_OPT[r][i], A_P_OPT[r][i], want0, 0u, 0u);
            if (!n) { Ls(" opt props bad r="); Ld2(r); Lnl(); return; }
            patch_val_recs(A_R_OPT[r][i], A_P_OPT[r][i][1], i);   /* val = 选项序号 */
            N_OPT[r][i][3] = (unsigned int)&A_P_OPT[r][i][0];
        }
        A_ITEM_CH[r][i] = (unsigned int)&N_OPT[r][i][0];
    }
    N_ITEM[r][0] = vptr;
    N_ITEM[r][1] = (unsigned int)&A_ITEM_CH[r][0];
    N_ITEM[r][2] = nopt;
    N_ITEM[r][3] = (unsigned int)&A_P_ITEM[r][0];
    N_ITEM[r][4] = (unsigned int)&N_PAGE[r / PAGE_ROWS][0];
    N_ITEM[r][5] = 4u;
    N_ITEM[r][6] = g_sel[r] + 1u;
    /* 行级取值记录 = 当前值（0xf/0x10，与 sync_row_nodes 一致） */
    patch_val_recs(A_R_ITEM[r], A_P_ITEM[r][1], g_sel[r]);
    /* [7]/[8] = 页内 1 基序号（doc 31/24 实证约定；每页 ≤6 行，页内序号 1..6） */
    {
        unsigned int ord = (r % PAGE_ROWS) + 1u;
        N_ITEM[r][7] = ord;
        N_ITEM[r][8] = ord;
    }
    N_ITEM[r][9] = 1u;
    for (i = 0; i < nopt; i++) N_OPT[r][i][9] = (i == g_sel[r]) ? 2u : 1u;
}

/* ---------------- 状态回读（v1.4：仅显示修正，不写值） ----------------
 * 值通道权威 = mgr set（实测全通）+ cfg_sync 显示同步；引擎弹窗的瞬态
 * state（如"SEL r=4 ->0"误吞）不得再污染 g_sel/配置——此处只把行的
 * selected 对齐到引擎 state 供渲染，值不同步。 */
/* 动作行（无持久选中值、不参与 harvest/cfg 同步）：7 试听 / 8 刷新 / 9 恢复 /
 * 11 原厂 / 12 快门次数 */
static int is_action_row(unsigned int r)
{
    return r == 7u || r == 8u || r == 9u || r == 11u || r == 12u || r == 18u || r == 21u;
}
static void harvest(void)
{
    unsigned int r, i;
    for (r = 0; r < NROWS; r++) {          /* 选择行 0..6,10；动作行 7/8/9/11/12 不回读 */
        unsigned int nopt = g_nopts[r];
        int want = -1;
        if (is_action_row(r)) continue;
        for (i = 0; i < nopt && i < MAX_OPTS; i++)
            if (N_OPT[r][i][9] == 2u) { want = (int)i; break; }
        if (want < 0) continue;
        if (N_ITEM[r][6] != (unsigned int)(want + 1)) N_ITEM[r][6] = (unsigned int)(want + 1);
    }
}

/* ---------------- 文本解析 ---------------- */
static const char *lookup(unsigned int id)
{
    if (id == ID_TAB) return "拓展菜单";
    if (id >= ID_T_BASE && id < ID_T_BASE + NROWS) return g_title[id - ID_T_BASE];
    if (id >= ID_G_BASE && id < ID_G_BASE + NROWS) return g_guide[id - ID_G_BASE];
    if (id >= ID_SFXM_BASE && id < ID_SFXM_BASE + 4u) return g_sfxmode_txt[id - ID_SFXM_BASE];
    if (id >= ID_VOL_BASE && id < ID_VOL_BASE + 3u) return g_vol_txt[id - ID_VOL_BASE];
    if (id == ID_EXEC) return "执行";
    if (id == ID_OK) return "确定";
    if (id == ID_SCAN) return g_scan_txt;
    if (id == ID_CNT) return g_cnt_txt;
    if (id >= ID_SND_BASE && id < ID_SND_BASE + MAX_OPTS) {
        unsigned int i = id - ID_SND_BASE;
        if (i == 0u) return "内置测试音";
        if (i - 1u < g_nsnd) return g_snames[i - 1u];
        return "—";
    }
    if (id >= ID_LUT_BASE && id < ID_LUT_BASE + MAX_OPTS) {
        unsigned int i = id - ID_LUT_BASE;
        if (i == 0u) return "关闭";
        if (i - 1u < g_nluts) return g_lnames[i - 1u];
        return "—";
    }
    if (id >= ID_ASP_BASE && id < ID_ASP_BASE + 13u) return g_asp_txt[id - ID_ASP_BASE];
    if (id >= ID_AST_BASE && id < ID_AST_BASE + 4u) return g_ast_txt[id - ID_AST_BASE];
    if (id >= ID_AGD_BASE && id < ID_AGD_BASE + 3u) return g_agd_txt[id - ID_AGD_BASE];
    if (id >= ID_BRKN_BASE && id < ID_BRKN_BASE + 5u) return g_brkn_txt[id - ID_BRKN_BASE];
    if (id >= ID_BRKS_BASE && id < ID_BRKS_BASE + 3u) return g_brks_txt[id - ID_BRKS_BASE];
    if (id >= ID_MXPM_BASE && id < ID_MXPM_BASE + 3u) return g_mxm_txt[id - ID_MXPM_BASE];
    if (id >= ID_MXPN_BASE && id < ID_MXPN_BASE + 5u) return g_mxn_txt[id - ID_MXPN_BASE];
    return 0;
}

/* ---------------- 动作行 ---------------- */
static void do_audition(void)
{
    const char *cmd = "P\n";
    int fd = m3_open(SFX_CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, cmd, 2); m3_close(fd); }
    Ls("ACT audition\n");
}
static void do_rescan(void)
{
    scan_sounds();
    sd_scan_sfx_fsys();   /* SD SFX/：Fsys_FindFirst/FindNext 高层扫描（内部自锁，
                           * 不碰 PrFILE 底层——PrFILE 手动锁是死锁根因）。同步安全。 */
    if (g_sel[6] > g_nsnd) { g_sel[6] = 0; write_cur(0); }
    read_cur();
    set_scan_text(g_nsnd, 1);
    Ls("ACT rescan\n");
}

/* 快门次数查询：读 m3_pbfocus 缓存（8B：'S','H','T','C' + u32 LE count），
 * 格式化到 g_cnt_txt 供结果弹窗；缓存缺失/校验失败 → 提示文本（fail-closed）。 */
static void do_shutter_query(void)
{
    char b[16];
    unsigned int cnt = 0;
    int ok = 0;
    int fd = m3_open(SHUTTER_CACHE, M3_O_RDONLY);
    if (fd >= 0) {
        long n = m3_read(fd, b, 8);
        m3_close(fd);
        if (n >= 8 &&
            b[0] == 'S' && b[1] == 'H' && b[2] == 'T' && b[3] == 'C') {
            cnt = (unsigned int)(unsigned char)b[4] |
                  ((unsigned int)(unsigned char)b[5] << 8) |
                  ((unsigned int)(unsigned char)b[6] << 16) |
                  ((unsigned int)(unsigned char)b[7] << 24);
            ok = 1;
        }
    }
    char *p = g_cnt_txt;
    if (!ok) {
        const char *s = "暂无快门数据";
        while (*s) *p++ = *s++;
        *p = 0;
    } else {
        const char *a = "快门次数: ";
        unsigned int v = cnt, rev = 0, d = 0;
        while (*a) *p++ = *a++;
        if (!v) { *p++ = '0'; }
        else {
            while (v) { rev = rev * 10 + (v % 10); v /= 10; d++; }
            while (d--) { *p++ = (char)('0' + (rev % 10)); rev /= 10; }
        }
        *p = 0;
    }
    Ls("ACT shutter-query ok="); Ld2((unsigned)ok); Lkv(" cnt", cnt); Lnl();
}
static void write_lut_cmd(char op, const char *name);   /* 定义在 mgr 区块 */

/* ---------------- 对焦包围 / 多重曝光 文件接口（m3_bracket/m3_multiexp 消费，零符号耦合） ----------------
 * 值变化 → 读-改-写插件 cfg 的 [4]/[5]（张数/模式、步长/张数），键码/flags 等
 * 其它字节保留（键码由 m3_afprobe 实测后 shell 预置，菜单不触碰）；
 * 执行行 → 写 cmd 文件首字节（与 sfx_cmd.txt 试听同构）。 */
#define BRK_CFG_PATH  "/tmp/jiritsu/m3brk.cfg"
#define BRK_CMD_PATH  "/tmp/jiritsu/m3brk_cmd.txt"
#define MXP_CFG_PATH  "/tmp/jiritsu/m3mxp.cfg"
#define MXP_CMD_PATH  "/tmp/jiritsu/m3mxp_cmd.txt"

static void write_brk_cfg(void)
{
    unsigned char b[12];
    int i, fd;
    long n = -1;
    for (i = 0; i < 12; i++) b[i] = 0;
    fd = m3_open(BRK_CFG_PATH, M3_O_RDONLY);
    if (fd >= 0) { n = m3_read(fd, b, 12); m3_close(fd); }
    if (n < 12 || b[0] != 'B' || b[1] != 'R' || b[2] != 'K' || b[3] != '1') {
        for (i = 0; i < 12; i++) b[i] = 0;
        b[0] = 'B'; b[1] = 'R'; b[2] = 'K'; b[3] = '1';
        b[6] = 1u;   /* flags bit0=无AF试拍：AF 槽（brk.cfg）未校准前先保时序（fail-closed） */
    }
    b[4] = (unsigned char)g_brk_counts[g_sel[16] % 5u];
    b[5] = (unsigned char)(g_sel[17] % 3u);
    fd = m3_open(BRK_CFG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, b, 12); m3_close(fd); }
    Ls("brk cfg"); Lkv(" n", b[4]); Lkv(" step", b[5]); Lnl();
}
static void write_mxp_cfg(void)
{
    unsigned char b[12];
    int i, fd;
    long n = -1;
    for (i = 0; i < 12; i++) b[i] = 0;
    fd = m3_open(MXP_CFG_PATH, M3_O_RDONLY);
    if (fd >= 0) { n = m3_read(fd, b, 12); m3_close(fd); }
    if (n < 12 || b[0] != 'M' || b[1] != 'X' || b[2] != 'P' || b[3] != '1') {
        for (i = 0; i < 12; i++) b[i] = 0;
        b[0] = 'M'; b[1] = 'X'; b[2] = 'P'; b[3] = '1';
        b[6] = 0u;   /* 后端 0=FB（实时帧） */
        b[7] = 6u;   /* flags bit1=取景叠加预览 + bit2=落盘 m3mxp_out.bin */
    }
    b[4] = (unsigned char)(g_sel[19] % 3u);
    b[5] = (unsigned char)g_mxp_counts[g_sel[20] % 5u];
    fd = m3_open(MXP_CFG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, b, 12); m3_close(fd); }
    Ls("mxp cfg"); Lkv(" mode", b[4]); Lkv(" n", b[5]); Lnl();
}
static void do_bracket_run(void)
{
    int fd;
    write_brk_cfg();
    fd = m3_open(BRK_CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, "B", 1); m3_close(fd); }
    Ls("ACT bracket-run\n");
}
static void do_multiexp_run(void)
{
    int fd;
    
    fd = m3_open(MXP_CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, "M", 1); m3_close(fd); }
    Ls("ACT multiexp-run\n");
}

static void do_reset(void)
{
    unsigned int r, i;
    g_sel[0] = 1u; g_sel[1] = 1u; g_sel[2] = 1u; g_sel[3] = 1u;
    g_sel[4] = 0u; g_sel[5] = 1u; g_sel[6] = 0u;
    g_sel[10] = 0u;
    g_sel[13] = 0u; g_sel[14] = 1u; g_sel[15] = 1u;
    g_sel[16] = 0u; g_sel[17] = 1u; g_sel[19] = 0u; g_sel[20] = 0u;
    write_lut_cmd('R', 0);   /* LUT 关闭（= 恢复原厂色彩表） */
    write_brk_cfg();
    
    for (r = 0; r < NROWS; r++) {
        unsigned int nopt = g_nopts[r];
        if (is_action_row(r)) continue;
        N_ITEM[r][6] = g_sel[r] + 1u;
        for (i = 0; i < nopt && i < MAX_OPTS; i++)
            N_OPT[r][i][9] = (i == g_sel[r]) ? 2u : 1u;
    }
    write_cur(0);
    cfg_from_sel();
    m3_cfg_save(&g_cfg);
    apply_ev();
    Ls("ACT reset-all\n");
}

/* ---------------- CmnViewProcessDataMgr 托管（A7R3 原方案；反汇编实证见 docs/37 §八） ----------------
 * 引擎按 proc id 经 mgr 取/存值；原厂分发器只认 proc ≤ 0x269，自定义 proc 的
 * getValue 恒 0（选项归零根因）、set/exec 落空（切换/执行失灵根因）。
 * 单例对象就在 vu2+0xa61c18（word[0]=vptr=0x15808720，vptr[0]=D1 0x2f2691）。
 * 换 vptr → 28 字副本（virtfn[0] 起），替换 get/set/exec/isGrayout/isDisable。 */
#define MGR_GUARD_OFF   0xa61c14u
#define MGR_INST_OFF    0xa61c18u
#define MGR_VT_OFF      0x87f720u   /* vptr 值 = virtfn[0]；表基址 = -8（2 头字） */
#define MGR_SLOT_GET    (2 + 3)     /* vptr+0x0c */
#define MGR_SLOT_GRAY1  (2 + 9)     /* vptr+0x24 */
#define MGR_SLOT_GRAY2  (2 + 11)    /* vptr+0x2c */
#define MGR_SLOT_DIS1   (2 + 13)    /* vptr+0x34 */
#define MGR_SLOT_DIS2   (2 + 14)    /* vptr+0x38 */
#define MGR_SLOT_SET    (2 + 17)    /* vptr+0x44 */
#define MGR_SLOT_EXEC   (2 + 21)    /* vptr+0x54 */

static unsigned int g_mgr_vt[28];
static int g_mgr_ok = 0;

typedef int (*mgr_get_fn)(void *, unsigned, unsigned *);
typedef int (*mgr_set_fn)(void *, unsigned, unsigned);
typedef int (*mgr_exec_fn)(void *, unsigned);
static mgr_get_fn g_real_get;
static mgr_set_fn g_real_set;
static mgr_exec_fn g_real_exec;

static int row_for_proc(unsigned int proc)
{
    switch (proc) {
    case 0x7f01u: return 0;
    case 0x7f02u: return 1;
    case 0x7f03u: return 2;
    case 0x7f0au: return 3;
    case 0x7f04u: return 4;
    case 0x7f05u: return 5;
    case 0x7f07u: return 6;
    case 0x7f0bu: return 10;
    case 0x7f0eu: return 13;
    case 0x7f0fu: return 14;
    case 0x7f10u: return 15;
    default: return -1;
    }
}

/* LUT 命令通道（m3_lut 插件消费）："L <令牌>" = 应用（本地=luts/<名> 或 SD="sd:<盘符>:<名>"），
 * "R" = 恢复原厂。令牌可能到 47 字（SD），缓冲放大到 64。 */
static void write_lut_cmd(char op, const char *name)
{
    char line[64];
    unsigned k = 0;
    line[k++] = op;
    if (op == 'L' && name) {
        line[k++] = ' ';
        while (*name && k < 60u) line[k++] = *name++;
    }
    line[k++] = '\n';
    int fd = m3_open(LUT_CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, line, k); m3_close(fd); }
    Ls("LUT cmd "); Lc(op); Lnl();
}

static void sync_row_nodes(unsigned int r)
{
    unsigned int nopt = g_nopts[r], i;
    N_ITEM[r][6] = g_sel[r] + 1u;
    for (i = 0; i < nopt && i < MAX_OPTS; i++)
        N_OPT[r][i][9] = (i == g_sel[r]) ? 2u : 1u;
    /* 行级取值记录也同步（0xf/0x10 = 当前值；覆盖"引擎读行级值"的取值来源） */
    patch_val_recs(A_R_ITEM[r], A_P_ITEM[r][1], g_sel[r]);
}

static int mgr_get_hook(void *self, unsigned proc, unsigned *out)
{
    int r = row_for_proc(proc);
    if (r < 0) return g_real_get ? g_real_get(self, proc, out) : 0;
    if (out) *out = g_sel[r];      /* 选项 val 已唯一化为序号，直接回 0 基序号 */
    return 0;
}

static int mgr_set_hook(void *self, unsigned proc, unsigned val)
{
    int r = row_for_proc(proc);
    unsigned int nopt;
    if (r < 0) return g_real_set ? g_real_set(self, proc, val) : 0;
    nopt = g_nopts[r];
    if (nopt == 0u) return 0;
    if (val >= nopt) val = nopt - 1u;
    if (r == 6u && val > g_nsnd) val = g_nsnd;   /* 空槽不可选（isDisableVal 双保险） */
    if (r == 10u && val > g_nluts) val = g_nluts; /* LUT 空槽不可选 */
    if (g_sel[r] != val) {
        g_sel[r] = val;
        sync_row_nodes(r);
        if (r == 6u) write_cur(val);
        if (r == 10u) {
            /* 写令牌 g_ltok（本地=文件名 / SD="sd:<盘符>:<文件名>"），m3_lut 据此按需读取 */
            if (val == 0u) write_lut_cmd('R', 0);
            else if (val - 1u < g_nluts) write_lut_cmd('L', g_ltok[val - 1u]);
        }
        
        
        cfg_from_sel();
        m3_cfg_save(&g_cfg);
        if (r == 0u) apply_ev();
        Ls("MGR set r="); Ld2((unsigned)r); Ls(" ->"); Ld2(val); Lnl();
    }
    return 0;
}

static int mgr_exec_hook(void *self, unsigned proc)
{
    if (proc == 0x7f06u) { do_audition(); return 0; }
    if (proc == 0x7f08u) { do_rescan(); return 0; }
    if (proc == 0x7f09u) { do_reset(); return 0; }
    if (proc == 0x7f0cu) { write_lut_cmd('R', 0); return 0; }
    if (proc == 0x7f0du) { do_shutter_query(); return 0; }
    
    
    return g_real_exec ? g_real_exec(self, proc) : 0;
}

static int mgr_gray_hook(void *self, unsigned proc) { (void)proc; return 0; }
static int mgr_gray2_hook(void *self, unsigned proc, unsigned val) { (void)proc; (void)val; return 0; }
static int mgr_dis_hook(void *self, unsigned proc) { (void)proc; return 0; }
static int mgr_dis2_hook(void *self, unsigned proc, unsigned val)
{
    /* isDisableVal：音效行（0x7f07）/LUT 行（0x7f0b）空槽隐藏（A7R3 同语义）。
     * val = 选项序号（音效 0=内置，1..g_nsnd；LUT 0=关闭，1..g_nluts；越界=空槽 → 引擎不画）。
     * 静态槽表恒建满 MAX_OPTS，SD 异步扫描晚到的条目靠这里动态放行显示（回调不重建节点）。 */
    if (proc == 0x7f07u && val > g_nsnd) return 1;
    if (proc == 0x7f0bu && val > g_nluts) return 1;
    return 0;
}

static int mgr_install(void)
{
    unsigned int vptr, i;
    unsigned char guard;
    if (!in_seg(g_vu2 + MGR_INST_OFF, 4u)) { Ls("MGR inst unmap\n"); return 0; }
    guard = *(volatile unsigned char *)(g_vu2 + MGR_GUARD_OFF);
    if (!(guard & 1u)) { Ls("MGR guard!=1\n"); return 0; }
    vptr = rd(g_vu2 + MGR_INST_OFF);          /* 对象 word[0] 即 vptr，勿再解引用 */
    if (vptr != g_vu2 + MGR_VT_OFF) {
        Ls("MGR vptr mismatch"); Lkh(" cur", vptr); Lkh(" want", g_vu2 + MGR_VT_OFF); Lnl();
        return 0;
    }
    if (!in_seg(vptr - 8u, 30u * 4u)) { Ls("MGR vt unmap\n"); return 0; }
    /* 28 字 = 2 头字（offset-to-top / RTTI）+ 26 槽（A7R3 同款；保住 vptr[-1] 可读） */
    for (i = 0; i < 28u; i++) g_mgr_vt[i] = rd(vptr - 8u + i * 4u);
    g_real_get  = (mgr_get_fn)g_mgr_vt[MGR_SLOT_GET];
    g_real_set  = (mgr_set_fn)g_mgr_vt[MGR_SLOT_SET];
    g_real_exec = (mgr_exec_fn)g_mgr_vt[MGR_SLOT_EXEC];
    g_mgr_vt[MGR_SLOT_GET]   = (unsigned int)&mgr_get_hook;
    g_mgr_vt[MGR_SLOT_SET]   = (unsigned int)&mgr_set_hook;
    g_mgr_vt[MGR_SLOT_EXEC]  = (unsigned int)&mgr_exec_hook;
    g_mgr_vt[MGR_SLOT_GRAY1] = (unsigned int)&mgr_gray_hook;
    g_mgr_vt[MGR_SLOT_GRAY2] = (unsigned int)&mgr_gray2_hook;
    g_mgr_vt[MGR_SLOT_DIS1]  = (unsigned int)&mgr_dis_hook;
    g_mgr_vt[MGR_SLOT_DIS2]  = (unsigned int)&mgr_dis2_hook;
    wr32(g_vu2 + MGR_INST_OFF, (unsigned int)&g_mgr_vt[2]);   /* vptr → 副本 virtfn[0] */
    g_mgr_ok = 1;
    Ls("MGR installed\n");
    return 1;
}

static int popup_hook(void *self, void *openinfo, unsigned int node)
{
    if (g_logs < 24u) {
        g_logs++;
        Ls("POPUP node="); Lh2(node); Lkv(" r7", node == (unsigned int)&N_ITEM[7][0]);
        Lkv(" r8", node == (unsigned int)&N_ITEM[8][0]);
        Lkv(" r9", node == (unsigned int)&N_ITEM[9][0]); Lnl();
    }
    if (node == (unsigned int)&N_ITEM[7][0]) { do_audition(); return 0; }
    if (node == (unsigned int)&N_ITEM[9][0]) { do_reset(); return 0; }
    if (node == (unsigned int)&N_ITEM[11][0]) { write_lut_cmd('R', 0); Ls("ACT lut-restore\n"); return 0; }
    if (node == (unsigned int)&N_ITEM[8][0]) {
        do_rescan();      /* 先重扫，再放行原生弹窗显示结果 */
    }
    if (node == (unsigned int)&N_ITEM[12][0]) {
        do_shutter_query();   /* 先读缓存计数，再放行原生弹窗显示结果 */
    }
    
    
    return g_real_popup ? g_real_popup(self, openinfo, node) : 0;
}

/* 文本公共逻辑：is_spr=1 走 TextSprite 通道，否则 GEN_Label 通道 */
static void text_common(void *sprite, unsigned id, int is_spr)
{
    const char *cs = lookup(id);
    harvest();
    if (!cs && id >= 0x7f010000u && id < 0x7f010400u) {
        if (g_txtmiss < 24u) {
            g_txtmiss++;
            Ls("TXT miss id="); Lh2(id); Lkv(" spr", (unsigned int)is_spr); Lnl();
        }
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

/* JUMP_SLOT 安装：现值必须是 真身|1（已解析）或模块 PLT 桩（未解析），否则 fail-closed */
static int hook_slot(unsigned int slot, unsigned int real, void *fn,
                     unsigned int plt_lo, unsigned int plt_hi, const char *name)
{
    unsigned int cur;
    if (!in_seg(slot, 4u) || !in_w(slot, 4u)) { Ls("slot unmap "); Ls(name); Lnl(); return 0; }
    cur = rd(slot);
    /* 双方都清 Thumb 位再比（符号值可能自带位）；未解析 PLT 桩也接受 */
    if ((cur & ~1u) != (real & ~1u) && !(cur >= plt_lo && cur < plt_hi)) {
        Ls("slot identity fail "); Ls(name); Lkh(" cur", cur); Lkh(" want", real); Lnl();
        return 0;
    }
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)fn);
    Ls("hook ok "); Ls(name); Lkh(" was", cur); Lnl();
    return 1;
}

__attribute__((visibility("default")))
int m3_tab7d_marker(void) { return 0x4d330183; }

/* ---------------- rcv 链节拍：持久化 + 显示同步 ---------------- */
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static volatile unsigned int g_ticks = 0;
static volatile unsigned int g_remounts = 0;

static void full_install(void);
static void sync_row_nodes(unsigned int r);   /* 定义在 mgr 区块 */

/* 配置 → 显示状态同步（行 selected + 选项 state + 值记录） */
static void cfg_sync(void)
{
    unsigned int r;
    if (!m3_cfg_load(&g_cfg)) return;
    sel_from_cfg();
    for (r = 0; r < NROWS; r++) {
        if (is_action_row(r)) continue;
        sync_row_nodes(r);
    }
}

static void persist_check(void)
{
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int cnt = rd(root + 8u);
    if (cnt != 7u) {
        g_remounts++;
        Ls("PERSIST remount"); Lkv(" n", g_remounts); Lkv(" cnt", cnt); Lnl();
        full_install();
    }
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    g_ticks++;
    if ((g_ticks & 127u) == 1u) { persist_check(); cfg_sync(); }
    /* SD 音效异步扫描：非 UI 线程（rcv 消息循环）执行阻塞 IO，
     * 每 1024 tick 扫一次（约几分钟），启动 100 tick 后才开始（等系统稳定） */
    if (g_ticks > 100u && (g_ticks & 1023u) == 5u) {
        static int sd_scanned = 0;
        if (!sd_scanned) {
            sd_scanned = 1;
            sd_scan_sfx_fsys();   /* SD SFX/ 首扫（Fsys 高层自锁，非 UI 线程双保险） */
            sd_scan_luts_fsys();  /* SD LUTS/ 的 .bin 同节拍（本地恒前，SD 追加） */
            Ls("SD async scan done\n");
        }
    }
    return rc;
}

static void install_rcv_chain(void)
{
    unsigned int slot = g_obj + 0x0126d3e4u;   /* osal_rcv_msg_tmo GOT */
    if (!in_seg(slot, 4u)) { Ls("rcv slot unmap\n"); return; }
    {
        unsigned int cur = rd(slot);
        g_next_rcv = (int (*)(unsigned int, void **, int))cur;
        mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
        wr32(slot, (unsigned int)&rcv_chain);
        Ls("rcv chain on\n");
    }
}

static void full_install(void)
{
    unsigned int vptr, o0, o1, item0, page0, cat0, ch, cnt, root;
    unsigned int p, r;
    ensure_log();
    Ls("m3_tab7d: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("no base\n"); return; }
    parse_maps();
    /* 真身直址（Thumb 位已含于符号值），不经槽调用 */
    g_real_lbl = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SETTEXT);
    g_direct_lbl = (void (*)(void *, const char *))(g_obj + LIBOBJ_SETTEXT_DIRECT);
    g_real_spr = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SPR_SETSTR);
    g_direct_spr = (void (*)(void *, const char *))(g_obj + LIBOBJ_SPR_DIRECT);

    /* 配置与行状态 */
    if (!m3_cfg_load(&g_cfg)) Ls("cfg default\n");
    sel_from_cfg();
    scan_sounds();
    /* sd_scan_sfx_fsys()/sd_scan_luts_fsys()：SD 首扫移至 rcv 节拍（等系统稳定），
     * 刷新行（do_rescan）同步重扫——Fsys 高层 API 内部自锁，无 PrFILE 死锁风险 */
    scan_luts();
    read_cur();
    set_scan_text(g_nsnd, 0);
    g_nopts[6] = MAX_OPTS;                 /* 恒建满槽 17（内置 1 + 音效 16）；空槽由 mgr_dis2 隐藏
                                          * （A7R3 "静态槽表 + isDisableVal 空槽隐藏" 同款，
                                          *   避免回调里重建节点——doc 31 红线） */
    if (g_nopts[6] > MAX_OPTS) g_nopts[6] = MAX_OPTS;
    g_nopts[10] = MAX_OPTS;                /* 恒建满槽 17（关闭 1 + LUT 16）；空槽由 mgr_dis2 隐藏，
                                           * SD 异步扫描晚到条目动态放行（同第 6 行音效款，回调不重建节点） */
    if (g_nopts[10] > MAX_OPTS) g_nopts[10] = MAX_OPTS;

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

    /* 10 行 */
    for (r = 0; r < NROWS; r++) {
        unsigned int opt_kind;
        unsigned int proc = 0x7f01u;
        switch (r) {
        case 0: proc = 0x7f01u; opt_kind = 0; break;
        case 1: proc = 0x7f02u; opt_kind = 0; break;
        case 2: proc = 0x7f03u; opt_kind = 0; break;
        case 3: proc = 0x7f0au; opt_kind = 0; break;
        case 4: proc = 0x7f04u; opt_kind = 1; break;
        case 5: proc = 0x7f05u; opt_kind = 2; break;
        case 6: proc = 0x7f07u; opt_kind = 3; break;
        case 7: proc = 0x7f06u; opt_kind = 4; break;
        case 8: proc = 0x7f08u; opt_kind = 5; break;
        case 9: proc = 0x7f09u; opt_kind = 4; break;
        case 10: proc = 0x7f0bu; opt_kind = 6; break;
        case 12: proc = 0x7f0du; opt_kind = 7; break;
        case 13: proc = 0x7f0eu; opt_kind = 8; break;
        case 14: proc = 0x7f0fu; opt_kind = 9; break;
        case 15: proc = 0x7f10u; opt_kind = 10; break;
        default: proc = 0x7f0cu; opt_kind = 4; break;
        }
        {
            unsigned int n = copy_props(rd(item0 + 0x0cu), A_R_ITEM[r], A_P_ITEM[r],
                                        ID_T_BASE + r, ID_G_BASE + r, proc);
            if (!n) { Ls("item props bad r="); Ld2(r); Lnl(); return; }
            N_ITEM[r][3] = (unsigned int)&A_P_ITEM[r][0];
        }
        build_row(vptr, r, o0, o1, opt_kind, proc);
        A_PAGE_CH[r / PAGE_ROWS][r % PAGE_ROWS] = (unsigned int)&N_ITEM[r][0];
    }

    /* 四页（6+6+6+4） */
    for (p = 0; p < NPAGES; p++) {
        unsigned int nrows = ((p + 1u) * PAGE_ROWS <= NROWS) ? PAGE_ROWS : (NROWS - p * PAGE_ROWS);
        unsigned int n = copy_props(rd(page0 + 0x0cu), A_R_PAGE[p], A_P_PAGE[p], ID_TAB, 0u, 0u);
        if (!n) { Ls("page props bad\n"); return; }
        patch_prop(A_P_PAGE[p], 0x0bu, p + 1u);      /* 页号 */
        node_copy(N_PAGE[p], page0);
        N_PAGE[p][1] = (unsigned int)&A_PAGE_CH[p][0];
        N_PAGE[p][2] = nrows;
        N_PAGE[p][3] = (unsigned int)&A_P_PAGE[p][0];
        N_PAGE[p][4] = (unsigned int)&N_TAB[0];
        N_PAGE[p][5] = 3u;
        N_PAGE[p][6] = 1u; N_PAGE[p][7] = p + 1u; N_PAGE[p][8] = p + 1u; N_PAGE[p][9] = 1u;
    }

    /* 大类 */
    node_copy(N_TAB, cat0);
    A_TAB_CH[0] = (unsigned int)&N_PAGE[0][0];
    A_TAB_CH[1] = (unsigned int)&N_PAGE[1][0];
    A_TAB_CH[2] = (unsigned int)&N_PAGE[2][0];
    A_TAB_CH[3] = (unsigned int)&N_PAGE[3][0];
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

    /* 钩子：文本 ×3（GEN_Label 双 GOT + TextSprite::setString）+ openMenuPopup（立即装） */
    hook_slot(g_vu2 + TEXT_GOT, g_obj + LIBOBJ_SETTEXT, (void *)&settext_hook,
              g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_vu2");
    hook_slot(g_obj + LIBOBJ_TEXT_GOT, g_obj + LIBOBJ_SETTEXT, (void *)&settext_hook,
              g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_obj");
    hook_slot(g_obj + LIBOBJ_SPR_GOT, g_obj + LIBOBJ_SPR_SETSTR, (void *)&setstr_hook,
              g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_sprite");
    {
        /* act3 真机验证路线：槽值身份校验后立即替换，真身直址调用（避开惰性绑定） */
        unsigned int slot = g_vu2 + POPUP_GOT;
        if (hook_slot(slot, g_vu2 + POPUP_REAL, (void *)&popup_hook,
                      g_vu2 + VU2_PLT_LO, g_vu2 + VU2_PLT_HI, "openMenuPopup")) {
            g_real_popup = (int (*)(void *, void *, unsigned int))(g_vu2 + POPUP_REAL);
            g_popup_hooked = 1;
        }
    }
    {
        unsigned int s = g_vu2 + KEYB_GOT;
        if (in_seg(s, 4u)) g_key_inh = (void (*)(int, int))rd(s);
    }
    apply_ev();
    mgr_install();   /* 自定义 proc 的取/存/执行托管（A7R3 正解） */
    
    

    for (unsigned int i = 0; i < 6u; i++) A_ROOT_CH[i] = rd(ch + i * 4u);
    A_ROOT_CH[6] = (unsigned int)&N_TAB[0];
    wr32(root + 4u, (unsigned int)&A_ROOT_CH[0]);
    wr32(root + 8u, 7u);
    Ls("mounted tab7d (3 pages / 16 rows)\nctor done\n");
}

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tab7d v1.6: enter\n");   /* v1.5: SD 扫描/读取改 Fsys 高层 API，目录 SFX/（8.3）
                                     * v1.6: +构图 3 行 +对焦包围/多重曝光 6 行（22 项 4 页） */
    full_install();
    install_rcv_chain();
    cfg_sync();
    Ls("treemgr ready\n");
}
