/* m3_cs3.c - 简化版：先写日志证明 ctor 执行，再做 guard 测试 */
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

#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_fsync 118

static void WS(const char *s)
{
    int fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/cs3.txt",
                          1 | 0100 | 02000 | 010000, 0644);
    if (fd >= 0) {
        long n = 0;
        while (s[n]) n++;
        m3m_sys(SYS_write, fd, (long)s, n);
        m3m_sys(SYS_fsync, fd, 0, 0);
        m3m_sys(SYS_close, fd, 0, 0);
    }
}

__attribute__((visibility("default")))
int m3_cs3_marker(void) { return 0x4d332600; }

__attribute__((constructor)) static void ctor(void)
{
    volatile u32 *bad;
    WS("cs3: ctor STARTED\n");
    WS("cs3: about to write to 0x10\n");
    bad = (volatile u32 *)0x10u;
    *bad = 0xDEADBEEF;
    WS("cs3: SHOULD NOT REACH (write succeeded?!)\n");
}
