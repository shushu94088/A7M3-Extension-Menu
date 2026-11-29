/* m3_hud_test.c - 持久叠加层验证：每 N 帧在帧缓冲底部画色条并回读 */
#include "m3_sys.h"
#include "m3_log.h"

#define FB_A 0x23E00000u
#define FB_B 0x23E96000u
#define TEXT_GOT 0x8e5ae8u
#define LIBOBJ_SETTEXT 0x10dcc5u
#ifndef M3_O_RDWR
#define M3_O_RDWR 2
#endif

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static volatile unsigned int g_text_calls = 0, g_paints = 0, g_keep = 0, g_lost = 0;
static volatile unsigned int g_lines = 0;
static volatile unsigned short *g_fbA = 0, *g_fbB = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7hud.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Ld2(unsigned int v)
{
    if (lfd < 0) return;
    char b[12]; int i = 11;
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
}
static void Lh2(unsigned int v)
{
    if (lfd < 0) return;
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10);
}
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
static void Lkd(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lnl(void) { Ls("\n"); }

static long sys_mmap2(unsigned long addr, unsigned long len, int prot, int flags, int fd, unsigned long off)
{
    register long r0 __asm__("r0") = (long)addr;
    register long r1 __asm__("r1") = (long)len;
    register long r2 __asm__("r2") = prot;
    register long r3 __asm__("r3") = flags;
    register long r4 __asm__("r4") = fd;
    register long r5 __asm__("r5") = (long)(off >> 12);
    register long r7 __asm__("r7") = 192;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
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
static void parse_maps(void)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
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
    nseg = c;
}
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static volatile unsigned short *map_fb(unsigned int pa)
{
    int fd = m3_open("/dev/mem", M3_O_RDWR | 0x8000);
    if (fd < 0) return 0;
    long m = sys_mmap2(0, 0x100000u, 3, 1, fd, pa);
    m3_close(fd);
    if (m < 0 && m > -4096) return 0;
    return (volatile unsigned short *)m;
}

static void paint(void)
{
    if (!g_fbA) return;
    for (unsigned int y = 470; y < 480; y++) {
        for (unsigned int x = 0; x < 640; x += 8) {
            unsigned short v = (unsigned short)(0x0F00u | ((x >> 4) & 0x0Fu));
            g_fbA[y * 640u + x] = v;
            if (g_fbB) g_fbB[y * 640u + x] = v;
        }
    }
    g_paints++;
    unsigned short back = g_fbA[475u * 640u + 320u];
    if (back != 0) g_keep++; else g_lost++;
    if (g_lines++ < 30u) { Ls("PAINT"); Lkd("n", g_paints); Lkh(" back", back); Lkd("keep", g_keep); Lkd("lost", g_lost); Lnl(); }
}

static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    if ((g_text_calls % 31u) == 0u) paint();
    if (g_real_st) g_real_st(sprite, id);
}

__attribute__((visibility("default")))
int m3_hud_test_marker(void) { return 0x4d3300f0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_hud: enter\n");
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    g_fbA = map_fb(FB_A);
    g_fbB = map_fb(FB_B);
    Lkh("fbA", (unsigned int)(unsigned long)g_fbA); Lkh("fbB", (unsigned int)(unsigned long)g_fbB); Lnl();
    if (!g_fbA) { Ls("fb map fail\n"); return; }
    if (g_vu2 && in_seg(g_vu2 + TEXT_GOT, 4u)) {
        g_real_st = (void (*)(void *, unsigned))(g_obj + LIBOBJ_SETTEXT);
        mprotect_rw((g_vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)(g_vu2 + TEXT_GOT) = (unsigned int)&st_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("text hook ok\n");
    }
    paint();
    Ls("done\n");
}
