/* m3_imgprobe.c - A7M3 4.04 图像数据管线只读探针（Multiple Exposure Phase A）
 * ============================================================================
 * 用途：为「多重曝光」定位拍摄后图像数据（JPEG/RAW/像素）在内存中的流转。
 * 纯观测：不改数据、不驱动拍摄，只做钩子转发 + 有界日志。
 *
 * 观测通道（全部 fail-closed）：
 *   1. MprIf::PlayStillSingle GOT 钩（libObj+0x0126c2fc，m3_pbfocus 既证钩位）：
 *      记录回调 LR + 参数字（含 exif_buf / PixelBufferArea 描述符指针），
 *      并对 in_seg 的描述符做头 12 字只读快照 → 解出缓冲区虚址/长度。
 *   2. MprIf::SetExifInfo GOT 钩（libObj+0x0126b4f4，m3_sfx13 既证"拍照完成"信号）：
 *      记录 LR/参数 + 拍照计数 → 各观测的时序对齐锚点。
 *   3. MWF::ObjMsg::GetMessageId GOT 钩（libObj+0x0126cb40）：
 *      LR 窗口命中打点：
 *        0x9b8b94..0x9b9ba0  ParseStillDataPinCommand（StillData 图像数据 PIN ★）
 *        0x9b792c..0x9b8878  ParseRecCntInfoPinCommand（0x1003 快门计数，sfx13 既证）
 *        0x5c6c68..0x5c6ca4  ActionExeRecordCapture（拍摄触发动作）
 *      + (LR,id) 普查（上限 120 对）。
 *   4. osal_rcv_msg_tmo GOT 链：节拍（懒挂载重试）+ 普查快照节流落盘（≥5s）。
 *   5. 启动一次性：/proc/self/maps 大 RW 区清单（≥1MB，图像缓冲区候选）。
 *
 * 静态线索（离线已证，详见 docs/41 探测报告）：
 *   - libmpr 导出：MprIf::GetStillPixelInfo(EntryId) 0x8607a5、
 *     EncodeStill 0x85ecdb、WriteStill 0x85ed3b/0x85ed19、FlushWriteStill 0x85edad、
 *     MakeWriteStillImage 0x85ee15、DrawPixels 0x866e39/0x866e69（Thumb）；
 *     [DCF] EncodeStillOnMemory(srcVirtAddr/srcSizeX/srcSizeY → dstBufVirtAddr) 机内 JPEG 编码；
 *   - libBizFw 导出：SdfCh::decodeJpeg / paintImage / copyImage / resizeRotate
 *     （硬件图像处理通道，JPEG 解码/贴图候选）；
 *   - libmpr write_still_info_dumper::find_head_and_tail(JpgInfoArea) = JPEG 首尾指针。
 *
 * 日志：/tmp/jiritsu/imgprobe.txt。红线：零 .text 补丁、纯 RAM、fail-closed、只读。
 * ============================================================================
 */
#include "m3_sys.h"
#include "m3_gate.h"

#define LOG_PATH        "/tmp/jiritsu/imgprobe.txt"
#define GOT_RCV         0x0126d3e4u   /* osal_rcv_msg_tmo */
#define MSG_GETID_GOT   0x0126cb40u   /* MWF::ObjMsg::GetMessageId() const */
#define PLAY_SINGLE_GOT 0x0126c2fcu   /* MprIf::PlayStillSingle */
#define SET_EXIF_GOT    0x0126b4f4u   /* MprIf::SetExifInfo */
#define PLT_LO          0x000ffc24u
#define PLT_HI          0x00107a0cu
#define LIBOBJ_MAPSZ    0x011fd054u

#define WIN_STILLD_LO   0x009b8b94u   /* ParseStillDataPinCommand */
#define WIN_STILLD_HI   0x009b9ba0u
#define WIN_RECCNT_LO   0x009b792cu   /* ParseRecCntInfoPinCommand */
#define WIN_RECCNT_HI   0x009b8878u
#define WIN_RECCAP_LO   0x005c6c68u   /* ActionExeRecordCapture */
#define WIN_RECCAP_HI   0x005c6ca4u

#define CENSUS_CAP      120u
#define WINLOG_CAP      160u
#define ARGLOG_CAP      48u           /* PlayStillSingle/SetExifInfo 参数日志上限 */
#define DUMP_CAP        16u           /* 描述符快照份数 */
#define MAPS_CAP        24u
#define FLUSH_GAP_MS    5000u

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

