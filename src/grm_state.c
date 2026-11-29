/*
 * grm_state.c —— 检查 im.elf 进程里 libObj 的 GRM/MemorySpace 全局状态
 *
 * 目标：判断 grm_init 是否已经跑过
 *   - GOT 槽 0x1271B9C（0x64e694 访问的全局）是否为 NULL
 *   - 若非 NULL，其 +4 处的 magic 是什么
 *
 * 同时扫描 .bss/.data 中所有 "全局+8" 单例指针，找出 magic=0xFECA0045 的对象。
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

#define MAGIC_A 0xFECA0045u   /* 0x6d95f0 检查的 */
#define MAGIC_B 0xEDFEFECAu   /* 0x6d9614 写的 */

void __attribute__((constructor)) grm_state(void) {
    g_fd = sc3(5, (int)"/tmp_bt/grmstate.txt", 0x241, 0644);
    kv("open_fd", (u32)g_fd);

    void* hb = dlsym((void*)0, "BMP_Create");
    kv("BMP_Create", (u32)hb);
    if (!hb) goto out;
    u32 base = ((u32)hb & ~1u) - 0x669690u;
    kv("libobj_base", base);

    /* 1. 0x64e694 访问的 GOT 槽 */
    u32 slot = base + 0x1271B9Cu;
    kv("got_slot_1271b9c", slot);
    u32 v = *(volatile u32*)slot;
    kv("  *slot", v);
    if (v) {
        u32 obj = v + 8;
        kv("  global+8", obj);
        /* 小心读：先判断像不像有效地址 */
        if (obj >= 0x04000000u && obj < 0x80000000u) {
            kv("  obj+0", *(volatile u32*)obj);
            kv("  obj+4", *(volatile u32*)(obj + 4));
            kv("  obj+16", *(volatile u32*)(obj + 16));
        }
    }

    /* 2. 扫描 .bss/.data 区（0x12749B0 .. 0x12EF0DC），找 magic 对象 */
    u32 scan_start = base + 0x12749B0u;
    u32 scan_end   = base + 0x12EF0DCu;
    puts_("scan .data/.bss: "); putx(scan_start); puts_(" .. "); putx(scan_end); puts_("\n"); commit();
    int found_a = 0, found_b = 0, i;
    u32 first_a = 0, first_b = 0;
    for (i = 0; i < (int)(scan_end - scan_start) / 4; i++) {
        u32 p = *(volatile u32*)(scan_start + i * 4);
        if (p >= 0x04000000u && p < 0x80000000u && (p & 3) == 0) {
            u32 m = *(volatile u32*)(p + 4);
            if (m == MAGIC_A) {
                if (!first_a) { first_a = p; }
                found_a++;
            } else if (m == MAGIC_B) {
                if (!first_b) { first_b = p; }
                found_b++;
            }
        }
    }
    kvd("found_magic_A_objects", found_a);
    kv("first_magic_A_obj", first_a);
    kvd("found_magic_B_objects", found_b);
    kv("first_magic_B_obj", first_b);

    if (first_a) {
        kv("A+0", *(volatile u32*)first_a);
        kv("A+8", *(volatile u32*)(first_a + 8));
        kv("A+16", *(volatile u32*)(first_a + 16));
        kv("A+20", *(volatile u32*)(first_a + 20));
    }

out:
    puts_("GRM_STATE end\n"); commit();
    if (g_fd >= 0) { sc3(6, g_fd, 0, 0); g_fd = -1; }
}
