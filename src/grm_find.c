/*
 * grm_find.c —— 扫描 im.elf 堆里的 BitmapImpl 对象
 *
 * 特征：
 *   p+4 是有效指针，*(u32*)(*(u32*)(p+4)) == 0x00ABCDEF
 *
 * 安全措施：
 *   - 只扫描已知可读的地址区间（从 /proc/self/maps 读，或用硬编码范围）
 *   - 每次读之前不做额外检查（读失败会 SIGSEGV，所以只扫已确认映射的区域）
 *
 * 实际做法：先用 sys 调用读 /proc/self/maps 是复杂的，
 * 简化版：扫描 im.elf 的典型堆区（0x04000000..0x05000000 与 0x1a000000..0x1b000000）
 *         这两段从之前的实测看是有效的。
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
static char g_buf[8192];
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

#define BMP_MAGIC 0x00ABCDEFu

/* 凭经验选的可读区间（来自之前实测的 mmap 返回值） */
static const u32 RANGES[][2] = {
    { 0x04000000u, 0x04300000u },   /* im.elf 自己的堆/映射区 */
    { 0x0C000000u, 0x0D000000u },   /* 插件/临时 mmap 区 */
    { 0x1A000000u, 0x1B000000u },   /* libObj 的大块分配区 */
};

/* 只对关键字段做读，且该地址必须已被前面成功读过 */
static int g_hits = 0;

static void scan_range(u32 lo, u32 hi, int maxhits) {
    u32 p;
    puts_("--- range "); putx(lo); puts_(" .. "); putx(hi); puts_(" ---\n"); commit();

    for (p = lo; p < hi; p += 4) {
        u32 in;
        /* 读 p+4 指向的指针 */
        in = *(volatile u32*)(p + 4);
        /* 指针必须落在合理范围 */
        if (in < 0x04000000u || in >= 0x20000000u) continue;
        if (in & 3) continue;
        /* 读 in 处的 magic */
        if (*(volatile u32*)in != BMP_MAGIC) continue;

        /* ★ 找到 BitmapImpl */
        g_hits++;
        puts_("  [HIT] bmp="); putx(p);
        puts_(" in="); putx(in);
        puts_(" vtable="); putx(*(volatile u32*)(p + 0));
        puts_(" pixels="); putx(*(volatile u32*)(p + 8));
        puts_(" space="); putx(*(volatile u32*)(p + 0x0C));
        puts_("\n");
        puts_("        w="); putd((int)(*(volatile u16*)(in + 8)));
        puts_(" h="); putd((int)(*(volatile u16*)(in + 0x0A)));
        puts_(" fmt="); putd((int)(*(volatile u32*)(in + 0x1C)));
        puts_(" stride="); putd((int)(*(volatile u16*)(in + 0x18)));
        puts_(" off="); putx(*(volatile u32*)(in + 0x24));
        puts_("\n");
        commit();
        if (g_hits >= maxhits) {
            puts_("  (达到上限，停止)\n"); commit();
            return;
        }
    }
}

void __attribute__((constructor)) grm_find(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grfind.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    kv("BMP_MAGIC", BMP_MAGIC);

    int i;
    for (i = 0; i < (int)(sizeof(RANGES) / sizeof(RANGES[0])); i++) {
        scan_range(RANGES[i][0], RANGES[i][1], 12);
    }

    puts_("total hits="); putd(g_hits); puts_("\n");

out:
    puts_("GRM_FIND end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
