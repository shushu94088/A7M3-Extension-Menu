/*
 * grm_trace.c —— 直接逐步调用内部函数，精确定位 -9999 的来源
 *
 * 步骤：
 *   S1: pool_lookup(a0)          -> 期望 0
 *   S2: 0x6d8f38(a0, 512, 128, 0) -> 直接调分配器
 *   S3: 0x6d9e1c(a0, 512, 128, &out) -> 更内层
 *
 * 每一步单独写日志（崩溃也能看到最后一步）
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
typedef int (*fn_alloc2)(void* pool, u32 size, u32 a2, u32* out);

void __attribute__((constructor)) grm_trace(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmtrace.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    u32 g = *(volatile u32*)(base + 0x1271B9Cu);
    u32 a0 = g + 8;
    kv("glob", g);
    kv("a0", a0);

    /* ---------- S1: pool_lookup(a0) ---------- */
    puts_("--- S1 pool_lookup(a0) ---\n"); commit();
    fn_lookup lookup = (fn_lookup)((base + 0x6d95F0u) | 1u);
    int r1 = lookup((void*)a0);
    kvd("S1 ret", r1);

    /* 也测一下 g 本身 */
    puts_("--- S1b pool_lookup(g) ---\n"); commit();
    int r1b = lookup((void*)g);
    kvd("S1b ret", r1b);

    /* ---------- S1c: dump a0+0..+0x20 ---------- */
    puts_("--- a0 内容 ---\n");
    int i;
    for (i = 0; i < 0x24; i += 4) {
        puts_("  a0+"); putx(i); puts_(" = ");
        putx(*(volatile u32*)(a0 + i)); puts_("\n");
    }
    commit();

    /* ---------- S2: 0x6d8f38 ---------- */
    puts_("--- S2 alloc(a0, 512, 128, 0, &out) ---\n"); commit();
    fn_alloc alloc = (fn_alloc)((base + 0x6D8F38u) | 1u);
    u32 o1 = 0;
    int r2 = alloc((void*)a0, 512, 128, 0, &o1);
    kvd("S2 ret", r2);
    kv("S2 out", o1);

    /* ---------- S3: 0x6d9e1c 直接调 ---------- */
    puts_("--- S3 alloc2(a0, 512, 128, &out) ---\n"); commit();
    fn_alloc2 alloc2 = (fn_alloc2)((base + 0x6D9E1Cu) | 1u);
    u32 o2 = 0;
    int r3 = alloc2((void*)a0, 512, 128, &o2);
    kvd("S3 ret", r3);
    kv("S3 out", o2);

out:
    puts_("GRM_TRACE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
