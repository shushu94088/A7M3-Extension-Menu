/* m3_split.c - 把 /usr/lib/libInfraFsys.so 切成小块放到 /tmp/jiritsu，便于 USB 分批取回 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char buf[16384];
static void ensure_log(void){ if(lfd>=0) return; lfd=m3_open("/tmp/jiritsu/tab7split.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }

static void mkn(char *dst, const char *dir, char prefix, unsigned idx)
{
    unsigned k = 0; const char *p = dir;
    while (*p && k < 40) dst[k++] = *p++;
    dst[k++] = prefix;
    dst[k++] = (char)('0' + (idx / 10) % 10);
    dst[k++] = (char)('0' + idx % 10);
    dst[k++] = '.'; dst[k++] = 'b'; dst[k++] = 'i'; dst[k++] = 'n'; dst[k] = 0;
}

static void split(const char *src, const char *dir, char prefix)
{
    int in = m3_open(src, M3_O_RDONLY);
    Ls("split "); Ls(src); Ls(" open="); Ld((unsigned)(in < 0 ? -in : in)); Ls("\n");
    if (in < 0) return;
    unsigned idx = 0; long n; unsigned long total = 0;
    char name[64];
    while ((n = m3_read(in, buf, sizeof(buf))) > 0) {
        if (idx > 40) break;
        mkn(name, dir, prefix, idx);
        int out = m3_open(name, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (out < 0) { Ls("  create fail "); Ls(name); Ls(" rc="); Ld((unsigned)(-out)); Ls("\n"); break; }
        long w = m3_write(out, buf, (unsigned long)n);
        m3_close(out);
        Ls("  "); Ls(name); Ls(" n="); Ld((unsigned)n); Ls(" w="); Ld((unsigned)(w < 0 ? -w : w)); Ls("\n");
        total += (unsigned long)n;
        idx++;
    }
    m3_close(in);
    Ls("  chunks="); Ld(idx); Ls(" total="); Ld((unsigned)total); Ls("\n");
}

static void fill(const char *path, unsigned size, char c)
{
    int out = m3_open(path, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (out < 0) { Ls("fill fail "); Ls(path); Ls(" rc="); Ld((unsigned)(-out)); Ls("\n"); return; }
    unsigned long i = 0;
    while (i < size) { unsigned long k = 0; while (k < sizeof(buf) && i + k < size) { buf[k] = c; k++; } m3_write(out, buf, k); i += k; }
    m3_close(out);
    Ls("fill "); Ls(path); Ls(" size="); Ld(size); Ls("\n");
}

__attribute__((visibility("default")))
int m3_split_marker(void) { return 0x4d3301d0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_split: enter\n");
    split("/usr/lib/libInfraFsys.so", "/tmp/jiritsu/", 'a');
    split("/proc/self/maps", "/tmp/jiritsu/", 'm');
    fill("/tmp/jiritsu/t04k.bin", 4096, 0x41);
    fill("/tmp/jiritsu/t16k.bin", 16384, 0x42);
    fill("/tmp/jiritsu/t32k.bin", 32768, 0x43);
    Ls("done\n");
}
