/* m3_crash_safe.c - 安全版崩溃处理器：记录现场但不终止进程
 *
 * 上一版问题：handler 末尾调用 _exit(1)，让 im.elf 直接退出 → 相机掉线。
 *
 * 本版设计：
 *   1) 记录崩溃现场到文件（PC/LR/SP/寄存器/栈）
 *   2) 用 siglongjmp 回到安全点，而不是退出进程
 *   3) 安全点在调用前设置；如果崩溃发生，恢复到安全点后继续
 *   4) 如果安全点没设置，则只记录不干预（让默认行为发生）
 *
 * 注意：siglongjmp 在多线程下不安全，但我们的插件构造函数运行在单线程上下文，
 *       且崩溃处理器只在目标函数调用期间生效，可接受。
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
#define SYS_rt_sigprocmask 175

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
#define SA_RESTART 0x10000000

struct kernel_sigaction {
    void *sa_handler;
    unsigned long sa_mask;
    unsigned long sa_flags;
    void *sa_restorer;
};

/* sigjmp_buf: 用于 siglongjmp 的上下文 */
#define JB_NUM 32
typedef struct {
    u32 regs[JB_NUM];
    u32 mask_saved;
} my_sigjmp_buf;

extern int sigsetjmp(my_sigjmp_buf *env, int savemask);
extern void siglongjmp(my_sigjmp_buf *env, int val) __attribute__((noreturn));

static my_sigjmp_buf g_jb;
static volatile int g_jb_set = 0;
static volatile int g_in_crash = 0;
static int g_fd = -1;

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

static void crash_handler(int sig, void *info, void *uc)
{
    (void)info;
    u32 *w;
    u32 *m;
    int i;

    if (g_in_crash) {
        /* 崩溃处理器内部又崩了：直接退出 */
        m3m_sys(SYS_exit, 1, 0, 0);
        for (;;) { }
    }
    g_in_crash = 1;

    /* uc_mcontext 在 ARM ucontext_t 的偏移：uc_mcontext 前有 5 个 u32 */
    w = (u32 *)uc;
    m = w + 5;

    WS("\n===== CRASH sig="); WD((u32)sig); WS("=====\n");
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
    WS("STACK:");
    {
        u32 *sp = (u32 *)m[13];
        for (i = 0; i < 24; i++) {
            u32 v = 0;
            if ((u32)sp > 0x1000 && (u32)sp < 0x7f000000u) v = sp[i];
            WH(v);
            if ((i & 3) == 3) WNL();
        }
    }
    WS("===== END =====\n");

    g_in_crash = 0;

    /* 如果设置了安全点，跳回去；否则让默认行为（进程终止）发生 */
    if (g_jb_set) {
        g_jb_set = 0;
        siglongjmp(&g_jb, 1);
    }
    /* 没安全点：不返回，直接退出（避免 handler 返回后再次触发） */
    m3m_sys(SYS_exit, 1, 0, 0);
    for (;;) { }
}

static void install_handlers(void)
{
    struct kernel_sigaction sa;
    int sigs[5] = { SIGSEGV, SIGABRT, SIGILL, SIGBUS, SIGFPE };
    int i;
    sa.sa_handler = (void *)crash_handler;
    sa.sa_mask = 0;
    sa.sa_flags = SA_RESTART;
    sa.sa_restorer = 0;
    for (i = 0; i < 5; i++) m3m_sys(SYS_sigaction, (long)sigs[i], (long)&sa, 0);
}

__attribute__((visibility("default")))
int m3_crash_safe_marker(void) { return 0x4d331a00; }

/* 对外接口 */
__attribute__((visibility("default")))
void m3_crash_install(void)
{
    g_fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/crash.txt",
                        O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
    install_handlers();
    WS("m3_crash_safe installed\n");
}

/* 在危险调用前设置安全点；返回 0 = 正常，1 = 从崩溃恢复 */
__attribute__((visibility("default")))
int m3_crash_guard_begin(void)
{
    if (sigsetjmp(&g_jb, 1) == 0) {
        g_jb_set = 1;
        return 0;
    }
    WS("m3_crash_guard: recovered from crash\n");
    return 1;
}

__attribute__((visibility("default")))
void m3_crash_guard_end(void)
{
    g_jb_set = 0;
}

__attribute__((visibility("default")))
void m3_crash_close(void)
{
    if (g_fd >= 0) { m3m_sys(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
