/* m3_draw_test.c - 相机内自绘：生成 ASTRA 风格菜单画面并写入真机帧缓冲 0x23e00000
 *
 * 不依赖上传的位图：像素全在插件内生成（640x480 RGBA4444），
 * 循环刷新 15 秒，验证"5 代 UI 画面能否真机出画"。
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
#define O_RDWR 2
#define O_SYNC 0x8000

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

static inline void px(u32 x, u32 y, unsigned short c)
{
    if (x < 640u && y < 480u) fb[y * 640u + x] = c;
}

static void rect(u32 x0, u32 y0, u32 w, u32 h, unsigned short c)
{
    u32 x, y;
    for (y = y0; y < y0 + h && y < 480u; y++)
        for (x = x0; x < x0 + w && x < 640u; x++) fb[y * 640u + x] = c;
}

/* 5x7 点阵字体（只做必需字符） */
static const unsigned char font_digits[10][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}
};

static const unsigned char font_alpha[26][7] = {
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

static void glyph(u32 x, u32 y, const unsigned char *g, unsigned short c, u32 scale)
{
    u32 r, b;
    for (r = 0; r < 7; r++)
        for (b = 0; b < 5; b++)
            if (g[r] & (0x10 >> b))
                rect(x + b * scale, y + r * scale, scale, scale, c);
}

static void text(const char *s, u32 x, u32 y, unsigned short c, u32 scale)
{
    u32 cx = x;
    while (*s) {
        char ch = *s++;
        if (ch == ' ') { cx += 6 * scale; continue; }
        if (ch >= '0' && ch <= '9') glyph(cx, y, font_digits[ch - '0'], c, scale);
        else if (ch >= 'A' && ch <= 'Z') glyph(cx, y, font_alpha[ch - 'A'], c, scale);
        else if (ch >= 'a' && ch <= 'z') glyph(cx, y, font_alpha[ch - 'a'], c, scale);
        cx += 6 * scale;
    }
}

#define C_BG    0x000F   /* 黑底 */
#define C_HDR   0x082Fu  /* 深绿 */
#define C_ORNG  0xFA3Fu  /* 橙 */
#define C_WHITE 0xFFFF
#define C_GRAY  0x444F
#define C_BLUE  0x135Fu
#define C_GREEN 0x2C3F
#define C_RED   0xF12F
#define C_CYAN  0x0FFF

static void draw_frame(void)
{
    u32 i;
    /* 背景 */
    rect(0, 0, 640, 480, C_BG);
    /* 顶栏 */
    rect(0, 0, 640, 42, C_HDR);
    rect(0, 40, 640, 2, 0x2A2Fu);
    text("ASTRA +", 16, 12, C_WHITE, 2);
    text("MENU", 240, 12, C_ORNG, 2);
    text("V5.01", 540, 12, C_WHITE, 2);
    /* 标签栏 */
    rect(0, 48, 640, 46, 0x111F);
    rect(0, 92, 640, 2, C_ORNG);
    text("COLOR", 24, 62, C_ORNG, 2);
    text("LUT", 220, 62, C_GRAY, 2);
    text("AUDIO", 330, 62, C_GRAY, 2);
    text("SYSTEM", 470, 62, C_GRAY, 2);
    /* 列表项 */
    {
        static const char *items[6] = {"TEMP", "SATURATION", "BRIGHTNESS", "CONTRAST", "RED GAIN", "GREEN GAIN"};
        u32 n;
        for (n = 0; n < 6; n++) {
            u32 y = 110 + n * 46;
            text(items[n], 56, y + 8, C_WHITE, 2);
            text("-", 380, y + 8, C_GRAY, 2);
            text("100", 440, y + 8, C_WHITE, 2);
            text("+", 560, y + 8, C_GRAY, 2);
        }
    }
    /* 选中行高亮 */
    rect(8, 110 + 5 * 46, 624, 40, C_ORNG);
    text("GREEN GAIN", 56, 110 + 5 * 46 + 8, 0x000F, 2);
    text("100", 440, 110 + 5 * 46 + 8, 0x000F, 2);
    /* 底部提示 */
    rect(0, 420, 640, 60, 0x111F);
    rect(0, 420, 640, 2, C_GRAY);
    text("UP DOWN MOVE", 20, 440, C_GRAY, 2);
    text("OK", 360, 440, C_WHITE, 2);
    text("MENU CLOSE", 430, 440, C_GRAY, 2);
    /* 图例色块 */
    rect(520, 150, 40, 20, C_RED);
    rect(520, 190, 40, 20, C_GREEN);
    rect(520, 230, 40, 20, C_BLUE);
    rect(520, 270, 40, 20, C_CYAN);
    (void)i;
}

__attribute__((visibility("default")))
int m3_draw_test_marker(void) { return 0x4d330900; }

__attribute__((constructor)) static void ctor(void)
{
    int memfd, loop;
    long m;
    lfd = m3o("/tmp/jiritsu/m3draw.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_draw_test enter\n");
    memfd = m3o("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { os("open mem fail\n"); m3c(lfd); lfd = -1; return; }
    m = sys_mmap2(0, 0x96000u, 3, 1, memfd, 0x23e00000u);
    os("fbA va="); oh((u32)m); onl();
    if (m < 0 && m > -4096) { os("mmap A fail\n"); m3c(memfd); m3c(lfd); lfd = -1; return; }
    fb = (volatile unsigned short *)(unsigned long)m;
    os("drawing, hold 15s\n");
    for (loop = 0; loop < 450; loop++) {
        draw_frame();
        if ((loop % 60) == 0) { os("loop "); oh((u32)loop); onl(); }
        sys_nanosleep(0, 33000000u);
    }
    os("m3_draw_test done\n");
    onl();
    m3c(memfd);
    m3c(lfd);
    lfd = -1;
}
