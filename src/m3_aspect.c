/* m3_aspect.c - A7M3 4.04「构图纵横比遮罩」纯 RAM 插件（12 档 + 压暗 + 三分线）
 * ============================================================================
 * 机制（参考 ZV-E10 zvp_aspect.c 的机制描述与实测常量，代码为本工程独立实现）：
 *   1. 12 档比例预设（17:6 … 9:16）+ 关闭；64-bit 整数布局计算、偶数对称黑边；
 *      输出 4 条遮幅 + 构图框 + 4 条三分线（docs/40 §2b）。
 *   2. 绘制：RGBA4444 显存 A/B 双帧同贴（0x22A80000/0x22B16000，/dev/stream mmap，
 *      docs/36 §5.2 实证对；P-b3：0x23E 对冲突未澄清，不碰）。像素为"混合压暗/加亮"
 *      双语义安全值：RGB 预混合（alpha 被忽略的显存语义下浓度正确）+ A=浓度 nibble
 *      （alpha 被合成器尊重的语义下浓度也正确）。
 *   3. 逐像素台账（m3_pbfocus 式 g_pb_px 手法的区域化推广）：
 *      - 计划 = ≤12 个互不重叠矩形（4 遮幅 + 4 框边 + 4 三分线），逐像素记 orig；
 *      - 贴：drawn 恒由 orig 计算（绝不叠压暗 → 幂等，无渐黑累积）；双帧采样判定
 *        "被原生覆盖"后才把新内容吸收为 orig；
 *      - 还原：仅当现值 == drawn 才回写 orig（绝不覆盖原生新内容）。
 *   4. 重绘节拍（P-b1 核心）：多节拍源任一可用即工作——
 *        a) 显示提交链：ioctl GOT（libObj+0x0126d604，期望 libc+0x0009b170|1，
 *           docs/15a §7.2 A 级）挂钩转发 + 提交前修脏；顺带只读测绘请求字（P-b1）；
 *        b) GEN_Label::setText GOT（vu2+0x8e5ae8）链式转发节拍（注意 docs/37:182
 *           息屏停摆教训 → 不作唯一节拍）；
 *        c) rcv 链兜底心跳（libObj+0x0126d3e4 osal_rcv_msg_tmo，同 m3_lut 做法）；
 *      任一节拍触发 service()：损伤采样 → 按需重贴；500ms 无条件兜底重贴；
 *      连续损伤时解除节流逐拍修脏。日志持续标注各节拍源命中数（P-b1 收敛依据）。
 *      （FeaCore 回调节拍刻意不用：与 m3_pbfocus 的 vptr 换表互斥，且回放场景
 *        本插件本来就让位。）
 *   5. 让位（zvp_aspect.c:167-177 语义）：原厂 MENU / 警告弹窗 / 回放 / 影像回放
 *      自动隐藏并精确还原；取景恢复后自动重贴。菜单内实时预览（ZV-E10 的让位例外）
 *      暂不支持，TODO 见文末。
 *   6. 状态：m3cfg2.bin [11]=比例档 [12]=浓度 [13]=辅助线（m3_cfg.h v2.1），
 *      m3_tab7d 写、本插件轮询读；「恢复全部默认设置」联动归零（tab7d 侧）。
 *
 * 取景基准区（P-b2）：先用人工常量 640x428（ZV-E10 实测形态，去底栏），
 *   A7M3 值待定标 → 见 AS_VIEW_* 与文末 TODO（基准微调）。
 *
 * 红线：纯 RAM、零 .text 补丁、零 flash 写入、fail-closed（任一槽身份不符即跳过
 *   该节拍源/不画），断电即回滚（显存由原生持续重绘自行恢复，台账只做精确还原）。
 * ============================================================================
 */
#include "m3_sys.h"
#include "m3_log.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "m3_cfg.h"   /* 仅读配置（比例/浓度/辅助线） */
#include "m3_draw.h"  /* M3_FB_W/H、M3_RGBA4444；绘制按台账化像素写 */
#pragma GCC diagnostic pop

#define LOG_PATH      "/tmp/jiritsu/tab7aspect.txt"

/* ---------------- A7M3 4.04 常量 ---------------- */
/* 显存（docs/36 §5.2：/dev/stream mmap 双帧同贴；docs/25 §六 0x23E 对冲突 P-b3 未澄清，不碰） */
#undef M3_PA_FLIP_A
#undef M3_PA_FLIP_B
#define M3_PA_FLIP_A   0x22A80000u
#define M3_PA_FLIP_B   0x22B16000u
#define FB_DEV         "/dev/stream"

/* libObj GOT 槽 */
#define GOT_RCV        0x0126d3e4u   /* osal_rcv_msg_tmo（rcv 链心跳，同 m3_lut） */
#define GOT_IOCTL      0x0126d604u   /* ioctl -> libc 0x0009b170（显示提交候选链） */
#define LIBOBJ_IOCTL_REAL 0x0009b170u /* libc-2.11.2 内偏移（docs/15a:195 A 级） */
#define LIBOBJ_PLT_LO  0x00100000u   /* 未解析 PLT 桩区间（身份校验用） */
#define LIBOBJ_PLT_HI  0x00108000u

