/* m3_sdprobe.c - 只读探针：按 A7R3 参考项目的 SD 扫描流程，验证 A7M3 的 drv 结构
 *
 * 参照 refs/a7r3-ram-extension-menu/src/modules/a7r3_shutter_sfx.c: scan_sd_dir_prfile
 *   Fsys_GetMountDrives() → fsys_GetDriveInfoFromPath("X:\\") → drv
 *   drv+0x954 设备名 / drv+0x0a 盘符 / drv+0x250 FS 上下文 / drv+0x254 PrFILE 缓存
 *   PrFILE_fsfirst(drv, "X:\\SHUTTER_SFX\\*", 0x80, find_info) + fsnext
 *
 * 本探针只读：不改游戏道具、不创建文件、不改 drv 以外的任何东西
 * （唯一写的是按参考项目做法的 "清 PrFILE 缓存 drv+0x254"，那是参考项目明确要求且在
 * 驱动缓存区里，扫描前清零；为稳妥本探针默认不清，先看原样是否能扫到）。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define FSYS_GET_DRV       0x00016b51u
#define FSYS_PRFILE_FIRST  0x000203a1u
#define FSYS_PRFILE_NEXT   0x00020595u
#define FSYS_GET_MOUNT     0x00017dd1u

static int lfd = -1;
static char maps[131072];
static unsigned char find_info[0x900] __attribute__((aligned(8)));

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7sd.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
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
typedef int (*fsfirst_fn)(void *drv, const char *pattern, unsigned char attr, void *find_info);
typedef int (*fsnext_fn)(void *drv, void *find_info);
typedef unsigned (*mount_fn)(void);

__attribute__((visibility("default")))
int m3_sdprobe_marker(void) { return 0x4d330151; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_sdprobe: enter\n");
    unsigned int base = find_base("libInfraFsys.so");
    Ls("fsys base="); Lh2(base); Lnl();
    if (!base) { Ls("no fsys\n"); return; }

    mount_fn getmount = (mount_fn)(base + FSYS_GET_MOUNT + 0u);
    get_drv_fn get_drv = (get_drv_fn)(base + FSYS_GET_DRV);
    fsfirst_fn fsfirst = (fsfirst_fn)(base + FSYS_PRFILE_FIRST);
    fsnext_fn fsnext = (fsnext_fn)(base + FSYS_PRFILE_NEXT);

    unsigned drives = 0;
    drives = getmount();
    Ls("mount drives="); Lh2(drives); Lnl();

    for (int d = 0; d < 3; d++) {
        char root[4];
        char pat[24];
        void *drv = 0;
        int rc;
        root[0] = (char)('A' + d); root[1] = ':'; root[2] = '\\'; root[3] = 0;
        if (drives && !(drives & (1u << d))) continue;
        rc = get_drv(root, &drv);
        Ls("DRV "); Ls(root); Lkv(" rc", (unsigned int)rc); Lkh(" drv", (unsigned int)drv); Lnl();
        if (!drv || rc != 0) continue;
        {
            unsigned int *p = (unsigned int *)drv;
            Ls("  words:");
            for (int w = 0; w < 8; w++) { Lkh("", p[w]); }
            Lnl();
            Ls("  +0x0a="); Ld2(*(unsigned char *)((char *)drv + 0x0a));
            Ls(" +0x250="); Lh2(*(unsigned int *)((char *)drv + 0x250));
            Ls(" +0x254="); Lh2(*(unsigned int *)((char *)drv + 0x254));
            Ls(" +0x920="); Lh2(*(unsigned char *)((char *)drv + 0x920));
            Lnl();
            /* +0x954 设备名字符串（最多 16 字符） */
            Ls("  +0x954='");
            for (int k = 0; k < 16; k++) {
                char c = *(char *)((char *)drv + 0x954 + k);
                if (!c) break;
                m3_write(lfd, &c, 1);
            }
            Ls("'"); Lnl();
        }
        {
            pat[0] = (char)('A' + d); pat[1] = ':'; pat[2] = '\\'; pat[3] = '*'; pat[4] = 0;
            __builtin_memset(find_info, 0, sizeof(find_info));
            rc = fsfirst(drv, pat, 0x80u, find_info);
            Ls("  ROOT scan rc="); Lh2((unsigned int)rc); Lnl();
            int n = 0;
            while (rc == 0 && n < 6) {
                const char *fn = *(const char *const *)find_info;
                Ls("    name="); Lh2((unsigned int)fn);
                Ls(" attr="); Lh2(find_info[0x26]);
                Ls(" size="); Ld2(*(unsigned int *)(find_info + 0x08));
                if (fn) { Ls(" '"); for (int k = 0; k < 24 && fn[k]; k++) m3_write(lfd, &fn[k], 1); Ls("'"); }
                Lnl();
                n++;
                rc = fsnext(drv, find_info);
            }
        }
        {
            pat[0] = (char)('A' + d); pat[1] = ':'; pat[2] = '\\';
            pat[3] = 'S'; pat[4] = 'H'; pat[5] = 'U'; pat[6] = 'T'; pat[7] = 'T';
            pat[8] = 'E'; pat[9] = 'R'; pat[10] = '_'; pat[11] = 'S'; pat[12] = 'F';
            pat[13] = 'X'; pat[14] = '\\'; pat[15] = '*'; pat[16] = 0;
            __builtin_memset(find_info, 0, sizeof(find_info));
            rc = fsfirst(drv, pat, 0x80u, find_info);
            Ls("  SHUTTER_SFX rc="); Lh2((unsigned int)rc); Lnl();
            int n = 0;
            while (rc == 0 && n < 8) {
                const char *fn = *(const char *const *)find_info;
                Ls("    sfx name="); Lh2((unsigned int)fn);
                Ls(" attr="); Lh2(find_info[0x26]);
                Ls(" size="); Ld2(*(unsigned int *)(find_info + 0x08));
                if (fn) { Ls(" '"); for (int k = 0; k < 24 && fn[k]; k++) m3_write(lfd, &fn[k], 1); Ls("'"); }
                Lnl();
                n++;
                rc = fsnext(drv, find_info);
            }
        }
    }
    Ls("ctor done\n");
}
