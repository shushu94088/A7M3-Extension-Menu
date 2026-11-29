/* m3_tp_msg.c - 只读探针：安全地记录输入队列消息（RAM 记录，UI 线程落盘）
 *
 * 先例（A7R3 a7r3_input.c）：hook libObj GOT osal_rcv_msg_tmo，
 *   int hook(unsigned qid, void **msg_out, int timeout)
 *   qid & 0xffffff 过滤；消息 w[0]=code, w[1]=packed XY, w[2]=status
 *
 * 本版安全措施：
 *   1. 只在 GOT 已解析（不在 .plt 范围）时安装，直接调用真实地址，绝不自递归；
 *   2. 输入线程内只写 RAM（计数器 + 环形缓冲），不写 flash；
 *   3. 由 GEN_Label::setText 钩子（UI 线程）把快照落盘。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_OSAL_RCV   0x0126d3e4u
#define GOT_OSAL_FREE  0x0126d2c0u
#define PLT_LO         0x00100000u
#define PLT_HI         0x00107a10u
#define TEXT_GOT       0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#define MAX_Q          8
#define MAX_EV         96

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_obj = 0, g_vu2 = 0;
static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static void (*g_real_settext)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0;
static volatile unsigned int g_evs = 0;
static volatile unsigned int g_dumped = 0;

struct qent { unsigned int qid, count, w0, w1, w2, w3; };
static volatile struct qent g_q[MAX_Q];
static volatile int g_nq = 0;

struct ev { unsigned int qid, w0, w1, w2, w3; };
static volatile struct ev g_ring[MAX_EV];
static volatile unsigned int g_head = 0;

#define MAX_PAIRS 64
struct pair { unsigned int qid, w0, count, w1, w2, w3; };
static volatile struct pair g_pairs[MAX_PAIRS];
static volatile int g_npairs = 0;
#define MAX_CAND 32
static volatile struct ev g_cand[MAX_CAND];
static volatile unsigned int g_ncand = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7tphist.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int in_w(unsigned int a, unsigned int len)
{
    return in_seg(a, len);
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

static int rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_orig_rcv(qid, msg_out, timeout);
    if (rc != 0 || !msg_out || !*msg_out) return rc;
    unsigned int q = qid & 0x00ffffffu;
    const unsigned int *w = (const unsigned int *)*msg_out;
    unsigned int a = w[0], b = w[1], c = w[2], d = w[3];
    g_evs++;
    int found = -1;
    for (int i = 0; i < g_nq; i++) if (g_q[i].qid == q) { found = i; break; }
    if (found < 0 && g_nq < MAX_Q) { found = g_nq; g_q[found].qid = q; g_q[found].count = 0; g_nq++; }
    if (found >= 0) {
        g_q[found].count++;
        g_q[found].w0 = a; g_q[found].w1 = b; g_q[found].w2 = c; g_q[found].w3 = d;
    }
    int pi = -1;
    for (int i = 0; i < g_npairs; i++) if (g_pairs[i].qid == q && g_pairs[i].w0 == a) { pi = i; break; }
    if (pi < 0 && g_npairs < MAX_PAIRS) { pi = g_npairs; g_pairs[pi].qid = q; g_pairs[pi].w0 = a; g_pairs[pi].count = 0; g_npairs++; }
    if (pi >= 0) {
        g_pairs[pi].count++;
        g_pairs[pi].w1 = b; g_pairs[pi].w2 = c; g_pairs[pi].w3 = d;
    }
    /* 候选触摸：坐标两半都在 0..4095，状态 0..3 */
    if (c <= 3u && b != 0u && (b >> 16) < 4096u && (b & 0xffffu) < 4096u) {
        unsigned int n = g_ncand;
        if (n < MAX_CAND) {
            g_cand[n].qid = q; g_cand[n].w0 = a; g_cand[n].w1 = b;
            g_cand[n].w2 = c; g_cand[n].w3 = d;
            g_ncand = n + 1;
        }
    }
    return rc;
}

static void dump_snapshot(void)
{
    if (g_npairs == 0) return;
    if (g_dumped >= 60u) return;
    g_dumped++;
    Ls("PN"); Lkv("n", (unsigned int)g_npairs); Lkv("ev", g_evs); Lnl();
    for (int i = 0; i < g_npairs && i < MAX_PAIRS; i++) {
        Ls("P"); Lkh("q", g_pairs[i].qid); Lkh(" w0", g_pairs[i].w0);
        Lkv(" cnt", g_pairs[i].count); Lkh(" w1", g_pairs[i].w1);
        Lkh(" w2", g_pairs[i].w2); Lkh(" w3", g_pairs[i].w3);
        Lnl();
    }
    if (g_ncand > 0) {
        Ls("CAND"); Lkv("n", g_ncand); Lnl();
        for (unsigned int i = 0; i < g_ncand && i < MAX_CAND; i++) {
            Ls(" C"); Lkh("q", g_cand[i].qid); Lkh(" w0", g_cand[i].w0);
            Lkh(" w1", g_cand[i].w1); Lkh(" w2", g_cand[i].w2); Lkh(" w3", g_cand[i].w3);
            Lnl();
        }
    }
}

static void settext_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls & 31u) == 0u) dump_snapshot();
    if (g_real_settext) g_real_settext(sprite, id);
}

__attribute__((visibility("default")))
int m3_tp_hist_marker(void) { return 0x4d330052; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_tp_hist: enter\n");
    unsigned int obj = find_base("libObj.so");
    g_obj = obj;
    if (!obj) { Ls("no libObj\n"); return; }
    parse_maps();
    Lkh("obj", obj); Lkv("segs", (unsigned int)nseg); Lnl();

    unsigned int slot = obj + GOT_OSAL_RCV;
    unsigned int cur = rd(slot);
    Lkh("slot", slot); Lkh("cur", cur);
    Lkv(" off", cur - obj); Lnl();
    if (!in_w(slot, 4u)) { Ls("slot unmapped\n"); return; }
    if (cur >= obj + PLT_LO && cur < obj + PLT_HI) {
        Ls("GOT still points to PLT stub -> skip hook (safe)\n");
        return;
    }
    g_orig_rcv = (int (*)(unsigned int, void **, int))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&rcv_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("rcv hook installed\n");

    unsigned int vu2 = find_base("viewUnified2.so");
    g_vu2 = vu2;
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
