/* m3_mute_test.c - 实验：静音音频输出，观察原生快门声是否消失 */
#include "m3_sys.h"
#include "m3_log.h"

#define BIZ_ADF_CTOR 0x0003a9d0u
#define BIZ_ADF_MUTE 0x0003ab04u
#define ADF_UNIT_ID  0x2bu

static int lfd = -1;
static char mbuf[262144];
static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7mute.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
int m3_mute_marker(void) { return 0x4d330180; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_mute: enter\n");
    unsigned int biz = find_base("libBizFw.so");
    if (!biz) { Ls("no biz\n"); return; }
    void (*f_ctor)(void *, unsigned short) = (void (*)(void *, unsigned short))(biz + BIZ_ADF_CTOR + 1u);
    int (*f_mute)(void *, unsigned char) = (int (*)(void *, unsigned char))(biz + BIZ_ADF_MUTE + 1u);
    unsigned char adf[0x40];
    for (unsigned i = 0; i < sizeof(adf); i++) adf[i] = 0;
    f_ctor(adf, ADF_UNIT_ID);
    int rc = f_mute(adf, 1u);
    Ls("MUTE"); Lkh(" rc", (unsigned int)rc); Lnl();
    Ls("done\n");
}
