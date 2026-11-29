/* m3_grm_fix.c - 修正调用方式：保留 Thumb 位（bit0），用寄存器间接调用
 *
 * 关键：ARM 中 Thumb 函数指针的 bit0 = 1，BLX 时 CPU 根据 bit0 决定模式。
 *      我上一版用 & ~1u 去掉了 bit0，导致按 ARM 模式执行 Thumb 代码 → 崩溃。
 *      正确做法：保留原址（奇数），用函数指针调用时由编译器生成 BLX Rm。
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
static char obuf[320];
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
static void od(u32 v)
{
    char b[12]; int i = 11, n;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) oput(b[n]);
}
static void onl(void) { oput('\n'); flush_out(); }

/* 用函数指针类型，编译器会生成 blx rN（保留 bit0 语义） */
typedef u32 (*fn_create)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

__attribute__((visibility("default")))
int m3_grm_fix_marker(void) { return 0x4d331600; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    void *sym;
    fn_create f_create;
    static u32 ctx_a[64];
    static u32 ctx_s3[64];
    u32 bmp = 0;
    int i;
    lfd = m3o("/tmp/jiritsu/m3grmfix.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_grm_fix enter\n");
    flush_out();
    h = dlopen("/usr/lib/libObj.so", 1);
    if (!h) { os("dlopen fail\n"); onl(); m3c(lfd); lfd = -1; return; }
    sym = dlsym(h, "GRM_bitmapCreate");
    os("raw sym="); oh((u32)sym); os(" (bit0="); od((u32)sym & 1u); os(")\n");
    flush_out();
    if (!sym) { os("no sym\n"); onl(); m3c(lfd); lfd = -1; return; }
    /* 关键：保留 bit0！不要 &~1 */
    f_create = (fn_create)sym;
    for (i = 0; i < 64; i++) { ctx_a[i] = 0; ctx_s3[i] = 0; }
    os("calling with a0=ctx, a1=1, a2=0, a3=0, s0=0, s1=16, s2=16, s3=ctx2, s4=0, s5=0\n");
    flush_out();
    bmp = f_create((u32)ctx_a, 1u, 0u, 0u, 0u, 16u, 16u, (u32)ctx_s3, 0u, 0u);
    os("bmp="); oh(bmp); onl();
    flush_out();
    if (bmp) {
        u32 *o = (u32 *)bmp;
        os("vtable="); oh(o[0]); os(" field4="); oh(o[1]);
        os(" w="); oh(o[0x70 / 4]); os(" h="); oh(o[0x74 / 4]); os(" fmt="); oh(o[0x78 / 4]);
        onl();
        if (o[1]) {
            u32 *f4 = (u32 *)o[1];
            os("field4 +0="); oh(f4[0]); os(" +4="); oh(f4[1]);
            os(" +8="); oh(f4[2]); os(" +12="); oh(f4[3]); onl();
        }
    } else {
        os("create returned NULL\n");
    }
    os("m3_grm_fix done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
