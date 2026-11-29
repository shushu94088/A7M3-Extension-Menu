/* m3_grm_params.c - 系统性测试 GRM_bitmapCreate 参数组合
 *
 * 依据 §172：4 代与 5 代参数契约一致，10 个参数：
 *   GRM_bitmapCreate(a0, a1, a2, a3, s0, s1, s2, s3, s4, s5)
 *     BMP_Create 需要 a0 != 0 且 s3 != 0
 *     s1 = 宽（int16），s2 = 高（int16）
 *
 * 本插件用宏控制参数组合，每次注入测试一种，通过日志判断结果。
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

#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_fsync 118

#define O_WRONLY 1
#define O_CREAT 0100
#define O_APPEND 02000
#define O_SYNC 010000

static int g_fd = -1;

static void W(const char *s)
{
    if (g_fd < 0) return;
    long n = 0;
    while (s[n]) n++;
    m3m_sys(SYS_write, g_fd, (long)s, n);
    m3m_sys(SYS_fsync, g_fd, 0, 0);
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
    char b[14]; int i = 11, n, j = 0;
    char out[14];
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) out[j++] = b[n];
    out[j++] = '\n'; out[j] = 0;
    W(out);
}

typedef u32 (*fn_create)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

/* 参数组合（编译期） */
#ifndef P_A1
#define P_A1 1
#endif
#ifndef P_S1
#define P_S1 16
#endif
#ifndef P_S2
#define P_S2 16
#endif
#ifndef P_S0
#define P_S0 0
#endif
#ifndef P_S4
#define P_S4 0
#endif
#ifndef P_S5
#define P_S5 0
#endif

__attribute__((visibility("default")))
int m3_grm_params_marker(void) { return 0x4d332700; }

__attribute__((constructor)) static void ctor(void)
{
    void *h, *sym;
    fn_create f;
    static u32 a0_buf[64];
    static u32 s3_buf[64];
    u32 bmp;
    int i;

    g_fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/grmp.txt",
                        O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
    W("=== grm_params test ===\n");
    h = dlopen("/usr/lib/libObj.so", 1);
    if (!h) { W("dlopen failed\n"); return; }
    sym = dlsym(h, "GRM_bitmapCreate");
    W("sym="); WH((u32)sym);
    if (!sym) { W("no sym\n"); return; }
    f = (fn_create)sym;
    for (i = 0; i < 64; i++) { a0_buf[i] = 0; s3_buf[i] = 0; }

    W("params: a0=buf a1="); WD(P_A1);
    W(" s0="); WD(P_S0); W(" s1="); WD(P_S1); W(" s2="); WD(P_S2);
    W(" s3=buf s4="); WD(P_S4); W(" s5="); WD(P_S5);
    W("calling...\n");

    bmp = f((u32)a0_buf, (u32)P_A1, 0u, 0u,
            (u32)P_S0, (u32)P_S1, (u32)P_S2, (u32)s3_buf,
            (u32)P_S4, (u32)P_S5);

    W("returned="); WH(bmp);
    if (bmp) {
        u32 *o = (u32 *)bmp;
        W("vtable="); WH(o[0]);
        W("field4="); WH(o[1]);
        W("w="); WH(o[0x70 / 4]);
        W("h="); WH(o[0x74 / 4]);
    }
    W("done\n");
    m3m_sys(SYS_close, g_fd, 0, 0);
    g_fd = -1;
}
