/* m3_dispatch_log.c - dispatch 跳板探针（记录调用 id 后完全按原逻辑执行）
 * 不改菜单表；仅把 dispatch 入口 10 字节替换为跳板：
 *   ldr.w ip,[pc,#2] ; bx ip ; .word g_tramp|1
 * 跳板：push/add → 记录 r1(id) → cmp #96 → bhi invalid → b tbh
 * 用于确认入口替换机制本身是否安全，以及崩溃前最后的 id。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define DISP_OFF    0x5b98dcu
#define TBH_OFF     0x5b98e6u
#define INVALID_OFF 0x5b9b6au

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_calls = 0;
static int g_logfd = -1;
static unsigned char g_tramp[64] __attribute__((aligned(4)));

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/menuadd.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void L(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static unsigned long read_all(const char *path, char *buf, unsigned long cap)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return 0;
    unsigned long total = 0; long n;
    while (total < cap && (n = m3_read(fd, buf + total, cap - total)) > 0) total += (unsigned long)n;
    m3_close(fd);
    return total;
}
static unsigned int find_base(const char *name)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    if (!n) return 0;
    unsigned long nl = m3_strlen(name), i = 0;
    while (i < n) {
        unsigned long le = i;
        while (le < n && mbuf[le] != '\n') le++;
        unsigned long q = i;
        while (q + nl <= le) {
            unsigned long k = 0;
            while (k < nl && mbuf[q + k] == name[k]) k++;
            if (k == nl) {
                unsigned int s = 0; unsigned long p = i;
                while (p < le && mbuf[p] != '-') {
                    int d = -1; char ch = mbuf[p];
                    if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                    if (d < 0) break;
                    s = (s << 4) | (unsigned int)d; p++;
                }
                return s;
            }
            q++;
        }
        i = le + 1;
    }
    return 0;
}
static int parse_all(unsigned long n)
{
    int c = 0; unsigned long i = 0;
    while (i < n && c < 1024) {
        unsigned long le = i;
        while (le < n && mbuf[le] != '\n') le++;
        unsigned int s = 0, e = 0; unsigned long p = i;
        while (p < le && mbuf[p] != '-') {
            int d = -1; char ch = mbuf[p];
            if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (d < 0) break;
            s = (s << 4) | (unsigned int)d; p++;
        }
        if (p < le && mbuf[p] == '-') p++;
        while (p < le && mbuf[p] != ' ') {
            int d = -1; char ch = mbuf[p];
            if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (d < 0) break;
            e = (e << 4) | (unsigned int)d; p++;
        }
        if (e > s) { segs[c].start = s; segs[c].end = e; c++; }
        i = le + 1;
    }
    return c;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + 4 <= (unsigned long)segs[i].end) {
            *out = *(volatile unsigned int *)a; return 1;
        }
    return 0;
}
static long mprotect(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

/* 由跳板调用的 C 函数：记录 id（最多 40 次） */
__attribute__((used, noinline)) void m3_log_dispatch(unsigned int id)
{
    if (g_calls >= 40u) return;
    g_calls++;
    if (g_logfd < 0) {
        extern int m3_open(const char *, int);
        g_logfd = m3_open("/tmp/jiritsu/dispatch.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (g_logfd < 0) return;
    char b[16];
    int n = 0;
    b[n++] = 'i'; b[n++] = 'd'; b[n++] = '=';
    for (int s = 28; s >= 0; s -= 4) {
        unsigned int d = (id >> s) & 0xF;
        b[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    b[n++] = '\n';
    m3_write(g_logfd, b, (unsigned long)n);
}

/* 跳板模板：占位 0x11223344(tbh) / 0x55667788(invalid) / 0x99AABBCC(日志函数) */
__attribute__((naked, noinline, used)) static void tramp_src(void)
{
    __asm__ volatile(
        "push {r7,lr}\n\t"
        "add r7, sp, #0\n\t"
        "push {r0,r1,r2,r3}\n\t"
        "mov r0, r1\n\t"
        "ldr r12, 5f\n\t"
        "blx r12\n\t"
        "pop {r0,r1,r2,r3}\n\t"
        "cmp r1, #96\n\t"
        "bhi 2f\n\t"
        "ldr r12, 3f\n\t"
        "ldr r12, [r12]\n\t"
        "bx r12\n\t"
        "2:\n\t"
        "ldr r12, 4f\n\t"
        "ldr r12, [r12]\n\t"
        "bx r12\n\t"
        ".align 2\n\t"
        "3: .word 0x11223344\n\t"
        "4: .word 0x55667788\n\t"
        "5: .word 0x99AABBCC\n\t"
    );
}

__attribute__((visibility("default")))
int m3_dispatch_log_marker(void) { return 0x4d330014; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_dispatch_log: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) { L("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    unsigned int entry = vu2 + DISP_OFF;
    unsigned int tbh = vu2 + TBH_OFF;
    unsigned int invalid = vu2 + INVALID_OFF;
    unsigned int w0 = 0, w1 = 0, w2 = 0;
    if (!rd_safe(entry, &w0) || !rd_safe(entry + 4, &w1) || !rd_safe(entry + 8, &w2)) {
        L("entry unmapped\n"); return;
    }
    Lh("entry ", entry); Lh(" w0 ", w0); Lh(" w1 ", w1); Lh(" w2 ", w2);
    if ((w0 & 0xFFFFu) != 0xB580u || ((w0 >> 16) & 0xFFFFu) != 0xAF00u ||
        (w1 & 0xFFFFu) != 0x2960u || ((w1 >> 16) & 0xFFFFu) != 0xF200u ||
        (w2 & 0xFFFFu) != 0x8142u) {
        L("entry mismatch, abort\n"); return;
    }
    const unsigned char *src = (const unsigned char *)(((unsigned int)&tramp_src) & ~1u);
    for (int i = 0; i < 64; i++) g_tramp[i] = src[i];
    for (int i = 0; i + 4 <= 64; i += 2) {
        unsigned int v = *(unsigned int *)(g_tramp + i);
        if (v == 0x11223344u) *(unsigned int *)(g_tramp + i) = tbh | 1u;
        else if (v == 0x55667788u) *(unsigned int *)(g_tramp + i) = invalid | 1u;
        else if (v == 0x99AABBCCu) *(unsigned int *)(g_tramp + i) = ((unsigned int)&m3_log_dispatch) | 1u;
    }
    Lh("g_tramp ", (unsigned int)g_tramp);
    if (mprotect((unsigned int)g_tramp & ~0xFFFu, 0x1000u, 7) != 0) { L("mprotect data fail\n"); return; }
    m3_cacheflush((unsigned int)g_tramp, (unsigned int)g_tramp + 64);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    unsigned char pb[10];
    pb[0] = 0xDF; pb[1] = 0xF8; pb[2] = 0x02; pb[3] = 0xC0;
    pb[4] = 0x60; pb[5] = 0x47;
    unsigned int taddr = ((unsigned int)g_tramp) | 1u;
    pb[6] = (unsigned char)(taddr & 0xFF); pb[7] = (unsigned char)((taddr >> 8) & 0xFF);
    pb[8] = (unsigned char)((taddr >> 16) & 0xFF); pb[9] = (unsigned char)((taddr >> 24) & 0xFF);
    if (mprotect(entry & ~0xFFFu, 0x1000u, 7) != 0) { L("mprotect text fail\n"); return; }
    volatile unsigned char *ep = (volatile unsigned char *)entry;
    for (int i = 0; i < 10; i++) ep[i] = pb[i];
    m3_cacheflush(entry, entry + 10);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    if (mprotect(entry & ~0xFFFu, 0x1000u, 5) != 0) L("mprotect rx warn\n");
    L("dispatch log trampoline patched\n");
    L("m3_dispatch_log: done\n");
}
