/* m3_bmp_create2.c - 修正版：s3 必须非 0（这是上一轮崩溃的根因）
 *
 * BMP_Create 断言（§162 精确解析）：
 *   6696aa: cbnz r3        ← [r7,#52] = sp[3] = s3 必须非 0
 *   6696bc: cbnz r0        ← a0 必须非 0
 *   6696d0: malloc(0x80)   ← 分配 BitmapImpl
 *
 * GRM_bitmapCreate 参数栈布局（r7 = S-56）：
 *   [r7,#56]=S+0=s0, [#60]=S+4=s1(int16), [#64]=S+8=s2(int16),
 *   [#68]=S+12=s3, [#72]=S+16=s4, [#76]=S+20=s5
 *
 * 安全策略：a0/a1/s3 都传非 0 的有效指针；宽高 16×16；不提交。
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

typedef u32 (*grm_bitmap_create_fn)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

__attribute__((visibility("default")))
int m3_bmp_create2_marker(void) { return 0x4d331400; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    void *pfn;
    static u32 ctx_a[32];      /* a0：非 0 的有效可写区 */
    static u32 ctx_out[32];    /* s3：输出/上下文指针，非 0 */
    u32 ret = 0;
    int i;
    lfd = m3o("/tmp/jiritsu/m3bmp2.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_bmp_create2 enter\n");
    flush_out();
    h = dlopen("/usr/lib/libObj.so", 1);
    if (!h) { os("dlopen fail\n"); onl(); m3c(lfd); lfd = -1; return; }
    pfn = dlsym(h, "GRM_bitmapCreate");
    os("fn="); oh((u32)pfn); onl();
    flush_out();
    if (!pfn) { os("no symbol\n"); onl(); m3c(lfd); lfd = -1; return; }
    for (i = 0; i < 32; i++) { ctx_a[i] = 0; ctx_out[i] = 0; }
    {
        grm_bitmap_create_fn f = (grm_bitmap_create_fn)((u32)pfn & ~1u);
        os("calling GRM_bitmapCreate(a0,a1=1,a2=0,a3=0, s0=0,s1=16,s2=16,s3=ptr,s4=0,s5=0)\n");
        flush_out();
        ret = f((u32)ctx_a, 1u, 0u, 0u,
                0u, 16u, 16u, (u32)ctx_out, 0u, 0u);
        os("returned="); oh(ret); onl();
        flush_out();
        if (ret) {
            u32 *obj = (u32 *)ret;
            os("obj vtable="); oh(obj[0]); onl();
            os("obj field_4="); oh(obj[1]); onl();
            os("obj +0x0C="); oh(obj[0x0C / 4]); onl();
            os("obj +0x70="); oh(obj[0x70 / 4]); onl();
            os("obj +0x74="); oh(obj[0x74 / 4]); onl();
            os("obj +0x78="); oh(obj[0x78 / 4]); onl();
        } else {
            os("NULL return\n");
        }
    }
    os("m3_bmp_create2 done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
