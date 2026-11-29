/* m3_fsys4.c - 辨识 A:/B: 是 SD 卡还是内部 flash；并列出内容 */
#include "m3_sys.h"
#include "m3_log.h"

#define FSYS_GET_DRV      0x00016b51u
#define FSYS_PRFILE_FIRST 0x000203a1u
#define FSYS_PRFILE_NEXT  0x00020595u

static int lfd = -1;
static char maps[65536];
static char find_info[4096];
static void ensure_log(void){ if(lfd>=0) return; lfd=m3_open("/tmp/jiritsu/tab7fs4.txt",M3_O_WRONLY|M3_O_CREAT|M3_O_APPEND); }
static void Ls(const char*s){ ensure_log(); if(lfd>=0) m3_write(lfd,s,m3_strlen(s)); }
static void Ld(unsigned v){ if(lfd<0) return; char b[12]; int i=11; if(!v)b[i--]='0'; while(v&&i>=0){b[i--]=(char)('0'+v%10);v/=10;} m3_write(lfd,&b[i+1],(unsigned long)(11-i)); }
static void Lx(unsigned v){ if(lfd<0) return; char b[12]="0x"; const char*h="0123456789abcdef"; for(int k=0;k<8;k++) b[2+k]=h[(v>>(28-4*k))&0xF]; m3_write(lfd,b,10); }
static void Lh(unsigned char c){ if(lfd<0) return; char b[2]; const char*h="0123456789abcdef"; b[0]=h[(c>>4)&0xF]; b[1]=h[c&0xF]; m3_write(lfd,b,2); }
static int sfind(const char *hay, int hlen, const char *needle)
{ int n=(int)m3_strlen(needle); for(int i=0;i+n<=hlen;i++){int j=0;while(j<n&&hay[i+j]==needle[j])j++;if(j==n)return i;} return -1; }
static unsigned hex8(const char *p)
{ unsigned v=0; for(int i=0;i<8;i++){char c=p[i];unsigned d;if(c>='0'&&c<='9')d=(unsigned)(c-'0');else if(c>='a'&&c<='f')d=(unsigned)(c-'a'+10);else return 0xffffffffu; v=(v<<4)|d;} return v; }

typedef int (*get_drv_fn)(const char *path, void **out_drv);
typedef int (*fsfirst_fn)(void *drv, const char *pattern, unsigned char attr, void *find_info);
typedef int (*fsnext_fn)(void *drv, void *find_info);

static void dump(const unsigned char *p, int n)
{
    for (int i = 0; i < n; i++) { Lh(p[i]); if ((i & 3) == 3) Ls(" "); }
}

static void inspect(unsigned base, char letter)
{
    char root[4]; char pat[8];
    void *drv = 0;
    get_drv_fn get_drv = (get_drv_fn)(base + FSYS_GET_DRV);
    fsfirst_fn fsfirst = (fsfirst_fn)(base + FSYS_PRFILE_FIRST);
    fsnext_fn fsnext = (fsnext_fn)(base + FSYS_PRFILE_NEXT);
    root[0]=letter; root[1]=':'; root[2]='\\'; root[3]=0;
    pat[0]=letter; pat[1]=':'; pat[2]='\\'; pat[3]='*'; pat[4]=0;

    Ls("=== drive "); { char t[2]; t[0]=letter; t[1]=0; m3_write(lfd,t,1);} Ls(" ===\n");
    int rc = get_drv(root, &drv);
    Ls("get_drv rc="); Ld((unsigned)(rc<0?-rc:rc)); Ls(" drv="); Lx((unsigned)drv); Ls("\n");
    if (rc != 0 || !drv) return;

    const unsigned char *d = (const unsigned char *)drv;
    Ls("drv+0x900: "); dump(d + 0x900, 32); Ls("\n");
    Ls("drv+0x920: "); dump(d + 0x920, 16); Ls("\n");
    Ls("drv+0x950: "); dump(d + 0x950, 32); Ls("\n");
    Ls("str@954: ");
    for (int i = 0; i < 24; i++) { char c = (char)d[0x954 + i]; if (c < 0x20 || c > 0x7e) break; { char t[2]; t[0]=c; t[1]=0; m3_write(lfd,t,1); } }
    Ls("\n");

    for (int i = 0; i < (int)sizeof(find_info); i++) find_info[i] = 0;
    rc = fsfirst(drv, pat, 0x80u, find_info);
    Ls("root first rc="); Lx((unsigned)rc); Ls(" ->");
    int cnt = 0;
    while (rc == 0 && cnt < 10) {
        const char *fname = *(const char *const *)find_info;
        unsigned attr = (unsigned char)find_info[0x26];
        Ls(" "); if (fname) { unsigned i=0; while (fname[i] && i<40) i++; if(i) m3_write(lfd,fname,i); } else Ls("null");
        Ls("("); Lx(attr); Ls(")");
        cnt++; rc = fsnext(drv, find_info);
    }
    Ls("\n");
}

static void sub(unsigned base, const char *root, const char *pat)
{
    void *drv = 0;
    get_drv_fn get_drv = (get_drv_fn)(base + FSYS_GET_DRV);
    fsfirst_fn fsfirst = (fsfirst_fn)(base + FSYS_PRFILE_FIRST);
    fsnext_fn fsnext = (fsnext_fn)(base + FSYS_PRFILE_NEXT);
    Ls(pat); Ls(" : ");
    if (get_drv(root, &drv) != 0 || !drv) { Ls("no drv\n"); return; }
    for (int i = 0; i < (int)sizeof(find_info); i++) find_info[i] = 0;
    int rc = fsfirst(drv, pat, 0x80u, find_info);
    if (rc != 0) { Ls("rc="); Lx((unsigned)rc); Ls("\n"); return; }
    int cnt = 0;
    while (rc == 0 && cnt < 6) {
        const char *fname = *(const char *const *)find_info;
        Ls(" "); if (fname) { unsigned i=0; while (fname[i] && i<40) i++; if(i) m3_write(lfd,fname,i); }
        cnt++; rc = fsnext(drv, find_info);
    }
    Ls("\n");
}

__attribute__((visibility("default")))
int m3_fsys4_marker(void) { return 0x4d3301e3; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fsys4: enter\n");
    int fd = m3_open("/proc/self/maps", M3_O_RDONLY);
    if (fd < 0) { Ls("maps fail\n"); return; }
    long total = 0, n;
    while (total < (long)sizeof(maps)-1 && (n = m3_read(fd, maps+total, sizeof(maps)-1-total)) > 0) total += n;
    m3_close(fd); maps[total] = 0;
    int off = sfind(maps, (int)total, "libInfraFsys.so");
    if (off <= 0) { Ls("no lib\n"); return; }
    int ls2 = off; while (ls2 > 0 && maps[ls2-1] != '\n') ls2--;
    unsigned base = hex8(maps+ls2);
    Ls("base="); Lx(base); Ls("\n");
    if (!base || base == 0xffffffffu) return;

    inspect(base, 'A');
    inspect(base, 'B');
    Ls("--- subdirs ---\n");
    sub(base, "A:\\", "A:\\DCIM\\*");
    sub(base, "A:\\", "A:\\M3SOUND\\*");
    sub(base, "B:\\", "B:\\DCIM\\*");
    sub(base, "B:\\", "B:\\M3SOUND\\*");
    sub(base, "B:\\", "B:\\INFO\\*");
    Ls("done\n");
}
