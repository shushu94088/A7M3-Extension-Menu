/* m3_disp_astra2.c - 诊断版：把 astra_1444.bin 写进 0x22a80000，记录帧头/帧尾写法
 *
 * 关键点：帧数据在 /tmp/jiritsu/astra_1444.bin（614400B），
 *        插件从 im.elf 进程内读取并逐字写入物理帧缓冲。
 * 诊断输出：首个字、若干采样字，判断格式/字节序是否与屏幕一致。
 */
typedef unsigned int u32;

static inline long m3m_sys(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}
static inline int m3o(const char *p, int f) { return (int)m3m_sys(5, (long)p, f, 0644); }
static inline long m3r(int fd, void *b, unsigned long l) { return m3m_sys(3, fd, (long)b, (long)l); }
static inline long m3w(int fd, const void *b, unsigned long l) { return m3m_sys(4, fd, (long)b, (long)l); }
static inline int m3c(int fd) { return (int)m3m_sys(6, fd, 0, 0); }

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_RDWR 2
#define O_SYNC 0x8000

#define FB_PA 0x22a80000u
#define FRAME_BYTES (640u * 480u * 2u)

static int lfd = -1;
static char obuf[256];
static int olen = 0;
static void flush_out(void) { if (olen > 0 && lfd >= 0) m3w(lfd, obuf, (unsigned long)olen); olen = 0; }
static void oput(char c) { if (olen >= (int)sizeof(obuf) - 1) flush_out(); obuf[olen++] = c; }
static void os(const char *s) { while (*s) oput(*s++); }
static void oh(u32 v)
{
    static const char d[] = "0123456789abcdef";
    int i;
    os("0x");
    for (i = 28; i >= 0; i -= 4) oput(d[(v >> i) & 0xF]);
}
static void onl(void) { oput('\n'); flush_out(); }

static long sys_mmap2(unsigned long addr, unsigned long len, int prot, int flags, int fd, unsigned long off)
{
    register long r0 __asm__("r0") = (long)addr;
    register long r1 __asm__("r1") = (long)len;
    register long r2 __asm__("r2") = prot;
    register long r3 __asm__("r3") = flags;
    register long r4 __asm__("r4") = fd;
    register long r5 __asm__("r5") = (long)(off >> 12);
    register long r7 __asm__("r7") = 192;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}
static void sys_nanosleep(u32 sec, u32 nsec)
{
    register long r0 __asm__("r0") = (long)sec;
    register long r1 __asm__("r1") = (long)nsec;
    register long r7 __asm__("r7") = 162;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
}

static unsigned char frame[FRAME_BYTES];

__attribute__((visibility("default")))
int m3_disp_astra2_marker(void) { return 0x4d330800; }

__attribute__((constructor)) static void ctor(void)
{
    int srcfd, memfd;
    long total = 0, m;
    int loop;
    lfd = m3o("/tmp/jiritsu/m3astra2.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    srcfd = m3o("/tmp/jiritsu/astra_1444.bin", O_RDONLY);
    if (srcfd < 0) { os("open frame fail\n"); return; }
    while (total < (long)FRAME_BYTES) {
        long n = m3r(srcfd, frame + total, (unsigned long)(FRAME_BYTES - total));
        if (n <= 0) break;
        total += n;
    }
    m3c(srcfd);
    os("frame read="); oh((u32)total); onl();
    os("src[0..3]="); oh(((u32 *)frame)[0]); os(" src[100]="); oh(((u32 *)frame)[100]); onl();
    memfd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { os("open /dev/mem fail\n"); return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, memfd, FB_PA);
    os("fb va="); oh((u32)m); onl();
    if (m < 0 && m > -4096) return;
    {
        volatile u32 *dst = (volatile u32 *)(unsigned long)m;
        const u32 *src = (const u32 *)frame;
        u32 i, words = FRAME_BYTES / 4u;
        for (loop = 0; loop < 240; loop++) {
            for (i = 0; i < words; i++) dst[i] = src[i];
            if ((loop % 20) == 0) {
                os("loop "); oh((u32)loop);
                os(" dst[0]="); oh(dst[0]);
                os(" dst[1]="); oh(dst[1]);
                os(" dst[640]="); oh(dst[640]);
                onl();
            }
            sys_nanosleep(0, 33000000u);
        }
    }
    os("m3_disp_astra2 done\n");
    onl();
    m3c(memfd);
    m3c(lfd);
    lfd = -1;
}
