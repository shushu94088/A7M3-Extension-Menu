/* m3_crash_install_only.c - 只安装 handler，不调用 guard（最小验证） */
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
#define SYS_fsync 118

#define O_WRONLY 1
#define O_CREAT 0100
#define O_APPEND 02000
#define O_SYNC 010000

#define SIGSEGV 11
#define SIGABRT 6
#define SIGILL 4
#define SIGBUS 7
#define SIGFPE 8
#define SA_RESTART 0x10000000

struct kernel_sigaction {
    void *sa_handler;
    unsigned long sa_mask;
    unsigned long sa_flags;
    void *sa_restorer;
};

static int g_fd = -1;

static void WS(const char *s)
{
    if (g_fd < 0) return;
    long n = 0;
    while (s[n]) n++;
    m3m_sys(SYS_write, g_fd, (long)s, n);
    m3m_sys(SYS_fsync, g_fd, 0, 0);
}

static void crash_handler(int sig, void *info, void *uc)
{
    (void)sig; (void)info; (void)uc;
    WS("CRASH caught!\n");
    m3m_sys(SYS_close, g_fd, 0, 0);
    g_fd = -1;
    /* 不退出，返回后内核会重复触发；这里直接 _exit 避免死循环 */
    register long r7 __asm__("r7") = 1;   /* SYS_exit */
    register long r0 __asm__("r0") = 1;
    __asm__ volatile("svc #0" :: "r"(r7), "r"(r0) : "memory");
    for (;;) { }
}

__attribute__((visibility("default")))
int m3_crash_install_only_marker(void) { return 0x4d331f00; }

__attribute__((constructor)) static void ctor(void)
{
    struct kernel_sigaction sa;
    int sigs[5] = { SIGSEGV, SIGABRT, SIGILL, SIGBUS, SIGFPE };
    int i;

    g_fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/crash3.txt",
                        O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
    WS("ctor entered\n");
    sa.sa_handler = (void *)crash_handler;
    sa.sa_mask = 0;
    sa.sa_flags = SA_RESTART;
    sa.sa_restorer = 0;
    for (i = 0; i < 5; i++) m3m_sys(SYS_sigaction, (long)sigs[i], (long)&sa, 0);
    WS("sigaction done\n");

    /* 测试：主动触发段错误 */
    WS("about to segv\n");
    {
        volatile u32 *bad = (volatile u32 *)0x10u;
        *bad = 0xDEAD;
    }
    WS("NOT REACHED\n");
}
