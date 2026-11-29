/* m3_touch_final.c - 绝对触摸（基于菜单实例真实状态）
 *
 * 状态字段（真机验证）：self+0x1e0 = 当前行(0基), +0x1d4 = 大类(1基), +0x1d8 = 页(1基),
 *                        +0x1c8 = 大类数, +0x1cc = 页数, +0x1d0 = 行数
 * 触摸：qid 0x007b0026, w1=(x<<16)|y, w2=1/0
 * 注入：osal_valloc_msg_wait + osal_snd_msg
 */
#include "m3_sys.h"
#include "m3_log.h"

#define VT_BASE     0x8d5498u
#define VT_EXT      0x8cf2d8u
#define SLOT        0x1acu
#define GOT_RCV     0x0126d3e4u
#define GOT_VALLOC  0x0126ce64u
#define GOT_SND     0x0126d5c8u
#define GOT_FREE    0x0126d2c0u
#define PLT_LO      0x00100000u
#define PLT_HI      0x00107a10u
#define TEXT_GOT    0x8e5ae8u
#define KEY_UP      0x003u
#define KEY_DOWN    0x030u
#define KEY_LEFT    0x015u
#define KEY_RIGHT   0x1afu
#define KEY_ENTER   0x1acu
#define QID_MAIN    0x007a0020u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_vu2 = 0, g_obj = 0;

static unsigned int g_orig_base = 0, g_orig_ext = 0;
static volatile unsigned int g_self = 0;

static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static int (*g_free)(unsigned int, void *) = 0;
static void (*g_real_st)(void *, unsigned) = 0;

static unsigned int g_qid = QID_MAIN;
static volatile unsigned int g_text_calls = 0;
static volatile int g_down = 0;
static volatile unsigned int g_x0, g_y0, g_x, g_y, g_t0, g_t;
static volatile unsigned int g_req_dir = 0, g_req_count = 0, g_req_enter = 0, g_phase = 0;
static volatile unsigned int g_taps = 0, g_moves = 0, g_enters = 0, g_skips = 0;
static volatile int g_pend = 0;
static volatile unsigned int g_p_row = 0, g_p_cur = 0, g_p_delta = 0, g_p_kind = 0;
static volatile unsigned int g_lines = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7fin.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
static void Lkd(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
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
        if (e > s) { segs[c].start = s; segs[c].end = e; c++; }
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
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void send_msg4(unsigned int w0, unsigned int w1, unsigned int w2, unsigned int w3)
{
    void *msg = 0;
    if (!g_valloc || !g_snd) return;
    if (g_valloc(g_qid, &msg, 16u, 100) != 0 || !msg) return;
    unsigned int *w = (unsigned int *)msg;
    w[0] = w0; w[1] = w1; w[2] = w2; w[3] = w3;
    __asm__ volatile("dsb" ::: "memory");
    if (g_snd(g_qid, msg) != 0) { if (g_free) g_free(g_qid, msg); }
}

static int w_base(unsigned int a, unsigned int b, unsigned int c, unsigned int d)
{
    if (!g_self) g_self = a;
    return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_base)(a, b, c, d);
}
static int w_ext(unsigned int a, unsigned int b, unsigned int c, unsigned int d)
{
    if (!g_self) g_self = a;
    return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_ext)(a, b, c, d);
}

static void drain(void)
{
    if (!g_pend) return;
    g_pend = 0;
    Ls("TAP"); Lkd("n", g_taps); Lkd("mv", g_moves); Lkd("en", g_enters); Lkd("sk", g_skips);
    Lkd(" kind", g_p_kind); Lkd("row", g_p_row); Lkd("cur", g_p_cur); Lkd("d", g_p_delta);
    Lkd("rawy", g_y0); Lnl();
}

static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 7u) == 0u) {
        drain();
        if (g_phase == 0u) {
            if (g_req_count > 0u) { send_msg4(g_req_dir, 0u, 1u, 0u); g_phase = 1u; }
            else if (g_req_enter) { g_req_enter = 0u; send_msg4(KEY_ENTER, 0u, 1u, 0u); g_phase = 1u; }
        } else if (g_phase == 1u) {
            unsigned int code = (g_req_count > 0u) ? g_req_dir : KEY_ENTER;
            send_msg4(code, 0u, 0u, 0u);
            g_phase = 0u;
            if (g_req_count > 0u) g_req_count--;
        }
    }
    if (g_real_st) g_real_st(sprite, id);
}