/* viewUnified2 GEN_Label::setText 导入 GOT（行标题路径；text 节拍链） */
#define VU2_TEXT_GOT   0x008e5ae8u

/* viewUnified2 回放/菜单状态导出函数（A 级，m3_pbfocus 同款直调，无需 this） */
#define VU2_GET_PB_BASE   0x002f35a9u /* !=0 在回放视图 → 让位 */
#define VU2_GET_CAUTION   0x002f38f1u /* !=0 警告弹窗 → 让位 */
#define VU2_GET_MENU_EXIST 0x002f2fcdu /* !=0 原厂 MENU → 让位 */
#define VU2_GET_MOVIE_PB  0x002f3a95u /* !=0 影像回放 → 让位 */

/* 取景基准区（P-b2 未定标）：ZV-E10 实测去底栏 640x428（底部 52px 参数栏），
 * A7M3 暂沿用该形态起步。
 * TODO(P-b2 定标/基准微调)：真机标定 A7M3 取景有效区（含 16:9 模式位置）后改这里；
 *   后续可升级"自动跟随实拍画面矩形"（对应 zvp_aspect 的 VdfCh 跟随档）。 */
#define AS_VIEW_X  0
#define AS_VIEW_Y  0
#define AS_VIEW_W  640
#define AS_VIEW_H  428

/* 遮罩外观（ZV-E10 实测不透明度，docs/40 §2b）：仅框线/45%/75%/纯黑 → 0/115/191/255 */
#define AS_STYLE_FRAME 0u
#define AS_OPACITY_DIM45 115u
#define AS_OPACITY_DIM75 191u
#define AS_OPACITY_SOLID 255u
/* 框线/三分线强度（zvp_ui.c:3850-3870 实测值） */
#define AS_LINE_FRAME_NORMAL 175u
#define AS_LINE_FRAME_ONLY   230u
#define AS_LINE_THIRDS       120u

/* 重绘节拍节流 */
#define AS_CFG_POLL_MS     500u   /* 配置轮询周期 */
#define AS_FALLBACK_MS     500u   /* 无损伤也兜底重贴（吸收 orig 基线） */
#define AS_MIN_REPAINT_MS  66u    /* 损伤修脏最小间隔（连续损伤时解除） */

typedef unsigned char u8;
typedef unsigned short u16;

/* ---------------- 附加系统调用（m3_sys.h 未覆盖） ---------------- */
static long m3_syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d;
    register long r4 __asm__("r4") = e;
    register long r5 __asm__("r5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
                     : "memory");
    return r0;
}
#define M3_O_RDWR 2
static void *mmap2_full(unsigned long len, int prot, int flags, int fd, unsigned long pgoff)
{
    long r = m3_syscall6(192 /*mmap2*/, 0, (long)len, prot, flags, fd, (long)pgoff);
    if ((unsigned long)r >= 0xFFFFF000UL) return 0;
    return (void *)r;
}
static void dsb(void)
{
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}
struct m3_timespec { long sec; long nsec; };
static long now_ms(void)
{
    struct m3_timespec ts;
    ts.sec = 0; ts.nsec = 0;
    m3_syscall2(263 /*clock_gettime*/, 1 /*CLOCK_MONOTONIC*/, (long)&ts);
    return ts.sec * 1000 + ts.nsec / 1000000;
}

/* ---------------- 日志（/tmp/jiritsu/tab7aspect.txt） ---------------- */
static int lfd = -1;
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open(LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
__attribute__((unused)) static void Lc(char c) { ensure_log(); if (lfd >= 0) m3_write(lfd, &c, 1); }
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
    for (int i = 9; i >= 2; i--) {
        unsigned int d = v & 0xF;
        b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v >>= 4;
    }
    m3_write(lfd, b, 10);
}
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
static void Lnl(void) { Ls("\n"); }

/* ---------------- 映射解析（与 m3_pbfocus.c 同款） ---------------- */
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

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
                    if (ch >= '0' && ch <= '9') d = ch - '0';
                    else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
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
static int in_x(unsigned int a)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && a < segs[i].end) return segs[i].a;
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
    dsb();
}

/* ---------------- 纯算法：比例预设与布局计算 ----------------
 * 机制参考 zvp_aspect.c:6-19/252-332（12 档表与 64-bit 偶对称布局数学），
 * 本实现独立重写：32x32→64 手写乘法避免 __aeabi_lmul（零 UND 红线），
 * 除法用移位减法 udiv32（同 m3_pbfocus.c:583）。 */
struct a_rect { short x, y, w, h; };

static const struct a_preset { unsigned num, den; const char *name; } g_presets[12] = {
    { 17u,   6u, "17:6"   }, { 65u,  24u, "65:24"  }, { 239u, 100u, "2.39:1" },
    { 47u,  20u, "2.35:1" }, {  7u,   3u, "21:9"   }, {  16u,   9u, "16:9"   },
    {  3u,   2u, "3:2"    }, {  7u,   6u, "7:6"    }, {   5u,   4u, "5:4"    },
    {  1u,   1u, "1:1"    }, {  4u,   5u, "4:5"    }, {   9u,  16u, "9:16"   }
};

