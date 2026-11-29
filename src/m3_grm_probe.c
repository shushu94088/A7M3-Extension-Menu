/* m3_grm_probe.c - 只读：验证 libObj 的 GRM_* 正规送帧 API 是否可用（不写像素）
 *
 * 目标：
 *   1) dlsym libObj 的 GRM_bitmapCreate / GRM_bitmapGetPhysicalAddress /
 *      GRM_gpermRectblit / GRM_gpermFillrect / grm_init 等，确认地址与签名；
 *   2) 调 grm_init（幂等，若已初始化应直接返回）并回读状态；
 *   3) 用 GRM_bitmapCreate 尝试创建一个小位图，拿物理地址；
 *   4) 只读输出到 /tmp/jiritsu/m3grm.txt（不写帧缓冲）。
 */
typedef unsigned int u32;

extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *name);
extern int dladdr(void *addr, void *info);

struct dlinfo { const char *fname; void *fbase; const char *sname; void *saddr; };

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

static void report_sym(void *h, const char *name, u32 expect)
{
    void *p = dlsym(h, name);
    os("SYM "); os(name); os("="); oh((u32)p);
    if (expect) { os(" expect="); oh(expect); os(((u32)p == expect) ? " MATCH" : " DIFF"); }
    onl();
}

__attribute__((visibility("default")))
int m3_grm_probe_marker(void) { return 0x4d330e00; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    u32 base = 0;
    void *p;
    struct dlinfo di;
    lfd = m3o("/tmp/jiritsu/m3grm.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_grm_probe enter\n");
    h = dlopen("/usr/lib/libObj.so", 1);
    os("libObj handle="); oh((u32)h); onl();
    if (!h) { os("dlopen failed\n"); m3c(lfd); lfd = -1; return; }
    p = dlsym(h, "grm_init");
    if (p) {
        di.fname = 0; di.fbase = 0; di.sname = 0; di.saddr = 0;
        if (dladdr(p, &di)) { base = (u32)di.fbase; }
    }
    os("libObj base="); oh(base); onl();
    /* 名称符号 */
    report_sym(h, "grm_init", base ? base + 0x6509a4u : 0);
    report_sym(h, "grm_sus", base ? base + 0x650bb4u : 0);
    report_sym(h, "grm_res", base ? base + 0x650c40u : 0);
    report_sym(h, "rm_reg_init", base ? base + 0x739af0u : 0);
    report_sym(h, "rm_reg_exit", base ? base + 0x739a30u : 0);
    report_sym(h, "rm_kick_thread_init", base ? base + 0x73aa70u : 0);
    report_sym(h, "rm_rqueue_init", base ? base + 0x73ac50u : 0);
    report_sym(h, "GRM_gpermRectblit", base ? base + 0x64ebd2u : 0);
    report_sym(h, "GRM_gpermFillrect", base ? base + 0x64ea98u : 0);
    report_sym(h, "GRM_bitmapCreate", base ? base + 0x64f764u : 0);
    report_sym(h, "GRM_bitmapGetPhysicalAddress", base ? base + 0x64f9b8u : 0);
    report_sym(h, "GRM_bitmapWriteLockBits", base ? base + 0x64f9f8u : 0);
    report_sym(h, "GRM_bitmapWriteUnlockBits", base ? base + 0x64fa08u : 0);
    report_sym(h, "GRM_fbrmSetScreenPreference", base ? base + 0x650498u : 0);
    report_sym(h, "infra_tp_sus", base ? base + 0x87b780u : 0);
    /* 桩函数 */
    report_sym(h, "GRM_fbrmUpdateYUV", base ? base + 0x6505c4u : 0);
    report_sym(h, "GRM_fbrmInitializeYUV", base ? base + 0x65058cu : 0);
    /* 首字节签名核对（只读） */
    if (base) {
        static const struct { const char *n; u32 off; } chk[] = {
            {"grm_init", 0x6509a4u}, {"GRM_gpermRectblit", 0x64ebd2u},
            {"GRM_bitmapCreate", 0x64f764u}, {"GRM_bitmapGetPhysicalAddress", 0x64f9b8u}
        };
        u32 i;
        for (i = 0; i < 4; i++) {
            const unsigned char *b = (const unsigned char *)(base + chk[i].off);
            os("SIG "); os(chk[i].n); os(" ");
            oh((u32)b[0]); oh((u32)b[1]); oh((u32)b[2]); oh((u32)b[3]);
            onl();
        }
    }
    os("m3_grm_probe done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