/* ---------------- 状态 ---------------- */
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static unsigned int (*g_orig_getid)(void *) = 0;
static int (*g_orig_play)(unsigned int, unsigned int, unsigned int, unsigned int) = 0;
static int (*g_orig_exif)(unsigned int, unsigned int) = 0;
static volatile int g_hook_lock = 0;
static volatile int g_id_state = 0, g_play_state = 0, g_exif_state = 0;

struct cen { unsigned int lr, id, n, seen; };
static struct cen g_cen[CENSUS_CAP];
static unsigned int g_ncen = 0;
static volatile unsigned int g_winlog = 0;
static volatile unsigned int g_arglog = 0;
static volatile unsigned int g_dumpn = 0;
static volatile unsigned int g_shots = 0;
static volatile unsigned int g_plays = 0;
static volatile unsigned int g_flush_ms = 0;
static volatile unsigned int g_retry_ms = 0;

static int win_of(unsigned int ra)
{
    unsigned int o;
    if (!g_obj || ra < g_obj) return 0;
    o = ra - g_obj;
    if (o >= WIN_STILLD_LO && o < WIN_STILLD_HI) return 1;
    if (o >= WIN_RECCNT_LO && o < WIN_RECCNT_HI) return 2;
    if (o >= WIN_RECCAP_LO && o < WIN_RECCAP_HI) return 3;
    return 0;
}
static const char *win_name(int w)
{
    switch (w) {
    case 1: return "STILLD";
    case 2: return "RECCNT";
    case 3: return "RECCAP";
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

/* 描述符只读快照：地址过 in_seg 才读 12 字 */
static void desc_dump(const char *tag, unsigned int p)
{
    unsigned int base = p & ~3u, k;
    if (g_dumpn >= DUMP_CAP) return;
    if (!base || !in_seg(base, 48u)) return;
    g_dumpn++;
    Ls("DESC "); Ls(tag); Lkh(" p", p);
    for (k = 0; k < 12u; k++) Lkh(" m", rd(base + k * 4u));
    Lnl();
}

/* ---------------- GetMessageId 钩 ---------------- */
static unsigned int getid_hook(void *self)
{
    unsigned int id = g_orig_getid ? g_orig_getid(self) : 0u;
    unsigned int ra = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1u);
    int w = win_of(ra);
    if (w && g_winlog < WINLOG_CAP) {
        g_winlog++;
        Ls("MSG"); Lkd(" w", (unsigned int)w); Ls(" "); Ls(win_name(w));
        Lkh(" lr", ra); Lkh(" id", id); Lnl();
    }
    cen_add(ra, id);
    return id;
}

/* ---------------- PlayStillSingle / SetExifInfo 钩（pbfocus/sfx13 既证钩位） ---------------- */
static int play_hook(unsigned int a, unsigned int b, unsigned int c, unsigned int d)
{
    unsigned int ra = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1u);
    g_plays++;
    if (g_arglog < ARGLOG_CAP) {
        g_arglog++;
        Ls("PLAY"); Lkh(" lr", ra); Lkh(" a", a); Lkh(" b", b); Lkh(" c", c); Lkh(" d", d); Lnl();
        desc_dump("play-a", a);
        desc_dump("play-b", b);
        desc_dump("play-c", c);
        desc_dump("play-d", d);
    }
    return g_orig_play ? g_orig_play(a, b, c, d) : 1;
}

static int exif_hook(unsigned int a, unsigned int b)
{
    unsigned int ra = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1u);
    g_shots++;
    if (g_arglog < ARGLOG_CAP) {
        g_arglog++;
        Ls("SHOT"); Lkd(" n", g_shots); Lkh(" lr", ra); Lkh(" a", a); Lkh(" b", b); Lnl();
        desc_dump("exif-a", a);
        desc_dump("exif-b", b);
    }
    return g_orig_exif ? g_orig_exif(a, b) : 1;
}

/* ---------------- 身份校验 + 懒挂载 ---------------- */
static int slot_identity(unsigned int cur)
{
    if (!cur) return 1;
    if (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI) return 1;
    if (cur >= g_obj && cur < g_obj + LIBOBJ_MAPSZ) return 2;
    if ((cur & 1u) ? !in_seg(cur - 1u, 4u) : ((cur & 3u) != 0u || !in_seg(cur, 4u))) return 2;
    return 0;
}

