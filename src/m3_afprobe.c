/* m3_afprobe.c - A7M3 4.04 对焦驱动只读探针（Focus Bracketing Phase A）
 * ============================================================================
 * 用途：为「对焦包围」定位/确认对焦马达控制链路。纯观测：不发声、不驱动、
 * 不改消息（钩内只读转发 + 有界日志），供真机跑一轮后回收日志做判读。
 *
 * 观测通道（全部 fail-closed：槽现值校验不过即跳过该钩，其余照常）：
 *   1. osal_rcv_msg_tmo GOT 链（libObj+0x0126d3e4，remotekey v2 已证链式安全）：
 *        a) 天然节拍（输入服务不停转）：懒挂载重试 + 节流落盘；
 *        b) 输入消息普查：QID_MAIN(0x007a0020) w0 码 + 计数（→ 快门键码实测！
 *           docs/21 只测了导航键，快门键码未知，按一次快门即现形）；
 *        c) 其它 qid 的 (qid,w0) 普查（对焦动作消息可能走 0x007b002b 等队列）。
 *   2. MWF::ObjMsg::GetMessageId GOT 钩（libObj+0x0126cb40）：
 *        a) 全局 (LR,id) 普查（= docs/26 要求的 MSGHIT 密度测绘，上限 160 对）；
 *        b) 重点窗口命中即打点（LR 落在对焦动作/拍摄解析窗口）+ ObjMsg 头 8 字
 *           只读快照（供离线复现消息格式）。
 *   3. GetParam(id,Type) GOT 钩（libObj+0x0126bf44，只链式转发+打点）：
 *        重点窗口内记录 (LR,id,type) 三元组（判据参数类型分布）。
 *
 * 重点窗口（libObj 内偏移，来源：静态字符串 xref + .ARM.exidx 函数定界，
 * 详见 docs/41 探测报告）：
 *   0x49d2f0..0x49d514  ActionExeAfRangeLimitDrive 处理函数
 *   0x49d920..0x49dab4  ActionExeFocusHold 处理函数
 *   0x49ef8c..0x49f12c  ActionExeFocusContDrive 处理函数
 *   0x49f12c..0x49f318  ActionExeFocusDrive 处理函数        ★ 一次性对焦驱动
 *   0x5c6c68..0x5c6ca4  ActionExeRecordCapture 处理函数      ★ 拍摄触发
 *   0x9b8b94..0x9b9ba0  ParseStillDataPinCommand（StillData 图像数据 PIN）
 *   0x9b792c..0x9b8878  ParseRecCntInfoPinCommand（0x1003 快门计数，sfx13 既证）
 *
 * 日志：/tmp/jiritsu/afprobe.txt（flash 持久；钩内只做 ≤64B 小写入，
 * 普查快照 ≥5s 一次，防 docs/21 的输入线程写闪崩溃教训）。
 * 红线：零 .text 补丁、零 flash 写入（/tmp/jiritsu 归档除外）、纯 RAM、fail-closed。
 * ============================================================================
 */
#include "m3_sys.h"
#include "m3_gate.h"

/* ---------------- 常量（docs/15a/26/sfx13/remotekey 既证） ---------------- */
#define LOG_PATH        "/tmp/jiritsu/afprobe.txt"
#define QID_MAIN        0x007a0020u
#define GOT_RCV         0x0126d3e4u   /* osal_rcv_msg_tmo */
#define GOT_VALLOC      0x0126ce64u   /* osal_valloc_msg_wait */
#define GOT_SND         0x0126d5c8u   /* osal_snd_msg */
#define GOT_FREE        0x0126d2c0u   /* osal_free_msg */
#define MSG_GETID_GOT   0x0126cb40u   /* MWF::ObjMsg::GetMessageId() const */
#define GETPARAM_GOT    0x0126bf44u   /* GetParam(unsigned,Param::Type) */
#define PLT_LO          0x000ffc24u   /* libObj .plt 起（懒绑定桩区间） */
#define PLT_HI          0x00107a0cu
#define LIBOBJ_MAPSZ    0x011fd054u   /* libObj 映射尺寸（身份校验用） */

