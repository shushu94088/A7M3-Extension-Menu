/*
 * grm_bits.c —— 用 BMP_CreateFromBits 创建位图（不需要 MemorySpace）
 *
 * 签名（来自 libObj assert 字符串 0x00EA6A8D）：
 *   BMP_Error grm::bmp::BMP_CreateFromBits(
 *       short int         width,
 *       short int         height,
 *       BMP_PixelFormat   format,
 *       BMP_YUVMode       yuvMode,
 *       void*             bits,
 *       short int         stride,
 *       void**            out);
 *
 * 问题：BMP_CreateFromBits 没有导出符号，需要找到它的地址。
 * 策略：先试几个候选地址（BMP 区的函数入口），用返回值判断。
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;
typedef short s16;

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

/* 7 参数：w, h, fmt, yuv, bits, stride, out */
typedef int (*fn_bits)(s16 w, s16 h, int fmt, int yuv, void* bits, s16 stride, void** out);

#define BUF_SZ (64 * 1024)

void __attribute__((constructor)) grm_bits(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grgbits.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* 像素缓冲 */
    int bits = sc6(192, 0, BUF_SZ, 3, 0x22, -1, 0);
    kv("bits", (u32)bits);
    if (bits < 0) goto out;
    /* 清零 */
    { volatile u8* p = (volatile u8*)bits; int i; for (i = 0; i < 4096; i++) p[i] = 0; }

    /* 候选地址：BMP 区里 7 参数、最后是 void** 的函数
       我们从 scan 结果里挑几个在 BMP_Create 附近、且未识别的入口 */
    static const struct { u32 off; const char* name; } CANDS[] = {
        { 0x669000, "0x669000" },
        { 0x669062, "0x669062" },
        { 0x669170, "0x669170" },
        { 0x669300, "0x669300" },
        { 0x669400, "0x669400" },
        { 0x669500, "0x669500" },
        { 0x6688D4, "0x6688D4" },
        { 0x66892C, "0x66892C" },
    };

    int i;
    for (i = 0; i < (int)(sizeof(CANDS) / sizeof(CANDS[0])); i++) {
        u32 fn = base + CANDS[i].off;
        void* o = 0xDEADBEEF;
        puts_("try "); puts_(CANDS[i].name);
        puts_(" addr="); putx(fn); puts_("\n"); commit();
        int r = ((fn_bits)(fn | 1u))(16, 16, 4, 0, (void*)bits, 16, &o);
        puts_("   ret="); putx((u32)r); puts_(" out="); putx((u32)o); puts_("\n");
        commit();
        if (r == 0 && o != (void*)0xDEADBEEFu && (u32)o > 0x04000000u) {
            puts_("   *** 成功! ***\n"); commit();
            kv("   bmp+0", *(volatile u32*)((u32)o + 0));
            kv("   bmp+4", *(volatile u32*)((u32)o + 4));
            kv("   bmp+8", *(volatile u32*)((u32)o + 8));
            kv("   bmp+0x0C", *(volatile u32*)((u32)o + 0x0C));
            goto out;
        }
    }

    puts_("所有候选都失败\n"); commit();

out:
    puts_("GRM_BITS end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
