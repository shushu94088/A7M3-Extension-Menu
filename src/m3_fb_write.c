/* m3_fb_write.c - 验证显存写入：在 A/B 帧上画白块 */
#include "m3_sys.h"
#include "m3_log.h"

#ifndef M3_O_RDWR
#define M3_O_RDWR 2
#endif

static int lfd = -1;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7fbw.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static void draw_square(unsigned int pa, const char *tag)
{
    int fd = m3_open("/dev/mem", M3_O_RDWR | 0x8000);
    if (fd < 0) { Ls("mem open fail\n"); return; }
    long m = sys_mmap2(0, 0x100000u, 3 /*RW*/, 1, fd, pa);
    if (m < 0 && m > -4096) { Ls(tag); Ls(" mmap fail\n"); m3_close(fd); return; }
    volatile unsigned short *p = (volatile unsigned short *)m;
    unsigned int x0 = 300, y0 = 200, w = 60, h = 40;
    unsigned short before = p[y0 * 640u + x0];
    for (unsigned int y = y0; y < y0 + h; y++)
        for (unsigned int x = x0; x < x0 + w; x++)
            p[y * 640u + x] = 0xFFFFu;
    unsigned short after = p[y0 * 640u + x0];
    Ls(tag); Lkh(" va", (unsigned int)(unsigned long)m); Lkh(" before", before); Lkh(" after", after); Lnl();
    m3_close(fd);
}

__attribute__((visibility("default")))
int m3_fb_write_marker(void) { return 0x4d3300d0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fbw: enter\n");
    draw_square(0x23E00000u, "A");
    draw_square(0x23E96000u, "B");
    Ls("done\n");
}
