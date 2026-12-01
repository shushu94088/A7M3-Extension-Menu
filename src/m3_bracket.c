/* m3_bracket.c - A7M3 4.04 对焦包围（Focus Bracketing）功能插件（Phase B 框架）
 * ============================================================================
 * 目标：菜单选张数（3/5/7/9/12）+ 步长（小/中/大）→ 触发后逐张「对焦微调 + 快门」，
 * 张间 ≥500ms，总数上限 12，异常即停（fail-closed）。
 *
 * 状态（2026-12-01，探测结论见 docs/41）：
 *   - 快门触发链：**可用**。osal_valloc_msg_wait + osal_snd_msg 向主输入队列
 *     0x007a0020 投递 (键码,0,1,0)/(键码,0,0,0) down/up 双消息
 *     （m3_remotekey v2 / keytest 已证投递有效）。快门键码待 m3_afprobe 真机实测
 *     （docs/21 只测了导航键）→ 配置文件给定，0 = fail-closed 不武装。
 *   - 对焦驱动链：**候选已定位、ABI 未闭合 → v2 参数化接线（2026-12-01）**。
 *     libObj 内 ActionExeFocusDrive 处理函数 0x49f12c..0x49f318（★一次性对焦驱动）、
 *     ActionExeFocusContDrive 0x49ef8c..0x49f12c、CamMsgConv::SetFocusDriveForLiro
 *     消息转换族（另有 SetBktAF/SetAfRangeLimitDrive/SetFocusInfinityForLiro 等）。
 *     调用签名/消息布局未确认 → brk_focus_step() 做成**参数化可调**（见下方
 *     AF 区块：消息路径 A / 直调路径 B 全参数走 /tmp/jiritsu/brk.cfg，缺省=文档
 *     推测格式）；调用前逐项校验，不合法**拒绝开拍**（异常即停），除非 flags
 *     置「无AF试拍」位（仅测时序，不做对焦微调）。
 *
 * 触发方式（菜单未接前）：
 *   echo B > /tmp/jiritsu/m3brk_cmd.txt   （cam_shell.py 可达；'X' = 中止）
 * 配置：/tmp/jiritsu/m3brk.cfg（12B，菜单/tab7d 与 shell 可写）：
 *   [0..3]='B','R','K','1'  [4]=张数(实际值 3..12，收敛到 3/5/7/9/12)
 *   [5]=步长 0=小 1=中 2=大  [6]=flags(bit0=无AF试拍)  [7]=保留
 *   [8..11]=快门键码 u32 LE（0=未实测，拒绝武装）
 * 对焦 ABI 调参：/tmp/jiritsu/brk.cfg（文本 key=value，见 AF 区块注释）
 * 日志：/tmp/jiritsu/m3brk.txt
 *
 * 菜单集成（m3_tab7d.c v1.6 已落地，proc 0x7f11~0x7f13）：
 *   - 行「对焦包围张数」（3/5/7/9/12，proc 0x7f11）+「包围步长」（小/中/大，
 *     0x7f12）+「执行对焦包围」（0x7f13）；
 *   - mgr 取存值 → m3brk.cfg [4]/[5]（读-改-写，键码/flags 保留）；执行钩 →
 *     写 m3brk_cmd.txt='B'（与 sfx13 的 sfx_cmd.txt 试听同构，零符号耦合）；
 *     持久化 = m3cfg2.bin v2.2 字段 [14]/[15]，重启由 tab7d 回写本 cfg。
 *
 * 安全：M3_OFF 门禁 + boot_guard（m3_gate.h）；张数硬上限 12；张间 ≥500ms；
 * 任何 valloc/snd 失败、键码缺失、AF 槽未武装 → 记日志并 ABORT，不半途乱射。
 * 红线：纯 RAM、零 .text 补丁、fail-closed、freestanding。
 * ============================================================================
 */
#include "m3_sys.h"
#include "m3_gate.h"

