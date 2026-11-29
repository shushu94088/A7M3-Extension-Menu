/* m3_disp_v6.c - 单候选物理区写帧验证：在 im.elf 内 mmap 指定物理地址，持续重绘色带
 *
 * 运行参数取自编译期常量（可用 -DFB_PA=0x... 覆盖），便于逐个候选区做"屏幕可见"实验。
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
static inline long m3w(int fd, const void *b, unsigned long l) { return m3m_sys(4, fd, (long)b, (long)l); }
static inline int m3c(int fd) { return (int)m3m_sys(6, fd, 0, 0); }

#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_RDWR 2
#define O_SYNC 0x8000

#ifndef FB_PA
#define FB_PA 0x23e00000u
#endif
#ifndef HOLD_MS
#define HOLD_MS 12000
#endif
#ifndef BAND_ROWS
#define BAND_ROWS 60
#endif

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

static void paint(u32 base, u32 rows)
{
    volatile unsigned short *p = (volatile unsigned short *)(unsigned long)base;
    u32 x, y;
    for (y = 0; y < rows; y++)
        for (x = 0; x < 640u; x++) {
            unsigned int seg = (x * 8u) / 640u;
            unsigned short c;
            switch (seg) {
            case 0: c = 0xF00Fu; break;
            case 1: c = 0x0FF0u; break;
            case 2: c = 0x00FFu; break;
            case 3: c = 0xFFFFu; break;
            case 4: c = 0xFFF0u; break;
            case 5: c = 0x0FFFu; break;
            case 6: c = 0xF0FFu; break;
            default: c = 0x888Fu; break;
            }
            p[y * 640u + x] = c;
        }
}

__attribute__((visibility("default")))
int m3_disp_v6_marker(void) { return 0x4d330600; }

__attribute__((constructor)) static void ctor(void)
{
    int fd;
    long m;
    int i;
    lfd = m3o("/tmp/jiritsu/m3disp_v6.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_disp_v6 enter pa="); oh((u32)FB_PA); os(" rows="); oh((u32)BAND_ROWS); onl();
    fd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) { os("open /dev/mem fail\n"); m3c(lfd); lfd = -1; return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, fd, FB_PA);
    os("mmap -> "); oh((u32)m); onl();
    if (m < 0 && m > -4096) { os("mmap fail\n"); m3c(fd); m3c(lfd); lfd = -1; return; }
    {
        volatile u32 *p0 = (volatile u32 *)(unsigned long)m;
        os("first before="); oh(p0[0]); onl();
        paint((u32)m, BAND_ROWS);
        os("first after="); oh(p0[0]); onl();
    }
    os("hold "); oh((u32)HOLD_MS); os("ms repaint 50ms\n");
    for (i = 0; i < HOLD_MS / 50; i++) {
        paint((u32)m, BAND_ROWS);
        sys_nanosleep(0, 50000000u);
    }
    os("m3_disp_v6 done\n");
    onl();
    m3c(fd);
    m3c(lfd);
    lfd = -1;
}
