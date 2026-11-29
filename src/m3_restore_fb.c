/* m3_restore_fb.c - 恢复真机显示：把帧缓冲写回黑底 + 触发 im.elf 重绘
 *
 * 背景：之前向 0x22a80000/0x23e00000 写入测试图后，相机 UI 可能进入异常状态
 *（屏幕提示"请检查链接的设备"）。本插件：
 *   1) 把 0x22a80000 / 0x23e00000 两块都清零（黑屏）；
 *   2) 尝试向 im.elf 主线程发送 SIGWINCH 之类无副作用信号？不：改为只清理显存。
 *   3) 记录各帧缓冲当前前 16 字节供诊断。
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

static void dump(const char *tag, u32 pa)
{
    int fd = m3o("/dev/mem", O_RDWR | O_SYNC);
    long m;
    if (fd < 0) { os("mem fail\n"); return; }
    m = sys_mmap2(0, 0x1000u, 3, 1, fd, pa);
    m3c(fd);
    if (m < 0 && m > -4096) { os(tag); os(" mmap fail\n"); return; }
    {
        volatile u32 *p = (volatile u32 *)(unsigned long)m;
        os(tag); os(" w0="); oh(p[0]); os(" w1="); oh(p[1]);
        os(" w2="); oh(p[2]); os(" w3="); oh(p[3]);
        onl();
    }
}

static void clear(u32 pa)
{
    int fd = m3o("/dev/mem", O_RDWR | O_SYNC);
    long m;
    u32 i;
    if (fd < 0) return;
    m = sys_mmap2(0, 0x96000u, 3, 1, fd, pa);
    m3c(fd);
    if (m < 0 && m > -4096) { os("clear mmap fail\n"); return; }
    {
        volatile u32 *p = (volatile u32 *)(unsigned long)m;
        for (i = 0; i < 0x96000u / 4u; i++) p[i] = 0x000F000Fu;
    }
    os("cleared "); oh(pa); onl();
}

__attribute__((visibility("default")))
int m3_restore_fb_marker(void) { return 0x4d330c00; }

__attribute__((constructor)) static void ctor(void)
{
    lfd = m3o("/tmp/jiritsu/m3restore.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_restore enter\n");
    dump("A(22a80000)", 0x22a80000u);
    dump("B(22b16000)", 0x22b16000u);
    dump("C(23e00000)", 0x23e00000u);
    dump("D(23e96000)", 0x23e96000u);
    os("clearing both pairs...\n");
    clear(0x22a80000u);
    clear(0x22b16000u);
    clear(0x23e00000u);
    clear(0x23e96000u);
    sys_nanosleep(1, 0);
    dump("A after", 0x22a80000u);
    dump("C after", 0x23e00000u);
    os("done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
