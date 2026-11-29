/* m3_soundlist.c - 只读探针：验证 getdents64 能否枚举 /tmp/jiritsu/sounds/
 *
 * 目的：为「菜单内选择快门音效」做前置验证。
 *   - open(/tmp/jiritsu/sounds, O_DIRECTORY) + getdents64 枚举
 *   - 打印每个文件名与类型
 *   - 顺便读 cur.txt 的内容
 * 不改任何东西。
 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static unsigned char dbuf[4096] __attribute__((aligned(8)));

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7ls.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
static void Lc(char c) { ensure_log(); if (lfd >= 0) m3_write(lfd, &c, 1); }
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

__attribute__((visibility("default")))
int m3_soundlist_marker(void) { return 0x4d330171; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_soundlist: enter\n");

    int fd = m3_open_dir("/tmp/jiritsu/sounds");
    Ls("open dir fd="); Ld2((unsigned int)fd); Ls("\n");
    if (fd < 0) {
        /* 退回普通 open 试试 */
        fd = m3_open("/tmp/jiritsu/sounds", M3_O_RDONLY);
        Ls("open plain fd="); Ld2((unsigned int)fd); Ls("\n");
        if (fd < 0) return;
    }

    int total = 0;
    for (int round = 0; round < 4; round++) {
        long n = m3_getdents64(fd, dbuf, sizeof(dbuf));
        Ls("getdents64 -> "); Ld2((unsigned int)(n < 0 ? 0xffffffffu : (unsigned int)n)); Ls("\n");
        if (n <= 0) break;
        long off = 0;
        while (off < n) {
            /* dirent64: ino(8) off(8) reclen(2) type(1) name */
            unsigned int reclen = *(unsigned short *)(dbuf + off + 16);
            unsigned char dtype = dbuf[off + 18];
            const char *name = (const char *)(dbuf + off + 19);
            Ls("  ent type="); Ld2(dtype); Ls(" '");
            for (int k = 0; k < 40 && name[k]; k++) Lc(name[k]);
            Ls("'\n");
            total++;
            if (reclen == 0) break;
            off += reclen;
        }
    }
    m3_close(fd);
    Ls("total="); Ld2((unsigned int)total); Ls("\n");

    /* 读 cur.txt */
    {
        int cf = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_RDONLY);
        if (cf >= 0) {
            char b[64];
            long n = m3_read(cf, b, 63);
            m3_close(cf);
            if (n > 0) { b[n] = 0; Ls("cur.txt='"); for (int k = 0; k < n; k++) if (b[k] != '\n') Lc(b[k]); Ls("'\n"); }
        } else {
            Ls("cur.txt missing\n");
        }
    }
    Ls("ctor done\n");
}
