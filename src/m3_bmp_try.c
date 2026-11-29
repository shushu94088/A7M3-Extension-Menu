/* m3_bmp_try.c - 运行期验证：尝试调用 GRM_bitmapCreate 的小位图创建（保守参数）
 *
 * 参数猜测依据（BMP_Create 反汇编 + GRM_bitmapCreate 封装）：
 *   GRM_bitmapCreate(r0..r3, sp[0..5])
 *   BMP_Create(r0..r3, sp[0..5])，其中：
 *     r0 = 非空指针（assert），可能是分配器/上下文
 *     r3 = 非空指针（assert），可能是输出指针
 *
 * 保守做法：先只试一次，所有指针指向我们自己的静态缓冲，任何 assert 都会
 * 触发 __assert_fail 使 im.elf 退出（camera 会重启），因此先放在 QEMU/离线推演，
 * 真机上只做"只读 + 单个最可能正确的调用"。
 *
 * 本插件默认 DRY_RUN=1：只打印参数，不实际调用。
 */
typedef unsigned int u32;

extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *name);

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
static inline long m3w(int fd, const void *b, unsigned long l) { return m3m_sys(4, fd, (long)b, (long)l); }
static inline int m3c(int fd) { return (int)m3m_sys(6, fd, 0, 0); }

#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000

static int lfd = -1;
static char obuf[256];
static int olen = 0;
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
static void onl(void) { oput('\n'); flush_out(); }

#ifndef DO_CALL
#define DO_CALL 0
#endif

__attribute__((visibility("default")))
int m3_bmp_try_marker(void) { return 0x4d331200; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    void *pCreate;
    static u32 ctx[64];
    static u32 out_holder[4];
    lfd = m3o("/tmp/jiritsu/m3bmptry.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_bmp_try enter DO_CALL="); oh((u32)DO_CALL); onl();
    h = dlopen("/usr/lib/libObj.so", 1);
    if (!h) { os("dlopen failed\n"); onl(); return; }
    pCreate = dlsym(h, "GRM_bitmapCreate");
    os("GRM_bitmapCreate="); oh((u32)pCreate); onl();
    if (!pCreate) { onl(); m3c(lfd); lfd = -1; return; }
#if DO_CALL
    {
        /* 参数：r0=ctx, r1=ctx, r2=ctx, r3=&out, sp[0]=0, sp[1]=w, sp[2]=h, sp[3]=&out2, sp[4]=0, sp[5]=0 */
        typedef u32 (*fn10)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);
        fn10 f = (fn10)((u32)pCreate & ~1u);
        u32 r;
        os("calling with ctx="); oh((u32)ctx); os(" out="); oh((u32)out_holder); onl();
        r = f((u32)ctx, (u32)ctx, (u32)ctx, (u32)out_holder,
              (u32)ctx, (u32)ctx, (u32)ctx, (u32)out_holder, 0, 0);
        os("return="); oh(r); onl();
        os("out_holder[0]="); oh(out_holder[0]); onl();
    }
#else
    os("dry run: not calling (set DO_CALL=1 to try)\n");
#endif
    onl();
    m3c(lfd);
    lfd = -1;
}
