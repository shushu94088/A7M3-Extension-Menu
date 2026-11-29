/* m3_fsys2.c - 只读探针：用 libInfraFsys 枚举 A:/B: 根目录 */
#include "m3_sys.h"
#include "m3_log.h"

#define FSYS_GET_DRV     0x00016b51u
#define FSYS_PRFILE_FIRST 0x000203a1u
#define FSYS_PRFILE_NEXT  0x00020595u

static int lfd = -1;
static char maps[65536];
static char find_info[4096];
static void ensure_log(void){ if(lfd>=0) return; lfd=m3_open("/tmp/jiritsu/tab7fs2.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }
static void Lx(unsigned v){ if(lfd<0) return; char b[12]="0x"; const char*h="0123456789abcdef"; for(int k=0;k<8;k++) b[2+k]=h[(v>>(28-4*k))&0xF]; m3_write(lfd,b,10); }

static int sfind(const char *hay, int hlen, const char *needle)
{
    int n = (int)m3_strlen(needle);
    for (int i = 0; i + n <= hlen; i++) { int j = 0; while (j < n && hay[i+j] == needle[j]) j++; if (j == n) return i; }
    return -1;
}
static unsigned hex8(const char *p)
{
    unsigned v = 0;
    for (int i = 0; i < 8; i++) {
        char c = p[i]; unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else return 0xffffffffu;
        v = (v << 4) | d;
    }
    return v;
}
static void Lstr(const char *s, unsigned maxn)
{
    unsigned i = 0;
    if (lfd < 0) return;
    while (s[i] && i < maxn) i++;
    if (i) m3_write(lfd, s, i);
}

__attribute__((visibility("default")))
int m3_fsys2_marker(void) { return 0x4d3301e1; }

typedef int (*get_drv_fn)(const char *path, void **out_drv);
typedef int (*fsfirst_fn)(void *drv, const char *pattern, unsigned char attr, void *find_info);
typedef int (*fsnext_fn)(void *drv, void *find_info);

static void list_drive(unsigned base, char letter)
{
    char root[4]; char pat[8];
    void *drv = 0;
    root[0] = letter; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    pat[0] = letter; pat[1] = ':'; pat[2] = '\\'; pat[3] = '*'; pat[4] = 0;

    get_drv_fn get_drv = (get_drv_fn)(base + FSYS_GET_DRV);
    fsfirst_fn fsfirst = (fsfirst_fn)(base + FSYS_PRFILE_FIRST);
    fsnext_fn fsnext = (fsnext_fn)(base + FSYS_PRFILE_NEXT);

    Ls("drive "); { char c[2]; c[0] = letter; c[1] = 0; m3_write(lfd, c, 1); } Ls("\n");
    int rc = get_drv(root, &drv);
    Ls("  get_drv rc="); Ld((unsigned)(rc < 0 ? -rc : rc)); Ls(" drv="); Lx((unsigned)drv); Ls("\n");
    if (rc != 0 || !drv) return;

    for (int i = 0; i < (int)sizeof(find_info); i++) find_info[i] = 0;
    rc = fsfirst(drv, pat, 0x80u, find_info);
    Ls("  first rc="); Ld((unsigned)(rc < 0 ? -rc : rc)); Ls("\n");
    int cnt = 0;
    while (rc == 0 && cnt < 8) {
        const char *fname = *(const char *const *)find_info;
        unsigned attr = (unsigned char)find_info[0x26];
        Ls("   - ");
        if (fname) Lstr(fname, 64); else Ls("(null)");
        Ls(" attr="); Lx(attr); Ls("\n");
        cnt++;
        rc = fsnext(drv, find_info);
    }
    Ls("  entries="); Ld((unsigned)cnt); Ls(" last_rc="); Ld((unsigned)(rc < 0 ? -rc : rc)); Ls("\n");
}

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fsys2: enter\n");

    int fd = m3_open("/proc/self/maps", M3_O_RDONLY);
    if (fd < 0) { Ls("maps open fail\n"); return; }
    long total = 0, n;
    while (total < (long)sizeof(maps) - 1 && (n = m3_read(fd, maps + total, sizeof(maps) - 1 - total)) > 0) total += n;
    m3_close(fd);
    maps[total] = 0;
    int off = sfind(maps, (int)total, "libInfraFsys.so");
    if (off <= 0) { Ls("no libInfraFsys\n"); return; }
    int ls = off; while (ls > 0 && maps[ls-1] != '\n') ls--;
    unsigned base = hex8(maps + ls);
    Ls("base="); Lx(base); Ls("\n");
    if (!base || base == 0xffffffffu) return;

    list_drive(base, 'A');
    list_drive(base, 'B');
    Ls("done\n");
}
