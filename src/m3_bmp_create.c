/* m3_bmp_create.c - 真机最小验证：调用 GRM_bitmapCreate 创建 16×16 位图（不提交）
 *
 * 参数（据 §161 解析）：
 *   GRM_bitmapCreate(a0..a3, s0..s5)
 *     BMP_Create 需要：
 *        - a0 必须非 0（否则跳过 malloc 分支 → UB）
 *        - 第 7 个参数 [r7,#52] 必须非 0（assert）
 *     a1 存入 this+0xC
 *     sp[1], sp[2] = int16 宽高（会写入 field_4+8/10 并派生）
 *
 * 安全策略：本次只验证"能否不崩溃地创建"，不写像素、不提交。
 *          如果失败，im.elf 可能因 __assert_fail 退出 → 相机重启（可接受）。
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
static void od(u32 v)
{
    char b[12]; int i = 11, n;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) oput(b[n]);
}
static void onl(void) { oput('\n'); flush_out(); }

/* GRM_bitmapCreate 原型（10 个参数） */
typedef u32 (*grm_bitmap_create_fn)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

__attribute__((visibility("default")))
int m3_bmp_create_marker(void) { return 0x4d331300; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    void *pfn;
    static u32 dummy_ctx[16];   /* 非 0 的有效可写地址 */
    u32 ret = 0;
    int i;
    lfd = m3o("/tmp/jiritsu/m3bmpexec.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_bmp_create enter\n");
    h = dlopen("/usr/lib/libObj.so", 1);
    if (!h) { os("dlopen fail\n"); onl(); m3c(lfd); lfd = -1; return; }
    pfn = dlsym(h, "GRM_bitmapCreate");
    os("fn="); oh((u32)pfn); onl();
    if (!pfn) { os("no symbol\n"); onl(); m3c(lfd); lfd = -1; return; }
    for (i = 0; i < 16; i++) dummy_ctx[i] = 0;
    {
        grm_bitmap_create_fn f = (grm_bitmap_create_fn)((u32)pfn & ~1u);
        os("calling: a0=dummy a1=1 a2=0 a3=0 s0=0x10 s1=0x10 s2=0 s3=0 s4=0 s5=0\n");
        flush_out();
        /* 参数布局：
           a0 = dummy_ctx（非 0）
           a1 = 1（非 0，会被存到 this+0xC）
           a2 = 0
           a3 = 0
           s0 = 16（宽）
           s1 = 16（高）
           s2..s5 = 0
           注意：s0/s1 会被 ldrsh 读取，所以是 int16 */
        ret = f((u32)dummy_ctx, 1u, 0u, 0u,
                16u, 16u, 0u, 0u, 0u, 0u);
        os("returned="); oh(ret); onl();
        if (ret) {
            /* 读返回值指向对象的字段（BitmapImpl 布局） */
            u32 *obj = (u32 *)ret;
            os("obj[0](vtable)="); oh(obj[0]); onl();
            os("obj[1](field_4)="); oh(obj[1]); onl();
            os("obj[0x70/4](w?)="); oh(obj[0x70 / 4]); onl();
            os("obj[0x74/4](h?)="); oh(obj[0x74 / 4]); onl();
        } else {
            os("NULL return - create failed\n");
        }
    }
    os("m3_bmp_create done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
