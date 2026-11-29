/* m3_fsys1.c - 只读探针：解析 maps 找 libInfraFsys 基址，调用 Fsys_GetMountDrives */
#include "m3_sys.h"
#include "m3_log.h"

#define FSYS_GET_MOUNT_DRIVES 0x00017dd1u

static int lfd = -1;
static char maps[98304];
static void ensure_log(void){ if(lfd>=0) return; lfd=m3_open("/tmp/jiritsu/tab7fs1.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }
static void Lx(unsigned v){ if(lfd<0) return; char b[12]="0x"; const char*h="0123456789abcdef"; for(int k=0;k<8;k++) b[2+k]=h[(v>>(28-4*k))&0xF]; m3_write(lfd,b,10); }

static int sfind(const char *hay, int hlen, const char *needle)
{
    int n = (int)m3_strlen(needle);
    for (int i = 0; i + n <= hlen; i++) {
        int j = 0;
        while (j < n && hay[i + j] == needle[j]) j++;
        if (j == n) return i;
    }
    return -1;
}

static unsigned hex8(const char *p)
{
    unsigned v = 0;
    for (int i = 0; i < 8; i++) {
        char c = p[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else return 0xffffffffu;
        v = (v << 4) | d;
    }
    return v;
}

__attribute__((visibility("default")))
int m3_fsys1_marker(void) { return 0x4d3301e0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fsys1: enter\n");

    int fd = m3_open("/proc/self/maps", M3_O_RDONLY);
    if (fd < 0) { Ls("maps open fail "); Ld((unsigned)(-fd)); Ls("\n"); return; }
    long total = 0, n;
    while (total < (long)sizeof(maps) - 1 && (n = m3_read(fd, maps + total, sizeof(maps) - 1 - total)) > 0)
        total += n;
    m3_close(fd);
    maps[total] = 0;
    Ls("maps bytes="); Ld((unsigned)total); Ls("\n");

    unsigned base = 0;
    int off = sfind(maps, (int)total, "libInfraFsys.so");
    Ls("pattern at "); if (off >= 0) Ld((unsigned)off); else Ls("-1"); Ls("\n");
    if (off > 0) {
        int ls = off;
        while (ls > 0 && maps[ls - 1] != '\n') ls--;
        base = hex8(maps + ls);
        Ls("line: ");
        for (int i = ls; i < off + 20 && maps[i] && maps[i] != '\n'; i++) { char c[2]; c[0] = maps[i]; c[1] = 0; m3_write(lfd, c, 1); }
        Ls("\n");
        Ls("base="); Lx(base); Ls("\n");
    }

    if (base && base != 0xffffffffu) {
        unsigned addr = base + FSYS_GET_MOUNT_DRIVES;
        Ls("fn="); Lx(addr); Ls("\n");
        typedef unsigned (*fn_t)(void);
        fn_t f = (fn_t)addr;
        unsigned drives = f();
        Ls("mount_drives="); Lx(drives); Ls("\n");
    }
    Ls("done\n");
}
