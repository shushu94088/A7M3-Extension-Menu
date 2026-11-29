/* m3_menu_dispatch3.c - 菜单 id=98 dispatch 跳板（更安全的实现）
 *
 * 思路：不改 mmap 新页，也不在 .text 里放重定位字面量。
 *  - 插件里放一个 naked 跳板函数（字面量用 0x11223344/0x55667788 占位）；
 *  - 运行时把跳板字节复制到插件 .data 的 g_tramp 缓冲区，替换占位符为真实地址；
 *  - mprotect(g_tramp 所在页, PROT_RWX) 后可执行；
 *  - dispatch 入口前 10 字节替换为：
 *      ldr.w ip,[pc,#2] ; bx ip ; .word (g_tramp|1)
 *    即 push/add/cmp/bhi 被跳过；tbh 指令（0x5b98e6）保持原样。
 *  - 非 98：直接跳到 tbh（r1<=96）或 invalid（r1>96）；98：返回 style 3。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define MENU_ROOT_OFF 0xa60c90u
#define DISP_OFF      0x5b98dcu
#define TBH_OFF       0x5b98e6u
#define INVALID_OFF   0x5b9b6au
#define ROWS 19
#define COLS 10
#define NEWID 98u
#define TITLE_RES 0x0204e0f2u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_table[ROWS * COLS + COLS];
static unsigned char g_tramp[64] __attribute__((aligned(4)));
static unsigned int g_tbh_val;
static unsigned int g_invalid_val;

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
static void Ld(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[12]; int i = 11; b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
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
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}
static long mprotect(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

/* naked 跳板：字面量占位，运行时复制并替换 */
__attribute__((naked, noinline, used)) static void tramp_src(void)
{
    __asm__ volatile(
        "push {r7,lr}\n\t"
        "add r7, sp, #0\n\t"
        "cmp r1, #98\n\t"
        "beq 1f\n\t"
        "cmp r1, #96\n\t"
        "bhi 2f\n\t"
        "ldr r12, 3f\n\t"
        "ldr r12, [r12]\n\t"
        "bx r12\n\t"
        "2:\n\t"
        "ldr r12, 4f\n\t"
        "ldr r12, [r12]\n\t"
        "bx r12\n\t"
        "1:\n\t"
        "movs r0, #3\n\t"
        "movs r3, #3\n\t"
        "str r3, [r2]\n\t"
        "pop {r7,pc}\n\t"
        ".align 2\n\t"
        "3: .word 0x11223344\n\t"
        "4: .word 0x55667788\n\t"
    );
}

__attribute__((visibility("default")))
int m3_menu_dispatch3_marker(void) { return 0x4d330013; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_menu_dispatch3: enter\n");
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
    /* 期望入口 12 字节：80 B5 00 AF 60 29 00 F2 42 81 DF E8
     * = push/add/cmp/bhi.W(前2字节 bhi 尾部在 e4/e5/... ) + tbh 首半字 */
    if ((w0 & 0xFFFFu) != 0xB580u || ((w0 >> 16) & 0xFFFFu) != 0xAF00u ||
        (w1 & 0xFFFFu) != 0x2960u || ((w1 >> 16) & 0xFFFFu) != 0xF200u ||
        (w2 & 0xFFFFu) != 0x8142u) {
        L("entry mismatch, abort\n"); return;
    }

    /* 复制跳板并替换占位符 */
    const unsigned char *src = (const unsigned char *)(((unsigned int)&tramp_src) & ~1u);
    for (int i = 0; i < 64; i++) g_tramp[i] = src[i];
    g_tbh_val = tbh | 1u;
    g_invalid_val = invalid | 1u;
    for (int i = 0; i + 4 <= 64; i += 2) {
        unsigned int v = *(unsigned int *)(g_tramp + i);
        if (v == 0x11223344u) *(unsigned int *)(g_tramp + i) = (unsigned int)&g_tbh_val;
        else if (v == 0x55667788u) *(unsigned int *)(g_tramp + i) = (unsigned int)&g_invalid_val;
    }
    Lh("g_tramp ", (unsigned int)g_tramp);
    if (mprotect((unsigned int)g_tramp & ~0xFFFu, 0x1000u, 7) != 0) { L("mprotect data fail\n"); return; }
    m3_cacheflush((unsigned int)g_tramp, (unsigned int)g_tramp + 64);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");

    /* 入口 10 字节补丁：ldr.w ip,[pc,#2]; bx ip; .word g_tramp|1 */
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
    L("dispatch entry patched (10 bytes)\n");

#ifndef SKIP_TABLE
    /* 菜单根表追加一行 */
    unsigned int root_addr = vu2 + MENU_ROOT_OFF;
    unsigned int table = 0, count = 0, rootid = 0;
    if (!rd_safe(root_addr, &table) || !rd_safe(root_addr + 4, &count) || !rd_safe(root_addr + 8, &rootid)) {
        L("root unmapped\n"); return;
    }
    Lh("root ", root_addr); Lh(" table ", table); Ld(" count ", count); Lh(" id ", rootid);
    if (rootid != 97u || (count != ROWS && count != ROWS + 1)) { L("root mismatch\n"); return; }
    if (!in_seg(table, ROWS * COLS * 4u)) { L("table unmapped\n"); return; }
    for (unsigned int r = 0; r < ROWS; r++)
        for (unsigned int c = 0; c < COLS; c++)
            g_table[r * COLS + c] = *(volatile unsigned int *)(table + (r * COLS + c) * 4u);
    for (unsigned int c = 0; c < COLS; c++) g_table[ROWS * COLS + c] = g_table[2 * COLS + c];
    g_table[ROWS * COLS + 2] = NEWID;
    g_table[ROWS * COLS + 3] = TITLE_RES;
    *(volatile unsigned int *)root_addr = (unsigned int)g_table;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    *(volatile unsigned int *)(root_addr + 4) = ROWS + 1;
    __asm__ volatile("dsb" ::: "memory");
    L("menu table: count=20 id=98 title=0x0204e0f2\n");
#endif
    L("m3_menu_dispatch3: done\n");
}