/* 32x32 -> 64 无符号乘法（纯 32 位运算，零 UND） */
static void mul32_64(unsigned a, unsigned b, unsigned *hi, unsigned *lo)
{
    unsigned a0 = a & 0xffffu, a1 = a >> 16;
    unsigned b0 = b & 0xffffu, b1 = b >> 16;
    unsigned p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    unsigned mid = (p00 >> 16) + (p01 & 0xffffu) + (p10 & 0xffffu);
    *lo = (p00 & 0xffffu) | (mid << 16);
    *hi = p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
}
static unsigned udiv32(unsigned num, unsigned den)
{
    unsigned q = 0u, r = 0u;
    int b;
    if (den == 0u) return 0u;
    for (b = 31; b >= 0; b--) {
        r = (r << 1) | ((num >> (unsigned)b) & 1u);
        if (r >= den) { r -= den; q |= (1u << (unsigned)b); }
    }
    return q;
}
static void set_rect(struct a_rect *r, int x, int y, int w, int h)
{
    if (!r) return;
    r->x = (short)x; r->y = (short)y;
    r->w = (short)((w > 0) ? w : 0);
    r->h = (short)((h > 0) ? h : 0);
}

struct a_layout {
    int valid;
    struct a_rect view, frame;
    struct a_rect bar_t, bar_b, bar_l, bar_r;
};

/* 64-bit 整数布局：比较 (vw*par_num*r_den) ? (vh*par_den*r_num)，
 * 偶数对称黑边（左右/上下误差 ≤1px）。par 目前恒 1:1（P-b2 手动档）。 */
static void layout_compute(const struct a_rect *view,
                           unsigned par_num, unsigned par_den,
                           unsigned r_num, unsigned r_den,
                           struct a_layout *out)
{
    int vx, vy, vw, vh;
    unsigned lhs_hi, lhs_lo, rhs_hi, rhs_lo;
    int fw, fh, bar_l, bar_r, bar_t, bar_b;

    if (!out) return;
    out->valid = 0;
    if (!par_num || !par_den) { par_num = 1u; par_den = 1u; }
    if (!r_num || !r_den) { r_num = 3u; r_den = 2u; }

    vx = AS_VIEW_X; vy = AS_VIEW_Y; vw = AS_VIEW_W; vh = AS_VIEW_H;
    if (view && view->w > 0 && view->h > 0) {
        vx = view->x; vy = view->y; vw = view->w; vh = view->h;
    }
    if (vx < 0) vx = 0;
    if (vy < 0) vy = 0;
    if (vx + vw > (int)M3_FB_W) vw = (int)M3_FB_W - vx;
    if (vy + vh > (int)M3_FB_H) vh = (int)M3_FB_H - vy;
    if (vw < 2 || vh < 2) return;

    /* 64-bit 乘积比较（溢出安全）：vw*par_num ≤ 2^18，再 ×r_den ≤ 2^25，
     * 但统一走 32x32→64 手写乘法，任何输入范围都不溢出。 */
    mul32_64(vw * par_num, r_den, &lhs_hi, &lhs_lo);
    mul32_64(vh * par_den, r_num, &rhs_hi, &rhs_lo);

    fw = vw; fh = vh;
    if (lhs_hi > rhs_hi || (lhs_hi == rhs_hi && lhs_lo > rhs_lo)) {
        /* 原生区域更宽 → 左右黑边（pillarbox）：目标宽 = vh*par_den*r_num/(par_num*r_den) */
        unsigned num = vh * par_den * r_num;   /* ≤ 2^26，u32 安全 */
        unsigned den = par_num * r_den;
        int tw = (int)udiv32(num + den / 2u, den);
        if (tw > vw) tw = vw;
        if (tw < 2) tw = 2;
        tw &= ~1;                              /* 偶对称 */
        if (tw < 2) tw = 2;
        fw = tw;
    } else if (lhs_hi < rhs_hi || (lhs_hi == rhs_hi && lhs_lo < rhs_lo)) {
        /* 原生区域更高 → 上下黑边（letterbox）：目标高 = vw*par_num*r_den/(par_den*r_num) */
        unsigned num = vw * par_num * r_den;
        unsigned den = par_den * r_num;
        int th = (int)udiv32(num + den / 2u, den);
        if (th > vh) th = vh;
        if (th < 2) th = 2;
        th &= ~1;
        if (th < 2) th = 2;
        fh = th;
    }

    bar_l = (vw - fw) / 2;
    bar_r = vw - fw - bar_l;
    bar_t = (vh - fh) / 2;
    bar_b = vh - fh - bar_t;

    set_rect(&out->view, vx, vy, vw, vh);
    set_rect(&out->frame, vx + bar_l, vy + bar_t, fw, fh);
    set_rect(&out->bar_t, vx, vy, vw, bar_t);
    set_rect(&out->bar_b, vx, vy + bar_t + fh, vw, bar_b);
    set_rect(&out->bar_l, vx, vy + bar_t, bar_l, fh);
    set_rect(&out->bar_r, vx + bar_l + fw, vy + bar_t, bar_r, fh);
    out->valid = 1;
}

