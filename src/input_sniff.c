/* m3_input_sniff.c - 输入事件嗅探（只记录，不改变行为）
 * 钩 libObj 的 GOT：osal_rcv_msg_tmo / get_phy / get_ev
 * 记录事件/按键码到 /tmp_bt/addon.log，随后调用原函数（完全透传）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define LIBOBJ_OSAL_GOT   0x0126d3e4u
#define LIBOBJ_GET_PHY_GOT 0x0126d4bcu
#define LIBOBJ_GET_EV_GOT  0x0126b6e4u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static int (*orig_osal)(unsigned, void **, int) = 0;
static int (*orig_phy)(void *, int, void *) = 0;
static int (*orig_ev)(void *, int, int, void *) = 0;
static unsigned int ev_count = 0;
static unsigned int phy_count = 0;
static unsigned int ev_count2 = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    m3_log_open(); lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
}
static void L(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[12]; int i = 11; b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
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
static int parse_all(unsigned long n)
{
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
    return c;
}
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}

/* ---- 包装函数（透传） ---- */
static int w_osal(unsigned qid, void **msg_out, int timeout)
{
    int rc = orig_osal(qid, msg_out, timeout);
    if (ev_count < 400u && rc == 0 && msg_out && *msg_out) {
        unsigned int m = (unsigned int)(*msg_out);
        unsigned int w0 = 0, w1 = 0, w2 = 0, w3 = 0;
        rd_safe(m, &w0); rd_safe(m + 4, &w1); rd_safe(m + 8, &w2); rd_safe(m + 12, &w3);
        ev_count++;
        L("MSG qid="); Lh("", (unsigned int)qid);
        Lh("  w0=", w0); Lh("  w1=", w1); Lh("  w2=", w2); Lh("  w3=", w3);
    }
    return rc;
}
static int w_phy(void *self, int code, void *out)
{
    int rc = orig_phy(self, code, out);
    if (phy_count < 200u) {
        unsigned int v = 0;
        if (out) rd_safe((unsigned int)out, &v);
        phy_count++;
        Ld("PHY code=", (unsigned int)code);
        Lh("  rc=", (unsigned int)rc);
        Lh("  out=", v);
    }
    return rc;
}
static int w_ev(void *self, int handle, int code, void *out)
{
    int rc = orig_ev(self, handle, code, out);
    if (ev_count2 < 200u) {
        unsigned int w0 = 0, w1 = 0, w2 = 0;
        if (out) { rd_safe((unsigned int)out, &w0); rd_safe((unsigned int)out + 4, &w1); rd_safe((unsigned int)out + 8, &w2); }
        ev_count2++;
        Ld("EV handle=", (unsigned int)handle);
        Ld("  code=", (unsigned int)code);
        Lh("  rc=", (unsigned int)rc);
        Lh("  w0=", w0); Lh("  w1=", w1); Lh("  w2=", w2);
    }
    return rc;
}

__attribute__((visibility("default")))
int m3_input_sniff_marker(void) { return 0x4d33000c; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_input_sniff: enter\n");
    unsigned int obj = find_base("libObj.so");
    Lh("libObj ", obj);
    if (!obj) return;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    unsigned int s1 = 0, s2 = 0, s3 = 0;
    if (!rd_safe(obj + LIBOBJ_OSAL_GOT, &s1)) { L("osal got unmapped\n"); return; }
    if (!rd_safe(obj + LIBOBJ_GET_PHY_GOT, &s2)) { L("phy got unmapped\n"); return; }
    if (!rd_safe(obj + LIBOBJ_GET_EV_GOT, &s3)) { L("ev got unmapped\n"); return; }
    Lh("osal orig ", s1); Lh("phy orig ", s2); Lh("ev orig ", s3);
    if (!s1 || !s2 || !s3) { L("orig null, abort\n"); return; }
    orig_osal = (int (*)(unsigned, void **, int))s1;
    orig_phy = (int (*)(void *, int, void *))s2;
    orig_ev = (int (*)(void *, int, int, void *))s3;
    *(volatile unsigned int *)(obj + LIBOBJ_OSAL_GOT) = (unsigned int)&w_osal;
    *(volatile unsigned int *)(obj + LIBOBJ_GET_PHY_GOT) = (unsigned int)&w_phy;
    *(volatile unsigned int *)(obj + LIBOBJ_GET_EV_GOT) = (unsigned int)&w_ev;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hooks installed (osal/get_phy/get_ev)\n");
}
