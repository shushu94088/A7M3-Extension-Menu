/* m3_fb_grab3.c - 写入统一大小的像素文本，便于 PC 端分块读取
 * /tmp/jiritsu/px_streamA.txt 与 px_fbA.txt，每行 2560 字符（640 像素 x 4 hex），共 480 行。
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

static char linebuf[2600];
static char hdr[64];
static int hl = 0;

static void put_hex(u32 v)
{
    static const char d[] = "0123456789abcdef";
    char b[10];
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 9; i >= 2; i--) { u32 x = v & 0xF; b[i] = d[x]; v >>= 4; }
    for (i = 0; i < 10; i++) hdr[hl++] = b[i];
}

__attribute__((visibility("default")))
int m3_fb_grab3_marker(void) { return 0x4d330125; }

__attribute__((constructor)) static void ctor(void)
{
    int lfd, memfd, of;
    int fd;
    unsigned int i;
    long m;
    const volatile unsigned short *p;
    /* 触发：只要构造器被调用就写标记 */
    lfd = m3o("/tmp/jiritsu/m3grab3.txt", 1 | 0100 | 01000);
    if (lfd < 0) return;
    hl = 0;
    put_hex(0xA7A7C0DE);
    m3w(lfd, hdr, (unsigned long)hl);
    m3w(lfd, "\n", 1);
    m3c(lfd);
    (void)memfd; (void)of; (void)fd; (void)i; (void)m; (void)p;
}
