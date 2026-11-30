/* m3_touch_nav.c - 菜单触摸：手势 -> 合成按键
 *
 * 触摸：qid=0x007b0026，w0=0x01000000，w1=(x<<16)|y，w2=1 按下/0 抬起，w3 高16=时间戳
 * 注入：osal_valloc_msg_wait + osal_snd_msg 往主输入队列(0x007a0020)塞按键消息
 *   w0=键码, w1=0, w2=1 按下 / 0 抬起, w3=0
 * 键码（doc 21 实测）：UP=0x003 DOWN=0x030 LEFT=0x015 RIGHT=0x1af ENTER=0x1ac MENU=0x1ab
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_gate.h"  /* 安全件三件套：M3_OFF 门禁 + boot_guard 自熔断（docs/40 §5） */

#define GOT_RCV        0x0126d3e4u
#define GOT_VALLOC     0x0126ce64u
#define GOT_SND        0x0126d5c8u
#define GOT_FREE       0x0126d2c0u
#define PLT_LO         0x00100000u
#define PLT_HI         0x00107a10u
#define QID_MAIN       0x007a0020u
#define KEY_UP         0x003u
#define KEY_DOWN       0x030u
#define KEY_LEFT       0x015u
#define KEY_RIGHT      0x1afu
#define KEY_ENTER      0x1acu
#define TEXT_GOT       0x8e5ae8u
#define VIEW_VT_OFF    0x87b600u
#define VIEW_EV_OFF    0x0ecu
#define VIEW_EV_REAL   0x218ebdu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static int (*g_free)(unsigned int, void *) = 0;
static unsigned int g_qid = QID_MAIN;

static volatile int g_down = 0;
static volatile int g_touch_on = 0;
static void cfg_refresh_touch(void)
{
    extern int m3_open(const char *, int);
    int fd = m3_open("/tmp/jiritsu/m3cfg.bin", M3_O_RDONLY);
    if (fd < 0) return;
    unsigned char b[3] = { 0, 0, 0 };
    long n = m3_read(fd, b, 3);
    m3_close(fd);
    if (n >= 3) g_touch_on = (b[2] & 1u);
}
static volatile unsigned int g_x0, g_y0, g_x, g_y, g_t0, g_t;
static volatile unsigned int g_gestures = 0, g_key_inj = 0;
static volatile int g_ev_pending = 0;
static volatile unsigned int g_ev_code = 0, g_ev_kind = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0;
static int (*g_real_view_ev)(void *, void *, void *) = 0;
static volatile unsigned int g_menu_act = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7touch.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static unsigned int rd_slot(unsigned int a)
{
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static int view_ev_hook(void *self, void *ev, void *arg)
{
    g_menu_act = g_text_calls;
    if (g_real_view_ev) return g_real_view_ev(self, ev, arg);
    return 0;
}

static void drain(void);
static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 7u) == 0u) drain();
    if (g_real_st) g_real_st(sprite, id);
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
    g_key_inj++;
    send_msg4(code, 0u, 0u, 0u);
}

