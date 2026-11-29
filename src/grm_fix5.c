/*
 * grm_fix5.c —— §186 最终参数版：
 *   magic = 0xFECA0045（真机 dump 确认：0xEBF1EC 处 = "45 00 CA FE"）
 *   输出指针 = s3
 *   a3 = 4 或 8
 *   s1 >= 128
 *
 * 真机 dump 依据（§186）：
 *   libobj_base = 0x0606D000
 *   lit@6d9610  = 0x007e5bf4   → magic VA 0xEBF1EC
 *   magic@ebf1ec = 45 00 CA FE → u32 = 0xFECA0045
 *   fmttbl: fmt 0..9 → bypp 0,2,4,2,1,2,2,2,4,4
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
    if (g_fd >= 0 && g_len > 0) sc3(SYS_write, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void kv(const char* k, u32 v) { puts_(k); puts_("="); putx(v); puts_("\n"); commit(); }
static void kvd(const char* k, int v) { puts_(k); puts_("="); putd(v); puts_("\n"); commit(); }

extern void* dlsym(void* h, const char* s);

typedef int (*fn_create)(void* a0, int a1, int a2, int a3,
                         u32 s0, u32 s1, u32 s2, void** s3,
                         u32 s4, u32 s5);

/* ★ 真机 dump 确认的 magic */
#define POOL_MAGIC 0xFECA0045u

static u8  g_mem[512] __attribute__((aligned(8)));
static u32 g_out;

static void build_fake(u32 state, u32 magic) {
    int i;
    for (i = 0; i < 512; i++) g_mem[i] = 0;
    *(volatile u32*)(g_mem + 0x00) = 0;
    *(volatile u32*)(g_mem + 0x04) = magic;
    *(volatile u32*)(g_mem + 0x08) = 0;
    *(volatile u32*)(g_mem + 0x0C) = 0;
    *(volatile u32*)(g_mem + 0x10) = state;
    *(volatile u32*)(g_mem + 0x14) = 0;
    *(volatile u32*)(g_mem + 0x28) = 0;
}

static void run(void* fn, const char* tag, u32 pool, int w, int h, int a3v, u32 s1v) {
    g_out = 0xDEADBEEF;
    puts_("== "); puts_(tag);
    puts_(" w="); putd(w); puts_(" h="); putd(h);
    puts_(" a3="); putd(a3v); puts_(" s1="); putd((int)s1v);
    puts_("\n"); commit();
    int r = ((fn_create)fn)((void*)pool, w, h, a3v, 1, s1v, 0, (void**)&g_out, 0, 0);
    puts_("   ret="); putx((u32)r); puts_(" out="); putx(g_out); puts_("\n");
    commit();
}

void __attribute__((constructor)) grm_fix5(void) {
    g_fd = sc3(SYS_open, (int)"/tmp_bt/grmfix5.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    kv("BMP_Create", (u32)hb);
    if (!hb) { puts_("no sym\n"); commit(); goto out; }

    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);
    /* 验证 magic 现场 */
    kv("magic_at_ebf1ec", *(volatile u32*)(base + 0xebf1ecu));

    /* V1: magic=0xFECA0045, state=1  -> 类型通过, state!=16 -> -9999 */
    build_fake(1, POOL_MAGIC);
    run(hb, "V1_state1_a3_4_s1_128", (u32)g_mem, 16, 16, 4, 128);

    /* V2: state=16, a3=4 */
    build_fake(16, POOL_MAGIC);
    run(hb, "V2_state16_a3_4_s1_128", (u32)g_mem, 16, 16, 4, 128);

    /* V3: state=16, a3=8 */
    build_fake(16, POOL_MAGIC);
    run(hb, "V3_state16_a3_8_s1_128", (u32)g_mem, 16, 16, 8, 128);

    /* V4: state=16, a3=4, 小尺寸 4x4 */
    build_fake(16, POOL_MAGIC);
    run(hb, "V4_state16_a3_4_4x4", (u32)g_mem, 4, 4, 4, 128);

    /* V5: magic 错误 -> 期望 -9999 */
    build_fake(16, 0xDEADBEEFu);
    run(hb, "V5_magic_bad", (u32)g_mem, 16, 16, 4, 128);

out:
    puts_("GRM_FIX5 end\n");
    commit();
    if (g_fd >= 0) { sc3(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
