/* m3_disp_v2.c - 显示后端探针 v2：像素统计 + 双缓冲切换观测 + 写测试
 *
 * 输出 /tmp/jiritsu/m3disp_v2.txt（txt 可完整读回；bin 大于 8KB 走不动）
 *  1) 对 streamA / streamB / fbA / fbB 各算 32 位校验和 + 非零像素数
 *  2) 间隔 300ms 再算一次 → 判断哪个是"实时刷新的前台帧"
 *  3) 找到前台帧后，在顶部 8 行写彩色条，并立即回读确认写入生效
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
static char obuf[512];
static int olen = 0;

static void flush_out(void)
{
    if (olen > 0 && lfd >= 0) m3w(lfd, obuf, (unsigned long)olen);
    olen = 0;
}
static void oput(char c)
{
    if (olen >= (int)sizeof(obuf) - 1) flush_out();
    obuf[olen++] = c;
}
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
    char b[12];
    int i = 11, n;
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

struct statres { u32 sum; u32 nz; u32 first; };

static struct statres snap(u32 pa, int writable)
{
    struct statres r;
    int fd;
    long m;
    u32 i, s = 0, nz = 0;
    r.sum = 0; r.nz = 0; r.first = 0xEEEEEEEEu;
    fd = m3o("/dev/mem", (writable ? O_RDWR : 0) | O_SYNC);
    if (fd < 0) { os("  mmap open fail\n"); return r; }
    m = sys_mmap2(0, 0x96000u, writable ? 3 : 1, 1, fd, pa);
    m3c(fd);
    if (m < 0 && m > -4096) { os("  mmap fail\n"); return r; }
    {
        volatile u32 *p = (volatile u32 *)m;
        r.first = p[0];
        for (i = 0; i < 0x96000u / 4u; i += 1u) {
            u32 v = p[i];
            s = (s * 33u) ^ v;
            if ((i & 1u) == 0u && (v & 0xFFFFu)) nz++;
        }
    }
    r.sum = s; r.nz = nz;
    return r;
}

static void paint(u32 pa)
{
    int fd;
    long m;
    u32 x, y;
    volatile unsigned short *p;
    fd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) { os("paint open fail\n"); return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, fd, pa);
    m3c(fd);
    if (m < 0 && m > -4096) { os("paint mmap fail\n"); return; }
    p = (volatile unsigned short *)m;
    for (y = 0; y < 24u; y++)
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
    os("paint done at ");
    oh(pa);
    onl();
}

__attribute__((visibility("default")))
int m3_disp_v2_marker(void) { return 0x4d330200; }

__attribute__((constructor)) static void ctor(void)
{
    struct statres a1, b1, c1, d1, a2, b2, c2, d2;
    lfd = m3o("/tmp/jiritsu/m3disp_v2.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_disp_v2 enter\n");
    os("[t0] streamA/B fbA/B\n");
    a1 = snap(0x22a80000u, 0);
    b1 = snap(0x22b16000u, 0);
    c1 = snap(0x23e00000u, 0);
    d1 = snap(0x23e96000u, 0);
    os(" A "); oh(a1.sum); os(" nz="); od(a1.nz); os(" first="); oh(a1.first); onl();
    os(" B "); oh(b1.sum); os(" nz="); od(b1.nz); os(" first="); oh(b1.first); onl();
    os(" C "); oh(c1.sum); os(" nz="); od(c1.nz); os(" first="); oh(c1.first); onl();
    os(" D "); oh(d1.sum); os(" nz="); od(d1.nz); os(" first="); oh(d1.first); onl();
    sys_nanosleep(0, 300000000u);
    a2 = snap(0x22a80000u, 0);
    b2 = snap(0x22b16000u, 0);
    c2 = snap(0x23e00000u, 0);
    d2 = snap(0x23e96000u, 0);
    os("[t1] diffs: ");
    os("A="); os((a1.sum == a2.sum) ? "SAME" : "CHANGED"); oput(' ');
    os("B="); os((b1.sum == b2.sum) ? "SAME" : "CHANGED"); oput(' ');
    os("C="); os((c1.sum == c2.sum) ? "SAME" : "CHANGED"); oput(' ');
    os("D="); os((d1.sum == d2.sum) ? "SAME" : "CHANGED");
    onl();
    os("[paint] writing band to fbA(0x23e00000)\n");
    paint(0x23e00000u);
    os("[paint] writing band to fbB(0x23e96000)\n");
    paint(0x23e96000u);
    c2 = snap(0x23e00000u, 0);
    d2 = snap(0x23e96000u, 0);
    os("[after] C "); oh(c2.sum); os(" nz="); od(c2.nz); os(" first="); oh(c2.first); onl();
    os("[after] D "); oh(d2.sum); os(" nz="); od(d2.nz); os(" first="); oh(d2.first); onl();
    sys_nanosleep(2, 0);
    c2 = snap(0x23e00000u, 0);
    d2 = snap(0x23e96000u, 0);
    os("[2s later] C "); oh(c2.sum); os(" D "); oh(d2.sum); onl();
    os("m3_disp_v2 done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
