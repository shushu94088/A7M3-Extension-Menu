/*
 * grm_probe4.c —— 验证伪对象的字节内容 + 手工调用 memcmp
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;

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

extern void* dlsym(void* h, const char* s);
extern int memcmp(const void*, const void*, unsigned int);

#define POOL_MAGIC 0xFECA0045u

static u8 g_mem[512] __attribute__((aligned(8)));
static u32 g_out;

void __attribute__((constructor)) grm_probe4(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmprobe4.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    kv("BMP_Create", (u32)hb);
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    u32 magic_va = base + 0xebf1ecu;
    kv("magic_va", magic_va);
    kv("magic_val", *(volatile u32*)magic_va);

    /* 构造伪对象 */
    int i;
    for (i = 0; i < 512; i++) g_mem[i] = 0;
    *(volatile u32*)(g_mem + 0x04) = POOL_MAGIC;
    *(volatile u32*)(g_mem + 0x10) = 16;

    kv("g_mem_addr", (u32)g_mem);
    kv("g_mem_+0", *(volatile u32*)(g_mem + 0));
    kv("g_mem_+4", *(volatile u32*)(g_mem + 4));
    kv("g_mem_+8", *(volatile u32*)(g_mem + 8));
    kv("g_mem_+16", *(volatile u32*)(g_mem + 16));

    /* dump 字节 */
    puts_("bytes @g_mem: ");
    for (i = 0; i < 24; i++) {
        u32 b = g_mem[i];
        u32 hi = (b >> 4) & 0xF, lo = b & 0xF;
        putc_(hi < 10 ? '0' + hi : 'a' + hi - 10);
        putc_(lo < 10 ? '0' + lo : 'a' + lo - 10);
        putc_(' ');
    }
    puts_("\n"); commit();

    puts_("bytes @magic_va: ");
    for (i = 0; i < 12; i++) {
        u32 b = *(volatile u8*)(magic_va + i);
        u32 hi = (b >> 4) & 0xF, lo = b & 0xF;
        putc_(hi < 10 ? '0' + hi : 'a' + hi - 10);
        putc_(lo < 10 ? '0' + lo : 'a' + lo - 10);
        putc_(' ');
    }
    puts_("\n"); commit();

    /* ★ 手工调用 memcmp */
    int r = memcmp((const void*)(g_mem + 4), (const void*)magic_va, 4);
    puts_("memcmp(g_mem+4, magic_va, 4) = "); putd(r); puts_("\n"); commit();
    /* 再试 pool（不带 +4）*/
    int r2 = memcmp((const void*)g_mem, (const void*)magic_va, 4);
    puts_("memcmp(g_mem,   magic_va, 4) = "); putd(r2); puts_("\n"); commit();

    /* 用 BMP_Create 试 */
    g_out = 0xDEADBEEF;
    typedef int (*fn_t)(void*, int, int, int, u32, u32, u32, void**, u32, u32);
    int rc = ((fn_t)hb)((void*)g_mem, 16, 16, 4, 1, 128, 0, (void**)&g_out, 0, 0);
    puts_("BMP_Create ret="); putx((u32)rc); puts_(" out="); putx(g_out); puts_("\n");
    commit();

out:
    puts_("PROBE4 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
