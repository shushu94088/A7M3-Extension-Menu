/* m3_sd.c - 只读：查 SD 设备节点 */
#include "m3_sys.h"
#include "m3_log.h"
static int lfd = -1;
static char buf[2048];
static void ensure_log(void){ if(lfd>=0) return; extern int m3_open(const char*,int); lfd=m3_open("/tmp/jiritsu/tab7sd.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static long slurp(const char*p){ int fd=m3_open(p,M3_O_RDONLY); if(fd<0) return -1; long t=0,n; while(t<(long)sizeof(buf)-1&&(n=m3_read(fd,buf+t,sizeof(buf)-1-t))>0)t+=n; m3_close(fd); buf[t]=0; return t; }
__attribute__((visibility("default"))) int m3_sd_marker(void){ return 0x4d3301a0; }
__attribute__((constructor)) static void ctor(void){
  ensure_log(); Ls("m3_sd: enter\n");
  long n=slurp("/proc/partitions");
  Ls("partitions("); if(n>0){ m3_write(lfd,buf,(unsigned long)n); } Ls(")\n");
  const char *devs[]={"/dev/mmcblk0","/dev/mmcblk0p1","/dev/mmcblk1","/dev/mmcblk1p1","/dev/sdda","/dev/sda","/dev/sda1",0};
  for(int i=0;devs[i];i++){ int fd=m3_open(devs[i],M3_O_RDONLY); Ls(devs[i]); Ls(fd>=0?" open OK\n":" no\n"); if(fd>=0) m3_close(fd); }
  Ls("done\n");
}
