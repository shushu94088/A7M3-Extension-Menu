/* m3_disp_probe.c - 只读：探测显示资源 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char buf[8192];

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7disp.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lnl(void) { Ls("\n"); }

static long slurp(const char *path)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return -1;
    long total = 0; long n;
    while (total < (long)sizeof(buf) - 1 && (n = m3_read(fd, buf + total, sizeof(buf) - 1 - total)) > 0)
        total += n;
    m3_close(fd);
    buf[total] = 0;
    return total;
}

__attribute__((visibility("default")))
int m3_disp_probe_marker(void) { return 0x4d3300b0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_disp: enter\n");

    int fdm = m3_open("/dev/mem", M3_O_RDONLY);
    Ls("dev/mem open rc="); Ld2((unsigned int)(fdm >= 0 ? 1 : 0));
    if (fdm >= 0) m3_close(fdm);
    Lnl();

    int fdf = m3_open("/dev/fb0", M3_O_RDONLY);
    Ls("dev/fb0 open rc="); Ld2((unsigned int)(fdf >= 0 ? 1 : 0));
    if (fdf >= 0) m3_close(fdf);
    Lnl();

    long n = slurp("/proc/cmdline");
    Ls("cmdline("); Ld2((unsigned int)(n > 0 ? n : 0)); Ls(")=\n");
    if (n > 0) { m3_write(lfd, buf, (unsigned long)n); Ls("\n"); }

    n = slurp("/proc/iomem");
    Ls("iomem("); Ld2((unsigned int)(n > 0 ? n : 0)); Ls(")=\n");
    if (n > 0) { m3_write(lfd, buf, (unsigned long)n); Ls("\n"); }
    Ls("done\n");
}