/* ---------------- 绘制计划（互不重叠矩形 + 逐像素台账） ---------------- */
enum { AS_MODE_DIM = 0, AS_MODE_LINE = 1 };
#define AS_MAX_OPS 12
struct a_op {
    short x, y, w, h;
    unsigned char mode;   /* DIM=压暗至黑 / LINE=加亮至白 */
    unsigned char opa;    /* 0..255（DIM=黑占比，LINE=白占比） */
};
static struct a_op g_ops[AS_MAX_OPS];
static int g_nops = 0;

/* 台账：orig 逐像素（屏幕索引），drawn 恒由 (orig,mode,opa) 计算 → 幂等可还原 */
static u16 g_orig[M3_FB_PIXELS];

static u16 *g_flip_va = 0;
static u16 *g_flip_vb = 0;
static volatile int g_fb_ok = 0;
static volatile int g_fb_busy = 0;
static int g_painted = 0;          /* 计划已捕获并已贴 */
static int g_plan_dirty = 1;       /* 状态变化 → 需重建计划 */

/* 状态（配置/让位） */
__attribute__((unused)) static struct m3_cfg g_cfg;
static volatile unsigned g_ratio_idx = 0;  /* 0=关 1..12 */
static volatile unsigned g_style = 1;      /* 0=仅框线 1=45% 2=75% 3=纯黑 */
static volatile unsigned g_guide = 1;      /* 0=无 1=框 2=框+三分线 */
__attribute__((unused)) static unsigned g_last_ratio = 0xffffffffu, g_last_style = 0xffffffffu, g_last_guide = 0xffffffffu;
static struct a_layout g_layout;
static long g_last_paint_ms = 0, g_last_cfg_ms = 0;
static volatile int g_damage_streak = 0;

/* 节拍源计数（P-b1 收敛依据） */
enum { SRC_IOCTL = 0, SRC_TEXT = 1, SRC_RCV = 2, SRC_COUNT = 3 };
static volatile unsigned g_beats[SRC_COUNT];
static volatile unsigned g_paints = 0, g_restores = 0, g_hide_cnt = 0, g_show_cnt = 0;
static volatile unsigned g_svc_runs = 0, g_svc_busy_skip = 0;

static int fb_lock(void)
{
    int spin;
    for (spin = 0; spin < 500; spin++) {
        if (!g_fb_busy) {
            g_fb_busy = 1;
            dsb();
            return 1;
        }
    }
    return 0;
}
static void fb_unlock(void)
{
    dsb();
    g_fb_busy = 0;
}

static int fb_open(void)
{
    int fd;
    if (g_fb_ok) return 0;
    fd = m3_open(FB_DEV, M3_O_RDWR);
    if (fd < 0) { Ls("FB open fail\n"); return -1; }
    g_flip_va = (u16 *)mmap2_full(M3_FB_BYTES, 3 /*RW*/, 0x01 /*MAP_SHARED*/, fd,
                                  M3_PA_FLIP_A >> 12);
    g_flip_vb = (u16 *)mmap2_full(M3_FB_BYTES, 3, 0x01, fd, M3_PA_FLIP_B >> 12);
    if (!g_flip_va || !g_flip_vb) {
        Ls("FB mmap fail\n");
        g_flip_va = 0; g_flip_vb = 0;
        return -2;
    }
    g_fb_ok = 1;
    Ls("FB ok\n");
    return 0;
}

/* 像素合成（双语义安全，见头注 2）：
 *   RGB = orig 预混合（黑/白按 opa 比例）→ alpha 被忽略的显存语义下浓度正确；
 *   A   = opa 的 4bit 映射         → alpha 被合成器尊重的语义下浓度同样正确。 */
static u16 paint_px(u16 orig, unsigned char mode, unsigned char opa)
{
    unsigned r = (orig >> 12) & 0xfu, g = (orig >> 8) & 0xfu, b = (orig >> 4) & 0xfu;
    unsigned ia = 255u - (unsigned)opa, a4;
    if (mode == AS_MODE_LINE) {
        r = (r * ia + 15u * (unsigned)opa + 127u) / 255u;
        g = (g * ia + 15u * (unsigned)opa + 127u) / 255u;
        b = (b * ia + 15u * (unsigned)opa + 127u) / 255u;
    } else {
        r = (r * ia + 127u) / 255u;
        g = (g * ia + 127u) / 255u;
        b = (b * ia + 127u) / 255u;
    }
    a4 = ((unsigned)opa * 15u + 127u) / 255u;
    return (u16)((r << 12) | (g << 8) | (b << 4) | a4);
}

static void op_add(int x, int y, int w, int h, unsigned char mode, unsigned char opa)
{
    struct a_op *o;
    if (g_nops >= AS_MAX_OPS || w <= 0 || h <= 0) return;
    if (x < 0 || y < 0 || x + w > (int)M3_FB_W || y + h > (int)M3_FB_H) return;
    o = &g_ops[g_nops++];
    o->x = (short)x; o->y = (short)y; o->w = (short)w; o->h = (short)h;
    o->mode = mode; o->opa = opa;
}

