/* m3_vtable_probe.c - 只读：提取 BMP 位图对象的虚表（vtable）内容
 *
 * 目标：找到可用的"现有位图对象"（比如 4 代 UI 自己的位图），读它的 vtable，
 *       解析 BMP 类的方法表（GetSubRectangle = slot 5, GetPhysicalAddress = slot 12），
 *       从而确定调用约定和结构布局。
 *
 * 做法：
 *   1) 从 GRM_fbrmSetScreenPreference / grm_init 已知句柄入手；
 *   2) 扫描 libObj 数据段里的 vtable 候选（指向 .text 的连续函数指针数组）；
 *   3) 把前 20 个 vtable 候选地址 + 前 16 个槽位函数地址写到日志。
 */
typedef unsigned int u32;

static inline long m3m_sys(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}
static inline int m3o(const char *p, int f) { return (int)m3m_sys(5, (long)p, f, 0644); }
static inline long m3w(int fd, const void *b, unsigned long l) { return m3m_sys(4, fd, (long)b, (long)l); }
static inline int m3c(int fd) { return (int)m3m_sys(6, fd, 0, 0); }

#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000

static int lfd = -1;
static char obuf[256];
static int olen = 0;
static void flush_out(void) { if (olen > 0 && lfd >= 0) m3w(lfd, obuf, (unsigned long)olen); olen = 0; }
static void oput(char c) { if (olen >= (int)sizeof(obuf) - 1) flush_out(); obuf[olen++] = c; }
static void os(const char *s) { while (*s) oput(*s++); }
static void oh(u32 v)
{
    static const char d[] = "0123456789abcdef";
    int i;
    os("0x");
    for (i = 28; i >= 0; i -= 4) oput(d[(v >> i) & 0xF]);
}
static void onl(void) { oput('\n'); flush_out(); }

/* libObj 运行时基址（由调用方通过 dlsym 算好，这里用固定值 0x0606d000 兜底） */
#define BASE 0x0606d000u

__attribute__((visibility("default")))
int m3_vtable_probe_marker(void) { return 0x4d331100; }

__attribute__((constructor)) static void ctor(void)
{
    u32 i, j;
    const u32 *p;
    lfd = m3o("/tmp/jiritsu/m3vtable.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_vtable_probe enter base="); oh(BASE); onl();
    /* 扫描 .data.rel.ro / .data 段：找"连续 8 个以上指向 .text 范围的指针"
       libObj .text 约 [BASE, BASE+0x11f6000) */
    for (i = 0; i < 0x200000u; i += 4) {
        p = (const u32 *)(BASE + 0x11f6000u + i);
        u32 a = *p;
        if (a < BASE || a >= BASE + 0x11f6000u) continue;
        /* 看连续 8 个是否都在 .text */
        u32 cnt = 0;
        for (j = 0; j < 12; j++) {
            u32 v = p[j];
            if (v >= BASE && v < BASE + 0x11f6000u) cnt++;
            else break;
        }
        if (cnt >= 8) {
            os("VT "); oh(BASE + 0x11f6000u + i); os(":");
            for (j = 0; j < 8; j++) { os(" "); oh(p[j] - BASE); }
            onl();
            i += 0x40u;
        }
    }
    os("m3_vtable_probe done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