static int rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_orig_rcv(qid, msg_out, timeout);
    if (rc != 0 || !msg_out || !*msg_out) return rc;
    unsigned int q = qid & 0x00ffffffu;
    const unsigned int *w = (const unsigned int *)*msg_out;

    if (q != 0x007b0026u) {
        if (q == QID_MAIN) {
            g_qid = qid;   /* 记住主输入队列的完整 qid */
            if (g_ev_pending) {
                /* 占位，不修改任何消息 */
            }
        }
        return rc;
    }

    unsigned int packed = w[1];
    unsigned int st = w[2];
    unsigned int t = (w[3] >> 16) & 0xffffu;
    unsigned int x = (packed >> 16) & 0xffffu, y = packed & 0xffffu;

    if (st == 1u) {
        if (!g_down) { g_down = 1; g_x0 = x; g_y0 = y; g_t0 = t; }
        g_x = x; g_y = y; g_t = t;
    } else if (st == 0u && g_down) {
        g_down = 0;
        int dx = (int)g_x - (int)g_x0;
        int dy = (int)g_y - (int)g_y0;
        unsigned int dur = (t >= g_t0) ? (t - g_t0) : (0x10000u - g_t0 + t);
        g_gestures++;
        cfg_refresh_touch();
        if (!g_touch_on) { g_ev_pending = 1; g_ev_kind = 0x98; return rc; }
        {
            unsigned int idle = g_text_calls - g_menu_act;
            if (idle > 600u) {
                g_ev_code = 0u; g_ev_kind = 0x99u; g_ev_pending = 1;
                return rc;   /* 菜单不活跃：不注入，避免拍摄界面误触 */
            }
        }
        if (dx > -30 && dx < 30 && dy > -30 && dy < 30 && dur < 60u) {
            g_ev_code = KEY_ENTER; g_ev_kind = 0x10; g_ev_pending = 1;
            send_key(KEY_ENTER);
        } else if (dy > 30 || dy < -30) {
            if (dy > 0) { g_ev_code = KEY_DOWN; g_ev_kind = 0x11; }
            else { g_ev_code = KEY_UP; g_ev_kind = 0x12; }
            g_ev_pending = 1;
            send_key(g_ev_code);
        } else if (dx > 30 || dx < -30) {
            if (dx > 0) { g_ev_code = KEY_RIGHT; g_ev_kind = 0x13; }
            else { g_ev_code = KEY_LEFT; g_ev_kind = 0x14; }
            g_ev_pending = 1;
            send_key(g_ev_code);
        }
    }
    return rc;
}

static void drain(void)
{
    if (!g_ev_pending) return;
    g_ev_pending = 0;
    Ls("G"); Lkv("n", g_gestures); Lkv("inj", g_key_inj);
    Lkv("code", g_ev_code); Lkv("kind", g_ev_kind);
    Lkv(" x0", g_x0); Lkv("y0", g_y0); Lkv("x", g_x); Lkv("y", g_y);
    Lnl();
}

__attribute__((visibility("default")))
int m3_touch_cfg_marker(void) { return 0x4d330071; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_touch_cfg: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    unsigned int obj = find_base("libObj.so");
    if (!obj) { Ls("no libObj\n"); return; }
    parse_maps();
    Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int s_rcv = obj + GOT_RCV;
    unsigned int cur = rd_slot(s_rcv);
    Lkh("rcv slot", s_rcv); Lkh("cur", cur); Lkv("off", cur - obj); Lnl();
    if (!in_seg(s_rcv, 4u)) { Ls("slot unmapped\n"); return; }
    if (cur >= obj + PLT_LO && cur < obj + PLT_HI) { Ls("PLT stub -> skip\n"); return; }

    g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd_slot(obj + GOT_VALLOC);
    g_snd    = (int (*)(unsigned int, void *))rd_slot(obj + GOT_SND);
    g_free   = (int (*)(unsigned int, void *))rd_slot(obj + GOT_FREE);
    Lkh("valloc", (unsigned int)g_valloc); Lkh("snd", (unsigned int)g_snd); Lkh("free", (unsigned int)g_free); Lnl();
    if (!g_valloc || !g_snd) { Ls("osal fns missing\n"); return; }

    g_orig_rcv = (int (*)(unsigned int, void **, int))cur;
    mprotect_rw(s_rcv & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)s_rcv = (unsigned int)&rcv_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("touch nav installed\n");

    /* 用 setText 做 drain 的节拍（UI 线程写日志） */
    unsigned int vu2 = find_base("viewUnified2.so");
    if (vu2) {
        unsigned int vslot = vu2 + VIEW_VT_OFF + VIEW_EV_OFF;
        unsigned int curv = rd_slot(vslot);
        Lkh("view slot", vslot); Lkh("cur", curv); Lkv("off", curv - vu2); Lnl();
        if (in_seg(vslot, 4u) && curv == vu2 + VIEW_EV_REAL) {
            g_real_view_ev = (int (*)(void *, void *, void *))curv;
            mprotect_rw(vslot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)vslot = (unsigned int)&view_ev_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("view ev hook ok\n");
        } else {
            Ls("view slot mismatch -> skip\n");
        }
    }
    if (vu2) {
        g_real_st = (void (*)(void *, unsigned))rd_slot(vu2 + TEXT_GOT);
        if (in_seg(vu2 + TEXT_GOT, 4u)) {
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&st_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        }
    }
}
