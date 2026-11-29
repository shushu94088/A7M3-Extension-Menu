/* m3_cp.c - 从 /usr 拷贝文件到 /tmp/jiritsu（供 PC 端取回分析） */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char buf[8192];
static void ensure_log(void){ if(lfd>=0) return; lfd=m3_open("/tmp/jiritsu/tab7cp.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }

static void cp(const char *src, const char *dst)
{
    int in = m3_open(src, M3_O_RDONLY);
    Ls("open "); Ls(src); Ls(" -> "); Ld((unsigned)(in < 0 ? -in : in)); Ls("\n");
    if (in < 0) return;
    int out = m3_open(dst, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    Ls("  create -> "); Ld((unsigned)(out < 0 ? -out : out)); Ls("\n");
    if (out < 0) { m3_close(in); return; }
    unsigned long total = 0;
    long n;
    while ((n = m3_read(in, buf, sizeof(buf))) > 0) {
        long w = m3_write(out, buf, (unsigned long)n);
        if (w != n) { Ls("  write fail rc="); Ld((unsigned)(w < 0 ? -w : w)); Ls("\n"); break; }
        total += (unsigned long)n;
    }
    if (n < 0) { Ls("  read fail rc="); Ld((unsigned)(-n)); Ls("\n"); }
    m3_close(out);
    m3_close(in);
    Ls("  bytes="); Ld((unsigned)total); Ls("\n");
}

__attribute__((visibility("default")))
int m3_cp_marker(void) { return 0x4d3301c0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_cp: enter\n");
    cp("/usr/lib/libInfraFsys.so", "/tmp/jiritsu/ifs.so");
    cp("/usr/lib/libInfraMediaCommon.so", "/tmp/jiritsu/imc.so");
    cp("/proc/self/maps", "/tmp/jiritsu/maps.txt");
    Ls("done\n");
}
