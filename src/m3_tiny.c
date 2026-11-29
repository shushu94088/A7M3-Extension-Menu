/* m3_tiny.c - 最小验证：只写日志 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static void Ls(const char *s) { if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }

__attribute__((visibility("default")))
int m3_tiny_marker(void) { return 0x4d330170; }

__attribute__((constructor)) static void ctor(void)
{
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp_bt/tiny.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    Ls("tiny-ram rc=");
    if (lfd >= 0) Ls("ok\n"); else Ls("fail\n");
    if (lfd >= 0) { m3_close(lfd); lfd = -1; }
    lfd = m3_open("/tmp/jiritsu/tiny.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    Ls("tiny-flash rc=");
    if (lfd >= 0) Ls("ok\n"); else Ls("fail\n");
    if (lfd >= 0) { m3_close(lfd); lfd = -1; }
}
