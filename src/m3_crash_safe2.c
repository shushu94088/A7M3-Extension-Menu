/* m3_crash_safe2.c - 自包含 setjmp/longjmp，不依赖 libc
 *
 * 上一版问题：crash_safe_test.so 有 UND sigsetjmp/siglongjmp，
 *            dlopen 时无法解析 → 构造函数不执行（静默失败）。
 *
 * 本版用内联汇编手写 ARM EABI 的 jmp_buf 保存/恢复：
 *   ARM jmp_buf 布局（APCS/EFI，40 字节）：
 *     [0..15]  r4-r11 (8 x 4)  ← callee-saved
 *     [16]     sp
 *     [24]     lr
 *   实际 glibc ARM: jmp_buf = {r4,r5,r6,r7,r8,r9,r10,r11,fp(=r11),sp,lr}
 */
typedef unsigned long u32;

struct jmp_buf_arm {
    u32 r4, r5, r6, r7, r8, r9, r10, r11;
    u32 sp;
    u32 lr;
};

/* 手写 setjmp：保存 callee-saved + sp + lr */
static inline int m3_setjmp(struct jmp_buf_arm *env)
{
    int r;
    __asm__ volatile(
        "mov r0, %0\n\t"
        "mov %0, #0\n\t"
        "str r4,  [r0, #0]\n\t"
        "str r5,  [r0, #4]\n\t"
        "str r6,  [r0, #8]\n\t"
        "str r7,  [r0, #12]\n\t"
        "str r8,  [r0, #16]\n\t"
        "str r9,  [r0, #20]\n\t"
        "str r10, [r0, #24]\n\t"
        "str r11, [r0, #28]\n\t"
        "str sp,  [r0, #32]\n\t"
        "str lr,  [r0, #36]\n\t"
        : "+r"(r)
        :
        : "r0", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "memory");
    return r;
}

/* 手写 longjmp */
static inline void m3_longjmp(struct jmp_buf_arm *env, int val) __attribute__((noreturn));
static inline void m3_longjmp(struct jmp_buf_arm *env, int val)
{
    __asm__ volatile(
        "mov r0, %0\n\t"
        "mov r1, %1\n\t"
        "ldr r4,  [r0, #0]\n\t"
        "ldr r5,  [r0, #4]\n\t"
        "ldr r6,  [r0, #8]\n\t"
        "ldr r7,  [r0, #12]\n\t"
        "ldr r8,  [r0, #16]\n\t"
        "ldr r9,  [r0, #20]\n\t"
        "ldr r10, [r0, #24]\n\t"
        "ldr r11, [r0, #28]\n\t"
        "ldr sp,  [r0, #32]\n\t"
        "ldr lr,  [r0, #36]\n\t"
        "mov r0, r1\n\t"
        "bx lr\n\t"
        :
        : "r"(env), "r"(val)
        : "r0", "r1", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "memory");
    __builtin_unreachable();
}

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

static struct jmp_buf_arm g_jb;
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
    u32 *w;
    u32 *m;
    int i;
    (void)info;

    if (g_in_crash) {
        m3m_sys(SYS_exit, 1, 0, 0);
        for (;;) { }
    }
    g_in_crash = 1;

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

    if (g_jb_set) {
        g_jb_set = 0;
        m3_longjmp(&g_jb, 1);
    }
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
int m3_crash_safe2_marker(void) { return 0x4d331d00; }

__attribute__((visibility("default")))
void m3_crash2_install(void)
{
    g_fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/crash2.txt",
                        O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
    install_handlers();
    WS("m3_crash_safe2 installed\n");
}

__attribute__((visibility("default")))
int m3_crash2_guard_begin(void)
{
    if (m3_setjmp(&g_jb) == 0) {
        g_jb_set = 1;
        return 0;
    }
    WS("m3_crash2_guard: recovered\n");
    return 1;
}

__attribute__((visibility("default")))
void m3_crash2_guard_end(void) { g_jb_set = 0; }

__attribute__((visibility("default")))
void m3_crash2_close(void)
{
    if (g_fd >= 0) { m3m_sys(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
