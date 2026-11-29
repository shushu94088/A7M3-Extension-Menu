/*
 * grm_probe3.c —— 在真机上精确模拟 pool_lookup 的指令，算出 magic 地址
 *
 * 关键：Thumb 下 `add rD, pc` 的 PC 值是 `Align(当前指令地址 + 4, 4)`
 *       而 `ldr rD, [pc, #imm]` 的 PC 值是 `Align(当前指令地址 + 4, 4)`
 *
 * 本探针用一个内联汇编函数，在真机上执行同样两条指令，然后报告结果。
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

/* 在真机上执行 `ldr rX,[pc,#28]; add rX,pc` 组合，返回最终地址 */
static u32 calc_addpc(u32 target_va) {
    /* 我们不复制指令码，而是直接读 libObj 里的字节并按 ARM 语义解码 */
    u32 addr_ldr = target_va + 0x6d95f0u;        /* ldr r1,[pc,#28] 的地址 */
    u32 addr_add = target_va + 0x6d95f6u;        /* add r1,pc 的地址 */

    /* ldr r1,[pc,#28] : PC = Align(addr_ldr + 4, 4) */
    u32 pc_ldr = (addr_ldr + 4) & ~3u;
    u32 lit_addr = pc_ldr + 28u;
    u32 lit = *(volatile u32*)lit_addr;

    /* add r1,pc : PC = Align(addr_add + 4, 4) */
    u32 pc_add = (addr_add + 4) & ~3u;
    u32 result = (lit + pc_add) & 0xFFFFFFFFu;

    puts_("  ldr@"); putx(addr_ldr);
    puts_(" pc_ldr="); putx(pc_ldr);
    puts_(" lit_addr="); putx(lit_addr);
    puts_(" lit="); putx(lit); puts_("\n");
    puts_("  add@"); putx(addr_add);
    puts_(" pc_add="); putx(pc_add);
    puts_(" -> r1="); putx(result); puts_("\n");

    /* 读该地址的 4 字节 */
    u32 m = *(volatile u32*)result;
    puts_("  *(r1) = "); putx(m); puts_("\n");
    return m;
}

void __attribute__((constructor)) grm_probe3(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmprobe3.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    kv("BMP_Create", (u32)hb);
    if (!hb) { puts_("no sym\n"); commit(); goto out; }

    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    puts_("=== pool_lookup magic 计算 ===\n");
    u32 magic = calc_addpc(base);
    kv("MAGIC", magic);

    /* 同时 dump 0xebf1e8..0xebf1f8 */
    puts_("=== 周边字节 ===\n");
    int i;
    for (i = 0; i < 24; i++) {
        u32 b = *(volatile u8*)(base + 0xebf1e8u + i);
        u32 hi = (b >> 4) & 0xF, lo = b & 0xF;
        putc_(hi < 10 ? '0' + hi : 'a' + hi - 10);
        putc_(lo < 10 ? '0' + lo : 'a' + lo - 10);
        putc_(' ');
    }
    puts_("\n"); commit();
    puts_("  起始 VA = "); putx(base + 0xebf1e8u); puts_("\n"); commit();

out:
    puts_("PROBE3 end\n");
    commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
