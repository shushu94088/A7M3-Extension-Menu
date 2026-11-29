/*
 * grm_real.c —— 用 libObj 真实的 GRM 单例（全局+8）作为 a0 调 BMP_Create
 *
 * 真机实测（§189）：
 *   GOT 槽 0x1271B9C = 0x072deb9c
 *   *slot            = 0x072baf50
 *   a0 = 全局+8      = 0x072baf58   ★ 这就是 0x64e694 返回的 GRM 句柄
 *
 * 先读 GOT 槽拿到 a0，再调 BMP_Create。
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

typedef int (*fn_create)(void* a0, int a1, int a2, int a3,
                         u32 s0, u32 s1, u32 s2, void** s3, u32 s4, u32 s5);
typedef int (*fn_lock)(void* this, int timeout, void** out);
typedef int (*fn_getphys)(void* this, u32* out);

void __attribute__((constructor)) grm_real(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmreal.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    void* hg = dlsym((void*)0, "GRM_bitmapCreate");
    kv("BMP_Create", (u32)hb);
    kv("GRM_bitmapCreate", (u32)hg);
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* 读 GRM 单例 */
    u32 slot = base + 0x1271B9Cu;
    u32 g = *(volatile u32*)slot;
    kv("got_slot", slot);
    kv("glob", g);
    u32 a0 = g + 8;
    kv("a0 = glob+8", a0);

    /* 验证 a0 的 magic */
    if (g) {
        kv("a0+0", *(volatile u32*)(a0 + 0));
        kv("a0+4", *(volatile u32*)(a0 + 4));
        kv("a0+8", *(volatile u32*)(a0 + 8));
        kv("a0+16", *(volatile u32*)(a0 + 16));
    }

    /* 用真 a0 调 BMP_Create，试多种参数 */
    {
        u32 o = 0xDEADBEEF;
        int r = ((fn_create)hb)((void*)a0, 16, 16, 4, 1, 128, 0, (void**)&o, 0, 0);
        kvd("C1 BMP_Create(a3=4) ret", r);
        kv("C1 out", o);
        if (r == 0 && o != 0xDEADBEEFu) goto got_bmp;
    }
    {
        u32 o = 0xDEADBEEF;
        int r = ((fn_create)hb)((void*)a0, 16, 16, 8, 1, 128, 0, (void**)&o, 0, 0);
        kvd("C2 BMP_Create(a3=8) ret", r);
        kv("C2 out", o);
        if (r == 0 && o != 0xDEADBEEFu) goto got_bmp;
    }
    {
        u32 o = 0xDEADBEEF;
        int r = ((fn_create)hb)((void*)a0, 64, 64, 4, 1, 128, 0, (void**)&o, 0, 0);
        kvd("C3 BMP_Create(64x64 a3=4) ret", r);
        kv("C3 out", o);
        if (r == 0 && o != 0xDEADBEEFu) goto got_bmp;
    }

    puts_("所有创建尝试失败\n"); commit();
    goto out;

got_bmp:
    puts_("*** BMP_Create 成功 ***\n"); commit();
    {
        /* 取 out 值：上面 goto 时 o 在各自作用域内，重新做一次 */
        u32 bmp = 0xDEADBEEF;
        int r = ((fn_create)hb)((void*)a0, 16, 16, 4, 1, 128, 0, (void**)&bmp, 0, 0);
        kvd("final ret", r);
        kv("bmp", bmp);
        if (r != 0 || bmp == 0xDEADBEEFu) goto out;

        kv("bmp+0  (vtable)", *(volatile u32*)(bmp + 0));
        kv("bmp+4  (field_4)", *(volatile u32*)(bmp + 4));
        kv("bmp+8  (pixels)", *(volatile u32*)(bmp + 8));
        kv("bmp+0x10(flag)", *(volatile u32*)(bmp + 0x10));

        u32 f4 = *(volatile u32*)(bmp + 4);
        if (f4) {
            kv("f4+0x00", *(volatile u32*)(f4 + 0x00));
            kv("f4+0x04", *(volatile u32*)(f4 + 0x04));
            kv("f4+0x08", *(volatile u32*)(f4 + 0x08));
            kv("f4+0x1C (fmt)", *(volatile u32*)(f4 + 0x1C));
            kv("f4+0x20", *(volatile u32*)(f4 + 0x20));
            kv("f4+0x24 (phys)", *(volatile u32*)(f4 + 0x24));
            kv("f4+0x2C", *(volatile u32*)(f4 + 0x2C));
            kv("f4+0x30", *(volatile u32*)(f4 + 0x30));
        }

        /* WriteLockBits */
        fn_lock lock = (fn_lock)(((u32)hb & ~1u) + (0x6684BCu - 0x669690u));
        kv("lock_addr", (u32)lock);
        void* px = 0;
        int lr = lock((void*)bmp, 0, &px);
        kvd("WriteLockBits ret", lr);
        kv("pixels_ptr", (u32)px);
        if (px && (u32)px > 0x04000000u) {
            /* 写一小块红色像素 */
            volatile u16* p = (volatile u16*)px;
            int i;
            for (i = 0; i < 8; i++) p[i] = 0xF800;
            puts_("已写 8 个像素 (0xF800)\n"); commit();
        }

        /* GetPhysicalAddress */
        fn_getphys gp = (fn_getphys)(((u32)hb & ~1u) + (0x667C6Eu - 0x669690u));
        u32 phys = 0;
        int gr = gp((void*)bmp, &phys);
        kvd("GetPhysicalAddress ret", gr);
        kv("phys_addr", phys);
    }

out:
    puts_("GRM_REAL end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
