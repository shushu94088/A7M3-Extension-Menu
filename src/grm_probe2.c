/*
 * grm_probe2.c —— 修正版最小探针：
 *   - 用 static 全局缓冲区（.data 段，与 grmfix4 一致）
 *   - 打印 open 的返回值
 *   - 先读 dlsym 拿到 libObj 基址，然后 dump 关键内存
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
#define SYS_write 4
#define SYS_open  5
#define SYS_close 6

/* ★ 与 grmfix4 相同：static 全局初始化 */
static int  g_fd = -1;
static char g_buf[4096];
static int  g_len = 0;

static void puts_(const char* s) {
    int n = 0; while (s[n]) n++;
    if (g_len + n < (int)sizeof(g_buf) - 1) { mcpy(g_buf + g_len, s, n); g_len += n; }
}
static void putc_(char c) {
    if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = c;
}
static void putx(u32 v) {
    int i; puts_("0x");
    for (i = 7; i >= 0; i--) {
        u32 d = (v >> (i * 4)) & 0xF;
        putc_(d < 10 ? '0' + d : 'a' + d - 10);
    }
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
    if (g_fd >= 0 && g_len > 0) sc3(SYS_write, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void kv(const char* k, u32 v) { puts_(k); puts_("="); putx(v); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

/* 只读 dump（地址必须已映射） */
static void dumphex(const char* label, u32 va, int n) {
    int i;
    puts_(label); puts_(" @"); putx(va); puts_("\n");
    for (i = 0; i < n; i++) {
        u32 b = *(volatile u8*)(va + i);
        u32 hi = (b >> 4) & 0xF, lo = b & 0xF;
        putc_(hi < 10 ? '0' + hi : 'a' + hi - 10);
        putc_(lo < 10 ? '0' + lo : 'a' + lo - 10);
        putc_((i % 16 == 15) ? '\n' : ' ');
        if ((i % 16 == 15) || i == n - 1) commit();
    }
    if (n % 16) puts_("\n");
    commit();
}

void __attribute__((constructor)) grm_probe2(void) {
    g_fd = sc3(SYS_open, (int)"/tmp_bt/grmprobe2.txt", 0x241, 0644);
    puts_("PROBE2 open fd="); putd(g_fd); puts_("\n"); commit();

    void* hb = dlsym((void*)0, "BMP_Create");
    kv("BMP_Create", (u32)hb);
    if (!hb) { puts_("no sym\n"); commit(); goto out; }

    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* 1. pool_lookup 的字面量 */
    dumphex("lit@6d9610", base + 0x6d9610u, 8);
    /* 2. magic 候选 */
    dumphex("magic@ebf1e4", base + 0xebf1e4u, 32);
    /* 3. pool_lookup 指令 */
    dumphex("code@6d95f0", base + 0x6d95f0u, 24);
    /* 4. pool_ctor 指令 */
    dumphex("code@6d9614", base + 0x6d9614u, 48);
    /* 5. format 表 */
    dumphex("fmttbl@ea6c5a", base + 0xea6c5au, 20);

out:
    puts_("PROBE2 end\n");
    commit();
    if (g_fd >= 0) { sc3(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
