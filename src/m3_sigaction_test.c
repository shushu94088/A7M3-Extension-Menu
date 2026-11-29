/* m3_sigaction_test.c - 最小化验证 sigaction syscall 是否可用 */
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
#define SYS_sigaction 67

static void W(const char *s, long rc)
{
    int fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/sigtest.txt",
                          1 | 0100 | 02000 | 010000, 0644);
    if (fd >= 0) {
        long n = 0;
        while (s[n]) n++;
        m3m_sys(SYS_write, fd, (long)s, n);
        /* 写 rc */
        {
            char b[16];
            int i = 15;
            unsigned long v = (unsigned long)rc;
            b[i--] = '\n';
            if (!v) b[i--] = '0';
            while (v) { b[i--] = (char)('0' + (v % 10)); v /= 10; }
            m3m_sys(SYS_write, fd, (long)&b[i + 1], (15 - i));
        }
        m3m_sys(SYS_close, fd, 0, 0);
    }
}

__attribute__((visibility("default")))
int m3_sigaction_test_marker(void) { return 0x4d332100; }

__attribute__((constructor)) static void ctor(void)
{
    long r;
    W("ctor start", 0);
    /* 测试 sigaction syscall：signum=0（无害），传入 NULL */
    r = m3m_sys(SYS_sigaction, 0, 0, 0);
    W("sigaction(0,NULL,NULL) returned", r);
    /* 再测一个真实信号 */
    r = m3m_sys(SYS_sigaction, 11, 0, 0);  /* SIGSEGV, NULL */
    W("sigaction(11,NULL,NULL) returned", r);
}
