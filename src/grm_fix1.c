/*
 * grm_fix1.c —— 按 §177 修正后的参数调用 GRM_bitmapCreate
 *
 * 参数契约（来自离线反汇编，见 docs/08 §176-177）：
 *   a0(r0) = 非0上下文    必须非0 (assert 0x6696bc)
 *   a1(r1) = 宽 (int16)   -> field_4+0x08
 *   a2(r2) = 高 (int16)   -> field_4+0x0A
 *   a3(r3) = 像素格式 1..9 (assert 0x669dd2/0x669de8)
 *                            1=16bit 2=32bit 3=16bit 4=8bit 8=32bit
 *   s0(sp+0)  = refcount 初值 -> this+0x20
 *   s1(sp+4)  = configure sp0
 *   s2(sp+8)  = configure sp1
 *   s3(sp+12) = configure sp2  (>=3，否则 fprintf+返回 -4)
 *   s4(sp+16) = ★输出指针 *(s4)=this  必须非0 (assert 0x6696aa)
 *   s5(sp+20) = init sp1   -> field_4+0x20
 *   s6(sp+24) = init sp2   -> field_4+0x2C
 *
 * 所有结果通过 /tmp_bt/grmfix.txt 输出（tmpfs 可写，不碰 flash）
 * 不写任何 flash 分区。
 */
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

/* 不用 <string.h>：-O2 会把 memcpy 换成 __memcpy_chk（需要 libssp）。
   这里手写字节复制，保持零额外依赖。 */
static void mcpy(void* d, const void* s, int n) {
    unsigned char* p = (unsigned char*)d;
    const unsigned char* q = (const unsigned char*)s;
    int i;
    for (i = 0; i < n; i++) p[i] = q[i];
}

typedef unsigned int u32;
typedef int i32;
typedef unsigned short u16;
typedef unsigned char u8;

/* ---- 手写 syscall ---- */
static inline int sc3(int n, int a, int b, int c) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}
static inline int sc4(int n, int a, int b, int c, int d) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r3 __asm__("r3") = d;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r7) : "memory");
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
#define SYS_write 4
#define SYS_open  5
#define SYS_close 6
#define SYS_mmap2 192

static int g_fd = -1;
static char g_buf[8192];
static int  g_len;

static void fl(const char* s, int n) { g_len += n; (void)s; }
static void puts_(const char* s) {
    /* 手写 strlen，避免 __strlen_chk */
    int n = 0;
    while (s[n]) n++;
    if (g_len + n < (int)sizeof(g_buf) - 1) { mcpy(g_buf + g_len, s, n); g_len += n; }
}
static void putx(u32 v) {
    char t[12]; int i = 0;
    puts_("0x");
    for (i = 7; i >= 0; i--) {
        u32 d = (v >> (i * 4)) & 0xF;
        char c = d < 10 ? '0' + d : 'a' + d - 10;
        if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = c;
    }
}
static void putd(int v) {
    char t[16]; int i = 0, neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    if (v == 0) { t[i++] = '0'; }
    while (v > 0) { t[i++] = '0' + (v % 10); v /= 10; }
    if (neg) t[i++] = '-';
    while (i > 0) { if (g_len < (int)sizeof(g_buf) - 1) g_buf[g_len++] = t[--i]; }
}
static void kv(const char* k, u32 v) { puts_(k); puts_("="); putx(v); puts_("\n"); }
static void kvd(const char* k, int v) { puts_(k); puts_("="); putd(v); puts_("\n"); }

static void open_log(const char* path) {
    g_len = 0;
    g_fd = sc3(SYS_open, (int)path, 0x241 /*O_WRONLY|O_CREAT|O_TRUNC*/, 0644);
}
static void commit(void) {
    if (g_fd >= 0 && g_len > 0) sc3(SYS_write, g_fd, (int)g_buf, g_len);
    g_len = 0;
}
static void close_log(void) {
    commit();
    if (g_fd >= 0) sc3(SYS_close, g_fd, 0, 0);
    g_fd = -1;
}

/* ---- dlsym ---- */
extern void* dlsym(void* h, const char* s);
static void* sym(void* h, const char* name) {
    return dlsym(h, name);
}

/* GRM_bitmapCreate 的 11 个参数（a0..a3 + s0..s6） */
typedef int (*fn_bmpcreate)(void* a0, int a1, int a2, int a3,
                            u32 s0, u32 s1, u32 s2, u32 s3,
                            u32* s4, u32 s5, u32 s6);

static u32 g_out = 0xDEADBEEF;
static int g_li;

/* 结果记录（静态，避免 dynamic linking 依赖） */
static u32 g_r[16];
static u32 g_o[16];
static int g_n = 0;

static void probe(void* fn, const char* tag,
                  void* a0, int a1, int a2, int a3,
                  u32 s0, u32 s1, u32 s2, u32 s3, u32 s5, u32 s6) {
    if (g_n >= 16) return;
    g_out = 0xDEADBEEF;
    int r = ((fn_bmpcreate)fn)(a0, a1, a2, a3, s0, s1, s2, s3, &g_out, s5, s6);
    g_r[g_n] = (u32)r;
    g_o[g_n] = g_out;
    g_n++;

    char t[256]; int i = 0;
    const char* p = tag;
    while (*p && i < 60) t[i++] = *p++;
    t[i] = 0;
    puts_("--- "); puts_(t); puts_("\n");
    puts_("  ret="); putx((u32)r); puts_("\n");
    puts_("  out="); putx(g_out); puts_("\n");
}

void __attribute__((constructor)) grm_fix1(void) {
    open_log("/tmp_bt/grmfix.txt");
    puts_("GRM_FIX1 begin\n");
    commit();

    void* h = sym((void*)0, "GRM_bitmapCreate");
    if (!h) h = sym((void*)-1, "GRM_bitmapCreate");
    kv("sym_GRM_bitmapCreate", (u32)h);
    void* h2 = sym((void*)0, "BMP_Create");
    if (!h2) h2 = sym((void*)-1, "BMP_Create");
    kv("sym_BMP_Create", (u32)h2);
    void* h3 = sym((void*)0, "GRM_bitmapWriteLockBits");
    if (!h3) h3 = sym((void*)-1, "GRM_bitmapWriteLockBits");
    kv("sym_GRM_bitmapWriteLockBits", (u32)h3);
    void* h4 = sym((void*)0, "GRM_gpermRectblit");
    if (!h4) h4 = sym((void*)-1, "GRM_gpermRectblit");
    kv("sym_GRM_gpermRectblit", (u32)h4);
    commit();

    /* 先在 BMP_Create 上试（它比 GRM_bitmapCreate 少一层 wrapper） */
    if (h2) {
        probe(h2, "BMP_Create a0=1 w=16 h=16 fmt=1", (void*)1, 16, 16, 1, 1, 0, 16, 8, 0, 0);
        commit();
        probe(h2, "BMP_Create a0=1 w=16 h=16 fmt=2", (void*)1, 16, 16, 2, 1, 0, 16, 8, 0, 0);
        commit();
        probe(h2, "BMP_Create a0=1 w=64 h=64 fmt=1", (void*)1, 64, 64, 1, 1, 0, 64, 8, 0, 0);
        commit();
    }
    if (h) {
        probe(h, "GRM_bitmapCreate w=16 h=16 fmt=1", (void*)1, 16, 16, 1, 1, 0, 16, 8, 0, 0);
        commit();
    }

    puts_("GRM_FIX1 end n="); putd(g_n); puts_("\n");
    commit();
    close_log();
}