static int rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_orig_rcv(qid, msg_out, timeout);
    if (rc != 0 || !msg_out || !*msg_out) return rc;
    unsigned int q = qid & 0x00ffffffu;
    const unsigned int *w = (const unsigned int *)*msg_out;
    if (q == QID_MAIN) { g_qid = qid; return rc; }
    if (q != 0x007b0026u) return rc;

    unsigned int packed = w[1], st = w[2], t = (w[3] >> 16) & 0xffffu;
    unsigned int x = (packed >> 16) & 0xffffu, y = packed & 0xffffu;
    if (st == 1u) {
        if (!g_down) { g_down = 1; g_x0 = x; g_y0 = y; g_t0 = t; }
        g_x = x; g_y = y; g_t = t;
        return rc;
    }
    if (st != 0u || !g_down) return rc;
    g_down = 0;

    int dx = (int)g_x - (int)g_x0, dy = (int)g_y - (int)g_y0;
    unsigned int dur = (t >= g_t0) ? (t - g_t0) : (0x10000u - g_t0 + t);

    /* 滑动：全局方向键 */
    if (dx <= -30 || dx >= 30 || dy <= -30 || dy >= 30) {
        unsigned int code = (dy >= 30 || dy <= -30) ? ((dy > 0) ? KEY_DOWN : KEY_UP)
                                                    : ((dx > 0) ? KEY_RIGHT : KEY_LEFT);
        g_req_dir = code; g_req_count = 1u; g_moves++; g_p_kind = 2u; g_pend = 1;
        return rc;
    }
    if (dur > 80u) return rc;

    g_taps++;
    unsigned int self = g_self;
    if (!self || !in_seg(self, 0x1e4u)) { g_skips++; g_p_kind = 9u; g_pend = 1; return rc; }

    int sy = (int)((g_y0 * 480u) / 256u);
    int sx = (int)((g_x0 * 640u) / 256u);
    int ncat = (int)rd(self + 0x1c8u);
    int cur_cat = (int)rd(self + 0x1d4u);
    int nrows = (int)rd(self + 0x1d0u);
    int cur_row = (int)rd(self + 0x1e0u);
    if (cur_cat < 1) cur_cat = 1;
    if (cur_row < 0) cur_row = 0;

    if (sy < 126) {
        /* 顶栏：x -> 大类序号 */
        int idx = (sx - 17) / 86;
        if (idx < 0) idx = 0;
        if (ncat > 0 && idx > ncat - 1) idx = ncat - 1;
        int target = idx + 1;
        int d = target - cur_cat;
        g_p_kind = 1u; g_p_row = (unsigned int)target; g_p_cur = (unsigned int)cur_cat;
        if (d != 0) {
            g_req_dir = (d > 0) ? KEY_RIGHT : KEY_LEFT;
            g_req_count = (unsigned int)(d < 0 ? -d : d);
            g_moves++;
            g_p_delta = (unsigned int)(d < 0 ? -d : d);
        } else {
            g_skips++;
        }
        g_pend = 1;
        return rc;
    }

    int row = (sy - 126) / 50;
    if (row < 0) row = 0;
    if (nrows > 0 && row > nrows - 1) row = nrows - 1;
    g_p_kind = 3u; g_p_row = (unsigned int)row; g_p_cur = (unsigned int)cur_row;
    if (row == cur_row) {
        g_req_enter = 1u; g_enters++;
    } else {
        int d = row - cur_row;
        g_req_dir = (d > 0) ? KEY_DOWN : KEY_UP;
        g_req_count = (unsigned int)(d < 0 ? -d : d);
        g_moves++;
        g_p_delta = (unsigned int)(d < 0 ? -d : d);
    }
    g_pend = 1;
    return rc;
}

__attribute__((visibility("default")))
int m3_touch_final_marker(void) { return 0x4d3300a0; }

static void hook_slot(unsigned int slot, unsigned int fn, unsigned int *orig)
{
    unsigned int cur = rd(slot);
    if (!in_seg(slot, 4u) || !cur) return;
    *orig = cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = fn;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_final: enter\n");
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj || !g_vu2) { Ls("no libs\n"); return; }
    parse_maps();
    Lkh("obj", g_obj); Lkh("vu2", g_vu2); Lnl();

    hook_slot(g_vu2 + VT_BASE + SLOT, (unsigned int)&w_base, &g_orig_base);
    hook_slot(g_vu2 + VT_EXT + SLOT, (unsigned int)&w_ext, &g_orig_ext);
    Ls("update hooked\n");

    unsigned int s_rcv = g_obj + GOT_RCV;
    unsigned int cur = rd(s_rcv);
    Lkh("rcv", s_rcv); Lkh("cur", cur); Lkd("off", cur - g_obj); Lnl();
    if (in_seg(s_rcv, 4u) && cur && !(cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI)) {
        g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd(g_obj + GOT_VALLOC);
        g_snd = (int (*)(unsigned int, void *))rd(g_obj + GOT_SND);
        g_free = (int (*)(unsigned int, void *))rd(g_obj + GOT_FREE);
        if (g_valloc && g_snd) {
            g_orig_rcv = (int (*)(unsigned int, void **, int))cur;
            mprotect_rw(s_rcv & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)s_rcv = (unsigned int)&rcv_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("touch hooked\n");
        }
    }

    if (in_seg(g_vu2 + TEXT_GOT, 4u)) {
        g_real_st = (void (*)(void *, unsigned))(g_obj + 0x10dcc5u);
        mprotect_rw((g_vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)(g_vu2 + TEXT_GOT) = (unsigned int)&st_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("text hooked\n");
    }
    Ls("ctor done\n");
}
