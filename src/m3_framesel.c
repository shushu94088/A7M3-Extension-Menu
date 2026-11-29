/* m3_framesel.c - 显示指定帧缓冲：把"内置绘制画面"或"上传帧"写到 0x23e00000
 *
 * 编译期开关：
 *   SEL_MODE 0 = 相机内绘制 ASTRA 风格菜单（内置，不依赖上传）
 *           1 = 从 /tmp/jiritsu/astra_1444.bin 读 640x480 RGBA4444 并写屏
 *   FB_PA     目标物理地址（默认 0x23e00000）
 *   HOLD_MS   持续刷新时长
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
static inline long m3r(int fd, void *b, unsigned long l) { return m3m_sys(3, fd, (long)b, (long)l); }
static inline long m3w(int fd, const void *b, unsigned long l) { return m3m_sys(4, fd, (long)b, (long)l); }
static inline int m3c(int fd) { return (int)m3m_sys(6, fd, 0, 0); }

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_RDWR 2
#define O_SYNC 0x8000

#ifndef SEL_MODE
#define SEL_MODE 1
#endif
#ifndef FB_PA
#define FB_PA 0x23e00000u
#endif
#ifndef HOLD_MS
#define HOLD_MS 15000
#endif

#define W 640u
#define H 480u
#define FRAME_BYTES (W * H * 2u)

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
static void sys_nanosleep(u32 sec, u32 nsec)
{
    register long r0 __asm__("r0") = (long)sec;
    register long r1 __asm__("r1") = (long)nsec;
    register long r7 __asm__("r7") = 162;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
}

static volatile unsigned short *fb;
static unsigned char frame[FRAME_BYTES];

/* ---------- 内置自绘（SEL_MODE 0） ---------- */
static inline void px(u32 x, u32 y, unsigned short c) { if (x < W && y < H) fb[y * W + x] = c; }
static void rect(u32 x0, u32 y0, u32 w, u32 h, unsigned short c)
{
    u32 x, y;
    for (y = y0; y < y0 + h && y < H; y++)
        for (x = x0; x < x0 + w && x < W; x++) fb[y * W + x] = c;
}

static const unsigned char glyphs_d[10][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}
};
static const unsigned char glyphs_a[26][7] = {
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}
};

static void glyph(u32 x, u32 y, const unsigned char *g, unsigned short c, u32 sc)
{
    u32 r, b;
    for (r = 0; r < 7; r++)
        for (b = 0; b < 5; b++)
            if (g[r] & (0x10 >> b)) rect(x + b * sc, y + r * sc, sc, sc, c);
}
static void text(const char *s, u32 x, u32 y, unsigned short c, u32 sc)
{
    u32 cx = x;
    while (*s) {
        char ch = *s++;
        if (ch == ' ') { cx += 6 * sc; continue; }
        if (ch >= '0' && ch <= '9') glyph(cx, y, glyphs_d[ch - '0'], c, sc);
        else if (ch >= 'A' && ch <= 'Z') glyph(cx, y, glyphs_a[ch - 'A'], c, sc);
        else if (ch >= 'a' && ch <= 'z') glyph(cx, y, glyphs_a[ch - 'a'], c, sc);
        cx += 6 * sc;
    }
}

static void draw_builtin(void)
{
    rect(0, 0, W, H, 0x000F);
    rect(0, 0, W, 42, 0x082F);
    text("ASTRA +", 16, 12, 0xFFFF, 2);
    text("MENU", 240, 12, 0xFA3F, 2);
    text("V5.01", 540, 12, 0xFFFF, 2);
    rect(0, 48, W, 2, 0x2A2F);
    rect(0, 50, W, 44, 0x111F);
    rect(0, 92, W, 2, 0xFA3F);
    text("COLOR", 24, 62, 0xFA3F, 2);
    text("LUT", 220, 62, 0x444F, 2);
    text("AUDIO", 330, 62, 0x444F, 2);
    text("SYSTEM", 470, 62, 0x444F, 2);
    {
        static const char *items[6] = {"TEMP", "SATURATION", "BRIGHTNESS", "CONTRAST", "RED GAIN", "GREEN GAIN"};
        u32 n;
        for (n = 0; n < 6; n++) {
            u32 y = 110 + n * 46;
            text(items[n], 56, y + 8, 0xFFFF, 2);
            text("-", 380, y + 8, 0x444F, 2);
            text("100", 440, y + 8, 0xFFFF, 2);
            text("+", 560, y + 8, 0x444F, 2);
        }
    }
    rect(8, 110 + 5 * 46, 624, 40, 0xFA3F);
    text("GREEN GAIN", 56, 110 + 5 * 46 + 8, 0x000F, 2);
    text("100", 440, 110 + 5 * 46 + 8, 0x000F, 2);
    rect(0, 420, W, 2, 0x444F);
    text("UP DOWN MOVE", 20, 440, 0x444F, 2);
    text("OK", 360, 440, 0xFFFF, 2);
    text("MENU CLOSE", 430, 440, 0x444F, 2);
    rect(520, 150, 40, 20, 0xF12F);
    rect(520, 196, 40, 20, 0x2C3F);
    rect(520, 242, 40, 20, 0x135F);
    rect(520, 288, 40, 20, 0x0FFF);
}

__attribute__((visibility("default")))
int m3_framesel_marker(void) { return 0x4d330a00; }

__attribute__((constructor)) static void ctor(void)
{
    int memfd, loop;
    long m;
    lfd = m3o("/tmp/jiritsu/m3framesel.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_framesel mode="); oh((u32)SEL_MODE); os(" pa="); oh((u32)FB_PA); onl();
#if SEL_MODE == 1
    {
        int srcfd = m3o("/tmp/jiritsu/astra_1444.bin", O_RDONLY);
        long total = 0;
        if (srcfd < 0) { os("frame open fail\n"); m3c(lfd); lfd = -1; return; }
        while (total < (long)FRAME_BYTES) {
            long n = m3r(srcfd, frame + total, (unsigned long)(FRAME_BYTES - total));
            if (n <= 0) break;
            total += n;
        }
        m3c(srcfd);
        os("frame read="); oh((u32)total);
        os(" w0="); oh(((u32 *)frame)[0]);
        os(" w320="); oh(((u32 *)frame)[320 * 2]);
        os(" wEnd="); oh(((u32 *)frame)[FRAME_BYTES / 4 - 1]);
        onl();
        if (total < 1024) { os("frame too small\n"); m3c(lfd); lfd = -1; return; }
    }
#endif
    memfd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { os("open mem fail\n"); m3c(lfd); lfd = -1; return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, memfd, FB_PA);
    os("fb va="); oh((u32)m); onl();
    if (m < 0 && m > -4096) { os("mmap fail\n"); m3c(memfd); m3c(lfd); lfd = -1; return; }
    fb = (volatile unsigned short *)(unsigned long)m;
    for (loop = 0; loop < HOLD_MS / 33; loop++) {
#if SEL_MODE == 1
        {
            volatile u32 *dst = (volatile u32 *)(unsigned long)m;
            const u32 *src = (const u32 *)frame;
            u32 i, words = FRAME_BYTES / 4u;
            for (i = 0; i < words; i++) dst[i] = src[i];
        }
#else
        draw_builtin();
#endif
        if ((loop % 90) == 0) { os("loop "); oh((u32)loop); os(" first="); oh(fb[0] | ((u32)fb[1] << 16)); onl(); }
        sys_nanosleep(0, 33000000u);
    }
    os("m3_framesel done\n");
    onl();
    m3c(memfd);
    m3c(lfd);
    lfd = -1;
}
