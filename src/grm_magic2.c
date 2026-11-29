/*
 * grm_magic2.c —— 一次性解决 magic 疑问
 *
 * 测试：
 *   T1: pool_lookup(memspace_obj)          → memspace_create 造的对象
 *   T2: pool_lookup(fake_magic_FECA0045)   → 手工填 0xFECA0045
 *   T3: pool_lookup(fake_magic_EDFEFECA)   → 手工填 0xEDFEFECA
 *   T4: pool_alloc(memspace_obj, 4096, 64, 0, &out)
 *   T5: pool_alloc(fake_FECA0045, 4096, 64, 0, &out)
 *
 * pool_lookup 返回值：
 *   0      = 类型通过
 *   -9999  = 类型不匹配 (0xFFFFD8F1)
 *   -2     = pool == NULL
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;
typedef short s16;

static void mcpy(void* d, const void* s, int n) {
    u8* p = (u8*)d; const u8* q = (const u8*)s; int i;
    for (i = 0; i < n; i++) p[i] = q[i];
}
static void mzero(void* d, int n) { u8* p = (u8*)d; int i; for (i = 0; i < n; i++) p[i] = 0; }

static inline int sc3(int n, int a, int b, int c) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}
static inline int sc6(int n, int a, int b, int c, int d, int e, int f) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r3 __asm__("r3") = d;
    register int r4 __asm__("r4") = e;
    register int r5 __asm__("r5") = f;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}

static int  g_fd = -1;
static char g_buf[4096];
static int  g_len = 0;

static void puts_(const char* s) {
    int n = 0; while (s[n]) n++;
    if (g_len + n < (int)sizeof(g_buf) - 1) { mcpy(g_buf + g_len, s, n); g_len += n; }
}
static void putc_(char c) { if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = c; }
static void putx(u32 v) {
    int i; puts_("0x");
    for (i = 7; i >= 0; i--) { u32 d = (v >> (i * 4)) & 0xF; putc_(d < 10 ? '0' + d : 'a' + d - 10); }
}
static void putd(int v) {
    char t[16]; int i = 0, neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    if (v == 0) t[i++] = '0';
    while (v > 0) { t[i++] = '0' + (v % 10); v /= 10; }
    if (neg) t[i++] = '-';
    while (i > 0) putc_(t[--i]);
}
static void commit(void) {
    if (g_fd >= 0 && g_len > 0) sc3(4, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void kv(const char* k, u32 v) { puts_(k); puts_("="); putx(v); puts_("\n"); commit(); }
static void kvd(const char* k, int v) { puts_(k); puts_("="); putd(v); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

typedef int (*fn_lookup)(void* pool);
typedef int (*fn_alloc)(void* pool, u32 size, u32 a2, u32 a3, u32* out);
typedef int (*fn_memspace)(u32* cfg, void** out);

#define HEAP_SZ (2 * 1024 * 1024)
static u32 g_cfg[16];
static char g_name[16];

static u8 g_fakeA[256] __attribute__((aligned(8)));   /* magic = 0xFECA0045 */
static u8 g_fakeB[256] __attribute__((aligned(8)));   /* magic = 0xEDFEFECA */

static void mkfake(u8* p, u32 magic, u32 state) {
    mzero(p, 256);
    *(volatile u32*)(p + 0x00) = 0;
    *(volatile u32*)(p + 0x04) = magic;
    *(volatile u32*)(p + 0x08) = 0;
    *(volatile u32*)(p + 0x0C) = 0;
    *(volatile u32*)(p + 0x10) = state;
    *(volatile u32*)(p + 0x14) = 0;
    *(volatile u32*)(p + 0x28) = 0;
}

void __attribute__((constructor)) grm_magic2(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmagic2.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    fn_lookup lookup = (fn_lookup)((base + 0x6D95F0u) | 1u);
    fn_alloc  alloc  = (fn_alloc)((base + 0x6D8F38u) | 1u);
    fn_memspace mk   = (fn_memspace)((base + 0x6D8E28u) | 1u);

    /* ---------- 造 memspace ---------- */
    { const char* nm = "MAGC"; int i; for (i = 0; i < 8; i++) g_name[i] = nm[i]; }
    int heap = sc6(192, 0, HEAP_SZ, 3, 0x22, -1, 0);
    kv("heap", (u32)heap);
    if ((int)heap < 0) goto out;
    mzero((void*)heap, 8192);
    {
        int i;
        for (i = 0; i < 16; i++) g_cfg[i] = 0;
        g_cfg[0] = (u32)g_name;
        g_cfg[1] = HEAP_SZ;
        g_cfg[6] = 0xFFFFFFFFu;
    }
    void* ms = 0;
    int rc = mk(g_cfg, &ms);
    kvd("memspace_create ret", rc);
    kv("ms", (u32)ms);
    if (rc != 0 || !ms) {
        puts_("memspace 失败，跳过 T1/T4\n"); commit();
    }

    /* ---------- 伪对象 ---------- */
    mkfake(g_fakeA, 0xFECA0045u, 16);
    mkfake(g_fakeB, 0xEDFEFECAu, 16);
    kv("fakeA", (u32)g_fakeA);
    kv("fakeB", (u32)g_fakeB);

    /* ---------- T1 ---------- */
    if (ms) {
        puts_("--- T1 pool_lookup(memspace_obj) ---\n");
        kv("  ms+4", *(volatile u32*)((u32)ms + 4));
        int r = lookup(ms);
        kvd("  ret", r);
    }

    /* ---------- T2 ---------- */
    puts_("--- T2 pool_lookup(fake 0xFECA0045, state=16) ---\n");
    kvd("  ret", lookup(g_fakeA));

    /* ---------- T3 ---------- */
    puts_("--- T3 pool_lookup(fake 0xEDFEFECA, state=16) ---\n");
    kvd("  ret", lookup(g_fakeB));

    /* ---------- T4 ---------- */
    if (ms) {
        puts_("--- T4 pool_alloc(memspace_obj, 4096, 64, 0) ---\n");
        u32 o = 0;
        int r = alloc(ms, 4096, 64, 0, &o);
        kvd("  ret", r);
        kv("  out", o);
    }

    /* ---------- T5 ---------- */
    puts_("--- T5 pool_alloc(fake 0xFECA0045, 4096, 64, 0) ---\n");
    {
        u32 o = 0;
        int r = alloc(g_fakeA, 4096, 64, 0, &o);
        kvd("  ret", r);
        kv("  out", o);
    }

out:
    puts_("GRM_MAGIC2 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
