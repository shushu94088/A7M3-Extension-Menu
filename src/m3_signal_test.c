/* m3_signal_test.c - 测试 signal syscall（48）替代 sigaction（67） */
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
#define SYS_signal 48

static void W(const char *s, long rc)
{
    int fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/sigtest2.txt",
                          1 | 0100 | 02000 | 010000, 0644);
    if (fd >= 0) {
        long n = 0;
        while (s[n]) n++;
        m3m_sys(SYS_write, fd, (long)s, n);
        {
            char b[24];
            int i = 23;
            unsigned long v = (unsigned long)rc;
            b[i--] = '\n';
            if (!v) b[i--] = '0';
            while (v) { b[i--] = (char)('0' + (v % 10)); v /= 10; }
            m3m_sys(SYS_write, fd, (long)&b[i + 1], (23 - i));
        }
        m3m_sys(SYS_close, fd, 0, 0);
    }
}

/* 简单 handler */
static void my_handler(int sig)
{
    (void)sig;
    W("SIGNAL HANDLER FIRED", 0);
}

__attribute__((visibility("default")))
int m3_signal_test_marker(void) { return 0x4d332200; }

__attribute__((constructor)) static void ctor(void)
{
    long r;
    volatile u32 *bad;
    W("ctor start (signal syscall test)", 0);

    /* signal(SIGSEGV, handler) —— syscall 48 */
    r = m3m_sys(SYS_signal, 11, (long)my_handler, 0);
    W("signal(11,handler) returned", r);

    W("about to segv", 0);
    bad = (volatile u32 *)0x10u;
    *bad = 0xDEAD;
    W("NOT REACHED (handler did not fire)", 0);
}