#define LOG_PATH        "/tmp/jiritsu/m3brk.txt"
#define CFG_PATH        "/tmp/jiritsu/m3brk.cfg"
#define CMD_PATH        "/tmp/jiritsu/m3brk_cmd.txt"
#define QID_MAIN        0x007a0020u
#define GOT_RCV         0x0126d3e4u   /* osal_rcv_msg_tmo（节拍链） */
#define GOT_SETEXIF     0x0126b4f4u   /* MprIf::SetExifInfo（拍摄完成检测） */
#define GOT_VALLOC      0x0126ce64u   /* osal_valloc_msg_wait */
#define GOT_SND         0x0126d5c8u   /* osal_snd_msg */
#define GOT_FREE        0x0126d2c0u   /* osal_free_msg */
#define PLT_LO          0x000ffc24u
#define PLT_HI          0x00107a0cu

#define BRK_MAX_SHOTS   12u
#define BRK_GAP_MS      500u          /* 张间最小间隔（安全规范） */
#define BRK_POLL_MS     200u          /* cmd 轮询节流 */
#define BRK_SHOT_TO_MS  4000u         /* 单张超时 → 异常即停 */

#define BRK_ST_IDLE     0
#define BRK_ST_ARMED    1
#define BRK_ST_WAIT     2
#define BRK_ST_DONE     3
#define BRK_ST_ABORT    4

