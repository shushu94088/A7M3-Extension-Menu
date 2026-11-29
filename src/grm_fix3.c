/*
 * grm_fix3.c —— §184：magic 修正为 0xEDFEFE00，a3 修正为 4/8
 *
 * 修正内容：
 *   1) pool magic = 0xEDFEFE00（"CA FE FE ED"），不是 0xFECA0045
 *      （add r1,pc 的 pc = 指令地址+4，之前算错 2 字节）
 *   2) a3 必须 ∈ {4, 8}（configure 要求 >3 且 2 的幂；init 要求 1..9）
 *   3) pool 对象的 +16 字段是 state：1=初始，16=可分配，2=已销毁
 *
 * 探针设计（从安全到激进）：
 *   T1: a3=4, a0=伪对象(magic 正确, state=1)  -> 期望 return -9999（state!=16），不崩
 *   T2: a3=4, a0=伪对象(magic 正确, state=16) -> 期望走到 0x6d9e1c 内部
 *   T3: a3=8, a0=伪对象(magic 正确, state=16) -> 同上，测 32bpp 路径
 *   T4: a3=4, a0=伪对象(magic 错)             -> 期望 return -9999（memcmp 不等）
 *
 * 全部只读探针，写日志到 /tmp_bt/grmfix3.txt
 */
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

typedef unsigned int u32;
typedef int i32;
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

typedef int (*fn_create)(void* a0, int a1, int a2, int a3,
                         u32 s0, u32 s1, u32 s2, u32 s3,
                         u32* s4, u32 s5, u32 s6);

/* 伪 MemorySpace 对象：256 字节，8 对齐 */
static u8 g_fake[256] __attribute__((aligned(8)));
/* 正确的 magic 0xEDFEFE00 的字节序 = ED FE FE CA? 
   不：pool_ctor 写 +4=CA, +5=FE, +6=FE, +7=ED
   小端 u32 = 0xEDFEFE00? 
   字节 CA FE FE ED -> u32 = 0xEDFEFECA
   算：b0=0xCA, b1=0xFE, b2=0xFE, b3=0xED
   u32 = 0xED * 2^24 + 0xFE * 2^16 + 0xFE * 2^8 + 0xCA = 0xEDFEFECA
   所以 magic 常量 = 0xEDFEFECA
*/
#define POOL_MAGIC 0xEDFEFECAu

static void build_fake(u32 state, int bad_magic) {
    int i;
    for (i = 0; i < 256; i++) g_fake[i] = 0;
    *(volatile u32*)(g_fake + 0)  = 0;
    *(volatile u32*)(g_fake + 4)  = bad_magic ? 0xDEADBEEFu : POOL_MAGIC;
    *(volatile u32*)(g_fake + 8)  = 0;
    *(volatile u32*)(g_fake + 12) = 0;
    *(volatile u32*)(g_fake + 16) = state;
    *(volatile u32*)(g_fake + 20) = 0;
    *(volatile u32*)(g_fake + 40) = 0;
}

static u32 g_out;

static void try1(void* fn, const char* tag, u32 pool, int w, int h, int fmt) {
    g_out = 0xDEADBEEF;
    puts_("T "); puts_(tag);
    puts_(" pool="); putx(pool);
    puts_(" w="); putd(w); puts_(" h="); putd(h); puts_(" a3="); putd(fmt);
    puts_("\n"); commit();
    int r = ((fn_create)fn)((void*)pool, w, h, fmt, 1, 0, 0, 0, &g_out, 0, 0);
    puts_("  ret="); putx((u32)r); puts_(" out="); putx(g_out); puts_("\n");
    commit();
}

void __attribute__((constructor)) grm_fix3(void) {
    g_fd = sc3(SYS_open, (int)"/tmp_bt/grmfix3.txt", 0x241, 0644);
    mark("GRM_FIX3 begin");

    void* hb = dlsym((void*)0, "BMP_Create");
    puts_("BMP_Create="); putx((u32)hb); puts_("\n"); commit();
    if (!hb) { mark("no BMP_Create"); goto done; }

    /* T1: magic 正确, state=1 -> 期望返回 -9999（0xFFFFD8F1），不崩 */
    build_fake(1, 0);
    try1(hb, "T1_magic_ok_state1_a3=4", (u32)g_fake, 16, 16, 4);

    /* T2: magic 正确, state=16 -> 走到分配器 */
    build_fake(16, 0);
    try1(hb, "T2_magic_ok_state16_a3=4", (u32)g_fake, 16, 16, 4);

    /* T3: a3=8 变体 */
    build_fake(16, 0);
    try1(hb, "T3_magic_ok_state16_a3=8", (u32)g_fake, 16, 16, 8);

    /* T4: magic 错误 -> 期望 -9999 */
    build_fake(16, 1);
    try1(hb, "T4_magic_bad_state16_a3=4", (u32)g_fake, 16, 16, 4);

done:
    mark("GRM_FIX3 end");
    if (g_fd >= 0) { sc3(SYS_close, g_fd, 0, 0); g_fd = -1; }
}
