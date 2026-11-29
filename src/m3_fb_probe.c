/* m3_fb_probe.c - 只读：确认 A7M3 显存地址 */
#include "m3_sys.h"
#include "m3_log.h"

static int lfd = -1;
static char mbuf[262144];

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7fb.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

static void probe_map(unsigned int pa, unsigned int len, const char *tag)
{
    int fd = m3_open("/dev/mem", M3_O_RDONLY | 0x8000 /*O_SYNC*/);
    if (fd < 0) { Ls("mem open fail\n"); return; }
    long m = sys_mmap2(0, len, 1 /*READ*/, 1 /*SHARED*/, fd, pa);
    if (m < 0 && m > -4096) { Ls(tag); Ls(" mmap fail rc="); Ld2((unsigned int)(-m)); Lnl(); m3_close(fd); return; }
    unsigned char *p = (unsigned char *)m;
    Ls(tag); Lkh(" pa", pa); Lkh(" va", (unsigned int)(unsigned long)m); Lnl();
    unsigned int sum = 0, mn = 0xffff, mx = 0;
    for (unsigned int i = 0; i < 256; i++) {
        unsigned int idx = (i * (len / 2u)) / 256u;
        unsigned int v = *(volatile unsigned short *)(p + idx * 2u);
        sum += v; if (v < mn) mn = v; if (v > mx) mx = v;
    }
    Ls("  stat"); Lkd("avg", (sum / 256u) & 0xffffu); Lkh("min", mn); Lkh("max", mx); Lnl();
    Ls("  px"); Lkh("p00", *(volatile unsigned short *)(p + 0));
    Lkh(" pmid", *(volatile unsigned short *)(p + (640u * 240u + 320u) * 2u));
    Lkh(" pend", *(volatile unsigned short *)(p + (640u * 479u + 639u) * 2u));
    Lnl();
    m3_close(fd);
}

__attribute__((visibility("default")))
int m3_fb_probe_marker(void) { return 0x4d3300c0; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_fb: enter\n");
    probe_map(0x23E00000u, 0x100000u, "A");
    probe_map(0x23E96000u, 0x100000u, "B");
    probe_map(0x202E0000u, 0x100000u, "R");
    Ls("done\n");
}