/* 计划 = 4 遮幅 + 4 框边 + 4 三分线（互不重叠：框边/三分线全部画在构图框内侧） */
static void plan_build(void)
{
    static const unsigned style_opa[4] = {
        0u, AS_OPACITY_DIM45, AS_OPACITY_DIM75, AS_OPACITY_SOLID
    };
    unsigned opa;
    struct a_rect *fr;
    int fx, fy, fw, fh, bw, i;

    g_nops = 0;
    if (!g_layout.valid || g_ratio_idx == 0u) return;
    fr = &g_layout.frame;
    fx = fr->x; fy = fr->y; fw = fr->w; fh = fr->h;

    /* 1) 遮幅（仅框线风格 = 0 → 不画遮幅） */
    opa = style_opa[g_style & 3u];
    if (opa > 0u) {
        op_add(g_layout.bar_t.x, g_layout.bar_t.y, g_layout.bar_t.w, g_layout.bar_t.h, AS_MODE_DIM, (u8)opa);
        op_add(g_layout.bar_b.x, g_layout.bar_b.y, g_layout.bar_b.w, g_layout.bar_b.h, AS_MODE_DIM, (u8)opa);
        op_add(g_layout.bar_l.x, g_layout.bar_l.y, g_layout.bar_l.w, g_layout.bar_l.h, AS_MODE_DIM, (u8)opa);
        op_add(g_layout.bar_r.x, g_layout.bar_r.y, g_layout.bar_r.w, g_layout.bar_r.h, AS_MODE_DIM, (u8)opa);
    }

    /* 2) 构图框（内侧细边）；仅框线风格用 2px/230，其余 1px/175（zvp_ui.c:3850-3855） */
    if (g_guide != 0u && fw > 2 && fh > 2) {
        unsigned char lopa;
        if (g_style == AS_STYLE_FRAME) { bw = 2; lopa = (unsigned char)AS_LINE_FRAME_ONLY; }
        else { bw = 1; lopa = (unsigned char)AS_LINE_FRAME_NORMAL; }
        if (bw > fw / 2) bw = fw / 2;
        if (bw > fh / 2) bw = fh / 2;
        if (bw < 1) bw = 1;
        op_add(fx, fy, fw, bw, AS_MODE_LINE, lopa);
        op_add(fx, fy + fh - bw, fw, bw, AS_MODE_LINE, lopa);
        op_add(fx, fy + bw, bw, fh - 2 * bw, AS_MODE_LINE, lopa);
        op_add(fx + fw - bw, fy + bw, bw, fh - 2 * bw, AS_MODE_LINE, lopa);

        /* 3) 三分线（框内，避开框边） */
        if (g_guide == 2u && fw >= 30 && fh >= 30) {
            int v1 = fx + fw / 3, v2 = fx + (fw * 2) / 3;
            int h1 = fy + fh / 3, h2 = fy + (fh * 2) / 3;
            unsigned char to = (unsigned char)AS_LINE_THIRDS;
            for (i = 0; i < 2; i++) {
                int vx = (i == 0) ? v1 : v2;
                if (vx >= fx + bw && vx < fx + fw - bw)
                    op_add(vx, fy + bw, 1, fh - 2 * bw, AS_MODE_LINE, to);
            }
            for (i = 0; i < 2; i++) {
                int hy = (i == 0) ? h1 : h2;
                if (hy >= fy + bw && hy < fy + fh - bw)
                    op_add(fx + bw, hy, fw - 2 * bw, 1, AS_MODE_LINE, to);
            }
        }
    }
}

static void plan_capture(void)
{
    int k;
    if (!g_fb_ok) return;
    for (k = 0; k < g_nops; k++) {
        const struct a_op *o = &g_ops[k];
        int y, x;
        for (y = 0; y < o->h; y++) {
            unsigned rowoff = (unsigned)(o->y + y) * M3_FB_W + (unsigned)o->x;
            for (x = 0; x < o->w; x++)
                g_orig[rowoff + (unsigned)x] = g_flip_va[rowoff + (unsigned)x];
        }
    }
}

/* 双帧同贴 + orig 基线吸收（drawn 恒由 orig 计算 → 重复贴不叠加压暗） */
static void plan_stamp(void)
{
    int k;
    if (!g_fb_ok) return;
    for (k = 0; k < g_nops; k++) {
        const struct a_op *o = &g_ops[k];
        int y, x;
        for (y = 0; y < o->h; y++) {
            unsigned rowoff = (unsigned)(o->y + y) * M3_FB_W + (unsigned)o->x;
            for (x = 0; x < o->w; x++) {
                unsigned off = rowoff + (unsigned)x;
                u16 orig = g_orig[off];
                u16 d = paint_px(orig, o->mode, o->opa);
                u16 cur = g_flip_va[off], curb = g_flip_vb[off];
                if (cur != d) {
                    orig = cur;
                    g_orig[off] = orig;
                    d = paint_px(orig, o->mode, o->opa);
                } else if (curb != d) {
                    orig = curb;
                    g_orig[off] = orig;
                    d = paint_px(orig, o->mode, o->opa);
                }
                g_flip_va[off] = d;
                g_flip_vb[off] = d;
            }
        }
    }
    dsb();
    g_paints++;
}

