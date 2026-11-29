/* m3_fb_grab.c - A7M3 4.04 真机帧缓冲抓取 + 像素格式判定（只读 /dev/mem）
 *
 * 目的：确认 0x22a80000/0x22b16000 到底是不是"实时可见帧"，
 *       以及与 0x23E00000/0x23E96000 的关系。
 * 做法：对每个候选地址取 N 个采样点（每秒 1 次，共 4 次）计算 32 位校验和，
 *       校验和稳定 = 静态帧；变化 = 实时帧（说明由硬件/软件持续刷新）。
 *       同时把首 64KB 原始数据 dump 到 /tmp/jiritsu/ 供 PC 端解码。
 */
typedef unsigned int u32;

/* 直接内联 syscall，避免与其他插件里的同名符号冲突（dlopen 全局符号域） */
static inline long m3m_sys(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}
static inline int m3m_open(const char *path, int flags)
{
    return (int)m3m_sys(5, (long)path, flags, 0644);
}
static inline long m3m_read(int fd, void *buf, unsigned long len)
{
    return m3m_sys(3, fd, (long)buf, (long)len);
}
static inline long m3m_write(int fd, const void *buf, unsigned long len)
{
    return m3m_sys(4, fd, (long)buf, (long)len);
}
static inline long m3m_lseek(int fd, long off, int whence)
{
    return m3m_sys(19, fd, off, whence);
}
static inline int m3m_close(int fd)
{
    return (int)m3m_sys(6, fd, 0, 0);
}


#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_APPEND 02000
#define O_SYNC 0x8000

static int lfd = -1;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3m_open("/tmp/jiritsu/m3grab.txt", O_WRONLY | O_CREAT | O_TRUNC);
}

static unsigned int slen(const char *s)
{
    unsigned int n = 0;
    while (s[n]) n++;
    return n;
}

static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3m_write(lfd, s, slen(s)); }

static void Lh(u32 v)
{
    char b[10];
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 9; i >= 2; i--) {
        u32 d = v & 0xF;
        b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v >>= 4;
    }
    m3m_write(lfd, b, 10);
}

static void Ld(u32 v)
{
    char b[12];
    int i = 11;
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3m_write(lfd, &b[i + 1], (unsigned long)(11 - i));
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

static void sys_nanosleep(u32 sec, u32 nsec)
{
    register long r0 __asm__("r0") = (long)sec;
    register long r1 __asm__("r1") = (long)nsec;
    register long r7 __asm__("r7") = 162;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
}

static u32 g_sum = 0;

static void snapshot(const char *tag, u32 pa, u32 span)
{
    int fd;
    long m;
    const volatile u32 *p;
    u32 i, s = 0, nz = 0, uniq = 0;
    fd = m3m_open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0) { Ls(tag); Ls(" open fail\n"); return; }
    m = sys_mmap2(0, span, 1, 1, fd, pa);
    m3m_close(fd);
    if (m < 0 && m > -4096) { Ls(tag); Ls(" mmap fail\n"); return; }
    p = (const volatile u32 *)m;
    for (i = 0; i < span / 4u; i++) {
        u32 v = p[i];
        s = (s * 31u) ^ v;
        if (v) nz++;
    }
    Ls("SNAP ");
    Ls(tag);
    Ls(" pa=");
    Lh(pa);
    Ls(" sum=");
    Lh(s);
    Ls(" nz=");
    Ld(nz);
    Ls(" prev=");
    Lh(g_sum);
    Ls((s == g_sum) ? " STABLE" : " CHANGED");
    Lnl();
    g_sum = s;
    (void)uniq;
}

/* 把物理区前 n 字节写文件 */
static void dump(const char *path, u32 pa, u32 bytes)
{
    int fd, of;
    long m;
    unsigned long off = 0;
    fd = m3m_open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0) { Ls("dump open fail\n"); return; }
    of = m3m_open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (of < 0) { Ls("dump create fail\n"); m3m_close(fd); return; }
    while (off < bytes) {
        u32 chunk = 0x40000u;
        long n;
        if (bytes - off < chunk) chunk = bytes - off;
        m = sys_mmap2(0, chunk, 1, 1, fd, pa + off);
        if (m < 0 && m > -4096) break;
        n = m3m_write(of, (void *)(unsigned long)m, chunk);
        if (n <= 0) break;
        off += (unsigned long)chunk;
    }
    m3m_close(of);
    m3m_close(fd);
    Ls("DUMP ");
    Ls(path);
    Ls(" bytes=");
    Ld((u32)off);
    Lnl();
}

__attribute__((visibility("default")))
int m3_fb_grab_marker(void) { return 0x4d330123; }

__attribute__((constructor)) static void ctor(void)
{
    int round;
    ensure_log();
    Ls("m3_fb_grab v1 enter\n");
    for (round = 0; round < 4; round++) {
        Ls("-- round ");
        Ld((u32)round);
        Lnl();
        g_sum = 0xDEADBEEFu;
        snapshot("streamA", 0x22a80000u, 0x10000u);
        snapshot("streamB", 0x22b16000u, 0x10000u);
        snapshot("fbA", 0x23e00000u, 0x10000u);
        snapshot("fbB", 0x23e96000u, 0x10000u);
        snapshot("m20098000", 0x20098000u, 0x10000u);
        sys_nanosleep(1, 0);
    }
    /* 全帧 dump，供 PC 端解码 */
    dump("/tmp/jiritsu/grab_streamA.bin", 0x22a80000u, 0x96000u);
    dump("/tmp/jiritsu/grab_streamB.bin", 0x22b16000u, 0x96000u);
    dump("/tmp/jiritsu/grab_fbA.bin", 0x23e00000u, 0x96000u);
    dump("/tmp/jiritsu/grab_fbB.bin", 0x23e96000u, 0x96000u);
    Ls("m3_fb_grab done\n");
    if (lfd >= 0) m3m_close(lfd);
    lfd = -1;
}
