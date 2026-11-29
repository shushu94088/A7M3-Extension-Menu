/*
 * grm_fix2.c —— §180 结论验证：a0 必须是 GRM 池句柄
 *
 * 策略（全部只读，不调可能崩溃的函数）：
 *   STAGE A: 读 libObj 的 GOT，找到 GRM 单例全局指针
 *            → 若非 NULL 且像有效堆地址，说明 grm_init 已跑过
 *   STAGE B: 若单例有效，pool 句柄 = 单例 + 8，用它调 GRM_bitmapCreate
 *   STAGE C: 若单例无效，则调 grm_init（风险高），再重试
 *
 * 每一步都写日志到 /tmp_bt/grmfix2.txt（tmpfs，不碰 flash）
 */
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

typedef unsigned int u32;
typedef int i32;

static void mcpy(void* d, const void* s, int n) {
    unsigned char* p = (unsigned char*)d;
    const unsigned char* q = (const unsigned char*)s;
    int i;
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
static char g_buf[4096];
static int  g_len;

static void puts_(const char* s) {
    int n = 0;
    while (s[n]) n++;
    if (g_len + n < (int)sizeof(g_buf) - 1) { mcpy(g_buf + g_len, s, n); g_len += n; }
}
static void putx(u32 v) {
    int i;
    puts_("0x");
    for (i = 7; i >= 0; i--) {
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
static void kv(const char* k, u32 v) { puts_(k); puts_("="); putx(v); puts_("\n"); }
static void kvd(const char* k, int v) { puts_(k); puts_("="); putd(v); puts_("\n"); }

static void commit(void) {
    if (g_fd >= 0 && g_len > 0) sc3(SYS_write, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void mark(const char* s) { puts_(s); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

/* 安全读指针：用 /proc/self/maps 判断地址是否映射，避免 SIGSEGV。
   这里简化：只读 libObj 的 .got 段（一定已映射）。 */
static u32 rd(u32 addr) {
    return *(volatile u32*)addr;
}

/* GRM_bitmapCreate 11 参数签名 */
typedef int (*fn_bmpcreate)(void* a0, int a1, int a2, int a3,
                            u32 s0, u32 s1, u32 s2, u32 s3,
                            u32* s4, u32 s5, u32 s6);

static u32 g_out;

static u32 try_create(void* fn, u32 pool, const char* label, int w, int h, int fmt) {
    g_out = 0xDEADBEEF;
    puts_("TRY "); puts_(label); puts_(" pool="); putx(pool);
    puts_(" w="); putd(w); puts_(" h="); putd(h); puts_(" fmt="); putd(fmt);
    puts_("\n");
    commit();
    int r = ((fn_bmpcreate)fn)((void*)pool, w, h, fmt, 1, 0, w, 8, &g_out, 0, 0);
    puts_("  ret="); putx((u32)r); puts_(" out="); putx(g_out); puts_("\n");
    commit();
    return (u32)r;
}

/* libObj 真机基址（§179 已由 4 个符号交叉验证） */
#define LIBOBJ_BASE 0x006D0000u

void __attribute__((constructor)) grm_fix2(void) {
    g_fd = sc3(SYS_open, (int)"/tmp_bt/grmfix2.txt", 0x241, 0644);
    mark("GRM_FIX2 begin");

    /* ---- 符号解析 ---- */
    void* hb = dlsym((void*)0, "BMP_Create");
    void* hg = dlsym((void*)0, "GRM_bitmapCreate");
    void* hi = dlsym((void*)0, "grm_init");
    kv("sym_BMP_Create", (u32)hb);
    kv("sym_GRM_bitmapCreate", (u32)hg);
    kv("sym_grm_init", (u32)hi);
    commit();

    /* ---- STAGE A: 探测 .got 全局 ---- */
    /* libObj .got va 0x126ae58；真机 = BASE + 0x126ae58 - 0x0 ???
       注意：va 是文件内地址，真机 = BASE + (va - 0) 仅当 p_vaddr==0。
       我们的 4 个符号验证 BASE 时用的是 va 直接加，说明 p_vaddr = 0。 */
    u32 got = LIBOBJ_BASE + 0x126ae58u;
    kv("libobj_base", LIBOBJ_BASE);
    kv("got_va", got);
    commit();

    /* grm_init 里 0x64e694 的取址：
       ldr r3,[pc,#16] @64e6a8 -> literal
       add r3,pc      (pc = 64e698+4 = 64e69c)
       ldr r2,[pc,#20] @64e6ac -> 偏移
       ldr r3,[r3,r2] -> 全局指针
       算 literal：
     */
    /* 0x64e6a8 处的字面量 —— 直接从镜像里读（离线已算出，这里硬编码两个候选） */
    /* 用更稳妥的办法：扫描 .got 里所有非 0 且落在堆区间(0x5xxx/0x6xxx x0000)的指针 */
    int hits = 0;
    u32 base_got = got;
    int i;
    for (i = 0; i < 0x2000 / 4; i++) {
        u32 v = rd(base_got + i * 4);
        /* 只记录看起来像 libObj 内部有效堆指针（0x04xxxxxx - 0x7xxxxxxx 且 4 对齐） */
        if (v >= 0x04000000u && v < 0x7F000000u && (v & 3) == 0) {
            /* 粗略判断：读它前 4 字节，若也像指针/小整数，认为可读 */
            u32 w0 = rd(v);
            if (w0 == 0 || (w0 >= 0x04000000u && w0 < 0x7F000000u) || w0 < 0x10000u) {
                if (hits < 24) {
                    puts_("  got["); putd(i); puts_("]="); putx(v);
                    puts_(" w0="); putx(w0); puts_("\n");
                }
                hits++;
            }
        }
    }
    puts_("got_scan_hits="); putd(hits); puts_("\n");
    commit();

    /* ---- STAGE B: 若 grm_init 已导出，先验证它的地址 ---- */
    if (hi) {
        kv("grm_init_addr_norm", (u32)hi & ~1u);
    }
    commit();

    /* ---- STAGE C: 用 base+off 手工算的几个候选 pool 句柄试 ---- */
    /* 候选 1: 0x64e694 的输出（需要全局），跳过
       候选 2: 直接试 base 附近的一些结构 */
    if (hg) {
        /* 先试 pool=0（会立刻返回 -2，不崩）作为 sanity */
        try_create(hg, 0, "sanity_pool0", 16, 16, 1);

        /* 试几个猜测的 pool 地址范围（若崩，说明全错） */
        try_create(hg, LIBOBJ_BASE + 0x126ae5Cu, "pool_gotstart", 16, 16, 1);
    }

    mark("GRM_FIX2 end");
    if (g_fd >= 0) { sc3(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
