/*
 * grm_fix4.c —— §185 修正版：输出指针在 s3（不是 s4）
 *
 * 参数契约（最终定稿）：
 *   a0(r0)  = MemorySpace*           assert(a0 != 0)
 *   a1(r1)  = 宽 (s16)
 *   a2(r2)  = 高 (s16)
 *   a3(r3)  = 像素格式 1..9 且 >3 的 2 的幂 → 只能 4 或 8
 *   s0(sp0) = → init sp[0] → this+0x20
 *   s1(sp4) = → configure 的 r2
 *   s2(sp8) = → configure 的 sp[0]
 *   s3(sp12)= ★输出指针 *(s3)=this   assert(s3 != 0)
 *   s4(sp16)= → init sp[1]
 *   s5(sp20)= → init sp[2]
 *
 * 伪 MemorySpace 对象布局（size 184，8 对齐）：
 *   +0x00 = 0
 *   +0x04 = 0xEDFEFECA   (magic "CA FE FE ED")
 *   +0x08 = 0
 *   +0x0C = 0
 *   +0x10 = state (1 或 16)
 *   +0x14 = 0
 *   +0x28 = 0
 *
 * 测试序列（从安全到深入）：
 *   U1: s3=NULL              -> assert(s3!=0) -> SIGABRT（预期，验证 assert 存在）
 *   U2: s3=&out, state=1     -> memcmp OK, state!=16 -> return 0xFFFFD8F1
 *   U3: s3=&out, state=16    -> 进入 0x6d9e1c 分配器
 *   U4: s3=&out, a3=8        -> 32bpp 路径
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
static char g_buf[4096];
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

/* 10 参数：a0..a3 + s0..s5（输出指针在 s3） */
typedef int (*fn_create)(void* a0, int a1, int a2, int a3,
                         u32 s0, u32 s1, u32 s2, void** s3,
                         u32 s4, u32 s5);

#define POOL_MAGIC 0xEDFEFECAu

static u8 g_mem[512] __attribute__((aligned(8)));
static u8* g_fake = g_mem;
static u32 g_out_slot;

static void build_fake(u32 state, int bad_magic) {
    int i;
    for (i = 0; i < 512; i++) g_mem[i] = 0;
    *(volatile u32*)(g_fake + 0x00) = 0;
    *(volatile u32*)(g_fake + 0x04) = bad_magic ? 0xDEADBEEFu : POOL_MAGIC;
    *(volatile u32*)(g_fake + 0x08) = 0;
    *(volatile u32*)(g_fake + 0x0C) = 0;
    *(volatile u32*)(g_fake + 0x10) = state;
    *(volatile u32*)(g_fake + 0x14) = 0;
    *(volatile u32*)(g_fake + 0x28) = 0;
}

static void try_create(void* fn, const char* tag, u32 pool,
                       int w, int h, int fmt, void** out, u32 st) {
    if (out) *out = (void*)0xDEADBEEF;
    puts_("== "); puts_(tag); puts_("\n");
    puts_("   pool="); putx(pool);
    puts_(" w="); putd(w); puts_(" h="); putd(h);
    puts_(" a3="); putd(fmt); puts_(" state="); putd((int)st);
    puts_(" outptr="); putx((u32)out);
    puts_("\n"); commit();

    int r = ((fn_create)fn)((void*)pool, w, h, fmt, 1, 0, 0, out, 0, 0);

    puts_("   ret="); putx((u32)r);
    if (out) { puts_(" out="); putx((u32)*out); }
    puts_("\n"); commit();
}

void __attribute__((constructor)) grm_fix4(void) {
    g_fd = sc3(SYS_open, (int)"/tmp_bt/grmfix4.txt", 0x241, 0644);
    mark("GRM_FIX4 begin §185");

    void* hb = dlsym((void*)0, "BMP_Create");
    puts_("BMP_Create="); putx((u32)hb); puts_("\n"); commit();
    if (!hb) { mark("NO BMP_Create"); goto done; }

    /* U2: magic 正确, state=1 -> memcmp 通过, state!=16 -> -9999，不崩 */
    build_fake(1, 0);
    try_create(hb, "U2_state1", (u32)g_fake, 16, 16, 4, (void**)&g_out_slot, 1);

    /* U3: magic 正确, state=16 -> 进入真正的分配器 */
    build_fake(16, 0);
    try_create(hb, "U3_state16", (u32)g_fake, 16, 16, 4, (void**)&g_out_slot, 16);

    /* U4: a3=8 (32bpp) */
    build_fake(16, 0);
    try_create(hb, "U4_a3_8", (u32)g_fake, 16, 16, 8, (void**)&g_out_slot, 16);

    /* U5: magic 错误 -> memcmp 不等 -> -9999 */
    build_fake(16, 1);
    try_create(hb, "U5_magic_bad", (u32)g_fake, 16, 16, 4, (void**)&g_out_slot, 16);

done:
    mark("GRM_FIX4 end");
    if (g_fd >= 0) { sc3(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