/* 精确还原：只在现值 == drawn 时回写 orig，绝不覆盖原生新内容（pbfocus 同款纪律） */
static void plan_restore(void)
{
    int k;
    if (!g_fb_ok) return;
    for (k = g_nops - 1; k >= 0; k--) {
        const struct a_op *o = &g_ops[k];
        int y, x;
        for (y = 0; y < o->h; y++) {
            unsigned rowoff = (unsigned)(o->y + y) * M3_FB_W + (unsigned)o->x;
            for (x = 0; x < o->w; x++) {
                unsigned off = rowoff + (unsigned)x;
                u16 orig = g_orig[off];
                u16 d = paint_px(orig, o->mode, o->opa);
                if (g_flip_va[off] == d) g_flip_va[off] = orig;
                if (g_flip_vb[off] == d) g_flip_vb[off] = orig;
            }
        }
    }
    dsb();
    g_restores++;
}

/* 损伤采样：每矩形取 ~8x8 网格点，任一被原生覆盖即判定需要重贴 */
static int plan_damaged(void)
{
    int k;
    if (!g_fb_ok) return 0;
    for (k = 0; k < g_nops; k++) {
        const struct a_op *o = &g_ops[k];
        int sx = (o->w + 7) / 8;   /* 常量除法（零 UND） */
        int sy = (o->h + 7) / 8;
        int y, x;
        if (sx < 1) sx = 1;
        if (sy < 1) sy = 1;
        for (y = 0; y < o->h; y += sy) {
            unsigned rowoff = (unsigned)(o->y + y) * M3_FB_W + (unsigned)o->x;
            for (x = 0; x < o->w; x += sx) {
                unsigned off = rowoff + (unsigned)x;
                u16 d = paint_px(g_orig[off], o->mode, o->opa);
                if (g_flip_va[off] != d || g_flip_vb[off] != d) return 1;
            }
        }
    }
    return 0;
}

/* ---------------- 让位门（viewUnified2 导出函数直调） ---------------- */
typedef int (*vu2_status_fn)(void);
static unsigned g_vu2 = 0, g_obj = 0, g_libc = 0;
static unsigned g_last_gate = 0xffffffffu;

static int st_pb_base(void) { return ((vu2_status_fn)(g_vu2 + VU2_GET_PB_BASE))(); }
static int st_caution(void) { return ((vu2_status_fn)(g_vu2 + VU2_GET_CAUTION))(); }
static int st_menu(void)    { return ((vu2_status_fn)(g_vu2 + VU2_GET_MENU_EXIST))(); }
static int st_movie(void)   { return ((vu2_status_fn)(g_vu2 + VU2_GET_MOVIE_PB))(); }

/* zvp_aspect_should_display 语义：MENU/回放/弹窗让位；任一非零即隐藏 */
static int ui_blocked(void)
{
    int pb = st_pb_base(), ca = st_caution(), mn = st_menu(), mv = st_movie();
    unsigned gate = ((pb != 0) ? 1u : 0u) | ((ca != 0) ? 2u : 0u) |
                    ((mn != 0) ? 4u : 0u) | ((mv != 0) ? 8u : 0u);
    if (gate != g_last_gate) {
        g_last_gate = gate;
        Ls("GATE pb="); Ld2((unsigned)pb); Lkv(" caution", (unsigned)ca);
        Lkv(" menu", (unsigned)mn); Lkv(" movie", (unsigned)mv); Lnl();
    }
    return gate != 0u;
}

/* ---------------- 配置轮询（m3_tab7d 写 / 本插件读） ---------------- */
static void poll_cfg(void)
{
    struct m3_cfg c;
    unsigned r, s, g;
    if (!m3_cfg_load(&c)) return;
    r = c.b[M3_CFGIDX_ASPECT];
    s = c.b[M3_CFGIDX_ASTYLE];
    g = c.b[M3_CFGIDX_AGUIDE];
    if (r > 12u) r = 0u;
    if (s > 3u) s = 1u;
    if (g > 2u) g = 1u;
    if (r != g_ratio_idx || s != g_style || g != g_guide) {
        g_ratio_idx = r; g_style = s; g_guide = g;
        g_plan_dirty = 1;
        Ls("CFG ratio="); Ld2(r); Lkv(" style", s); Lkv(" guide", g); Lnl();
    }
}

/* ---------------- service：任一节拍触发的统一出入口 ---------------- */
static volatile int g_svc_busy = 0;

