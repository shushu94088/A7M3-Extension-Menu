/*
 * grm_magic.c —— 确定 pool_lookup 到底检查 pool 的哪个偏移、期望什么值
 *
 * 做法：
 *   1. 用 memspace_create 造一个真实对象 ms
 *   2. 调 pool_lookup(ms)，记录返回值
 *   3. 遍历 ms+0..ms+16，把每个偏移处改成 0xFECA0045，看哪个能让 pool_lookup 返回 0
 *   4. 同时验证原始值
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;

static void mcpy(void* d, const void* s, int n) {
    u8* p = (u8*)d; const u8* q = (const u8*)s; int i;
    for (i = 0; i < n; i++) p[i] = q[i];
}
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

typedef int (*fn_memspace)(u32* cfg, void** out);
typedef int (*fn_lookup)(void* pool);

#define HEAP_SZ (4 * 1024 * 1024)
static u32 g_cfg[16];
static char g_name[16];

void __attribute__((constructor)) grm_magic(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grgmagic.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    { const char* nm = "MAGTEST"; int i; for (i = 0; i < 8; i++) g_name[i] = nm[i]; }
    int heap = sc6(192, 0, HEAP_SZ, 3, 0x22, -1, 0);
    kv("heap", (u32)heap);
    if (heap < 0) goto out;
    {
        volatile u8* p = (volatile u8*)heap; int i;
        for (i = 0; i < 8192; i++) p[i] = 0;
    }
    {
        int i;
        for (i = 0; i < 16; i++) g_cfg[i] = 0;
        g_cfg[0] = (u32)g_name;
        g_cfg[1] = HEAP_SZ;
        g_cfg[6] = 0xFFFFFFFFu;
    }

    fn_memspace mk = (fn_memspace)((base + 0x6D8E28u) | 1u);
    void* ms = 0;
    int rc = mk(g_cfg, &ms);
    kvd("memspace_create ret", rc);
    kv("ms", (u32)ms);
    if (rc != 0 || !ms) goto out;

    fn_lookup lookup = (fn_lookup)((base + 0x6D95F0u) | 1u);

    /* 原始值 */
    puts_("--- 原始 ms ---\n");
    {
        int i;
        for (i = 0; i < 0x20; i += 4) {
            puts_("  ms+"); putx(i); puts_(" = ");
            putx(*(volatile u32*)((u32)ms + i)); puts_("\n");
        }
        commit();
    }
    int r0 = lookup(ms);
    kvd("lookup(ms) 原始", r0);

    /* 逐个偏移试 0xFECA0045 */
    puts_("--- 逐个偏移试 magic 0xFECA0045 ---\n");
    commit();
    {
        int off;
        u32 saved[8];
        int i;
        for (i = 0; i < 8; i++) saved[i] = *(volatile u32*)((u32)ms + i * 4);

        for (off = 0; off <= 0x10; off += 4) {
            /* 恢复 */
            for (i = 0; i < 8; i++) *(volatile u32*)((u32)ms + i * 4) = saved[i];
            /* 改这一个 */
            *(volatile u32*)((u32)ms + off) = 0xFECA0045u;
            int r = lookup(ms);
            puts_("  ms+"); putx(off); puts_(" := 0xFECA0045 -> lookup=");
            putd(r); puts_("\n"); commit();
        }
        /* 再试 0xEDFEFECA */
        puts_("--- 逐个偏移试 0xEDFEFECA ---\n"); commit();
        for (off = 0; off <= 0x10; off += 4) {
            for (i = 0; i < 8; i++) *(volatile u32*)((u32)ms + i * 4) = saved[i];
            *(volatile u32*)((u32)ms + off) = 0xEDFEFECAu;
            int r = lookup(ms);
            puts_("  ms+"); putx(off); puts_(" := 0xEDFEFECA -> lookup=");
            putd(r); puts_("\n"); commit();
        }
        /* 全部恢复 */
        for (i = 0; i < 8; i++) *(volatile u32*)((u32)ms + i * 4) = saved[i];
    }

    /* 试 byte 级偏移（+0..+8 单字节写 0x45） */
    puts_("--- 逐字节试 ---\n"); commit();
    {
        u8 sav[32]; int i, off;
        u8* p = (u8*)ms;
        for (i = 0; i < 32; i++) sav[i] = p[i];
        for (off = 0; off < 16; off++) {
            for (i = 0; i < 32; i++) p[i] = sav[i];
            /* 在 off 处写 "45 00 CA FE" */
            p[off] = 0x45; p[off + 1] = 0x00; p[off + 2] = 0xCA; p[off + 3] = 0xFE;
            int r = lookup(ms);
            puts_("  bytes[+"); putd(off); puts_("] = 45 00 CA FE -> lookup=");
            putd(r); puts_("\n"); commit();
        }
        for (i = 0; i < 32; i++) p[i] = sav[i];
    }

out:
    puts_("GRM_MAGIC end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
