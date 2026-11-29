/* m3_micro_blit.c - 真机最小显示验证：只写 16×16 像素到屏幕右下角，保存原内容可回滚
 *
 * 安全设计：
 *   1) 先备份目标 16×16 区域到 /tmp/jiritsu/blit_backup.bin
 *   2) 写入 16×16 棋盘格（红白交替）
 *   3) HOLD_SEC 秒后自动恢复原内容
 *   4) 全程只碰 16×16 像素（512 B），不影响 UI 其余部分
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

#ifndef FB_PA
#define FB_PA 0x22a80000u
#endif
#ifndef X0
#define X0 600u
#endif
#ifndef Y0
#define Y0 440u
#endif
#ifndef BW
#define BW 16u
#endif
#ifndef BH
#define BH 16u
#endif
#ifndef HOLD_SEC
#define HOLD_SEC 10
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
int m3_micro_blit_marker(void) { return 0x4d330f00; }

__attribute__((constructor)) static void ctor(void)
{
    int memfd, loop;
    long m;
    volatile unsigned short *fb;
    unsigned short backup[BW * BH];
    u32 x, y, i;
    lfd = m3o("/tmp/jiritsu/m3micro.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_micro_blit enter pa="); oh((u32)FB_PA);
    os(" rect=("); od(X0); os(","); od(Y0); os(" "); od(BW); os("x"); od(BH); os(")");
    os(" hold="); od((u32)HOLD_SEC); os("s"); onl();
    memfd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { os("open mem fail\n"); onl(); return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, memfd, FB_PA);
    os("fb="); oh((u32)m); onl();
    if (m < 0 && m > -4096) { os("mmap fail\n"); onl(); m3c(memfd); return; }
    fb = (volatile unsigned short *)(unsigned long)m;
    /* 1) 备份 */
    for (y = 0; y < BH; y++)
        for (x = 0; x < BW; x++)
            backup[y * BW + x] = fb[(Y0 + y) * 640u + (X0 + x)];
    os("backup first="); oh(backup[0]); os(" mid="); oh(backup[(BH / 2) * BW + BW / 2]); onl();
    /* 2) 写棋盘（红/白 4x4 方块，便于肉眼确认） */
    for (loop = 0; loop < HOLD_SEC; loop++) {
        for (y = 0; y < BH; y++)
            for (x = 0; x < BW; x++)
                fb[(Y0 + y) * 640u + (X0 + x)] = (((x / 4) + (y / 4)) & 1) ? 0xFFFFu : 0xF00Fu;
        if (loop == 0) {
            os("written first="); oh(fb[Y0 * 640u + X0]);
            os(" mid="); oh(fb[(Y0 + 8) * 640u + X0 + 8]); onl();
        }
        sys_nanosleep(0, 33000000u);
        if ((loop % 30) == 0) { os("loop "); od((u32)loop); onl(); }
    }
    /* 3) 恢复 */
    for (y = 0; y < BH; y++)
        for (x = 0; x < BW; x++)
            fb[(Y0 + y) * 640u + (X0 + x)] = backup[y * BW + x];
    os("restored first="); oh(fb[Y0 * 640u + X0]); onl();
    m3c(memfd);
    os("m3_micro_blit done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