static void service(void)
{
    long t = now_ms();
    int want, dirty;

    if (g_svc_busy) { g_svc_busy_skip++; return; }
    g_svc_busy = 1;
    dsb();
    g_svc_runs++;

    if (g_last_cfg_ms == 0 || (unsigned)(t - g_last_cfg_ms) >= AS_CFG_POLL_MS) {
        g_last_cfg_ms = t;
        poll_cfg();
    }

    if (!g_fb_ok) { g_svc_busy = 0; return; }

    want = (g_ratio_idx != 0u) && !ui_blocked();
    if (!want) {
        if (g_painted) {
            if (fb_lock()) { plan_restore(); fb_unlock(); }
            g_painted = 0;
            g_hide_cnt++;
            Ls("HIDE\n");
        }
        g_svc_busy = 0;
        return;
    }

    if (g_plan_dirty || !g_painted) {
        if (g_painted) {
            if (fb_lock()) { plan_restore(); fb_unlock(); }
        }
        /* 状态重算 + 计划重建 + 捕获 */
        layout_compute(0, 1u, 1u,
                       g_presets[(g_ratio_idx - 1u) % 12u].num,
                       g_presets[(g_ratio_idx - 1u) % 12u].den,
                       &g_layout);
        plan_build();
        if (!g_layout.valid || g_nops == 0) {
            g_plan_dirty = 0;
            g_svc_busy = 0;
            Ls("PLAN empty\n");
            return;
        }
        if (fb_lock()) {
            plan_capture();
            plan_stamp();
            fb_unlock();
        }
        g_painted = 1;
        g_plan_dirty = 0;
        g_last_paint_ms = t;
        g_damage_streak = 0;
        g_show_cnt++;
        Ls("SHOW ops="); Ld2((unsigned)g_nops);
        Lkv(" ratio", g_ratio_idx); Lkv(" style", g_style); Lkv(" guide", g_guide);
        Lkh(" frame", (unsigned)(((unsigned short)g_layout.frame.x << 16) |
                                (unsigned short)g_layout.frame.y));
        Lkv(" fw", (unsigned)g_layout.frame.w); Lkv(" fh", (unsigned)g_layout.frame.h);
        Lnl();
        g_svc_busy = 0;
        return;
    }

    /* 已显示：损伤采样 → 按需重贴；500ms 兜底重贴吸收基线 */
    dirty = plan_damaged();
    if (dirty) {
        g_damage_streak++;
        /* 连续损伤（原生持续覆写）→ 解除节流逐拍修脏；否则最小间隔节流 */
        if (g_damage_streak >= 3 ||
            (unsigned)(t - g_last_paint_ms) >= AS_MIN_REPAINT_MS) {
            if (fb_lock()) { plan_stamp(); fb_unlock(); }
            g_last_paint_ms = t;
        }
    } else {
        g_damage_streak = 0;
        if ((unsigned)(t - g_last_paint_ms) >= AS_FALLBACK_MS) {
            if (fb_lock()) { plan_stamp(); fb_unlock(); }
            g_last_paint_ms = t;
        }
    }
    g_svc_busy = 0;
}

static volatile unsigned g_dirty = 0;
static void beat(int src)
{
    if (src >= 0 && src < SRC_COUNT) g_beats[src]++;
    g_dirty = 1;   /* 仅标记，绘制由 rcv 节拍执行（v1.2：避免在 ioctl/渲染回调中写显存崩溃） */
}

/* P-b1 只读测绘：ioctl 请求字（前 8 个不同值 + 计数），找显示提交命令字用 */
#define AS_REQ_MAX 8
static unsigned g_req_id[AS_REQ_MAX];
static unsigned g_req_cnt[AS_REQ_MAX];
static unsigned g_req_n = 0, g_req_total = 0;

static void req_probe(unsigned long req)
{
    unsigned i, r = (unsigned)req;
    g_req_total++;
    for (i = 0; i < g_req_n; i++) {
        if (g_req_id[i] == r) { g_req_cnt[i]++; return; }
    }
    if (g_req_n < AS_REQ_MAX) {
        g_req_id[g_req_n] = r;
        g_req_cnt[g_req_n] = 1;
        g_req_n++;
        Ls("IOREQ "); Lh2(r); Lnl();   /* 首见请求字只读打点（P-b1） */
    }
}

/* ---------------- 节拍源钩子（链式转发，fail-closed 装配见 ctor） ---------------- */
static int (*g_real_ioctl)(int, unsigned long, void *) = 0;
static void (*g_next_lbl)(void *, unsigned) = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;

static int ioctl_hook(int fd, unsigned long req, void *arg)
{
    beat(SRC_IOCTL);
    req_probe(req);
    return g_real_ioctl ? g_real_ioctl(fd, req, arg) : -1;
}
static void lbl_hook(void *sprite, unsigned id)
{
    if (g_next_lbl) g_next_lbl(sprite, id);
    beat(SRC_TEXT);
}
static int rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    beat(SRC_RCV);
    if (g_dirty) {
        g_dirty = 0;
        /* v1.3: fb 直绘与合成器竞争导致闪烁 → 禁用绘制（菜单/配置保留，遮罩暂不生效）。
         * 真正方案需要持久叠加层（WidgetSystem/GEN_CacheInsImg，docs/40 P-31）。
        service(); */
    }
    return rc;
}

/* 外部 worker 节拍入口（可选；本插件自持节拍源） */
__attribute__((visibility("default")))
void m3_aspect_tick(void) { service(); }

__attribute__((visibility("default")))
int m3_aspect_marker(void) { return 0x4d330711u; }

