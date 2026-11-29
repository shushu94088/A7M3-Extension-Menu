/* m3_sdscan26.c - 全盘符扫描：不依赖 mount_drives 的位掩码，A..Z 逐个试
 *
 * 每个盘符检查：
 *   +0x954 设备名（判断是内部 flash 还是 SD）
 *   ROOT    X:\*
 *   DCIM    X:\DCIM\*
 *   SFX     X:\SHUTTER_SFX\*
 * 只读：不创建、不修改、不写卡。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define FSYS_GET_DRV       0x00016b51u
#define FSYS_PRFILE_FIRST  0x000203a1u
#define FSYS_PRFILE_NEXT   0x00020595u

static int lfd = -1;
static char maps[131072];
static unsigned char fi[0x900] __attribute__((aligned(8)));

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7s26.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
    unsigned long n = read_all("/proc/self/maps", maps, sizeof(maps));
    if (!n) return 0;
    unsigned long nl = slen(name), i = 0;
    while (i < n) {
        unsigned long le = i;
        while (le < n && maps[le] != '\n') le++;
        unsigned long q = i;
        while (q + nl <= le) {
            unsigned long k = 0;
            while (k < nl && maps[q + k] == name[k]) k++;
            if (k == nl) {
                unsigned int s = 0; unsigned long p = i;
                while (p < le && maps[p] != '-') {
                    int d = -1; char ch = maps[p];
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

typedef int (*get_drv_fn)(const char *path, void **out_drv);
typedef int (*fsfirst_fn)(void *drv, const char *pattern, unsigned char attr, void *fi);
typedef int (*fsnext_fn)(void *drv, void *fi);

static void scan_dir(fsfirst_fn fsfirst, fsnext_fn fsnext, void *drv, const char *pat, const char *tag)
{
    unsigned char fi2[0x900] __attribute__((aligned(8)));
    __builtin_memset(fi2, 0, sizeof(fi2));
    int rc = fsfirst(drv, pat, 0x80u, fi2);
    Ls("  "); Ls(tag); Ls(" rc="); Lh2((unsigned int)rc);
    if (rc == 0) {
        const char *fn = *(const char *const *)fi2;
        Ls(" attr="); Lh2(fi2[0x26]);
        if (fn) { Ls(" '"); for (int k = 0; k < 20 && fn[k]; k++) Lc(fn[k]); Ls("'"); }
    }
    Ls("\n");
    int n = 0;
    while (rc == 0 && n < 10) {
        const char *fn = *(const char *const *)fi2;
        if (fn) { Ls("     '"); for (int k = 0; k < 24 && fn[k]; k++) Lc(fn[k]); Ls("'"); }
        Ls(" attr="); Lh2(fi2[0x26]); Ls(" sz="); Ld2(*(unsigned int *)(fi2 + 0x08));
        Ls("\n");
        n++;
        rc = fsnext(drv, fi2);
    }
}

__attribute__((visibility("default")))
int m3_sdscan26_marker(void) { return 0x4d330161; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_sdscan26: enter\n");
    unsigned int base = find_base("libInfraFsys.so");
    if (!base) { Ls("no fsys\n"); return; }
    Ls("fsys base="); Lh2(base); Ls("\n");

    get_drv_fn get_drv = (get_drv_fn)(base + FSYS_GET_DRV);
    fsfirst_fn fsfirst = (fsfirst_fn)(base + FSYS_PRFILE_FIRST);
    fsnext_fn fsnext = (fsnext_fn)(base + FSYS_PRFILE_NEXT);

    for (int d = 0; d < 26; d++) {
        char root[4];
        char pat[24];
        void *drv = 0;
        int rc;
        char dev[17];
        root[0] = (char)('A' + d); root[1] = ':'; root[2] = '\\'; root[3] = 0;
        rc = get_drv(root, &drv);
        if (rc != 0 || !drv) continue;
        for (int k = 0; k < 16; k++) {
            char c = *(char *)((char *)drv + 0x954 + k);
            dev[k] = c;
            if (!c) break;
            dev[k] = c;
            if (k == 15) dev[16] = 0;
        }
        Ls("DRV "); Ls(root); Ls(" drv="); Lh2((unsigned int)drv);
        Ls(" pf="); Ld2(*(unsigned char *)((char *)drv + 0x0a));
        Ls(" ctx="); Lh2(*(unsigned int *)((char *)drv + 0x250));
        Ls(" fs="); Lh2(*(unsigned char *)((char *)drv + 0x920));
        Ls(" dev='"); for (int k = 0; k < 16 && *(char *)((char *)drv + 0x954 + k); k++) Lc(*(char *)((char *)drv + 0x954 + k)); Ls("'");
        Ls("\n");

        pat[0] = (char)('A' + d); pat[1] = ':'; pat[2] = '\\'; pat[3] = '*'; pat[4] = 0;
        scan_dir(fsfirst, fsnext, drv, pat, "ROOT");
    }
    Ls("ctor done\n");
}