/* 重点窗口（libObj 偏移，半开区间 [lo,hi)） */
#define WIN_AFRNG_LO    0x0049d2f0u
#define WIN_AFRNG_HI    0x0049d514u
#define WIN_FHOLD_LO    0x0049d920u
#define WIN_FHOLD_HI    0x0049dab4u
#define WIN_FCONT_LO    0x0049ef8cu
#define WIN_FCONT_HI    0x0049f12c
#define WIN_FDRIVE_LO   0x0049f12cu
#define WIN_FDRIVE_HI   0x0049f318u
#define WIN_RECCAP_LO   0x005c6c68u
#define WIN_RECCAP_HI   0x005c6ca4u
#define WIN_STILLD_LO   0x009b8b94u
#define WIN_STILLD_HI   0x009b9ba0u
#define WIN_RECCNT_LO   0x009b792cu
#define WIN_RECCNT_HI   0x009b8878u

#define CENSUS_CAP      160u          /* (LR,id) 普查对上限 */
#define KEYS_CAP        64u           /* 输入 w0 码普查上限 */
#define QID_CAP         16u           /* 非主队列 (qid,w0) 普查上限 */
#define WINLOG_CAP      200u          /* 窗口命中日志条数上限 */
#define DUMP_CAP        12u           /* ObjMsg 头快照份数 */
#define FLUSH_GAP_MS    5000u         /* 普查快照最小间隔 */

/* ---------------- 基础设施（remotekey/sfx13 同款，逐插件自含） ---------------- */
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
    m3_syscall2(263 /*clock_gettime*/, 1 /*CLOCK_MONOTONIC*/, (long)&ts);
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
static int cas_try(volatile int *p)
{
    int old, tmp, one = 1;
    __asm__ volatile(
        "1: ldrex  %0, [%2]\n"
        "   cmp    %0, #0\n"
        "   bne    2f\n"
        "   strex  %1, %3, [%2]\n"
        "   cmp    %1, #0\n"
        "   bne    1b\n"
        "2:\n"
        : "=&r"(old), "=&r"(tmp)
        : "r"(p), "r"(one)
        : "cc", "memory");
    return old == 0;
}
static void cas_release(volatile int *p)
{
    __asm__ volatile("dmb" ::: "memory");
    *p = 0;
}

/* ---------------- 普查状态 ---------------- */
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static unsigned int (*g_orig_getid)(void *) = 0;
static void *(*g_orig_getprm)(void *, unsigned int, unsigned int) = 0;
static volatile int g_hook_lock = 0;
static volatile int g_id_state = 0;    /* 0=未挂 1=已挂 2=放弃 */
static volatile int g_prm_state = 0;

struct cen { unsigned int lr, id, n, seen; };
static struct cen g_cen[CENSUS_CAP];
static unsigned int g_ncen = 0;
struct keyc { unsigned int code, n, seen; };
static struct keyc g_keys[KEYS_CAP];
static unsigned int g_nkeys = 0;
struct qidc { unsigned int qid, w0, n, seen; };
static struct qidc g_qids[QID_CAP];
static unsigned int g_nqids = 0;
static volatile unsigned int g_winlog = 0;
static volatile unsigned int g_dumpn = 0;
static volatile unsigned int g_all_ids = 0;
static volatile unsigned int g_flush_ms = 0;
static volatile unsigned int g_retry_ms = 0;

/* 重点窗口判定：ra 为返回地址（已清 thumb 位）；0=否，1..7=窗口号 */
static int win_of(unsigned int ra)
{
    unsigned int o;
    if (!g_obj) return 0;
    if (ra < g_obj) return 0;
    o = ra - g_obj;
    if (o >= WIN_FDRIVE_LO && o < WIN_FDRIVE_HI) return 1;
    if (o >= WIN_FCONT_LO && o < WIN_FCONT_HI) return 2;
    if (o >= WIN_FHOLD_LO && o < WIN_FHOLD_HI) return 3;
    if (o >= WIN_AFRNG_LO && o < WIN_AFRNG_HI) return 4;
    if (o >= WIN_RECCAP_LO && o < WIN_RECCAP_HI) return 5;
    if (o >= WIN_STILLD_LO && o < WIN_STILLD_HI) return 6;
    if (o >= WIN_RECCNT_LO && o < WIN_RECCNT_HI) return 7;
    return 0;
}
static const char *win_name(int w)
{
    switch (w) {
    case 1: return "FDRIVE";
    case 2: return "FCONT";
    case 3: return "FHOLD";
    case 4: return "AFRNG";
    case 5: return "RECCAP";
    case 6: return "STILLD";
    case 7: return "RECCNT";
    default: return "-";
    }
}

