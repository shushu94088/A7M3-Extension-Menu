/*
 * grm_dump.c —— 在真机上 dump libObj 的关键内存，直接确定 magic 和对象布局。
 *
 * 目标：
 *   1. 读 0x6D0000 + 0xEBF1EC = 0x0157F1EC 处的 16 字节（magic 字符串）
 *   2. 读 0x6D0000 + 0x6D9610 = 0x00DA9610 处的 4 字节（pool_lookup 的字面量）
 *   3. 读 0x6D0000 + 0x6D95F0 = 0x00DA95F0 处的 32 字节（指令码，验证反汇编）
 *   4. 读 0x6D0000 + 0x126AE58 = 0x0192AE58 处的 32 字节（.got 起始）
 *
 * 全部只读，不会崩溃（前提是这些地址都已映射，libObj 已加载）
 */
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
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

static int g_fd = -1;
static char g_buf[8192];
static int  g_len;

static void puts_(const char* s) {
    int n = 0; while (s[n]) n++;
    if (g_len + n < (int)sizeof(g_buf) - 1) { mcpy(g_buf + g_len, s, n); g_len += n; }
}
static void putx(u32 v) {
    int i; puts_("0x");
    for (i = 7; i >= 0; i--) {
        u32 d = (v >> (i * 4)) & 0xF;
        if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = d < 10 ? '0' + d : 'a' + d - 10;
    }
}
static void putx2(u32 v) {
    int i; 
    for (i = 1; i >= 0; i--) {
        u32 d = (v >> (i * 4)) & 0xF;
        if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = d < 10 ? '0' + d : 'a' + d - 10;
    }
}
static void putd(int v) {
    char t[16]; int i = 0, neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    if (v == 0) t[i++] = '0';
    while (v > 0) { t[i++] = '0' + (v % 10); v /= 10; }
    if (neg) t[i++] = '-';
    while (i > 0) { if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = t[--i]; }
}
static void commit(void) {
    if (g_fd >= 0 && g_len > 0) sc3(SYS_write, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void mark(const char* s) { puts_(s); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

#define LIBOBJ_BASE 0x006D0000u

static void dump(const char* label, u32 va, int n) {
    int i;
    puts_(label); puts_(" @"); putx(va); puts_(":\n  ");
    for (i = 0; i < n; i++) {
        u32 b = *(volatile u8*)(va + i);
        putx2(b);
        if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = ' ';
        if ((i + 1) % 16 == 0 && i + 1 < n) {
            puts_("\n  ");
        }
    }
    puts_("\n");
    commit();
}

static void dumpascii(const char* label, u32 va, int n) {
    int i;
    puts_(label); puts_(" ascii: ");
    for (i = 0; i < n; i++) {
        u32 b = *(volatile u8*)(va + i);
        if (g_len < (int)sizeof(g_buf) - 1)
            g_buf[g_len++] = (b >= 32 && b < 127) ? (char)b : '.';
    }
    puts_("\n");
    commit();
}

void __attribute__((constructor)) grm_dump(void) {
    g_fd = sc3(SYS_open, (int)"/tmp_bt/grmdump.txt", 0x241, 0644);
    puts_("GRM_DUMP begin fd="); putd(g_fd); puts_("\n");
    commit();

    void* hb = dlsym((void*)0, "BMP_Create");
    puts_("BMP_Create ptr = "); putx((u32)hb); puts_("\n");
    puts_("assumed base   = "); putx(LIBOBJ_BASE); puts_("\n");
    puts_("real base      = "); putx((u32)hb & ~1u); puts_(" - 0x669690 = ");
    putx(((u32)hb & ~1u) - 0x669690u); puts_("\n");
    commit();

    u32 base = ((u32)hb & ~1u) - 0x669690u;

    /* 1. pool_lookup 的字面量 0x6d9610 */
    dump("literal@6d9610", base + 0x6d9610u, 8);

    /* 2. magic 字符串候选 0xebf1ec */
    dump("magic@ebf1ec", base + 0xebf1ecu, 16);
    dumpascii("magic@ebf1ec-8", base + 0xebf1e4u, 32);

    /* 3. pool_lookup 的代码 */
    dump("code@6d95f0", base + 0x6d95f0u, 32);

    /* 4. pool_ctor 的代码 */
    dump("code@6d9614", base + 0x6d9614u, 48);

    /* 5. format 表 */
    dump("fmt_table@ea6c5a", base + 0xea6c5au, 20);

    mark("GRM_DUMP end");
    if (g_fd >= 0) { sc3(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