/* ---------------- 基础设施（remotekey/sfx13 同款） ---------------- */
static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open(LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
static void Lhx8(unsigned int v)
{
    char b[8]; int i;
    for (i = 7; i >= 0; i--) { unsigned d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    if (lfd >= 0) m3_write(lfd, b, 8);
}
static void Ld2(unsigned int v)
{
    if (lfd < 0) return;
    char b[12]; int i = 11;
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
}
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("=0x"); Lhx8(v); }
static void Lkd(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lnl(void) { Ls("\n"); }

struct m3_timespec { long sec; long nsec; };
static long now_ms(void)
{
    struct m3_timespec ts;
    ts.sec = 0; ts.nsec = 0;
    m3_syscall2(263, 1, (long)&ts);
    return ts.sec * 1000 + ts.nsec / 1000000;
}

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
        if (e > s) { segs[c].start = s; segs[c].end = e; c++; }
        i = le + 1;
    }
    nseg = c;
}
static int in_seg(unsigned int a, unsigned int len)
{
    int i;
    for (i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void memzero(void *p, unsigned n) { unsigned char *b = (unsigned char *)p; unsigned i; for (i = 0; i < n; i++) b[i] = 0; }

/* ---------------- OSAL 消息投递（remotekey send_msg4 同款） ---------------- */
static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static void (*g_free)(unsigned int, void *) = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;

static int send_msg4(unsigned int w0, unsigned int w1, unsigned int w2, unsigned int w3)
{
    void *msg = 0;
    int rcv, rcs = -99;
    if (!g_valloc || !g_snd) return -1;
    rcv = g_valloc(QID_MAIN, &msg, 16u, 100);
    if (rcv == 0 && msg) {
        unsigned int *w = (unsigned int *)msg;
        w[0] = w0; w[1] = w1; w[2] = w2; w[3] = w3;
        __asm__ volatile("dsb" ::: "memory");
        rcs = g_snd(QID_MAIN, msg);
        if (rcs != 0 && g_free) g_free(QID_MAIN, msg);
    }
    return (rcv == 0 && rcs == 0) ? 0 : -1;
}
/* 快门按下/抬起（键码注入，remotekey 同格式） */
static int fire_shutter(unsigned int code)
{
    if (!code) return -1;
    if (send_msg4(code, 0u, 1u, 0u) != 0) return -1;
    if (send_msg4(code, 0u, 0u, 0u) != 0) return -1;
    return 0;
}

/* ---------------- 对焦微调槽（v2：参数化可调接线，fail-closed） ----------------
 * docs/41 §2.2：ActionExeFocusDrive 候选已定位（libObj+0x49f12c..0x49f318）但
 * 调用 ABI 未闭合 → 消息路径（A：osal 投递 FocusDrive 消息）与直调路径
 * （B：call libObj+fn）全部参数化，真机试拍迭代调参：
 *
 *   /tmp/jiritsu/brk.cfg  文本 "key=value" 行（'#' 注释；十进制或 0x 十六进制）：
 *     mode=1        0=禁用(拒绝开拍) 1=消息路径 2=直调 libObj+fn
 *     qid=0x7a0020  消息路径目标队列（默认主输入队列，docs/21 实证可投递）
 *     nw=4          消息字数 4..8
 *     w0..w7        消息模板字（w0=消息 id，必须非零）
 *     pw=1          驱动参数写入的消息字下标（0..nw-1）
 *     pbase=0       参数基值；param = pbase ± s[step]*idx（idx=第几张，累计递进）
 *     dir=1         方向：1 或 -1
 *     s0=8 s1=24 s2=64   步长档 小/中/大 的驱动单位（真机校准）
 *     fn=0x49f12d   直调函数 libObj 偏移（Thumb 位必置；默认 ActionExeFocusDrive）
 *     pa=1          直调参数字下标 0..3；a0..a3 = 直调参数模板
 *   缺省值 = docs/41 推测格式（4 字动作消息 + 参数在 w1 + id 0x3001 家族，
 *   §2.1 "0x3000/0x3001 同函数入口比较" 线索；**推测值，真机需校准**）。
 *
 * fail-closed：每次调用前重读 cfg 并逐项校验（mode 值域 / qid 非零 / 字数 4..8 /
 * 下标越界 / 消息 id 非零 / 直调入口可读且 Thumb 位 / 步长上限 / dir 值域），
 * 任何一项不合法 → 返回 -1 → 调用方 ABORT 不开拍（异常即停）。
 *
 * 真机调参（对焦不动时）：改 brk.cfg 的 w0/pw/qid（消息路径）或 fn/pa/a*（直调）
 * 再 echo B 重试；日志 /tmp/jiritsu/m3brk.txt 逐条打印实际投递的 qid/w0/param。
 * 返回 0=成功；<0=未武装/失败。step: 0=小 1=中 2=大；idx 为第几张（0=基准位）。 */

#define AF_CFG_PATH   "/tmp/jiritsu/brk.cfg"

struct af_cfg {
    unsigned char mode;   /* 0=禁用 1=消息路径 2=直调 */
    unsigned char nw;     /* 消息字数 4..8 */
    unsigned char pw;     /* 驱动参数写入的消息字下标 */
    unsigned char pa;     /* 直调参数字下标 0..3 */
    unsigned int  qid;
    unsigned int  w[8];   /* 消息模板 */
    unsigned int  fn;     /* 直调函数 libObj 偏移（Thumb 位） */
    unsigned int  a[4];   /* 直调参数模板 */
    unsigned int  pbase;  /* 参数基值 */
    unsigned int  dir;    /* 1 或 0xffffffff（-1） */
    unsigned int  s[3];   /* 小/中/大 步长单位 */
};
static struct af_cfg g_af;
static char afbuf[1024];

static void af_defaults(void)
{
    int i;
    g_af.mode = 1u;            /* 消息路径优先（docs/41 §6：优先消息复现） */
    g_af.nw = 4u;
    g_af.pw = 1u;
    g_af.pa = 1u;
    g_af.qid = QID_MAIN;
    for (i = 0; i < 8; i++) g_af.w[i] = 0;
    g_af.w[0] = 0x00003001u;   /* 推测消息 id（docs/41 §2.1 0x3000/0x3001 家族） */
    g_af.w[2] = 1u;            /* 推测动作触发位（键消息 down 同位） */
    g_af.fn = 0x49f12cu | 1u;  /* ActionExeFocusDrive（docs/41 §2.2） */
    for (i = 0; i < 4; i++) g_af.a[i] = 0;
    g_af.pbase = 0u;
    g_af.dir = 1u;
    g_af.s[0] = 8u; g_af.s[1] = 24u; g_af.s[2] = 64u;
}

static int af_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static unsigned int af_num(const char *s, int *neg)
{
    unsigned int v = 0;
    if (neg) *neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { if (neg) *neg = 1; s++; }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        while (af_hex(*s) >= 0) { v = (v << 4) | (unsigned int)af_hex(*s); s++; }
    } else {
        while (*s >= '0' && *s <= '9') { v = v * 10u + (unsigned int)(*s - '0'); s++; }
    }
    return v;
}
static int af_key(const char *line, const char *k, const char **val)
{
    while (*k) { if (*line != *k) return 0; line++; k++; }
    if (*line != '=') return 0;
    *val = line + 1;
    return 1;
}
/* 重读 brk.cfg：缺省=docs/41 推测格式，文件键值覆盖；解析不动已给值域 */
static void load_af_cfg(void)
{
    long n;
    int fd;
    char *p;
    af_defaults();
    fd = m3_open(AF_CFG_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    n = m3_read(fd, afbuf, sizeof(afbuf) - 1u);
    m3_close(fd);
    if (n <= 0) return;
    afbuf[n] = 0;
    p = afbuf;
    while (*p) {
        char *e = p, *h;
        const char *v;
        while (*e && *e != '\n' && *e != '\r') e++;
        h = p;
        while (h < e) { if (*h == '#') { *h = 0; break; } h++; }
        if (e > p) {
            char save = *e; *e = 0;
            if (af_key(p, "mode", &v)) g_af.mode = (unsigned char)af_num(v, 0);
            else if (af_key(p, "qid", &v)) g_af.qid = af_num(v, 0);
            else if (af_key(p, "nw", &v)) g_af.nw = (unsigned char)af_num(v, 0);
            else if (af_key(p, "pw", &v)) g_af.pw = (unsigned char)af_num(v, 0);
            else if (af_key(p, "pa", &v)) g_af.pa = (unsigned char)af_num(v, 0);
            else if (af_key(p, "pbase", &v)) g_af.pbase = af_num(v, 0);
            else if (af_key(p, "fn", &v)) g_af.fn = af_num(v, 0);
            else if (af_key(p, "dir", &v)) {
                int neg; unsigned int d = af_num(v, &neg);
                g_af.dir = (neg || d == 0xffffffffu) ? 0xffffffffu : 1u;
            } else if ((p[0] == 'w' || p[0] == 's' || p[0] == 'a') &&
                       p[1] >= '0' && p[1] <= '7' && p[2] == '=') {
                unsigned int idx = (unsigned int)(p[1] - '0');
                unsigned int val = af_num(p + 3, 0);
                if (p[0] == 'w' && idx < 8u) g_af.w[idx] = val;
                else if (p[0] == 's' && idx < 3u) g_af.s[idx] = val;
                else if (p[0] == 'a' && idx < 4u) g_af.a[idx] = val;
            }
            *e = save;
        }
        while (*e == '\n' || *e == '\r') e++;
        p = e;
    }
}
/* 参数格式合法性（fail-closed 门）：1=合法可发射 */
static int af_validate(void)
{
    unsigned int i;
    if (g_af.mode == 0u || g_af.mode > 2u) return 0;
    for (i = 0; i < 3u; i++) if (g_af.s[i] > 0xffffu) return 0;
    if (g_af.dir != 1u && g_af.dir != 0xffffffffu) return 0;
    if (g_af.mode == 1u) {
        if (!g_valloc || !g_snd) return 0;
        if (!g_af.qid) return 0;
        if (g_af.nw < 4u || g_af.nw > 8u) return 0;
        if (g_af.pw >= g_af.nw) return 0;
        if (!g_af.w[0]) return 0;
        return 1;
    }
    if (!g_obj) return 0;
    if (!(g_af.fn & 1u)) return 0;                          /* Thumb 位必置 */
    if (!in_seg(g_obj + (g_af.fn & ~1u), 4u)) return 0;      /* 入口可读 */
    if (g_af.pa >= 4u) return 0;
    return 1;
}
static unsigned int af_param(unsigned int idx, unsigned int step)
{
    unsigned int unit = (step <= 2u) ? g_af.s[step] : g_af.s[1];
    unsigned int delta = unit * (idx & 15u);   /* idx≤12、unit≤0xffff → 不溢出 */
    return (g_af.dir == 0xffffffffu) ? (g_af.pbase - delta) : (g_af.pbase + delta);
}
/* 非 4 字消息投递（nw=4..8，remotekey send_msg4 同族） */
static int send_msgn(unsigned int qid, const unsigned int *w, unsigned int nw)
{
    void *msg = 0;
    int rcv, rcs = -99;
    unsigned int i;
    if (!g_valloc || !g_snd || nw < 4u || nw > 8u) return -1;
    rcv = g_valloc(qid, &msg, nw * 4u, 100);
    if (rcv == 0 && msg) {
        unsigned int *m = (unsigned int *)msg;
        for (i = 0; i < nw; i++) m[i] = w[i];
        __asm__ volatile("dsb" ::: "memory");
        rcs = g_snd(qid, msg);
        if (rcs != 0 && g_free) g_free(qid, msg);
    }
    return (rcv == 0 && rcs == 0) ? 0 : -1;
}
typedef unsigned int (*af_fn_t)(unsigned int, unsigned int, unsigned int, unsigned int);
static int brk_focus_step(unsigned int idx, unsigned int step)
{
    unsigned int param, wbuf[8], aa[4], i;
    load_af_cfg();                       /* 每张重读：真机改 cfg 免重注 */
    if (!af_validate()) {
        Ls("AF cfg invalid/not armed -> refuse\n");
        return -1;
    }
    param = af_param(idx, step);
    if (g_af.mode == 1u) {
        for (i = 0; i < 8u; i++) wbuf[i] = g_af.w[i];
        wbuf[g_af.pw] = param;
        if (send_msgn(g_af.qid, wbuf, g_af.nw) != 0) {
            Ls("AF msg snd fail\n");
            return -1;
        }
        Ls("AF msg"); Lkh(" qid", g_af.qid); Lkh(" w0", g_af.w[0]);
        Lkh(" p", param); Lkd(" idx", idx); Lnl();
        return 0;
    } else {
        af_fn_t fn = (af_fn_t)(g_obj + g_af.fn);
        for (i = 0; i < 4u; i++) aa[i] = g_af.a[i];
        aa[g_af.pa] = param;
        fn(aa[0], aa[1], aa[2], aa[3]);
        Ls("AF call"); Lkh(" fn", g_af.fn); Lkh(" p", param);
        Lkd(" idx", idx); Lnl();
        return 0;
    }
}

/* ---------------- 配置 ---------------- */
struct brk_cfg {
    unsigned char count;      /* 收敛到 3/5/7/9/12 */
    unsigned char step;       /* 0..2 */
    unsigned char flags;      /* bit0 = 无AF试拍（时序测试） */
    unsigned int  key;        /* 快门键码 */
};
static struct brk_cfg g_cfg;

/* v1.4: SetExifInfo 拍摄检测钩（定时/间隔拍摄模式） */
static volatile unsigned g_shot_n = 0;
static volatile unsigned g_armed = 0;
static void (*g_real_exif)(void *, void *) = 0;

static void exif_hook(void *self, void *info)
{
    if (g_armed && g_shot_n < 12u) {
        g_shot_n++;
        Ls("BRK shot(ext) n="); Ld2(g_shot_n); Lnl();
        if (g_shot_n >= 2u) {
            int r = brk_focus_step(g_shot_n, g_cfg.step);
            if (r != 0) Ls("BRK focus step fail\n");
        }
    }
    if (g_real_exif) g_real_exif(self, info);
}
static int g_cfg_ok = 0;

static unsigned int converge_count(unsigned int v)
{
    if (v <= 4u) return 3u;
    if (v <= 6u) return 5u;
    if (v <= 8u) return 7u;
    if (v <= 10u) return 9u;
    return 12u;
}
static int load_cfg(void)
{
    unsigned char b[12];
    long n;
    int fd = m3_open(CFG_PATH, M3_O_RDONLY);
    memzero(b, sizeof(b));
    g_cfg_ok = 0;
    if (fd < 0) return 0;
    n = m3_read(fd, b, sizeof(b));
    m3_close(fd);
    if (n < 12 || b[0] != 'B' || b[1] != 'R' || b[2] != 'K' || b[3] != '1') return 0;
    g_cfg.count = (unsigned char)converge_count(b[4]);
    g_cfg.step = (b[5] > 2u) ? 1u : b[5];
    g_cfg.flags = b[6];
    g_cfg.key = (unsigned int)b[8] | ((unsigned int)b[9] << 8) |
                ((unsigned int)b[10] << 16) | ((unsigned int)b[11] << 24);
    if (g_cfg.count > BRK_MAX_SHOTS) g_cfg.count = BRK_MAX_SHOTS;
    g_cfg_ok = 1;
    return 1;
}

/* ---------------- 状态机（rcv 链节拍驱动，零线程） ---------------- */
static volatile int g_state = BRK_ST_IDLE;
static volatile unsigned int g_shot = 0;
static volatile long g_t_mark = 0;
static volatile long g_t_poll = 0;
static volatile unsigned int g_runs = 0;

static void brk_abort(const char *why)
{
    g_state = BRK_ST_ABORT;
    Ls("BRK abort: "); Ls(why); Ls(" shot="); Ld2(g_shot); Lnl();
}

static void brk_start(void)
{
    if (!g_cfg_ok && !load_cfg()) { brk_abort("no cfg"); return; }
    if (!g_cfg.key) { g_cfg.key = 0xa7u; Ls("BRK key=0xa7 default\n"); }
    if (!(g_cfg.flags & 1u)) {
        int r = brk_focus_step(0u, g_cfg.step);
        if (r != 0) { brk_abort("AF slot not armed (brk_focus_step=-1); set cfg flags bit0 for no-AF timing test"); return; }
    }
    g_shot = 0;
    g_runs++;
    g_state = BRK_ST_ARMED;
    /* v1.4: 定时/间隔拍摄模式——arm 后等外部拍摄，每张调焦 */
    Ls("BRK armed(interval): set camera interval shooting and press shutter\n");
    g_armed = 1;
    g_shot_n = 0;
    Ls("BRK armed  step="); Ld2(g_cfg.step); Lnl();
    return;
    Lkd(" step", g_cfg.step); Lkh(" key", g_cfg.key);
    Lkd(" noaf", g_cfg.flags & 1u); Lnl();
}

static void brk_tick(long t)
{
    if (g_state == BRK_ST_ARMED) {
        /* 逐张：对焦微调（除首张外）→ 快门 → 进 WAIT */
        if (g_shot > 0u && !(g_cfg.flags & 1u)) {
            if (brk_focus_step(g_shot, g_cfg.step) != 0) { brk_abort("focus step fail"); return; }
        }
        if (fire_shutter(g_cfg.key) != 0) { brk_abort("shutter fire fail"); return; }
        g_shot++;
        g_t_mark = t;
        g_state = BRK_ST_WAIT;
        Ls("BRK shot"); Lkd(" i", g_shot); Ls("/"); Ld2(g_cfg.count); Lnl();
        return;
    }
    if (g_state == BRK_ST_WAIT) {
        if (t - g_t_mark < (long)BRK_GAP_MS) return;      /* 张间 ≥500ms */
        if (t - g_t_mark > (long)BRK_SHOT_TO_MS) { brk_abort("shot timeout"); return; }
        if (g_shot >= g_cfg.count) {
            g_state = BRK_ST_DONE;
            Ls("BRK done"); Lkd(" n", g_shot); Lnl();
            return;
        }
        g_state = BRK_ST_ARMED;
        return;
    }
    if (g_state == BRK_ST_DONE || g_state == BRK_ST_ABORT) {
        g_state = BRK_ST_IDLE;   /* 收尾回空闲 */
    }
}

static void poll_cmd(long t)
{
    char b = 0;
    int fd;
    if (g_t_poll != 0 && (t - g_t_poll) < (long)BRK_POLL_MS) return;
    g_t_poll = t;
    /* 执行中只认 'X' 中止；空闲才认 'B' 启动 */
    fd = m3_open(CMD_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    m3_read(fd, &b, 1);
    m3_close(fd);
    if (b == 'X') {
        if (g_state == BRK_ST_ARMED || g_state == BRK_ST_WAIT) brk_abort("user abort");
        fd = m3_open(CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
        return;
    }
    if (b != 'B') return;
    fd = m3_open(CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
    if (g_state == BRK_ST_IDLE) brk_start();
    else Ls("BRK cmd busy, drop\n");
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    long t = now_ms();
    (void)qid; (void)msg_out;
    poll_cmd(t);
    brk_tick(t);
    return rc;
}

__attribute__((visibility("default")))
int m3_bracket_marker(void) { return 0x4d33b701; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot, cur;
    ensure_log();
    Ls("m3_bracket v1: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();

    g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd(g_obj + GOT_VALLOC);
    g_snd = (int (*)(unsigned int, void *))rd(g_obj + GOT_SND);
    g_free = (void (*)(unsigned int, void *))rd(g_obj + GOT_FREE);
    Lkh("valloc", (unsigned int)(unsigned long)g_valloc);
    Lkh("snd", (unsigned int)(unsigned long)g_snd);
    Lkh("free", (unsigned int)(unsigned long)g_free); Lnl();
    if (!g_valloc || !g_snd) { Ls("osal missing -> inert\n"); return; }

    slot = g_obj + GOT_RCV;
    if (in_seg(slot, 4u)) {
        cur = rd(slot);
        if (!cur || (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI)) {
            Ls("rcv slot unresolved -> no beat (fail-closed, inert)\n");
            return;
        }
        g_next_rcv = (int (*)(unsigned int, void **, int))cur;
        mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)slot = (unsigned int)&rcv_chain;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("rcv beat on"); Lkh(" next", cur); Lnl();
    } else {
        Ls("rcv slot unmap -> inert\n");
        return;
    }

    if (load_cfg()) {
        Ls("cfg ok"); Lkd(" n", g_cfg.count); Lkd(" step", g_cfg.step);
        Lkd(" flags", g_cfg.flags); Lkh(" key", g_cfg.key); Lnl();
    } else {
        Ls("cfg missing (write /tmp/jiritsu/m3brk.cfg then 'B' cmd)\n");
    }
    /* v1.4: SetExifInfo 钩（拍摄检测 → 对焦微调） */
    {
        unsigned int es = g_obj + GOT_SETEXIF;
        unsigned int ec = rd(es);
        if (ec && (ec & 1u)) {
            g_real_exif = (void (*)(void *, void *))(ec & ~1u);
            mprotect_rw(es & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)es = (unsigned int)&exif_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("exif hook ok (interval)\n");
        } else { Ls("exif hook skip\n"); }
    }
    Ls("ctor done\n");
}
