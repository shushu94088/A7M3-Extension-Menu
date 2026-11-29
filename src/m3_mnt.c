/* m3_mnt.c - 只读：dump /proc/mounts，找 SD 卡挂载点 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char buf[4096];
static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7mnt.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static long slurp(const char *path)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return -1;
    long total = 0, n;
    while (total < (long)sizeof(buf) - 1 && (n = m3_read(fd, buf + total, sizeof(buf) - 1 - total)) > 0) total += n;
    m3_close(fd);
    buf[total] = 0;
    return total;
}
__attribute__((visibility("default")))
int m3_mnt_marker(void) { return 0x4d330190; }
__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_mnt: enter\n");
    long n = slurp("/proc/mounts");
    Ls("mounts("); 
    { char b[12]; int i = 11; unsigned v = (unsigned)(n > 0 ? n : 0); if (!v) b[i--] = '0'; while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; } m3_write(lfd, &b[i+1], (unsigned long)(11-i)); }
    Ls(")=\n");
    if (n > 0) { m3_write(lfd, buf, (unsigned long)n); Ls("\n"); }
    Ls("done\n");
}
