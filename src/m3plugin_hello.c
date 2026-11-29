/* ---------------------------------------------------------------------------
 * m3plugin_hello.c - A7M3 4.04 RAM injection smoke-test plugin
 *
 * Loaded into a running /usr/bin/im.elf by m3inject (or by hand under qemu).
 * The constructor:
 *   1. writes "M3PLUGIN enter" to /tmp/jiritsu/plugin.log
 *   2. reports its own load base via dladdr()
 *   3. dlopen()s /usr/lib/libObj.so with RTLD_LAZY, dlsym()s "grm_init" and
 *      reports the libObj load base via dladdr()  (the "is the plugin really
 *      inside im.elf" proof: libObj.so is im.elf's own big library)
 *   4. writes "M3PLUGIN done"
 *
 * Freestanding: no libc.  File I/O and getpid() use raw `svc #0`; the only
 * undefined symbols are the four glibc/libdl functions the probe is meant to
 * exercise (dlopen/dlsym/dladdr/dlerror), which the dynamic linker resolves
 * in im.elf's global scope (im.elf itself links libdl.so.2 and libc.so.6).
 *
 * Build: ./build_plugin.sh  ->  build/m3plugin.so  (< 8 KiB, soft-float)
 * ------------------------------------------------------------------------- */

typedef unsigned int  u32;
typedef unsigned char u8;

/* ---- arm EABI syscalls ---- */
#define SYS_exit    1
#define SYS_read    3
#define SYS_write   4
#define SYS_open    5
#define SYS_close   6
#define SYS_getpid  20

#define O_WRONLY    1
#define O_CREAT     0100
#define O_APPEND    02000

#ifndef M3_LOG_PATH
#define M3_LOG_PATH      "/tmp/jiritsu/plugin.log"
#endif
#ifndef M3_LOG_FALLBACK
#define M3_LOG_FALLBACK  "/tmp/m3plugin.log"
#endif
#ifndef M3_LIBOBJ_PATH
#define M3_LIBOBJ_PATH   "/usr/lib/libObj.so"
#endif

/* the four injection-relevant imports (resolved by im.elf's linker scope) */
extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *name);
extern int   dladdr(const void *addr, void *info);
extern char *dlerror(void);

/* glibc <dlfcn.h> Dl_info, spelled out to stay libc-header free */
struct m3_dl_info {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
};

static inline long sc1(long n, long a)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return r0;
}

static inline long sc3(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}

/* ---- tiny log helpers ---- */
static int g_fd = -1;

static u32 m3h_len(const char *s)
{
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

static void m3h_put(const char *s)
{
    if (g_fd >= 0 && s) sc3(SYS_write, g_fd, (long)s, (long)m3h_len(s));
}

static void m3h_putn(const char *s, u32 n)
{
    if (g_fd >= 0) sc3(SYS_write, g_fd, (long)s, (long)n);
}

static void m3h_nl(void) { m3h_putn("\n", 1); }

static void m3h_hex(u32 v)
{
    char b[10];
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 9; i >= 2; i--) {
        u32 d = v & 0xFu;
        b[i] = (char)(d < 10 ? ('0' + d) : ('a' + (d - 10)));
        v >>= 4;
    }
    m3h_putn(b, 10);
}

static void m3h_dec(u32 v)
{
    char b[10];
    int i = 10;
    if (v == 0) { m3h_putn("0", 1); return; }
    while (v && i > 0) {
        b[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    m3h_putn(b + i, (u32)(10 - i));
}

static void m3h_zero_info(struct m3_dl_info *di)
{
    di->dli_fname = 0;
    di->dli_fbase = 0;
    di->dli_sname = 0;
    di->dli_saddr = 0;
}

/* exported marker so the injector / a harness can dlsym() this plugin */
__attribute__((visibility("default")))
int m3plugin_hello_marker(void)
{
    return 0x4d330001;
}

/* the work itself; kept non-static and noinline so dladdr() has an address */
__attribute__((noinline))
static void m3plugin_hello_main(void)
{
    struct m3_dl_info di;
    void *h;
    void *sym;

    m3h_put("M3PLUGIN enter\n");
    m3h_put("M3PLUGIN pid=");
    m3h_dec((u32)sc1(SYS_getpid, 0));
    m3h_nl();

    /* own base: proves dladdr() works inside im.elf */
    m3h_zero_info(&di);
    if (dladdr((const void *)&m3plugin_hello_marker, &di)) {
        m3h_put("M3PLUGIN self base=");
        m3h_hex((u32)di.dli_fbase);
        m3h_nl();
    } else {
        m3h_put("M3PLUGIN self dladdr failed\n");
    }

    /* libObj: im.elf's main engine library (already mapped) */
    m3h_put("M3PLUGIN dlopen ");
    m3h_put(M3_LIBOBJ_PATH);
    m3h_nl();
    h = dlopen(M3_LIBOBJ_PATH, 1 /* RTLD_LAZY */);
    m3h_put("M3PLUGIN libObj handle=");
    m3h_hex((u32)h);
    m3h_nl();
    if (!h) {
        char *e = dlerror();
        m3h_put("M3PLUGIN dlopen failed: ");
        m3h_put(e ? e : "(no dlerror)");
        m3h_nl();
        m3h_put("M3PLUGIN done\n");
        return;
    }

    sym = dlsym(h, "grm_init");
    m3h_put("M3PLUGIN grm_init=");
    m3h_hex((u32)sym);
    m3h_nl();
    if (sym) {
        m3h_zero_info(&di);
        if (dladdr(sym, &di)) {
            m3h_put("M3PLUGIN libObj base=");
            m3h_hex((u32)di.dli_fbase);
            m3h_nl();
            m3h_put("M3PLUGIN libObj fname=");
            m3h_put(di.dli_fname ? di.dli_fname : "?");
            m3h_nl();
        } else {
            m3h_put("M3PLUGIN libObj dladdr failed\n");
        }
    } else {
        m3h_put("M3PLUGIN grm_init not found\n");
    }
    m3h_put("M3PLUGIN done\n");
}

__attribute__((constructor))
static void m3plugin_hello_ctor(void)
{
    g_fd = (int)sc3(SYS_open, (long)M3_LOG_PATH,
                    O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_fd < 0)
        g_fd = (int)sc3(SYS_open, (long)M3_LOG_FALLBACK,
                        O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_fd < 0) return;              /* nowhere to log: stay silent */

    m3plugin_hello_main();

    sc1(SYS_close, g_fd);
    g_fd = -1;
}
