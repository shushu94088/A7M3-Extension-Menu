/* m3_disp_v4.c - 定位真机"可见帧"：遍历候选物理区，写入签名图案并立即比对
 *
 * 思路：在 im.elf 进程内 mmap /dev/mem 读各候选区，找到内容与屏幕一致的缓冲后，
 *       写一条彩色带并统计写入是否真正生效（不依赖外部读回）。
 * 同时记录 im.elf 自己的 /dev/mem 映射区间（通过 /proc/self/maps 解析）。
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

static int lfd = -1;
static char obuf[512];
static int olen = 0;
static char mbuf[65536];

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

/* ---- 解析 /proc/self/maps：列 /dev/mem 映射中 size>=0x60000 的物理区 ---- */
struct devmap { u32 va, size, off; };

static int collect_maps(struct devmap *out, int maxn)
{
    int fd, n = 0;
    long got;
    char *p, *line;
    fd = m3o("/proc/self/maps", O_RDONLY);
    if (fd < 0) return 0;
    got = m3r(fd, mbuf, sizeof(mbuf) - 1);
    m3c(fd);
    if (got <= 0) return 0;
    mbuf[got] = 0;
    line = mbuf;
    while (*line && n < maxn) {
        char *eol = line;
        int has_devmem = 0, i;
        u32 va0 = 0, va1 = 0, offv = 0;
        while (*eol && *eol != '\n') eol++;
        /* 解析 va0(hex)-va1(hex) ... off(hex) */
        for (i = 0; i < 8 && line[i]; i++) {
            char ch = line[i];
            if (ch >= '0' && ch <= '9') { va0 = va0 * 16u + (u32)(ch - '0'); }
            else if (ch >= 'a' && ch <= 'f') { va0 = va0 * 16u + (u32)(ch - 'a' + 10); }
            else break;
        }
        if (line[i] == '-') {
            i++;
            while (line[i] && line[i] != ' ') {
                char ch = line[i];
                if (ch >= '0' && ch <= '9') va1 = va1 * 16u + (u32)(ch - '0');
                else if (ch >= 'a' && ch <= 'f') va1 = va1 * 16u + (u32)(ch - 'a' + 10);
                i++;
            }
        }
        /* 第 3 个字段是 offset：跳过 perms dev inode 之后的 offset 在第 3 列 */
        {
            int col = 0;
            char *q = line;
            while (col < 2 && *q && *q != '\n') { if (*q == ' ') col++; q++; }
            /* q 现在指向 offset 列 */
            while (*q == ' ') q++;
            while (*q && *q != ' ') {
                char ch = *q;
                if (ch >= '0' && ch <= '9') offv = offv * 16u + (u32)(ch - '0');
                else if (ch >= 'a' && ch <= 'f') offv = offv * 16u + (u32)(ch - 'a' + 10);
                q++;
            }
        }
        {
            char *q = line;
            while (*q && *q != '/') q++;
            if (q[0] == '/' && q[1] == 'd' && q[2] == 'e' && q[3] == 'v' && q[4] == '/'
                && q[5] == 'm' && q[6] == 'e' && q[7] == 'm') has_devmem = 1;
        }
        if (has_devmem && va1 > va0 && (va1 - va0) >= 0x60000u) {
            out[n].va = va0;
            out[n].size = va1 - va0;
            out[n].off = offv;
            n++;
        }
        line = eol;
        if (*line == '\n') line++;
    }
    return n;
}

static void paint_va(u32 va)
{
    volatile unsigned short *p = (volatile unsigned short *)(unsigned long)va;
    u32 x, y;
    for (y = 0; y < 60u; y++)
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
int m3_disp_v4_marker(void) { return 0x4d330400; }

__attribute__((constructor)) static void ctor(void)
{
    static struct devmap maps[64];
    int n, i, pass;
    lfd = m3o("/tmp/jiritsu/m3disp_v4.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_disp_v4 enter\n");
    n = collect_maps(maps, 64);
    os("[maps] devmem regions >=384KB: "); od((u32)n); onl();
    for (i = 0; i < n; i++) {
        os("  va="); oh(maps[i].va); os(" size="); od(maps[i].size);
        os(" pa="); oh(maps[i].off); onl();
    }
    /* 对每个区间：写签名，再回读前 4 字节，验证是否落地 */
    for (pass = 0; pass < 3; pass++) {
        os("[pass "); od((u32)pass); os("]\n");
        for (i = 0; i < n; i++) {
            volatile u32 *p = (volatile u32 *)(unsigned long)maps[i].va;
            u32 before = p[0];
            paint_va(maps[i].va);
            sys_nanosleep(0, 50000000u);
            {
                u32 after = p[0];
                os("  pa="); oh(maps[i].off);
                os(" before="); oh(before); os(" after="); oh(after);
                os((before != after) ? " WROTE" : " unchanged");
                onl();
            }
        }
        sys_nanosleep(0, 500000000u);
    }
    os("[hold] repaint every mapped region every 150ms for 15s\n");
    for (i = 0; i < 100; i++) {
        int k;
        for (k = 0; k < n; k++) paint_va(maps[k].va);
        sys_nanosleep(0, 150000000u);
    }
    os("m3_disp_v4 done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
