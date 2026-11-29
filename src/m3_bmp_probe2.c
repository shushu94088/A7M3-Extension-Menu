/* m3_bmp_probe2.c - 分步验证 GRM_bitmapCreate，每步立即 fsync 写日志
 *
 * 上一版的教训：
 *   1) Thumb 位必须保留（已修）
 *   2) 日志要立即落盘（用 O_SYNC + 每行 fsync），否则崩溃时日志丢失
 *   3) 参数要逐步试探，先最小化
 *
 * BMP_Create 的断言：
 *   6696aa: cbnz r3  ← s3 != 0
 *   6696bc: cbnz r0  ← a0 != 0
 *
 * 本轮策略：只调用 GRM_bitmapCreate 一次，参数全给有效值，
 *          每次写日志后 fsync，确保崩溃前的记录能保留。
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
static inline int m3o(const char *p, int f, int m) { return (int)m3m_sys(5, (long)p, f, (long)m); }
static inline long m3w(int fd, const void *b, unsigned long l) { return m3m_sys(4, fd, (long)b, (long)l); }
static inline int m3c(int fd) { return (int)m3m_sys(6, fd, 0, 0); }
static inline int m3fsync(int fd) { return (int)m3m_sys(118, fd, 0, 0); }

#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_SYNC 010000

static int lfd = -1;

/* 直接写 + fsync，保证崩溃前落盘 */
static void W(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    if (lfd >= 0) { m3w(lfd, s, (unsigned long)n); m3fsync(lfd); }
}
static void WH(u32 v)
{
    static const char d[] = "0123456789abcdef";
    char b[12];
    int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 9; i >= 2; i--) { b[i] = d[v & 0xF]; v >>= 4; }
    b[10] = '\n'; b[11] = 0;
    W(b);
}
static void WD(u32 v)
{
    char b[14];
    int i = 11, n, j = 0;
    char out[14];
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) out[j++] = b[n];
    out[j++] = '\n'; out[j] = 0;
    W(out);
}

typedef u32 (*fn_create)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

__attribute__((visibility("default")))
int m3_bmp_probe2_marker(void) { return 0x4d331700; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    void *sym;
    fn_create f;
    static u32 a0_buf[64];
    static u32 s3_buf[64];
    u32 ret;
    int i;

    lfd = m3o("/tmp/jiritsu/m3probe2.txt", O_WRONLY | O_CREAT | O_TRUNC | O_SYNC, 0644);
    W("m3_bmp_probe2 start\n");
    if (lfd < 0) return;

    h = dlopen("/usr/lib/libObj.so", 1);
    W("dlopen="); WH((u32)h);
    if (!h) { W("dlopen fail\n"); m3c(lfd); lfd = -1; return; }

    sym = dlsym(h, "GRM_bitmapCreate");
    W("dlsym raw="); WH((u32)sym);
    W("bit0="); WD((u32)sym & 1u);
    if (!sym) { W("no sym\n"); m3c(lfd); lfd = -1; return; }

    /* 保留 Thumb 位 */
    f = (fn_create)sym;
    for (i = 0; i < 64; i++) { a0_buf[i] = 0; s3_buf[i] = 0; }

    W("calling: a0=");  WH((u32)a0_buf);
    W("a1=1 a2=0 a3=0 s0=0 s1=16 s2=16 s3="); WH((u32)s3_buf);
    W("s4=0 s5=0 -> about to call\n");

    ret = f((u32)a0_buf, 1u, 0u, 0u,
            0u, 16u, 16u, (u32)s3_buf, 0u, 0u);

    W("RETURNED ret="); WH(ret);
    if (ret) {
        u32 *o = (u32 *)ret;
        W("vtable="); WH(o[0]);
        W("field4="); WH(o[1]);
        W("+0x70="); WH(o[0x70 / 4]);
        W("+0x74="); WH(o[0x74 / 4]);
        W("+0x78="); WH(o[0x78 / 4]);
    } else {
        W("NULL return\n");
    }
    W("m3_bmp_probe2 done\n");
    m3c(lfd);
    lfd = -1;
}
