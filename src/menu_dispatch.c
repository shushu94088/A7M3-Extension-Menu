/* m3_menu_dispatch.c - 菜单条目 id=98 + dispatch 跳板（纯 RAM）
 * 1) 在 viewUnified2+0x5b98dc（dispatch 入口）处打 4 字节 Thumb-2 B.W 跳板，
 *    飞到附近空闲页里的 trampoline：id==98 → style 3/slot 3；其它 → 原函数 0x5b98e0。
 * 2) 菜单根表追加一行：w2=98，w3=0x0204e0f2（自有标题「自定义」）。
 * 失败即恢复/不写。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define MENU_ROOT_OFF 0xa60c90u
#define DISP_OFF      0x5b98dcu
#define ORIG_CONT_OFF 0x5b98e0u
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
static int overlaps(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a < segs[i].end && (unsigned long)a + len > segs[i].start) return 1;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}

static long mmap2_full(unsigned long addr, unsigned long len, int prot, int flags, int fd, unsigned long offp)
{
    register long r7 __asm__("r7") = M3_SYS_mmap2;
    register long r0 __asm__("r0") = (long)addr;
    register long r1 __asm__("r1") = (long)len;
    register long r2 __asm__("r2") = prot;
    register long r3 __asm__("r3") = flags;
    register long r4 __asm__("r4") = fd;
    register long r5 __asm__("r5") = (long)offp;
    __asm__ volatile("svc #0" : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
                     : "memory", "cc");
    return r0;
}
static long mprotect(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static int enc_bw(unsigned char *out, unsigned int instr, unsigned int target)
{
    int d = (int)(target & ~1u) - (int)(instr + 4);
    if (d < -16777216 || d > 16777214) return 0;
    unsigned int S = ((unsigned int)d >> 24) & 1;
    unsigned int I1 = ((unsigned int)d >> 23) & 1;
    unsigned int I2 = ((unsigned int)d >> 22) & 1;
    unsigned int imm10 = ((unsigned int)d >> 12) & 0x3FF;
    unsigned int imm11 = ((unsigned int)d >> 1) & 0x7FF;
    unsigned int J1 = (~(I1 ^ S)) & 1;
    unsigned int J2 = (~(I2 ^ S)) & 1;
    unsigned int hw1 = 0xF000u | (S << 10) | imm10;
    unsigned int hw2 = 0x9000u | (J1 << 13) | (J2 << 11) | imm11;
    out[0] = (unsigned char)(hw1 & 0xFF); out[1] = (unsigned char)(hw1 >> 8);
    out[2] = (unsigned char)(hw2 & 0xFF); out[3] = (unsigned char)(hw2 >> 8);
    return 1;
}

/* trampoline 模板（32 字节，与 tramp_test.s 汇编结果一致；0x1C 处为 orig_cont 字面量） */
static const unsigned char tramp_tmpl[32] = {
    0x80, 0xB5, 0x00, 0xAF, 0x62, 0x29, 0x03, 0xD1,
    0x03, 0x20, 0x03, 0x23, 0x13, 0x60, 0x80, 0xBD,
    0xDF, 0xF8, 0x08, 0xC0, 0xDC, 0xF8, 0x00, 0xC0,
    0x60, 0x47, 0xC0, 0x46, 0x00, 0x00, 0x00, 0x00,
};

__attribute__((visibility("default")))
int m3_menu_dispatch_marker(void) { return 0x4d330012; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_menu_dispatch: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    Lh("vu2 ", vu2);
    if (!vu2) { L("no vu2\n"); return; }
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    Ld("segs ", (unsigned int)nseg);

    unsigned int entry = vu2 + DISP_OFF;
    unsigned int orig_cont = vu2 + ORIG_CONT_OFF;
    unsigned int b0 = 0;
    if (!rd_safe(entry, &b0)) { L("entry unmapped\n"); return; }
    Lh("entry bytes ", b0);
    if ((b0 & 0xFFFFu) != 0xB580u) { L("entry mismatch, abort\n"); return; }

    /* 找空闲页（±14MB 内） */
    unsigned int page = 0;
    unsigned int cand;
    for (int pass = 0; pass < 2 && !page; pass++) {
        unsigned int step = pass == 0 ? 0x100000u : 0x10000u;
        for (int dir = 0; dir < 2 && !page; dir++) {
            for (unsigned int off = 0x100000u; off <= 0xE00000u; off += step) {
                cand = dir == 0 ? (entry + off) : (entry - off);
                cand &= ~0xFFFu;
                if (overlaps(cand, 0x1000u)) continue;
                long rc = mmap2_full(cand, 0x1000u, 7, 0x32, -1, 0);
                if ((unsigned int)rc == cand) { page = cand; break; }
            }
        }
    }
    if (!page) { L("no free page near entry\n"); return; }
    Lh("tramp page ", page);

    /* 写 trampoline */
    unsigned char *tp = (unsigned char *)page;
    for (int i = 0; i < 32; i++) tp[i] = tramp_tmpl[i];
    *(volatile unsigned int *)(page + 28) = orig_cont | 1u;
    m3_cacheflush(page, page + 32);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");

    /* 打入口 B.W 跳板 */
    unsigned char bw[4];
    if (!enc_bw(bw, entry, page)) { L("bw out of range\n"); return; }
    if (mprotect(entry & ~0xFFFu, 0x1000u, 7) != 0) { L("mprotect rwx fail\n"); return; }
    volatile unsigned char *ep = (volatile unsigned char *)entry;
    for (int i = 0; i < 4; i++) ep[i] = bw[i];
    m3_cacheflush(entry, entry + 4);
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    if (mprotect(entry & ~0xFFFu, 0x1000u, 5) != 0) L("mprotect rx warn\n");
    Lh("patched entry -> ", page);
    Lh("bw bytes ", (unsigned int)bw[0] | ((unsigned int)bw[1] << 8) | ((unsigned int)bw[2] << 16) | ((unsigned int)bw[3] << 24));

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
    L("m3_menu_dispatch: done\n");
}
