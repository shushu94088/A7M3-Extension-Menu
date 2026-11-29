/* m3_textfix.c - 文本路径补丁（临时会话补丁，与 m3_tab7d v1.1 二选一）
 *
 * 背景（docs/37 §八）：行标题走 vu2 的 GEN_Label::setText（tab7d 已钩），
 * 但弹窗选项标签走 libObj 内部 GEN_Label::setText / TextSprite::setString(uint)
 * —— 未钩 → 合成 ID 解析失败 → 弹窗“没有数据”、选中无法回写。
 * 本插件只补钩这两个 GOT（不碰菜单树、不与已注入 tab7d 冲突），
 * 并按 proc-id 拦截执行行（0x7f06 试听 / 0x7f08 刷新 / 0x7f09 恢复默认）。
 *
 * A7R3 参考：a7r3_native_tab7.c 的 TextSprite::SetString(res) 钩子（docs/34 §0）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_cfg.h"

#define LIBOBJ_TEXT_GOT   0x126d254u /* GEN_Label::setText（libObj 内部） */
#define LIBOBJ_SPR_GOT    0x126b544u /* TextSprite::setString(uint) */
#define LIBOBJ_SETTEXT        0x10dcc5u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define LIBOBJ_SPR_SETSTR     0x5f5311u
#define LIBOBJ_SPR_DIRECT     0x5f54a9u
#define POPUP_GOT     0x8e4d88u
#define POPUP_REAL    0x54fefdu
#define VU2_PLT_LO    0x157824u
#define VU2_PLT_HI    0x15fbb4u
#define OBJ_PLT_LO    0x0ffc24u
#define OBJ_PLT_HI    0x107a0cu

#define ID_TAB        0x7f010020u
#define ID_T_BASE     0x7f010001u
#define ID_G_BASE     0x7f010011u
#define ID_SFXM_BASE  0x7f010031u
#define ID_VOL_BASE   0x7f010041u
#define ID_EXEC       0x7f010051u
#define ID_OK         0x7f010052u
#define ID_SCAN       0x7f010061u
#define ID_SND_BASE   0x7f010100u
#define MAX_SND       16u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_vu2 = 0;

static void (*g_real_lbl)(void *, unsigned) = 0;
static void (*g_direct_lbl)(void *, const char *) = 0;
static void (*g_real_spr)(void *, unsigned) = 0;
static void (*g_direct_spr)(void *, const char *) = 0;
static int (*g_real_popup)(void *, void *, unsigned) = 0;

static char g_snames[MAX_SND][32];
static unsigned int g_nsnd = 0;
static char g_scan_txt[40];

