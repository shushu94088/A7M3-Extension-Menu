/* m3_cleanup.c - 释放之前实例占用的 DMM 单元 */
#include "m3_sys.h"
#include "m3_log.h"

#define BIZ_DMM_CTOR  0x00035ba8u
#define BIZ_DMM_DTOR  0x00035b54u
#define BIZ_DMM_CLOSE 0x00036038u
#define BIZ_DMM_FREE  0x00036130u
#define ADF_UNIT_ID   0x2bu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_biz = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7cleanup.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

__attribute__((visibility("default")))
int m3_cleanup_marker(void) { return 0x4d330150; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_cleanup: enter\n");
    g_obj = find_base("libObj.so");
    g_biz = find_base("libBizFw.so");
    if (!g_biz) { Ls("no biz\n"); return; }
    void (*f_ctor)(void *, unsigned short) = (void (*)(void *, unsigned short))(g_biz + BIZ_DMM_CTOR + 1u);
    void (*f_dtor)(void *) = (void (*)(void *))(g_biz + BIZ_DMM_DTOR + 1u);
    int (*f_close)(void *, void *, unsigned short) = (int (*)(void *, void *, unsigned short))(g_biz + BIZ_DMM_CLOSE + 1u);
    int (*f_free)(void *, void *, unsigned short, unsigned short) = (int (*)(void *, void *, unsigned short, unsigned short))(g_biz + BIZ_DMM_FREE + 1u);

    unsigned short handles[8] = { 0x6cc, 0x72d, 0x764, 0x90f5, 0, 0, 0, 0 };
    for (int i = 0; i < 8; i++) {
        if (!handles[i]) continue;
        unsigned char dmm[0x40]; unsigned char resp[0x20];
        for (unsigned k = 0; k < sizeof(dmm); k++) dmm[k] = 0;
        for (unsigned k = 0; k < sizeof(resp); k++) resp[k] = 0;
        f_ctor(dmm, ADF_UNIT_ID);
        int rc1 = f_close(dmm, resp, handles[i]);
        int rc2 = f_free(dmm, resp, handles[i], 0u);
        f_dtor(dmm);
        Ls("FREE"); Lkh(" h", handles[i]); Lkh(" c", (unsigned int)rc1); Lkh(" f", (unsigned int)rc2); Lnl();
    }
    Ls("done\n");
}
