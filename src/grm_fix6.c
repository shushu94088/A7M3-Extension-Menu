/*
 * grm_fix6.c —— 用 libObj 自己的工厂 0x6d8e84 创建一个真正的 MemorySpace 对象，
 *               然后用它调 BMP_Create。
 *
 * 工厂签名（离线分析）：
 *   int factory(u32 a0, u32 a1, u32 a2, u32 a3, void** out)
 *     a1          基地址，必须 4 字节对齐
 *     a2          大小，必须 > 1024
 *     out         输出指针 *(out) = 对象
 *   返回 0 表示成功
 *
 * 内部流程：
 *   operator new(184)
 *   0x6d9614  <- pool_ctor（写 magic CA FE FE ED = 0xEDFEFECA）
 *   0x6d9f60  <- 初始化（检查 state==1, addr 4对齐, size>1024，成功后 state=16）
 *
 * 注：我们已实测 memcmp(g_mem+4, magic_va, 4) == 0 用的是 0xFECA0045，
 *     但工厂写的是 0xEDFEFECA。两个 magic 都要试。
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

typedef int (*fn_factory)(u32 a0, u32 a1, u32 a2, u32 a3, void** out);
typedef int (*fn_create)(void* pool, int w, int h, int a3,
                         u32 s0, u32 s1, u32 s2, void** s3, u32 s4, u32 s5);

/* ★ 工厂真正的入口是 0x6d8e88，不是 0x6d8e84
   0x6d8e84 处是字面量 0xFFFFD8F1（d8 f1 ff ff），随后 0x6d8e88 才是
   e92d 4ff0 = stmdb sp!, {r4-r9,sl,fp,lr}  ← 函数序言 */
#define BASE_OFF_FACTORY 0x6d8e88u
#define BASE_OFF_BMPCREATE 0x669690u

/* 供 MemorySpace 使用的 RAM 区域（64 KB，页对齐） */
#define POOL_SZ (64 * 1024)

void __attribute__((constructor)) grm_fix6(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmfix6.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    kv("BMP_Create", (u32)hb);
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - BASE_OFF_BMPCREATE;
    kv("libobj_base", base);
    kv("magic_val", *(volatile u32*)(base + 0xebf1ecu));

    /* 申请 64KB 供 pool 使用 */
    int pool_mem = sc6(192, 0, POOL_SZ, 3 /*PROT_READ|WRITE*/, 0x22 /*MAP_PRIVATE|ANON*/, -1, 0);
    kv("pool_mem", (u32)pool_mem);
    if (pool_mem < 0) { puts_("mmap failed\n"); commit(); goto out; }

    u32 fact_addr = base + BASE_OFF_FACTORY;
    kv("factory_addr", fact_addr);
    /* Thumb 位：函数地址若为偶数说明是 ARM，我们的 base 是从 Thumb 符号算的，
       工厂也在 Thumb 区，用 |1 */
    fn_factory factory = (fn_factory)(fact_addr | 1u);

    void* pool = 0;
    int rc = factory(0, (u32)pool_mem, POOL_SZ, 0, &pool);
    kvd("factory_rc", rc);
    kv("pool_obj", (u32)pool);

    if (!pool) { puts_("factory 失败\n"); commit(); goto out; }

    /* dump 对象前 32 字节 */
    puts_("pool bytes: ");
    int i;
    for (i = 0; i < 32; i++) {
        u32 b = *(volatile u8*)((u32)pool + i);
        u32 hi = (b >> 4) & 0xF, lo = b & 0xF;
        putc_(hi < 10 ? '0' + hi : 'a' + hi - 10);
        putc_(lo < 10 ? '0' + lo : 'a' + lo - 10);
        putc_(' ');
    }
    puts_("\n"); commit();
    kv("pool+0x00", *(volatile u32*)((u32)pool + 0x00));
    kv("pool+0x04", *(volatile u32*)((u32)pool + 0x04));
    kv("pool+0x08", *(volatile u32*)((u32)pool + 0x08));
    kv("pool+0x0C", *(volatile u32*)((u32)pool + 0x0C));
    kv("pool+0x10", *(volatile u32*)((u32)pool + 0x10));
    kv("pool+0x14", *(volatile u32*)((u32)pool + 0x14));

    /* 用它调 BMP_Create */
    u32 out_bmp = 0xDEADBEEF;
    int r = ((fn_create)hb)(pool, 16, 16, 4, 1, 128, 0, (void**)&out_bmp, 0, 0);
    kvd("BMP_Create ret", r);
    kv("out_bmp", out_bmp);

    /* 再试 a3=8 与 64x64 */
    if (r == 0 && out_bmp != 0xDEADBEEFu) {
        puts_("*** BMP_Create 成功！ ***\n"); commit();
    } else {
        u32 o2 = 0xDEADBEEF;
        int r2 = ((fn_create)hb)(pool, 16, 16, 8, 1, 128, 0, (void**)&o2, 0, 0);
        kvd("BMP_Create(a3=8) ret", r2);
        kv("out_bmp2", o2);

        u32 o3 = 0xDEADBEEF;
        int r3 = ((fn_create)hb)(pool, 64, 64, 4, 1, 128, 0, (void**)&o3, 0, 0);
        kvd("BMP_Create(64x64) ret", r3);
        kv("out_bmp3", o3);
    }

out:
    puts_("GRM_FIX6 end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
