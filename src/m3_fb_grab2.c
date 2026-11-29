/* m3_fb_grab2.c - 只读采样各帧缓冲，输出 ASCII 像素值到文本，供 8KB 分块读回
 *
 * 输出：/tmp/jiritsu/px_<tag>.txt，每行 640 个 4 位十六进制像素值（1 像素 = 4 字符）
 *       共 480 行 → 每行 2560 字节，一个 8KB 块可装 3 行多。
 *       为便于分块，每行补齐到 2560 字节。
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
static inline int m3m_open(const char *path, int flags) { return (int)m3m_sys(5, (long)path, flags, 0644); }
static inline long m3m_read(int fd, void *buf, unsigned long len) { return m3m_sys(3, fd, (long)buf, (long)len); }
static inline long m3m_write(int fd, const void *buf, unsigned long len) { return m3m_sys(4, fd, (long)buf, (long)len); }
static inline int m3m_close(int fd) { return (int)m3m_sys(6, fd, 0, 0); }

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_SYNC 0x8000

static int lfd = -1;
static char linebuf[2560 + 8];

static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3m_open("/tmp/jiritsu/m3grab2.txt", O_WRONLY | O_CREAT | O_TRUNC);
}
static unsigned int slen(const char *s) { unsigned int n = 0; while (s[n]) n++; return n; }
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3m_write(lfd, s, slen(s)); }
static void Lh(u32 v)
{
    char b[10]; int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 9; i >= 2; i--) { u32 d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3m_write(lfd, b, 10);
}
static void Lnl(void) { Ls("\n"); }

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

static void dump_pixels(const char *path, u32 pa)
{
    static const char hexd[] = "0123456789abcdef";
    int memfd, of;
    long m;
    const volatile unsigned short *p;
    unsigned int x, y, n = 0;
    memfd = m3m_open("/dev/mem", O_RDONLY | O_SYNC);
    if (memfd < 0) { Ls("mem open fail\n"); return; }
    m = sys_mmap2(0, 0x96000u, 1, 1, memfd, pa);
    m3m_close(memfd);
    if (m < 0 && m > -4096) { Ls("mmap fail\n"); return; }
    of = m3m_open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (of < 0) { Ls("create fail\n"); return; }
    p = (const volatile unsigned short *)m;
    for (y = 0; y < 480u; y++) {
        for (x = 0; x < 640u; x++) {
            unsigned short v = p[y * 640u + x];
            linebuf[x * 4 + 0] = hexd[(v >> 12) & 0xF];
            linebuf[x * 4 + 1] = hexd[(v >> 8) & 0xF];
            linebuf[x * 4 + 2] = hexd[(v >> 4) & 0xF];
            linebuf[x * 4 + 3] = hexd[v & 0xF];
        }
        linebuf[2560] = '\n';
        m3m_write(of, linebuf, 2561);
        n++;
    }
    m3m_close(of);
    Ls("DUMP ");
    Ls(path);
    Ls(" rows=");
    Lh(n);
    Lnl();
}

__attribute__((visibility("default")))
int m3_fb_grab2_marker(void) { return 0x4d330124; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fb_grab2 enter\n");
    dump_pixels("/tmp/jiritsu/px_streamA.txt", 0x22a80000u);
    dump_pixels("/tmp/jiritsu/px_fbA.txt", 0x23e00000u);
    Ls("m3_fb_grab2 done\n");
    if (lfd >= 0) m3m_close(lfd);
    lfd = -1;
}