static void cen_add(unsigned int lr, unsigned int id)
{
    unsigned int i;
    for (i = 0; i < g_ncen; i++) {
        if (g_cen[i].lr == lr && g_cen[i].id == id) { g_cen[i].n++; return; }
    }
    if (g_ncen >= CENSUS_CAP) return;
    g_cen[g_ncen].lr = lr;
    g_cen[g_ncen].id = id;
    g_cen[g_ncen].n = 1;
    g_ncen++;
}

static void objmsg_dump(void *self, unsigned int id, unsigned int ra, int w)
{
    unsigned int base = (unsigned int)((unsigned long)self & ~3u);
    unsigned int k;
    if (g_dumpn >= DUMP_CAP) return;
    if (!base || !in_seg(base, 32u)) return;
    g_dumpn++;
    Ls("DUMP"); Lkd(" w", (unsigned int)w); Lkh(" lr", ra); Lkh(" id", id); Lkh(" self", base);
    for (k = 0; k < 8u; k++) Lkh(" m", rd(base + k * 4u));
    Lnl();
}

/* ---------------- GetMessageId 钩（懒挂载 + fail-closed 身份校验） ---------------- */
static unsigned int getid_hook(void *self)
{
    unsigned int id = g_orig_getid ? g_orig_getid(self) : 0u;
    unsigned int ra = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1u);
    int w = win_of(ra);
    g_all_ids++;
    if (w) {
        if (g_winlog < WINLOG_CAP) {
            g_winlog++;
            Ls("MSG"); Lkd(" w", (unsigned int)w); Ls(" "); Ls(win_name(w));
            Lkh(" lr", ra); Lkh(" id", id); Lkd(" n", g_all_ids); Lnl();
            objmsg_dump(self, id, ra, w);
        }
    }
    cen_add(ra, id);
    return id;
}

/* GetParam 钩：窗口内记 (LR,id,type) */
static void *getprm_hook(void *self, unsigned int id, unsigned int type)
{
    void *p = g_orig_getprm ? g_orig_getprm(self, id, type) : 0;
    unsigned int ra = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1u);
    int w = win_of(ra);
    if (w && g_winlog < WINLOG_CAP) {
        g_winlog++;
        Ls("PRM"); Lkd(" w", (unsigned int)w); Ls(" "); Ls(win_name(w));
        Lkh(" lr", ra); Lkh(" id", id); Lkh(" ty", type); Lnl();
    }
    return p;
}

/* 身份校验（sfx13 同款）：0/PLT 桩=未解析→延后；libObj 映射内真身=已被人挂钩→放弃；
 * 映射外：thumb 位/对齐 + in_seg 过了才挂。返回 0=可挂，1=延后，2=放弃。 */
static int slot_identity(unsigned int slot, unsigned int cur)
{
    if (!cur) return 1;
    if (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI) return 1;
    if (cur >= g_obj && cur < g_obj + LIBOBJ_MAPSZ) return 2;
    if ((cur & 1u) ? !in_seg(cur - 1u, 4u) : ((cur & 3u) != 0u || !in_seg(cur, 4u))) return 2;
    return 0;
}

static void try_hook_getid(void)
{
    unsigned int slot, cur;
    if (g_id_state != 0u) return;
    if (!g_obj) return;
    slot = g_obj + MSG_GETID_GOT;
    if (!in_seg(slot, 4u)) return;
    cur = rd(slot);
    {
        int idn = slot_identity(slot, cur);
        if (idn == 1) return;
        if (idn == 2) { g_id_state = 2; Ls("getid identity fail"); Lkh(" cur", cur); Lnl(); return; }
    }
    if (!cas_try(&g_hook_lock)) return;
    g_orig_getid = (unsigned int (*)(void *))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&getid_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    g_id_state = 1;
    cas_release(&g_hook_lock);
    Ls("getid hook ok"); Lkh(" cur", cur); Lkh(" slot", slot); Lnl();
}

static void try_hook_getprm(void)
{
    unsigned int slot, cur;
    if (g_prm_state != 0u) return;
    if (!g_obj) return;
    slot = g_obj + GETPARAM_GOT;
    if (!in_seg(slot, 4u)) return;
    cur = rd(slot);
    {
        int idn = slot_identity(slot, cur);
        if (idn == 1) return;
        if (idn == 2) { g_prm_state = 2; Ls("getprm identity fail"); Lkh(" cur", cur); Lnl(); return; }
    }
    if (!cas_try(&g_hook_lock)) return;
    g_orig_getprm = (void *(*)(void *, unsigned int, unsigned int))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&getprm_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    g_prm_state = 1;
    cas_release(&g_hook_lock);
    Ls("getprm hook ok"); Lkh(" cur", cur); Lnl();
}

