/* display_probe.c - A7M3 4.04 真机显示后端探针（RAM-only，scenario.elf 插件）
 *
 * 在 im.elf 进程内运行：只做 dlsym/dladdr 查询并写日志到 /tmp/jiritsu/m3disp.log，
 * 不调用任何显示函数（第一版只读探测）。
 * 导出：int scenario_run(unsigned int data, unsigned int size, unsigned int arg2)
 */
typedef unsigned int u32;
typedef int s32;

extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *name);
extern int dladdr(void *addr, void *info);

struct dlinfo {
    const char *fname;
    void *fbase;
    const char *sname;
    void *saddr;
};

static int log_fd = -1;

static long sys3(long n, long a, long b, long c)
{
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r7 __asm__("r7") = n;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

static u32 slen(const char *s)
{
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

static void slog(const char *s)
{
    if (log_fd >= 0) sys3(4, log_fd, (long)s, (long)slen(s));
}

static void hexval(u32 v, char *out)
{
    static const char d[] = "0123456789abcdef";
    int i;
    out[0] = '0';
    out[1] = 'x';
    for (i = 0; i < 8; i++) out[2 + i] = d[(v >> (28 - i * 4)) & 15];
    out[10] = 0;
}

static void log_sym(void *h, const char *name)
{
    void *p = dlsym(h, name);
    char b[160];
    int i = 0;
    slog("SYM ");
    slog(name);
    slog(" = ");
    hexval((u32)p, b);
    slog(b);
    slog("\n");
    (void)i;
}

int scenario_run(u32 data, u32 size, u32 arg2)
{
    void *h;
    struct dlinfo di;
    void *p;
    char b[160];
    u32 base = 0;
    (void)data; (void)size; (void)arg2;

    log_fd = (int)sys3(5, (long)"/tmp/jiritsu/m3disp.log", 0101 | 01000, 0);
    if (log_fd < 0) return 0;
    slog("M3DISP v1 enter\n");

    h = dlopen("/usr/lib/libObj.so", 1);
    hexval((u32)h, b);
    slog("libObj handle = "); slog(b); slog("\n");

    /* 取 libObj 基址：用任意导出符号 dladdr */
    p = dlsym(h, "grm_init");
    if (p) {
        di.fname = 0; di.fbase = 0; di.sname = 0; di.saddr = 0;
        if (dladdr(p, &di)) {
            base = (u32)di.fbase;
            hexval(base, b);
            slog("libObj base = "); slog(b); slog("\n");
        }
    }

    /* 4 代显示相关导出符号探测 */
    log_sym(h, "GRM_fbrmInitializeYUV");
    log_sym(h, "GRM_fbrmPrepareUpdateYUV");
    log_sym(h, "GRM_fbrmUpdateYUV");
    log_sym(h, "GRM_fbrmRectblitYUV");
    log_sym(h, "GRM_fbrmFillrectYUV");
    log_sym(h, "GRM_fbrmTerminateYUV");
    log_sym(h, "GRM_fbrmSetScreenPreference");
    log_sym(h, "GRM_gpermRectblit");
    log_sym(h, "GRM_gpermFillrect");
    log_sym(h, "GRM_screenGetOnBitmap");
    log_sym(h, "GRM_bitmapCreate");
    log_sym(h, "GRM_bitmapGetPhysicalAddress");
    log_sym(h, "GRM_bitmapGetRowPixelCount");
    log_sym(h, "GRM_bitmapWriteLockBits");
    log_sym(h, "grm_init");
    log_sym(h, "grm_sus");
    log_sym(h, "grm_res");
    log_sym(h, "GRM_fbrmCheckUpdateFinished");

    /* 5 代侧查看 openView 是否存在（libObj 里） */
    log_sym(h, "_ZN13viewManagerIf8openViewEPKci");

    slog("M3DISP done\n");
    sys3(6, log_fd, 0, 0);
    log_fd = -1;
    return 0;
}
