/* m3_tp_tap.c - 触摸事件确认探针
 * 只记录 qid & 0xffffff 落在 0x7b0000..0x7b00ff 的消息（A7R3 触摸队列 0x7b0026 同族），
 * 按时间顺序存 RAM 环形，UI 线程（setText 钩子）逐条落盘。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_OSAL_RCV 0x0126d3e4u
#define PLT_LO       0x00100000u
#define PLT_HI       0x00107a10u
#define TEXT_GOT     0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define MAX_EV 128

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static void (*g_real_settext)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0;
static volatile unsigned int g_other = 0;

struct ev { unsigned int qid, w0, w1, w2, w3; };
static volatile struct ev g_ring[MAX_EV];
static volatile unsigned int g_head = 0, g_tail = 0, g_lines = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7tap.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int in_seg(unsigned int a, unsigned int len);
static unsigned int rd_slot(unsigned int a)
{
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static int rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_orig_rcv(qid, msg_out, timeout);
    if (rc != 0 || !msg_out || !*msg_out) return rc;
    unsigned int q = qid & 0x00ffffffu;
    if ((q & 0x00ffff00u) != 0x007b0000u) { g_other++; return rc; }
    const unsigned int *w = (const unsigned int *)*msg_out;
    unsigned int h = g_head;
    if (h - g_tail < MAX_EV) {
        unsigned int i = h & (MAX_EV - 1u);
        g_ring[i].qid = q; g_ring[i].w0 = w[0]; g_ring[i].w1 = w[1];
        g_ring[i].w2 = w[2]; g_ring[i].w3 = w[3];
        g_head = h + 1u;
    }
    return rc;
}

static void drain(void)
{
    while (g_tail != g_head && g_lines < 400u) {
        unsigned int i = g_tail & (MAX_EV - 1u);
        unsigned int q = g_ring[i].qid, a = g_ring[i].w0, b = g_ring[i].w1, c = g_ring[i].w2, d = g_ring[i].w3;
        Ls("T"); Lkh(" q", q); Lkh(" w0", a); Lkh(" w1", b); Lkh(" w2", c); Lkh(" w3", d); Lnl();
        g_lines++;
        g_tail++;
    }
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 15u) == 0u) drain();
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_tp_tap_marker(void) { return 0x4d330060; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tp_tap: enter\n");
    unsigned int obj = find_base("libObj.so");
    if (!obj) { Ls("no libObj\n"); return; }
    parse_maps();
    unsigned int slot = obj + GOT_OSAL_RCV;
    if (!in_seg(slot, 4u)) { Ls("slot unmapped\n"); return; }
    unsigned int cur = rd_slot(slot);
    Lkh("slot", slot); Lkh("cur", cur); Lkv("off", cur - obj); Lnl();
    if (cur >= obj + PLT_LO && cur < obj + PLT_HI) { Ls("PLT stub -> skip\n"); return; }
    g_orig_rcv = (int (*)(unsigned int, void **, int))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&rcv_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("rcv hook installed\n");

    unsigned int vu2 = find_base("viewUnified2.so");
    if (vu2) {
        g_real_settext = (void (*)(void *, unsigned))(obj + LIBOBJ_SETTEXT);
        if (in_seg(vu2 + TEXT_GOT, 4u)) {
            mprotect_rw((vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)(vu2 + TEXT_GOT) = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        }
    }
}