static void hook_one(unsigned int off, void *mine, void **orig_out, volatile int *state, const char *name)
{
    unsigned int slot, cur;
    int idn;
    if (*state != 0u || !g_obj) return;
    slot = g_obj + off;
    if (!in_seg(slot, 4u)) return;
    cur = rd(slot);
    idn = slot_identity(cur);
    if (idn == 1) return;
    if (idn == 2) { *state = 2; Ls(name); Ls(" identity fail"); Lkh(" cur", cur); Lnl(); return; }
    if (!cas_try(&g_hook_lock)) return;
    *orig_out = (void *)cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)mine;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *state = 1;
    cas_release(&g_hook_lock);
    Ls(name); Ls(" hook ok"); Lkh(" cur", cur); Lkh(" slot", slot); Lnl();
}

/* ---------------- maps 大 RW 区一次性清单 ---------------- */
static void log_big_maps(void)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    unsigned long i = 0;
    unsigned int cnt = 0;
    while (i < n && cnt < MAPS_CAP) {
        unsigned long le = i, p;
        unsigned int s = 0, e = 0;
        int perm_ok = 0;
        while (le < n && mbuf[le] != '\n') le++;
        p = i;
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
        /* 权限段：" rwxp" 形式，找 'w' */
        {
            unsigned long q = p;
            while (q < le && mbuf[q] != ' ') q++;
            if (q < le && q + 1 < le && mbuf[q + 1] == 'w') perm_ok = 1;
        }
        if (perm_ok && e > s && (e - s) >= 0x100000u) {
            Ls("MAPRW"); Lkh(" s", s); Lkh(" e", e); Lkd(" mb", (e - s) >> 20); Lnl();
            cnt++;
        }
        i = le + 1;
    }
}

static void snapshot_flush(long t)
{
    unsigned int i;
    if (g_flush_ms != 0 && (unsigned long)(t - (long)g_flush_ms) < FLUSH_GAP_MS) return;
    g_flush_ms = (unsigned int)t;
    Ls("SNAP shots="); Ld2(g_shots); Ls(" plays="); Ld2(g_plays);
    Ls(" cen="); Ld2(g_ncen); Ls(" win="); Ld2(g_winlog); Lnl();
    /* 只输出增量，防持续写闪（docs/21 教训） */
    for (i = 0; i < g_ncen; i++) {
        if (g_cen[i].n == g_cen[i].seen) continue;
        g_cen[i].seen = g_cen[i].n;
        Ls("C"); Lkd(" i", i); Lkh(" lr", g_cen[i].lr); Lkh(" id", g_cen[i].id);
        Lkd(" n", g_cen[i].n); Lnl();
    }
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    long t = now_ms();
    (void)qid; (void)msg_out;
    if (g_id_state == 0u || g_play_state == 0u || g_exif_state == 0u) {
        if (g_retry_ms == 0 || (unsigned long)(t - (long)g_retry_ms) >= 250u) {
            g_retry_ms = (unsigned int)t;
            hook_one(MSG_GETID_GOT, (void *)&getid_hook, (void **)&g_orig_getid, &g_id_state, "getid");
            hook_one(PLAY_SINGLE_GOT, (void *)&play_hook, (void **)&g_orig_play, &g_play_state, "play");
            hook_one(SET_EXIF_GOT, (void *)&exif_hook, (void **)&g_orig_exif, &g_exif_state, "exif");
        }
    }
    snapshot_flush(t);
    return rc;
}

__attribute__((visibility("default")))
int m3_imgprobe_marker(void) { return 0x4d336701; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot, cur;
    ensure_log();
    Ls("m3_imgprobe v1: enter (read-only)\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    Lkh("obj", g_obj); Lnl();
    log_big_maps();

    slot = g_obj + GOT_RCV;
    if (in_seg(slot, 4u)) {
        cur = rd(slot);
        if (!cur || (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI)) {
            Ls("rcv slot unresolved -> no chain (fail-closed)\n");
        } else {
            g_next_rcv = (int (*)(unsigned int, void **, int))cur;
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&rcv_chain;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("rcv chain on"); Lkh(" next", cur); Lnl();
        }
    }

    hook_one(MSG_GETID_GOT, (void *)&getid_hook, (void **)&g_orig_getid, &g_id_state, "getid");
    hook_one(PLAY_SINGLE_GOT, (void *)&play_hook, (void **)&g_orig_play, &g_play_state, "play");
    hook_one(SET_EXIF_GOT, (void *)&exif_hook, (void **)&g_orig_exif, &g_exif_state, "exif");
    Ls("ctor done: probe armed (read-only)\n");
}
