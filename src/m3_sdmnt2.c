/* m3_sdmnt.c - 只读挂载 SD 并列目录 */
#include "m3_sys.h"
#include "m3_log.h"
static int lfd = -1;
static char buf[4096];
static void ensure_log(void){ if(lfd>=0) return; extern int m3_open(const char*,int); lfd=m3_open("/tmp/jiritsu/tab7sdm2.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }
static void Lx(unsigned v){ if(lfd<0) return; char b[12]="0x"; const char*h="0123456789abcdef"; for(int k=0;k<8;k++) b[2+k]=h[(v>>(28-4*k))&0xF]; m3_write(lfd,b,10); }
static long sys5(long n,long a,long b,long c,long d,long e){ register long r0 __asm__("r0")=a; register long r1 __asm__("r1")=b; register long r2 __asm__("r2")=c; register long r3 __asm__("r3")=d; register long r4 __asm__("r4")=e; register long r7 __asm__("r7")=n; __asm__ volatile("svc 0":"+r"(r0):"r"(r1),"r"(r2),"r"(r3),"r"(r4),"r"(r7):"memory"); return r0; }
static long sys3(long n,long a,long b,long c){ register long r0 __asm__("r0")=a; register long r1 __asm__("r1")=b; register long r2 __asm__("r2")=c; register long r7 __asm__("r7")=n; __asm__ volatile("svc 0":"+r"(r0):"r"(r1),"r"(r2),"r"(r7):"memory"); return r0; }
__attribute__((visibility("default"))) int m3_sdmnt_marker(void){ return 0x4d3301b0; }
__attribute__((constructor)) static void ctor(void){
  ensure_log(); Ls("m3_sdmnt2: enter\n");
  sys3(39 /*mkdir*/, (long)"/tmp_bt/sd", 0777, 0);
  /* 自建设备节点：major 250, minor 31（old dev encoding） */
  unsigned dev = ((250u & 0xfffu) << 8) | (31u & 0xffu);
  long mr = sys3(14 /*mknod*/, (long)"/tmp_bt/sddev", 0060600, (long)dev);
  Ls("mknod rc="); Ld((unsigned)(mr<0?-mr:0)); Ls("\n");
  long rc = sys5(21 /*mount*/, (long)"/tmp_bt/sddev", (long)"/tmp_bt/sd", (long)"vfat", 1 /*MS_RDONLY*/, (long)"");
  if (rc < 0) rc = sys5(21, (long)"/tmp_bt/sddev", (long)"/tmp_bt/sd", (long)"vfat", 1, (long)"");
  Ls("mount rc="); Lx((unsigned)(rc<0?-rc:rc)); Ls(" err="); Ld((unsigned)(rc<0?-rc:0)); Ls("\n");
  int fd = m3_open("/tmp_bt/sd", 0x10000 /*O_DIRECTORY*/);
  Ls("open dir fd="); Ld((unsigned)fd); Ls("\n");
  if (fd < 0) { Ls("done\n"); return; }
  long n = sys3(217 /*getdents64*/, (long)fd, (long)buf, (long)sizeof(buf));
  Ls("getdents n="); Ld((unsigned)(n<0?-n:(n>0?n:0))); Ls("\n");
  if (n > 0) {
    long off = 0; int cnt = 0;
    while (off < n && cnt < 12) {
      unsigned short reclen = *(unsigned short *)(buf + off + 16);
      if (!reclen) break;
      const char *name = buf + off + 19;
      Ls("  "); Ls(name); Ls("\n");
      off += reclen; cnt++;
    }
  }
  Ls("done\n");
}
