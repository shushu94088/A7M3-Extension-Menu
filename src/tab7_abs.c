/* m3_touch_abs.c - 菜单绝对触摸：点哪行就选哪行
 *
 * 触摸：qid=0x007b0026, w1=(x<<16)|y, w2=1 按下/0 抬起
 * 屏幕映射（经验标定）：sx = raw_x * 640 / 256, sy = raw_y * 480 / 256
 * 行矩形（.rodata 0x77d82c）：x=17, y=126, w=606, h=48, step=50 → row = (sy-126)/50
 * 驱动：合成 UP/DOWN/ENTER（osal_valloc_msg_wait + osal_snd_msg）
 * 门控：ViewSettingMenu onEvent 最近活跃才处理
 */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_RCV    0x0126d3e4u
#define GOT_VALLOC 0x0126ce64u
#define GOT_SND    0x0126d5c8u
#define GOT_FREE   0x0126d2c0u
#define PLT_LO     0x00100000u
#define PLT_HI     0x00107a10u
#define TEXT_GOT   0x8e5ae8u
#define VIEW_VT_OFF 0x87b600u
#define VIEW_EV_OFF 0x0ecu
#define VIEW_EV_REAL 0x218ebdu
#define ROOT_OFF   0xa673dcu
#define KEY_UP     0x003u
#define KEY_DOWN   0x030u
#define KEY_ENTER  0x1acu
#define KEY_LEFT   0x015u
#define KEY_RIGHT  0x1afu
#define QID_MAIN   0x007a0020u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_vu2 = 0, g_obj = 0;

static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static int (*g_free)(unsigned int, void *) = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static int (*g_real_view_ev)(void *, void *, void *) = 0;

static unsigned int g_qid = QID_MAIN;
static volatile unsigned int g_text_calls = 0;
static volatile unsigned int g_menu_act = 0;
static volatile int g_down = 0;
static volatile unsigned int g_x0, g_y0, g_x, g_y, g_t0, g_t;
static volatile unsigned int g_taps = 0, g_moves = 0, g_enters = 0, g_skip = 0;
static volatile int g_pend = 0;
static volatile unsigned int g_req_dir = 0, g_req_count = 0, g_req_enter = 0;
static volatile unsigned int g_inj_phase = 0;
static volatile unsigned int g_p_row = 0, g_p_cur = 0, g_p_n = 0, g_p_delta = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7abs.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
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
static unsigned int rd_slot(unsigned int a)
{
    if (!in_seg(a, 4)) return 0;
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
    if (g_snd(g_qid, msg) != 0) {
        if (g_free) g_free(g_qid, msg);
    }
}
static void send_key(unsigned int code)
{
    send_msg4(code, 0u, 1u, 0u);
    send_msg4(code, 0u, 0u, 0u);
}

/* 找当前显示的页：激活大类(state==2) 的 children[cat->selected - 1]；
 * 页的 selected = 当前行号（1 基）。 */
static unsigned int find_page(int *cur_row, int *nrows)
{
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int ncat = rd(root + 8u);
    if (ncat < 6u || ncat > 8u || !in_seg(ch, 32u)) return 0;
    for (unsigned int i = 0; i < ncat; i++) {
        unsigned int cat = rd(ch + i * 4u);
        if (!in_seg(cat, 40u)) continue;
        if (rd(cat + 0x24u) != 2u) continue;          /* 只认激活大类 */
        unsigned int parr = rd(cat + 4u);
        unsigned int np = rd(cat + 8u);
        if (!in_seg(parr, 8u) || np == 0u || np > 16u) continue;
        unsigned int csel = rd(cat + 0x18u);          /* 当前页号(1基) */
        unsigned int idx = (csel >= 1u && csel <= np) ? (csel - 1u) : 0u;
        unsigned int pg = rd(parr + idx * 4u);
        if (!in_seg(pg, 40u)) continue;
        unsigned int cnt = rd(pg + 8u);
        unsigned int sel = rd(pg + 0x18u);
        if (cnt == 0u || cnt > 12u) continue;
        if (sel < 1u || sel > cnt) sel = 1u;
        *cur_row = (int)sel - 1;
        *nrows = (int)cnt;
        return pg;
    }
    return 0;
}

static int view_ev_hook(void *self, void *ev, void *arg)
{
    g_menu_act = g_text_calls;
    if (g_real_view_ev) return g_real_view_ev(self, ev, arg);
    return 0;
}

static void drain(void)
{
    if (!g_pend) return;
    g_pend = 0;
    Ls("TAP"); Lkv("n", g_taps); Lkv("mv", g_moves); Lkv("en", g_enters); Lkv("sk", g_skip);
    Lkv(" row", g_p_row); Lkv("cur", g_p_cur); Lkv("nr", g_p_n); Lkv("d", g_p_delta);
    Lkv(" rawx", g_x0); Lkv("rawy", g_y0);
    Lnl();
}

