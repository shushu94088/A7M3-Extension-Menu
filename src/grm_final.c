/*
 * grm_final.c —— 用 libObj 自己的 memspace_create(0x6d8e28) 创建 MemorySpace，
 *                然后用它调 BMP_Create。
 *
 * 离线分析结论（§191）：
 *   memspace_create(u32* cfg, void** out):
 *     cfg+0  = 16 字节名称串指针（可 NULL）
 *     cfg+4  = 大小（必须 > 1024）
 *     cfg+8,12,16,20 = 0
 *     cfg+24 = -1
 *     cfg+28 = 0
 *   内部：new(184) -> pool_ctor(0x6d9614) -> memspace_init(0x6da040) -> state=16
 *
 * 参考 dmp_allocator_lib_init(0x678d38) 的用法：
 *     堆上分配 0x258000 字节，cfg+4 = 640
 */
#include <unistd.h>

typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned short u16;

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

typedef int (*fn_memspace)(u32* cfg, void** out);
typedef int (*fn_create)(void* a0, int a1, int a2, int a3,
                         u32 s0, u32 s1, u32 s2, void** s3, u32 s4, u32 s5);
typedef int (*fn_lock)(void* this, int timeout, void** out);
typedef int (*fn_getphys)(void* this, u32* out);

#define HEAP_SZ (8 * 1024 * 1024)

static u32 g_cfg[16];
static char g_name[16];

void __attribute__((constructor)) grm_final(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmfinal.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* 名称串 */
    { const char* nm = "GRMPOOL"; int i; for (i = 0; i < 8; i++) g_name[i] = nm[i]; }

    /* 堆内存 */
    int heap = sc6(192, 0, HEAP_SZ, 3, 0x22, -1, 0);
    kv("heap", (u32)heap);
    if (heap < 0) { puts_("mmap failed\n"); commit(); goto out; }
    /* 清零 */
    { volatile u8* p = (volatile u8*)heap; int i; for (i = 0; i < 4096; i++) p[i] = 0; }

    /* 配置结构 */
    {
        int i;
        for (i = 0; i < 16; i++) g_cfg[i] = 0;
        g_cfg[0] = (u32)g_name;   /* 名称串 */
        g_cfg[1] = HEAP_SZ;       /* 大小 */
        g_cfg[2] = 0;
        g_cfg[3] = 0;
        g_cfg[4] = 0;
        g_cfg[5] = 0;
        g_cfg[6] = 0xFFFFFFFFu;   /* -1 */
        g_cfg[7] = 0;
    }
    kv("cfg[0]", g_cfg[0]);
    kv("cfg[1]", g_cfg[1]);
    kv("cfg[6]", g_cfg[6]);

    /* ---- S1: memspace_create ---- */
    puts_("--- S1 memspace_create ---\n"); commit();
    fn_memspace mk = (fn_memspace)((base + 0x6D8E28u) | 1u);
    kv("mk_addr", (u32)mk);
    void* ms = 0;
    int r1 = mk(g_cfg, &ms);
    kvd("S1 ret", r1);
    kv("S1 ms", (u32)ms);
    if (r1 != 0 || !ms) { puts_("memspace 创建失败\n"); commit(); goto out; }

    /* dump 对象 */
    {
        int i;
        for (i = 0; i < 0x24; i += 4) {
            puts_("  ms+"); putx(i); puts_(" = ");
            putx(*(volatile u32*)((u32)ms + i)); puts_("\n");
        }
        commit();
    }
    kv("ms+0x10 (state)", *(volatile u32*)((u32)ms + 0x10));

    /* ---- S2: BMP_Create ---- */
    puts_("--- S2 BMP_Create ---\n"); commit();
    {
        u32 bmp = 0;
        int r = ((fn_create)hb)(ms, 16, 16, 4, 1, 128, 0, (void**)&bmp, 0, 0);
        kvd("S2 ret", r);
        kv("S2 bmp", bmp);
        if (r != 0 || bmp == 0) {
            u32 b2 = 0;
            int r2 = ((fn_create)hb)(ms, 16, 16, 8, 1, 128, 0, (void**)&b2, 0, 0);
            kvd("S2b (a3=8) ret", r2);
            kv("S2b bmp", b2);
            if (r2 != 0 || b2 == 0) { puts_("BMP_Create 全部失败\n"); commit(); goto out; }
            bmp = b2;
        }
        puts_("*** BMP_Create 成功 ***\n"); commit();

        kv("bmp+0", *(volatile u32*)(bmp + 0));
        kv("bmp+4", *(volatile u32*)(bmp + 4));
        kv("bmp+8", *(volatile u32*)(bmp + 8));
        kv("bmp+0x0C", *(volatile u32*)(bmp + 0x0C));
        kv("bmp+0x10", *(volatile u32*)(bmp + 0x10));
        {
            u32 f4 = *(volatile u32*)(bmp + 4);
            if (f4) {
                kv("f4+0x00", *(volatile u32*)(f4 + 0x00));
                kv("f4+0x08", *(volatile u32*)(f4 + 0x08));
                kv("f4+0x0C", *(volatile u32*)(f4 + 0x0C));
                kv("f4+0x18", *(volatile u32*)(f4 + 0x18));
                kv("f4+0x1A", *(volatile u32*)(f4 + 0x1A));
                kv("f4+0x1C", *(volatile u32*)(f4 + 0x1C));
                kv("f4+0x20", *(volatile u32*)(f4 + 0x20));
                kv("f4+0x24", *(volatile u32*)(f4 + 0x24));
            }
        }

        /* WriteLockBits */
        fn_lock lock = (fn_lock)(((u32)hb & ~1u) + (0x6684BCu - 0x669690u));
        void* px = 0;
        int lr = lock((void*)bmp, 0, &px);
        kvd("WriteLockBits ret", lr);
        kv("pixels", (u32)px);

        /* GetPhysicalAddress */
        fn_getphys gp = (fn_getphys)(((u32)hb & ~1u) + (0x667C6Eu - 0x669690u));
        u32 phys = 0;
        int gr = gp((void*)bmp, &phys);
        kvd("GetPhysicalAddress ret", gr);
        kv("phys", phys);

        /* 写像素 */
        if (px && (u32)px > 0x04000000u) {
            volatile u16* p = (volatile u16*)px;
            int i;
            for (i = 0; i < 64; i++) p[i] = 0xF800;
            puts_("已写 64 像素\n"); commit();
        }
    }

out:
    puts_("GRM_FINAL end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
