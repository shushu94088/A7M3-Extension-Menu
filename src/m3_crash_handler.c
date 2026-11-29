/* m3_crash_handler.c - 真机调试通道：崩溃现场留存
 *
 * 目的：GRM 调用崩溃时，把寄存器/崩溃地址写盘，下次读取即可定位问题。
 *
 * 实现：
 *   1) sigaction 注册 SIGSEGV/SIGABRT/SIGILL/SIGBUS/SIGFPE
 *   2) handler 里用 siglongjmp 不安全（跨线程），改用直接写文件
 *   3) 写：信号号、PC、LR、SP、R0-R12、栈顶 512 字节
 *   4) handler 里只用 async-signal-safe 的 write/open/close（不使用 printf/malloc）
 *
 * 注意：handler 必须尽快返回，然后重新抛出信号让进程正常终止（或继续）。
 *       本版采用 _exit(1) 终止，避免无限循环。
 */
typedef unsigned long u32;

static inline long m3m_sys(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}

#define SYS_exit 1
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_sigaction 67
#define SYS_fsync 118
#define SYS_gettid 224

#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_APPEND 02000
#define O_SYNC 010000

#define SIGSEGV 11
#define SIGABRT 6
#define SIGILL 4
#define SIGBUS 7
#define SIGFPE 8
#define SA_SIGINFO 4
#define SA_RESTART 0x10000000

struct kernel_sigaction {
    void *sa_handler;
    unsigned long sa_mask;
    unsigned long sa_flags;
    void *sa_restorer;
};

static int g_fd = -1;

/* async-signal-safe 写 */
static void swrite(const char *s, long n)
{
    if (g_fd >= 0 && n > 0) m3m_sys(SYS_write, g_fd, (long)s, n);
    m3m_sys(SYS_fsync, g_fd, 0, 0);
}
static long slen(const char *s) { long n = 0; while (s[n]) n++; return n; }
static void WS(const char *s) { swrite(s, slen(s)); }
static void WH(u32 v)
{
    static const char d[] = "0123456789abcdef";
    char b[12];
    int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 9; i >= 2; i--) { b[i] = d[v & 0xF]; v >>= 4; }
    b[10] = ' '; b[11] = 0;
    swrite(b, 11);
}
static void WD(u32 v)
{
    char b[14]; int i = 11, n, j = 0;
    char out[14];
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) out[j++] = b[n];
    out[j++] = ' '; out[j] = 0;
    swrite(out, j);
}
static void WNL(void) { swrite("\n", 1); }

/* sigaction handler：第三个参数是 ucontext_t* */
static void crash_handler(int sig, void *info, void *uc)
{
    (void)info;
    /* ARM ucontext_t 布局：
       uc[0]  = uc_flags      (4)
       uc[1]  = uc_link       (4)
       uc[2]  = uc_stack.ss_sp   (4)
       uc[3]  = uc_stack.ss_flags (4)
       uc[4]  = uc_stack.ss_size  (4)
       uc[5]  = uc_mcontext (sigcontext 开始):
         arm_r0..r15 (16x4=64), cpsr, fault_address
    */
    u32 *w = (u32 *)uc;
    u32 *m = w + 5;   /* uc_mcontext */
    int i;

    WS("\n===== CRASH sig="); WD((u32)sig); WS("=====\n");
    /* m[0..15] = r0..r15, m[16]=cpsr, m[17]=fault_address (ARM) */
    WS("PC="); WH(m[15]);
    WS("LR="); WH(m[14]);
    WS("SP="); WH(m[13]);
    WNL();
    for (i = 0; i < 13; i++) {
        WS("R"); WD((u32)i); WS("="); WH(m[i]);
        if ((i & 3) == 3) WNL();
    }
    WS("CPSR="); WH(m[16]);
    WS("FAR="); WH(m[17]);
    WNL();
    /* 栈顶 128 字节 */
    WS("STACK:");
    {
        u32 *sp = (u32 *)m[13];
        for (i = 0; i < 32; i++) {
            u32 v = 0;
            /* 防御性读：先检查地址可读范围（简单判断） */
            if ((u32)sp > 0x1000 && (u32)sp < 0x7f000000u) v = sp[i];
            WH(v);
            if ((i & 3) == 3) WNL();
        }
    }
    WS("===== CRASH END =====\n");
    m3m_sys(SYS_close, g_fd, 0, 0);
    g_fd = -1;
    m3m_sys(SYS_exit, 1, 0, 0);
    /* 不会返回 */
    for (;;) { }
}

static void install_handlers(void)
{
    struct kernel_sigaction sa;
    int sigs[5] = { SIGSEGV, SIGABRT, SIGILL, SIGBUS, SIGFPE };
    int i;
    sa.sa_handler = (void *)crash_handler;
    sa.sa_mask = 0;
    sa.sa_flags = SA_RESTART;   /* 不用 SA_SIGINFO，handler 第二三参数仍会传 */
    sa.sa_restorer = 0;
    for (i = 0; i < 5; i++) {
        m3m_sys(SYS_sigaction, (long)sigs[i], (long)&sa, 0);
    }
}

__attribute__((visibility("default")))
int m3_crash_handler_marker(void) { return 0x4d331800; }

__attribute__((constructor)) static void ctor(void)
{
    /* 只装 handler，不打开日志文件（在 handler 里现开） */
    g_fd = (int)m3m_sys(SYS_open,
                        (long)"/tmp/jiritsu/crash.txt",
                        O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
    install_handlers();
    if (g_fd >= 0) {
        WS("m3_crash_handler installed\n");
        m3m_sys(SYS_close, g_fd, 0, 0);
        g_fd = -1;
    }
    /* 重新打开为 append 供 handler 用 */
    g_fd = (int)m3m_sys(SYS_open,
                        (long)"/tmp/jiritsu/crash.txt",
                        O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
}