static const char *g_title[10] = {
    "屏蔽曝光补偿波轮", "水平仪与直方图同显", "相册显示焦点位置", "菜单触摸控制",
    "快门自定义音效", "快门音效音量", "选择快门音效", "试听当前快门音效",
    "刷新SD卡音效列表", "恢复全部默认设置"
};
static const char *g_guide[10] = {
    "将曝光补偿拨盘输入固定为0防误触", "电子水平仪模式下同步显示实时直方图",
    "回放照片时叠加标注对焦点位置", "支持触摸操作菜单大类翻页与弹窗",
    "设置自定义快门音的触发模式", "调节自定义快门音播放音量",
    "选择内置或内存卡中的快门音效", "立即试听当前选择的快门音效",
    "重新扫描音效目录并显示结果", "将所有增强开关与音效恢复默认"
};
static const char *g_sfxmode_txt[4] = { "关闭", "机械快门启用", "电子快门启用", "均启用" };
static const char *g_vol_txt[3] = { "低", "中", "高" };

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7fix.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        if (p + 3 < le && mbuf[p] == ' ') w = (mbuf[p + 2] == 'w');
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
static void wr32(unsigned int a, unsigned int v)
{
    *(volatile unsigned int *)a = v;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

/* ---------------- 音效目录（与 tab7d 同源扫描） ---------------- */
static int ends_ext(const char *n, char a, char b, char c)
{
    unsigned long l = slen(n);
    return l > 4 && n[l - 4] == '.' &&
           (n[l - 3] | 0x20) == a && (n[l - 2] | 0x20) == b && (n[l - 1] | 0x20) == c;
}
static int ends_adf(const char *n) { return ends_ext(n, 'a', 'd', 'f'); }
static int ends_wav(const char *n) { return ends_ext(n, 'w', 'a', 'v'); }
static void scan_sounds(void)
{
    unsigned char dbuf[2048] __attribute__((aligned(8)));
    g_nsnd = 0;
    int fd = m3_open("/tmp/jiritsu/sounds", M3_O_RDONLY);
    if (fd < 0) return;
    for (int round = 0; round < 6 && g_nsnd < MAX_SND; round++) {
        long n = m3_getdents64(fd, dbuf, sizeof(dbuf));
        if (n <= 0) break;
        long off = 0;
        while (off < n && g_nsnd < MAX_SND) {
            unsigned int reclen = *(unsigned short *)(dbuf + off + 16);
            unsigned char dtype = dbuf[off + 18];
            const char *name = (const char *)(dbuf + off + 19);
            if (dtype == 8u && (ends_adf(name) || ends_wav(name)) && name[0] != '.') {
                char *dst = g_snames[g_nsnd];
                unsigned long l = slen(name), k = 0;
                for (; k < l && k < 31u; k++) dst[k] = name[k];
                dst[k] = 0;
                g_nsnd++;
            }
            if (!reclen) break;
            off += reclen;
        }
    }
    m3_close(fd);
    Lkv("scan snds", g_nsnd); Lnl();
}
static void set_scan_text(void)
{
    char *p = g_scan_txt;
    const char *a = "已找到 ";
    const char *b = " 个音效";
    unsigned int v = g_nsnd, rev = 0, cnt = 0;
    while (*a) *p++ = *a++;
    if (!v) { *p++ = '0'; }
    else {
        while (v) { rev = rev * 10 + (v % 10); v /= 10; cnt++; }
        while (cnt--) { *p++ = (char)('0' + (rev % 10)); rev /= 10; }
    }
    while (*b) *p++ = *b++;
    *p = 0;
}

static const char *lookup(unsigned int id)
{
    if (id == ID_TAB) return "拓展菜单";
    if (id >= ID_T_BASE && id < ID_T_BASE + 10u) return g_title[id - ID_T_BASE];
    if (id >= ID_G_BASE && id < ID_G_BASE + 10u) return g_guide[id - ID_G_BASE];
    if (id >= ID_SFXM_BASE && id < ID_SFXM_BASE + 4u) return g_sfxmode_txt[id - ID_SFXM_BASE];
    if (id >= ID_VOL_BASE && id < ID_VOL_BASE + 3u) return g_vol_txt[id - ID_VOL_BASE];
    if (id == ID_EXEC) return "执行";
    if (id == ID_OK) return "确定";
    if (id == ID_SCAN) return g_scan_txt;
    if (id >= ID_SND_BASE && id < ID_SND_BASE + 17u) {
        unsigned int i = id - ID_SND_BASE;
        if (i == 0u) return "内置测试音";
        if (i - 1u < g_nsnd) return g_snames[i - 1u];
        return "—";
    }
    return 0;
}

/* ---------------- 文本钩子 ---------------- */
static unsigned int g_txtmiss = 0;
static void text_common(void *sprite, unsigned id, int is_spr)
{
    const char *cs = lookup(id);
    if (!cs && id >= 0x7f010000u && id < 0x7f010200u) {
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

/* ---------------- CmnViewProcessDataMgr 托管（A7R3 原方案，docs/34 §2） ----------------
 * 引擎按 proc id 经 mgr 取/存值：未托管 proc 恒返回 0（= 选项0，"自动归零"根因）。
 * 换单例 vptr → 拷贝 28 字（2 头 + 26 槽），替换 get/set/exec/isGrayout/isDisable。 */
#define MGR_GUARD_OFF   0xa61c14u   /* 字节，&1 */
#define MGR_INST_OFF    0xa61c18u   /* 单例指针 */
#define MGR_VT_OFF      0x87f720u   /* vtable 基址（实例 vptr 期望值） */
#define MGR_SLOT_GET    3           /* vptr+0x0c */
#define MGR_SLOT_GRAY1  9           /* vptr+0x24 */
#define MGR_SLOT_GRAY2  11          /* vptr+0x2c */
#define MGR_SLOT_DIS1   13          /* vptr+0x34 */
#define MGR_SLOT_DIS2   14          /* vptr+0x38 */
#define MGR_SLOT_SET    17          /* vptr+0x44 */
#define MGR_SLOT_EXEC   21          /* vptr+0x54 */

static unsigned int g_mgr_vt[28];
static int g_mgr_ok = 0;

typedef int (*mgr_get_fn)(void *, unsigned, unsigned *);
typedef int (*mgr_set_fn)(void *, unsigned, unsigned);
typedef int (*mgr_exec_fn)(void *, unsigned);
typedef int (*mgr_pred_fn)(void *, unsigned);
typedef int (*mgr_pred2_fn)(void *, unsigned, unsigned);
static mgr_get_fn g_real_get;
static mgr_set_fn g_real_set;
static mgr_exec_fn g_real_exec;
static mgr_pred_fn g_real_gray;
static mgr_pred2_fn g_real_gray2;
static mgr_pred_fn g_real_dis;
static mgr_pred2_fn g_real_dis2;

/* 我们的值表：0x7f01 EV / 0x7f02 双显 / 0x7f03 对焦 / 0x7f0a 触摸（0=开 1=关）
 * 0x7f04 模式 0..3 / 0x7f05 音量 0..2 / 0x7f07 音效索引 */
static unsigned int g_val_ev = 1, g_val_dual = 1, g_val_pb = 1, g_val_tch = 1;
static unsigned int g_val_mode = 3, g_val_vol = 1, g_val_snd = 0;
static unsigned int g_mgrlog = 0;

/* proc → 当前值（0 基选项序号） */
static unsigned int value_for_proc(unsigned int proc)
{
    switch (proc) {
    case 0x7f01u: return g_val_ev;
    case 0x7f02u: return g_val_dual;
    case 0x7f03u: return g_val_pb;
    case 0x7f0au: return g_val_tch;
    case 0x7f04u: return g_val_mode;
    case 0x7f05u: return g_val_vol;
    case 0x7f07u: return g_val_snd;
    default: return 0;
    }
}

static void val_load(void)
{
    struct m3_cfg c;
    (void)m3_cfg_load(&c);
    g_val_ev = c.b[M3_CFGIDX_EV] ? 0u : 1u;
    g_val_dual = c.b[M3_CFGIDX_DUAL] ? 0u : 1u;
    g_val_pb = c.b[M3_CFGIDX_PBFOCUS] ? 0u : 1u;
    g_val_tch = c.b[M3_CFGIDX_TOUCH] ? 0u : 1u;
    g_val_mode = c.b[M3_CFGIDX_SFXMODE] & 3u;
    g_val_vol = c.b[M3_CFGIDX_VOL] % 3u;
    /* 当前音效索引：从 cur.txt 的完整文件名匹配 */
    g_val_snd = 0;
    {
        char b[40];
        int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_RDONLY);
        long n = 0;
        if (fd >= 0) { n = m3_read(fd, b, 39); m3_close(fd); }
        if (n > 0) {
            unsigned int i;
            b[n] = 0;
            while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) b[--n] = 0;
            if (n >= 7 && b[0] == 'b' && b[1] == 'u' && b[2] == 'i') g_val_snd = 0;
            else for (i = 0; i < g_nsnd; i++) {
                const char *s = g_snames[i];
                unsigned long k = 0;
                while (s[k] && b[k] && s[k] == b[k]) k++;
                if (s[k] == 0 && b[k] == 0) { g_val_snd = i + 1u; break; }
            }
        }
    }
}
static void val_save(void)
{
    struct m3_cfg c;
    (void)m3_cfg_load(&c);
    c.b[M3_CFGIDX_EV] = (g_val_ev == 0u) ? 1u : 0u;
    c.b[M3_CFGIDX_DUAL] = (g_val_dual == 0u) ? 1u : 0u;
    c.b[M3_CFGIDX_PBFOCUS] = (g_val_pb == 0u) ? 1u : 0u;
    c.b[M3_CFGIDX_TOUCH] = (g_val_tch == 0u) ? 1u : 0u;
    c.b[M3_CFGIDX_SFXMODE] = (unsigned char)(g_val_mode & 3u);
    c.b[M3_CFGIDX_VOL] = (unsigned char)(g_val_vol % 3u);
    m3_cfg_save(&c);
}

static int mgr_get_hook(void *self, unsigned proc, unsigned *out)
{
    unsigned int v;
    switch (proc) {
    case 0x7f01u: v = g_val_ev; break;
    case 0x7f02u: v = g_val_dual; break;
    case 0x7f03u: v = g_val_pb; break;
    case 0x7f0au: v = g_val_tch; break;
    case 0x7f04u: v = g_val_mode; break;
    case 0x7f05u: v = g_val_vol; break;
    case 0x7f07u: v = g_val_snd; break;
    default: return g_real_get ? g_real_get(self, proc, out) : 0;
    }
    if (out) *out = v;
    if (g_mgrlog < 40u) { g_mgrlog++; Ls("MGR get"); Lkh(" p", proc); Lkv(" v", v); Lnl(); }
    return 0;
}

static void patch_tree(void);   /* 前置声明：set 后同步行级值记录 */
static unsigned int node_proc(unsigned int node);

static int mgr_set_hook(void *self, unsigned proc, unsigned val)
{
    int ours = 1;
    if (g_mgrlog < 40u) { g_mgrlog++; Ls("MGR set"); Lkh(" p", proc); Lkv(" v", val); Lnl(); }
    switch (proc) {
    case 0x7f01u: g_val_ev = val & 1u; break;
    case 0x7f02u: g_val_dual = val & 1u; break;
    case 0x7f03u: g_val_pb = val & 1u; break;
    case 0x7f0au: g_val_tch = val & 1u; break;
    case 0x7f04u: g_val_mode = val & 3u; break;
    case 0x7f05u: g_val_vol = val % 3u; break;
    case 0x7f07u:
        g_val_snd = val;
        if (val > 0u && val <= g_nsnd) {
            /* 写 cur.txt（完整文件名） */
            char line[40]; unsigned k = 0;
            const char *s = g_snames[val - 1u];
            while (*s && k < 35u) line[k++] = *s++;
            line[k++] = '\n';
            { int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
              if (fd >= 0) { m3_write(fd, line, k); m3_close(fd); } }
        } else if (val == 0u) {
            int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
            if (fd >= 0) { m3_write(fd, "builtin\n", 8); m3_close(fd); }
        }
        break;
    default: ours = 0; break;
    }
    if (ours) { val_save(); patch_tree(); return 0; }
    return g_real_set ? g_real_set(self, proc, val) : 0;
}

static int mgr_exec_hook(void *self, unsigned proc)
{
    if (g_mgrlog < 40u) { g_mgrlog++; Ls("MGR exec"); Lkh(" p", proc); Lnl(); }
    if (proc == 0x7f06u) {                 /* 试听 */
        int fd = m3_open("/tmp/jiritsu/sfx_cmd.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (fd >= 0) { m3_write(fd, "P\n", 2); m3_close(fd); }
        Ls("ACT audition\n");
        return 0;
    }
    if (proc == 0x7f08u) {                 /* 刷新 SD 音效列表 */
        scan_sounds();
        set_scan_text();
        if (g_val_snd > g_nsnd) {
            g_val_snd = 0;
            { int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
              if (fd >= 0) { m3_write(fd, "builtin\n", 8); m3_close(fd); } }
        }
        Ls("ACT rescan\n");
        return 0;
    }
    if (proc == 0x7f09u) {                 /* 恢复全部默认设置 */
        g_val_ev = 1; g_val_dual = 1; g_val_pb = 1; g_val_tch = 1;
        g_val_mode = 0; g_val_vol = 1; g_val_snd = 0;
        val_save();
        { int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
          if (fd >= 0) { m3_write(fd, "builtin\n", 8); m3_close(fd); } }
        Ls("ACT reset-all\n");
        return 0;
    }
    return g_real_exec ? g_real_exec(self, proc) : 0;
}

static int mgr_gray_hook(void *self, unsigned proc)
{ (void)proc; return 0; }
static int mgr_gray2_hook(void *self, unsigned proc, unsigned val)
{ (void)proc; (void)val; return 0; }
static int mgr_dis_hook(void *self, unsigned proc)
{ (void)proc; return 0; }
static int mgr_dis2_hook(void *self, unsigned proc, unsigned val)
{ (void)proc; (void)val; return 0; }

/* 行级取值记录同步（0xf/0x10 = 当前值；覆盖"引擎读行级值"的第三取值来源） */
static void patch_recs_val(unsigned int node, unsigned int val)
{
    unsigned int props, recs, last, k;
    if (!in_seg(node, 40u)) return;
    props = rd(node + 0x0cu);
    if (!in_seg(props, 8u)) return;
    recs = rd(props);
    last = rd(props + 4u);
    if (!in_seg(recs, 12u) || last > 20u) return;
    for (k = 0; k <= last; k++) {
        unsigned int key = rd(recs + k * 12u);
        if (key == 0x0fu || key == 0x10u) {
            wr32(recs + k * 12u + 8u, val);
        }
    }
}

/* 选项取值记录唯一化：key 0xf/0x10 → 子项序号（克隆模板的重复值是"切不动"根因）。
 * 不依赖钩子：直接从菜单根（root->children[6]）走树打补丁（recs 在插件 .bss，可写）。 */
static void patch_opt_vals_node(unsigned int node)
{
    unsigned int ch = rd(node + 4u), cnt = rd(node + 8u), i;
    if (!in_seg(ch, 4u) || cnt == 0u || cnt > 32u) return;
    for (i = 0; i < cnt; i++) {
        unsigned int child = rd(ch + i * 4u);
        unsigned int props, recs, last, k;
        if (!in_seg(child, 40u)) continue;
        props = rd(child + 0x0cu);
        if (!in_seg(props, 8u)) continue;
        recs = rd(props);
        last = rd(props + 4u);
        if (!in_seg(recs, 12u) || last > 20u) continue;
        for (k = 0; k <= last; k++) {
            unsigned int key = rd(recs + k * 12u);
            if (key == 0x0fu || key == 0x10u) {
                wr32(recs + k * 12u + 8u, i);   /* val = 选项序号（0 基） */
            }
        }
    }
}

static void patch_tree(void)
{
    unsigned int root = g_vu2 + 0xa673dcu;
    unsigned int ch, cnt, t, tab, tch, tcnt, p;
    ch = rd(root + 4u);
    cnt = rd(root + 8u);
    if (!in_seg(ch, 4u) || cnt < 7u) { Ls("PATCH tree: no tab7\n"); return; }
    tab = rd(ch + 6u * 4u);
    if (!in_seg(tab, 40u)) { Ls("PATCH tree: tab bad\n"); return; }
    tch = rd(tab + 4u);
    tcnt = rd(tab + 8u);
    if (!in_seg(tch, 4u) || tcnt == 0u || tcnt > 4u) { Ls("PATCH tree: pages bad\n"); return; }
    for (p = 0; p < tcnt; p++) {
        unsigned int page = rd(tch + p * 4u);
        unsigned int pch, pcnt, r;
        if (!in_seg(page, 40u)) continue;
        pch = rd(page + 4u);
        pcnt = rd(page + 8u);
        if (!in_seg(pch, 4u) || pcnt == 0u || pcnt > 16u) continue;
        for (r = 0; r < pcnt; r++) {
            unsigned int item = rd(pch + r * 4u);
            if (!in_seg(item, 40u)) continue;
            patch_opt_vals_node(item);
            patch_recs_val(item, value_for_proc(node_proc(item)));   /* 行级值记录 = 当前值 */
        }
    }
    Ls("PATCH tree done\n");
}

static int mgr_install(void)
{
    /* 单例对象本体位于 vu2+0xa61c18（word[0]=vptr；反汇编实证 vptr[0]=D1 0x2f2691，
     * 与 doc 31 探针 inst_vptr=0x15808720 一致）。不要再解引用一层！ */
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
    if (!in_seg(vptr, 28u * 4u)) { Ls("MGR vt unmap\n"); return 0; }
    for (i = 0; i < 28u; i++) g_mgr_vt[i] = rd(vptr + i * 4u);
    g_real_get  = (mgr_get_fn)g_mgr_vt[MGR_SLOT_GET];
    g_real_set  = (mgr_set_fn)g_mgr_vt[MGR_SLOT_SET];
    g_real_exec = (mgr_exec_fn)g_mgr_vt[MGR_SLOT_EXEC];
    g_real_gray = (mgr_pred_fn)g_mgr_vt[MGR_SLOT_GRAY1];
    g_real_gray2 = (mgr_pred2_fn)g_mgr_vt[MGR_SLOT_GRAY2];
    g_real_dis  = (mgr_pred_fn)g_mgr_vt[MGR_SLOT_DIS1];
    g_real_dis2 = (mgr_pred2_fn)g_mgr_vt[MGR_SLOT_DIS2];
    g_mgr_vt[MGR_SLOT_GET]   = (unsigned int)&mgr_get_hook;
    g_mgr_vt[MGR_SLOT_SET]   = (unsigned int)&mgr_set_hook;
    g_mgr_vt[MGR_SLOT_EXEC]  = (unsigned int)&mgr_exec_hook;
    g_mgr_vt[MGR_SLOT_GRAY1] = (unsigned int)&mgr_gray_hook;
    g_mgr_vt[MGR_SLOT_GRAY2] = (unsigned int)&mgr_gray2_hook;
    g_mgr_vt[MGR_SLOT_DIS1]  = (unsigned int)&mgr_dis_hook;
    g_mgr_vt[MGR_SLOT_DIS2]  = (unsigned int)&mgr_dis2_hook;
    mprotect_rw((unsigned long)(unsigned)&g_mgr_vt[0] & ~0xFFFLu, 0x2000u, 3);
    wr32(g_vu2 + MGR_INST_OFF, (unsigned int)&g_mgr_vt[0]);   /* 对象 word[0]=vptr → 我们的副本 */
    g_mgr_ok = 1;
    Ls("MGR installed\n");
    return 1;
}

/* ---------------- 弹窗拦截（按节点 proc-id 分派；mgr 托管后的兜底/诊断） ---------------- */
static unsigned int node_proc(unsigned int node)
{
    unsigned int props, recs, last, k;
    if (!in_seg(node, 40u)) return 0;
    props = rd(node + 0x0cu);
    if (!in_seg(props, 8u)) return 0;
    recs = rd(props);
    last = rd(props + 4u);
    if (!in_seg(recs, 12u) || last > 20u) return 0;
    for (k = 0; k <= last; k++)
        if (rd(recs + k * 12u) == 0x0eu) return rd(recs + k * 12u + 8u);
    return 0;
}
static unsigned int g_poplog = 0;
static int popup_hook(void *self, void *openinfo, unsigned int node)
{
    unsigned int proc = node_proc(node);
    if (g_poplog < 24u) {
        g_poplog++;
        Ls("POPUP node="); Lh2(node); Lkh(" proc", proc); Lnl();
    }
    patch_opt_vals_node(node);   /* 选项取值唯一化（重复值是切换失灵根因） */
    /* 执行行走 mgr_exec_hook 同一实现（双通道兜底：mgr exec 或弹窗拦截） */
    if (proc == 0x7f06u || proc == 0x7f08u || proc == 0x7f09u) {
        return mgr_exec_hook(self, proc);
    }
    return g_real_popup ? g_real_popup(self, openinfo, node) : 0;
}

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
int m3_textfix_marker(void) { return 0x4d330301; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_textfix: enter\n");
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj || !g_vu2) { Ls("no base\n"); return; }
    parse_maps();
    g_real_lbl = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SETTEXT);
    g_direct_lbl = (void (*)(void *, const char *))(g_obj + LIBOBJ_SETTEXT_DIRECT);
    g_real_spr = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SPR_SETSTR);
    g_direct_spr = (void (*)(void *, const char *))(g_obj + LIBOBJ_SPR_DIRECT);
    scan_sounds();
    set_scan_text();
    val_load();
    mgr_install();
    patch_tree();

    hook_slot(g_obj + LIBOBJ_TEXT_GOT, g_obj + LIBOBJ_SETTEXT, (void *)&settext_hook,
              g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_obj");
    hook_slot(g_obj + LIBOBJ_SPR_GOT, g_obj + LIBOBJ_SPR_SETSTR, (void *)&setstr_hook,
              g_obj + OBJ_PLT_LO, g_obj + OBJ_PLT_HI, "text_sprite");
    if (hook_slot(g_vu2 + POPUP_GOT, g_vu2 + POPUP_REAL, (void *)&popup_hook,
                  g_vu2 + VU2_PLT_LO, g_vu2 + VU2_PLT_HI, "openMenuPopup")) {
        g_real_popup = (int (*)(void *, void *, unsigned int))(g_vu2 + POPUP_REAL);
    }
    Ls("ctor done\n");
}
