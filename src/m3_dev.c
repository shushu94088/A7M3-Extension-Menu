/* m3_dev.c - 只读探针：SD 块设备原始读取 + 分区/容量 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char buf[4096];
static void ensure_log(void){ if(lfd>=0) return; lfd=m3_open("/tmp/jiritsu/tab7dev.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }
static void Lx(unsigned v){ if(lfd<0) return; char b[12]="0x"; const char*h="0123456789abcdef"; for(int k=0;k<8;k++) b[2+k]=h[(v>>(28-4*k))&0xF]; m3_write(lfd,b,10); }
static void Lh(unsigned char c){ if(lfd<0) return; char b[2]; const char*h="0123456789abcdef"; b[0]=h[(c>>4)&0xF]; b[1]=h[c&0xF]; m3_write(lfd,b,2); }

static long sys3(long n,long a,long b,long c){ register long r0 __asm__("r0")=a; register long r1 __asm__("r1")=b; register long r2 __asm__("r2")=c; register long r7 __asm__("r7")=n; __asm__ volatile("svc 0":"+r"(r0):"r"(r1),"r"(r2),"r"(r7):"memory"); return r0; }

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
int m3_dev_marker(void) { return 0x4d3301f0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_dev: enter\n");

    Ls("-- /sys/class/block/mmcb30 --\n");
    if (slurp("/sys/class/block/mmcb30/dev") > 0) { Ls("dev="); Ls(buf); Ls("\n"); } else Ls("no dev\n");
    if (slurp("/sys/class/block/mmcb30/size") > 0) { Ls("size="); Ls(buf); Ls("\n"); } else Ls("no size\n");
    if (slurp("/sys/class/block/mmcb30/ro") > 0) { Ls("ro="); Ls(buf); Ls("\n"); } else Ls("no ro\n");

    Ls("-- partitions --\n");
    if (slurp("/proc/partitions") > 0) { Ls(buf); Ls("\n"); }

    Ls("-- mknod mmcb30p1 (250:31) --\n");
    unsigned dev = ((250u & 0xfffu) << 8) | (31u & 0xffu);
    long mr = sys3(14, (long)"/tmp_bt/sddev", 0060600, (long)dev);
    Ls("mknod rc="); Ld((unsigned)(mr < 0 ? -mr : mr)); Ls("\n");

    int fd = m3_open("/tmp_bt/sddev", M3_O_RDONLY);
    Ls("open O_RDONLY fd="); Ld((unsigned)(fd < 0 ? -fd : fd)); Ls("\n");
    if (fd >= 0) {
        long sr = sys3(19 /*lseek*/, fd, 0, 0);
        Ls("lseek rc="); Ld((unsigned)(sr < 0 ? -sr : sr)); Ls("\n");
        long n = m3_read(fd, buf, 512);
        Ls("read rc="); Ld((unsigned)(n < 0 ? -n : n)); Ls("\n");
        if (n > 0) {
            Ls("boot: ");
            for (int i = 0; i < 32 && i < n; i++) { Lh((unsigned char)buf[i]); if (i < 31) Ls(" "); }
            Ls("\n");
            Ls("sig@3: "); for (int i = 3; i < 11; i++) { char c[2]; c[0]=buf[i]; c[1]=0; m3_write(lfd,c,1);} Ls("\n");
        }
        m3_close(fd);
    }
    int fd2 = m3_open("/dev/mmcb30p1", M3_O_RDONLY);
    Ls("open /dev/mmcb30p1 fd="); Ld((unsigned)(fd2 < 0 ? -fd2 : fd2)); Ls("\n");
    if (fd2 >= 0) m3_close(fd2);
    Ls("done\n");
}
