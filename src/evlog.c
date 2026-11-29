/* m3_evlog.c - 输入事件记录（只挂钩 osal_rcv_msg_tmo，日志写 /tmp/jiritsu/evlog.txt 持久保存）*/
#include "m3_sys.h"
#include "m3_log.h"

#define LIBOBJ_OSAL_GOT 0x0126d3e4u

static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static int (*orig_osal)(unsigned, void **, int) = 0;
static unsigned int ev_count = 0;
static int logfd = -1;

static unsigned long slen2(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void rawput(const char *s) { if (logfd >= 0) m3_write(logfd, s, slen2(s)); }
static void rawhex(unsigned int v)
{
    if (logfd < 0) return;
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(logfd, b, 10);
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

static int w_osal(unsigned qid, void **msg_out, int timeout)
{
    int rc = orig_osal(qid, msg_out, timeout);
    if (ev_count < 150u && rc == 0 && msg_out && *msg_out) {
        unsigned int m = (unsigned int)(*msg_out);
        unsigned int w0 = 0, w1 = 0, w2 = 0, w3 = 0;
        rd_safe(m, &w0); rd_safe(m + 4, &w1); rd_safe(m + 8, &w2); rd_safe(m + 12, &w3);
        ev_count++;
        rawput("E ");
        rawhex((unsigned int)qid); rawput(" ");
        rawhex(w0); rawput(" ");
        rawhex(w1); rawput(" ");
        rawhex(w2); rawput(" ");
        rawhex(w3); rawput("\n");
    }
    return rc;
}

__attribute__((visibility("default")))
int m3_evlog_marker(void) { return 0x4d33000d; }

__attribute__((constructor)) static void ctor(void)
{
    extern int m3_open(const char *, int);
    logfd = m3_open("/tmp/jiritsu/evlog.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    rawput("EVLOG start\n");
    unsigned int obj = find_base("libObj.so");
    if (!obj) { rawput("no libObj\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    unsigned int s1 = 0;
    if (!rd_safe(obj + LIBOBJ_OSAL_GOT, &s1)) { rawput("got unmapped\n"); return; }
    if (!s1) { rawput("orig null\n"); return; }
    orig_osal = (int (*)(unsigned, void **, int))s1;
    rawput("orig ");
    rawhex(s1);
    rawput("\n");
    *(volatile unsigned int *)(obj + LIBOBJ_OSAL_GOT) = (unsigned int)&w_osal;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    rawput("hook installed\n");
}
