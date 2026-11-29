/* m3_crash_safe2_test.c - 自包含崩溃处理器测试 */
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

extern void m3_crash2_install(void);
extern int m3_crash2_guard_begin(void);
extern void m3_crash2_guard_end(void);
extern void m3_crash2_close(void);

static void W(const char *s)
{
    int fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/crashtest3.txt",
                         1 | 0100 | 02000 | 010000, 0644);
    if (fd >= 0) {
        long n = 0;
        while (s[n]) n++;
        m3m_sys(SYS_write, fd, (long)s, n);
        m3m_sys(SYS_close, fd, 0, 0);
    }
}

__attribute__((visibility("default")))
int m3_crash_safe2_test_marker(void) { return 0x4d331e00; }

__attribute__((constructor)) static void ctor(void)
{
    volatile u32 *bad;
    int recovered;

    W("m3_crash_safe2_test start\n");
    m3_crash2_install();
    W("handlers installed\n");

    recovered = m3_crash2_guard_begin();
    if (recovered) {
        W("RECOVERED from crash\n");
    } else {
        W("in guard, about to crash...\n");
        bad = (volatile u32 *)0x00000010u;
        *bad = 0xDEADBEEF;
        W("should not reach here\n");
    }
    m3_crash2_guard_end();
    m3_crash2_close();
    W("m3_crash_safe2_test done\n");
}