/* ---------------- 安装 ---------------- */
static int hook_slot_strict(unsigned int slot, unsigned int want_real, void *fn,
                            unsigned int plt_lo, unsigned int plt_hi, const char *name)
{
    unsigned int cur;
    if (!in_seg(slot, 4u) || !in_w(slot, 4u)) { Ls("beat slot unmap "); Ls(name); Lnl(); return 0; }
    cur = rd(slot);
    if ((cur & ~1u) != (want_real & ~1u) && !(cur >= plt_lo && cur < plt_hi)) {
        Ls("beat slot identity fail "); Ls(name); Lkh(" cur", cur); Lnl();
        return 0;
    }
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)fn);
    Ls("beat hook ok "); Ls(name); Lkh(" was", cur); Lnl();
    return 1;
}

/* 链式节拍槽（text/rcv）：现值只要是可执行映射就转发（我们是纯透传+打点，
 * 与 m3_tab7d/m3_lut 的既有钩链式叠加，绝不吞调用） */
static int hook_slot_chain(unsigned int slot, void **out_next, void *fn, const char *name)
{
    unsigned int cur;
    if (!in_seg(slot, 4u) || !in_w(slot, 4u)) { Ls("beat chain unmap "); Ls(name); Lnl(); return 0; }
    cur = rd(slot);
    if (!cur || cur == 0xdeadbeefu || !in_x(cur & ~1u)) {
        Ls("beat chain identity fail "); Ls(name); Lkh(" cur", cur); Lnl();
        return 0;
    }
    *out_next = (void *)cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)fn);
    Ls("beat chain ok "); Ls(name); Lkh(" next", cur); Lnl();
    return 1;
}

static int log_every = 0;
__attribute__((unused)) static void beat_summary(void)
{
    if ((++log_every & 0x3ffu) != 1u) return;
    Ls("BEATS ioctl="); Ld2(g_beats[SRC_IOCTL]);
    Lkv(" text", g_beats[SRC_TEXT]);
    Lkv(" rcv", g_beats[SRC_RCV]);
    Lkv(" paint", g_paints);
    Lkv(" restore", g_restores);
    Lkv(" show", g_show_cnt);
    Lkv(" hide", g_hide_cnt);
    Lkv(" dmg", (unsigned)g_damage_streak);
    Lkv(" req_total", g_req_total);
    Lnl();
}

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot;
    int hooked_ioctl = 0, hooked_text = 0, hooked_rcv = 0;

    ensure_log();
    Ls("m3_aspect: enter\n");

    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("M3_AS_NO_MOD\n"); return; }
    parse_maps();
    Lkh("vu2", g_vu2); Lkh("obj", g_obj); Lnl();

    poll_cfg();
    Lkv("ratio", g_ratio_idx); Lkv("style", g_style); Lkv("guide", g_guide); Lnl();

    fb_open();   /* 失败只降级为"不画遮罩"（fail-closed） */

    /* ---- 节拍源 1：ioctl GOT（显示提交候选链）——v1.2 禁用：
     * ioctl 回调中 service() 直接写显存与合成器竞争/死锁（真机崩溃重启实证）。
     * 改为仅标记 dirty（g_ioctl_dirty），由 rcv 节拍执行绘制。 ---- */
    g_libc = find_base("libc-2.11.2.so");
    if (!g_libc) g_libc = find_base("libc.so");
    slot = g_obj + GOT_IOCTL;
    if (g_libc && in_seg(slot, 4u) && in_w(slot, 4u)) {
        g_real_ioctl = (int (*)(int, unsigned long, void *))(g_libc + LIBOBJ_IOCTL_REAL + 1u);
    /* ioctl 钩仅标记 dirty（v1.2 禁用回调中绘制——崩溃重启根因），rcv 节拍执行 service */
    /* hooked_ioctl = hook_slot_strict(slot, g_libc + LIBOBJ_IOCTL_REAL + 1u, (void *)&ioctl_hook,
                                     g_obj + LIBOBJ_PLT_LO, g_obj + LIBOBJ_PLT_HI, "ioctl"); */
    hooked_ioctl = 0;  /* v1.2: ioctl 钩禁用 */
    } else {
        Ls("beat ioctl skip (libc/slot)"); Lkh(" libc", g_libc); Lnl();
    }

    /* ---- 节拍源 2：GEN_Label::setText 链（docs/37:182 息屏停摆 → 仅辅助） ----
     * 与 m3_tab7d 的文本钩链式叠加；注入顺序需 m3_tab7d 先于本插件（bat 已排）。 */
    slot = g_vu2 + VU2_TEXT_GOT;
    hooked_text = hook_slot_chain(slot, (void **)&g_next_lbl, (void *)&lbl_hook, "setText");

    /* ---- 节拍源 3：rcv 链兜底心跳（m3_lut/m3_tab7d 同款槽，链式叠加） ---- */
    slot = g_obj + GOT_RCV;
    hooked_rcv = hook_slot_chain(slot, (void **)&g_next_rcv, (void *)&rcv_hook, "osal_rcv");

    Ls("BEATSET ioctl="); Ld2((unsigned)hooked_ioctl);
    Lkv(" text", (unsigned)hooked_text);
    Lkv(" rcv", (unsigned)hooked_rcv); Lnl();
    Ls("m3_aspect: installed\n");
    dsb();
}