static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 7u) == 0u) {
        drain();
        /* 按键状态机：按下 -> 隔几帧 -> 抬起；每步只发一条消息 */
        if (g_inj_phase == 0u) {
            if (g_req_count > 0u) {
                send_msg4(g_req_dir, 0u, 1u, 0u);
                g_inj_phase = 1u;
            } else if (g_req_enter) {
                g_req_enter = 0u;
                send_msg4(KEY_ENTER, 0u, 1u, 0u);
                g_inj_phase = 1u;
            }
        } else if (g_inj_phase == 1u) {
            unsigned int code = (g_req_count > 0u) ? g_req_dir : KEY_ENTER;
            send_msg4(code, 0u, 0u, 0u);
            g_inj_phase = 0u;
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
    /* 先处理滑动（全局）：上/下/左/右 -> 方向键 */
    if (dx <= -30 || dx >= 30 || dy <= -30 || dy >= 30) {
        unsigned int code;
        if (dy >= 30 || dy <= -30) code = (dy > 0) ? KEY_DOWN : KEY_UP;
        else code = (dx > 0) ? KEY_RIGHT : KEY_LEFT;
        g_req_dir = code; g_req_count = 1u;
        g_moves++;
        g_pend = 1;
        return rc;
    }
    if (dur > 60u) return rc;   /* 长按不算轻点 */

    g_taps++;

    int sy = (int)((g_y0 * 480u) / 256u);
    int sx = (int)((g_x0 * 640u) / 256u);
    /* 只在菜单行区域内生效：y 126..424、x 17..623；顶栏/标题栏一律忽略 */
    if (sy < 126 || sy > 424 || sx < 17 || sx > 623) { g_skip++; g_pend = 1; return rc; }
    int row = (sy - 126) / 50;
    if (row < 0) row = 0;
    if (row > 5) row = 5;

    int cur = 0, nrows = 0;
    unsigned int pg = find_page(&cur, &nrows);
    if (!pg || nrows <= 0) { g_skip++; g_pend = 1; return rc; }
    if (row >= nrows) row = nrows - 1;

    g_p_row = (unsigned int)row; g_p_cur = (unsigned int)cur; g_p_n = (unsigned int)nrows;
    if (row == cur) {
        g_req_enter = 1u; g_enters++; g_p_delta = 0;
    } else {
        /* 直接写页节点的 selected（1 基），让引擎自己重绘 */
        *(volatile unsigned int *)(pg + 0x18u) = (unsigned int)(row + 1);
        __asm__ volatile("dsb" ::: "memory");
        g_p_delta = (unsigned int)(row > cur ? row - cur : cur - row);
        g_moves++;
    }
    g_pend = 1;
    return rc;
}

__attribute__((visibility("default")))
int m3_touch_abs_marker(void) { return 0x4d330071; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_touch_abs: enter\n");
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj || !g_vu2) { Ls("no libs\n"); return; }
    parse_maps();
    Lkh("obj", g_obj); Lkh("vu2", g_vu2); Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int s_rcv = g_obj + GOT_RCV;
    unsigned int cur = rd_slot(s_rcv);
    Lkh("rcv", s_rcv); Lkh("cur", cur); Lkv("off", cur - g_obj); Lnl();
    if (!in_seg(s_rcv, 4u)) { Ls("rcv unmapped\n"); return; }
    if (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI) { Ls("PLT stub -> skip\n"); return; }

    g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd_slot(g_obj + GOT_VALLOC);
    g_snd = (int (*)(unsigned int, void *))rd_slot(g_obj + GOT_SND);
    g_free = (int (*)(unsigned int, void *))rd_slot(g_obj + GOT_FREE);
    Lkh("valloc", (unsigned int)g_valloc); Lkh("snd", (unsigned int)g_snd); Lnl();
    if (!g_valloc || !g_snd) { Ls("osal missing\n"); return; }

    g_orig_rcv = (int (*)(unsigned int, void **, int))cur;
    mprotect_rw(s_rcv & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)s_rcv = (unsigned int)&rcv_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("touch abs installed\n");

    unsigned int vslot = g_vu2 + VIEW_VT_OFF + VIEW_EV_OFF;
    unsigned int curv = rd_slot(vslot);
    Lkh("view", vslot); Lkh("cur", curv); Lkv("off", curv - g_vu2); Lnl();
    if (in_seg(vslot, 4u) && curv && curv != (unsigned int)&view_ev_hook) {
        g_real_view_ev = (int (*)(void *, void *, void *))curv;
        mprotect_rw(vslot & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)vslot = (unsigned int)&view_ev_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("view hook ok\n");
    } else {
        Ls("view slot mismatch\n");
    }

    if (in_seg(g_vu2 + TEXT_GOT, 4u)) {
        g_real_st = (void (*)(void *, unsigned))(g_obj + 0x10dcc5u);
        mprotect_rw((g_vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)(g_vu2 + TEXT_GOT) = (unsigned int)&st_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("text hook ok\n");
    }
}