/* ---------------- 输入消息普查 + 节拍（osal_rcv_msg_tmo 链） ---------------- */
static void msg_census(unsigned int qid, void *m)
{
    unsigned int w0, i;
    if (!m || !in_seg((unsigned int)((unsigned long)m & ~3u), 16u)) return;
    w0 = ((unsigned int *)m)[0];
    if (qid == QID_MAIN) {
        for (i = 0; i < g_nkeys; i++) {
            if (g_keys[i].code == w0) { g_keys[i].n++; return; }
        }
        if (g_nkeys >= KEYS_CAP) return;
        g_keys[g_nkeys].code = w0;
        g_keys[g_nkeys].n = 1;
        g_nkeys++;
        /* 新码立即打一行（快门键码就是要抓这个） */
        Ls("KEY new"); Lkh(" w0", w0);
        Lkh(" w1", ((unsigned int *)m)[1]);
        Lkh(" w2", ((unsigned int *)m)[2]);
        Lkh(" w3", ((unsigned int *)m)[3]); Lnl();
    } else {
        for (i = 0; i < g_nqids; i++) {
            if (g_qids[i].qid == qid && g_qids[i].w0 == w0) { g_qids[i].n++; return; }
        }
        if (g_nqids >= QID_CAP) return;
        g_qids[g_nqids].qid = qid;
        g_qids[g_nqids].w0 = w0;
        g_qids[g_nqids].n = 1;
        g_nqids++;
        Ls("Q new"); Lkh(" q", qid); Lkh(" w0", w0); Lnl();
    }
}

static void snapshot_flush(long t)
{
    unsigned int i;
    if (g_flush_ms != 0 && (unsigned long)(t - (long)g_flush_ms) < FLUSH_GAP_MS) return;
    g_flush_ms = (unsigned int)t;
    Ls("SNAP ids="); Ld2(g_all_ids); Ls(" cen="); Ld2(g_ncen);
    Ls(" win="); Ld2(g_winlog); Ls(" keys="); Ld2(g_nkeys); Lnl();
    /* 只输出增量（计数有变化的项），防持续写闪（docs/21 教训） */
    for (i = 0; i < g_ncen; i++) {
        if (g_cen[i].n == g_cen[i].seen) continue;
        g_cen[i].seen = g_cen[i].n;
        Ls("C"); Lkd(" i", i); Lkh(" lr", g_cen[i].lr); Lkh(" id", g_cen[i].id);
        Lkd(" n", g_cen[i].n); Lnl();
    }
    for (i = 0; i < g_nkeys; i++) {
        if (g_keys[i].n == g_keys[i].seen) continue;
        g_keys[i].seen = g_keys[i].n;
        Ls("K"); Lkd(" i", i); Lkh(" w0", g_keys[i].code); Lkd(" n", g_keys[i].n); Lnl();
    }
    for (i = 0; i < g_nqids; i++) {
        if (g_qids[i].n == g_qids[i].seen) continue;
        g_qids[i].seen = g_qids[i].n;
        Ls("Q"); Lkd(" i", i); Lkh(" q", g_qids[i].qid); Lkh(" w0", g_qids[i].w0);
        Lkd(" n", g_qids[i].n); Lnl();
    }
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    long t = now_ms();
    if (rc == 0 && msg_out && *msg_out) msg_census(qid, *msg_out);
    if (g_id_state == 0u || g_prm_state == 0u) {
        if (g_retry_ms == 0 || (unsigned long)(t - (long)g_retry_ms) >= 250u) {
            g_retry_ms = (unsigned int)t;
            try_hook_getid();
            try_hook_getprm();
        }
    }
    snapshot_flush(t);
    return rc;
}

__attribute__((visibility("default")))
int m3_afprobe_marker(void) { return 0x4d33a701; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_afprobe: enter\n");
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    Lkh("obj", g_obj); Lnl();
    parse_maps();
    Ls("ctor done\n");
}
    ensure_log();
    Ls("m3_afprobe: enter (minimal test)\n");
");
    g_obj = find_base("libObj.so");
    Lkh("obj", g_obj); Lnl();
    parse_maps();
    Ls("ctor done: minimal (hooks disabled)\n");
");
}
