/*
 * grm_regq.c —— 查询哪些地址已注册在 ma:: 内存注册表中
 *
 * 发现（§213）：
 *   BMP_CreateFromBits 的 bits 必须在 MemorySpace 的分配表里。
 *   校验函数链：0x6D8DE6(bits, out) -> 0x6DA4D8 -> 0x6D977A(reg, bits, out)
 *
 * 直接调 0x6D8DE6 查询候选地址，找出哪些已注册。
 *
 * 返回值：
 *   0     = 找到（已注册）
 *   -2    = 参数为空
 *   -4    = 在该 MemorySpace 中找不到（0x6D977A 返回）
 *   -8    = 遍历完所有 MemorySpace 都没找到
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
static void step(const char* s) { puts_(">>> "); puts_(s); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

/* 0x6D8DE6(bits, out) */
typedef int (*fn_regq)(void* bits, void* out);

#define FB_W 640
#define FB_H 480
#define FB_SZ (FB_W * FB_H * 2)
#define FB_PHYS 0x22A80000u

void __attribute__((constructor)) grm_regq(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmregq.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* 打开 /dev/stream 映射屏幕缓冲 */
    int sfd = sc3(5, (int)"/dev/stream", 2, 0);
    kv("stream_fd", (u32)sfd);
    if (sfd < 0) goto out;

    int m = sc6(192, 0, FB_SZ, 3, 0x01, sfd, (int)(FB_PHYS >> 12));
    kv("fb_vaddr", (u32)m);
    if ((int)m < 0) goto out;

    /* 分配一个普通匿名缓冲作为对照 */
    int anon = sc6(192, 0, 64 * 1024, 3, 0x22, -1, 0);
    kv("anon_vaddr", (u32)anon);

    fn_regq q = (fn_regq)((base + 0x6D8DE6u) | 1u);
    kv("regq_addr", (u32)q);

    /* 逐个候选查询 */
    struct { const char* name; void* addr; } CANDS[] = {
        { "fb_vaddr        ", (void*)m },
        { "anon_vaddr      ", (void*)anon },
        { "fb+0x1000       ", (void*)(m + 0x1000) },
        { "fb+0x96000      ", (void*)(m + 0x96000) },
        { "phys 0x22A80000 ", (void*)0x22A80000u },
        { "libobj_base     ", (void*)base },
        { "0x0419b000      ", (void*)0x0419b000u },
        { "(null)          ", (void*)0 },
    };

    int i;
    for (i = 0; i < (int)(sizeof(CANDS) / sizeof(CANDS[0])); i++) {
        /* ★ out 是指针变量（存放 MemorySpace* 的地址），不是值本身 */
        static u32 space_out;
        space_out = 0xDEADBEEF;
        puts_("QUERY "); puts_(CANDS[i].name);
        puts_(" addr="); putx((u32)CANDS[i].addr);
        int r = q(CANDS[i].addr, &space_out);
        puts_(" -> ret="); putd(r);
        puts_(" space="); putx(space_out);
        puts_(r == 0 ? "  [已注册]" : "");
        puts_("\n");
        commit();
    }

out:
    puts_("GRM_REGQ end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
