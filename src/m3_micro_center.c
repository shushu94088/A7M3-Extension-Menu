/* m3_micro_center.c - 在屏幕正中写 64x64 高对比十字/棋盘（红黄），保持 N 秒后恢复
 *
 * 用最大对比度、屏幕中心、较大尺寸，便于肉眼确认。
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
#define FB_PA 0x22a80000u
#endif
#ifndef HOLD_SEC
#define HOLD_SEC 30
#endif
#define CX 320u
#define CY 240u
#define R 32u

static int lfd = -1;
static char obuf[192];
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
static void od(u32 v)
{
    char b[12]; int i = 11, n;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) oput(b[n]);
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

__attribute__((visibility("default")))
int m3_micro_center_marker(void) { return 0x4d331000; }

__attribute__((constructor)) static void ctor(void)
{
    int memfd, loop;
    long m;
    volatile unsigned short *fb;
    unsigned short backup[(2 * R) * (2 * R)];
    u32 x, y;
    lfd = m3o("/tmp/jiritsu/m3center.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_micro_center enter pa="); oh((u32)FB_PA);
    os(" center=("); od(CX); os(","); od(CY); os(") R="); od(R);
    os(" hold="); od((u32)HOLD_SEC); os("s"); onl();
    memfd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { os("open mem fail\n"); onl(); return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, memfd, FB_PA);
    os("fb="); oh((u32)m); onl();
    if (m < 0 && m > -4096) { m3c(memfd); return; }
    fb = (volatile unsigned short *)(unsigned long)m;
    for (y = 0; y < 2 * R; y++)
        for (x = 0; x < 2 * R; x++)
            backup[y * (2 * R) + x] = fb[(CY - R + y) * 640u + (CX - R + x)];
    os("backup ctr="); oh(backup[R * (2 * R) + R]); onl();
    for (loop = 0; loop < HOLD_SEC * 30; loop++) {
        for (y = 0; y < 2 * R; y++)
            for (x = 0; x < 2 * R; x++) {
                u32 dx = x - R, dy = y - R;
                unsigned short c;
                if (dx < 6u && dx >= (u32)(-6) && dy < 6u && dy >= (u32)(-6)) c = 0xFFFFu;   /* 中心白方块 */
                else if (((x / 8) + (y / 8)) & 1) c = 0xFF00u;                                  /* 黄 */
                else c = 0xF00Fu;                                                               /* 红 */
                fb[(CY - R + y) * 640u + (CX - R + x)] = c;
            }
        if (loop == 0) {
            os("written ctr="); oh(fb[CY * 640u + CX]);
            os(" corner="); oh(fb[(CY - R) * 640u + (CX - R)]); onl();
        }
        sys_nanosleep(0, 33000000u);
        if ((loop % 30) == 0) { os("loop "); od((u32)loop); onl(); }
    }
    for (y = 0; y < 2 * R; y++)
        for (x = 0; x < 2 * R; x++)
            fb[(CY - R + y) * 640u + (CX - R + x)] = backup[y * (2 * R) + x];
    os("restored ctr="); oh(fb[CY * 640u + CX]); onl();
    m3c(memfd);
    os("m3_micro_center done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
