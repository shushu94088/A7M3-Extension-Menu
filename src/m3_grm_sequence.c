/* m3_grm_sequence.c - 完整的 GRM 位图创建 → 写像素 → 提交 调用序列（真机安全版）
 *
 * 依据 docs/08 §159/§162 的解析：
 *   GRM_bitmapCreate(a0, a1, a2, a3, s0, s1, s2, s3, s4, s5)
 *     - a0 != 0, s3 != 0（两个 assert）
 *     - s1 = 宽（int16）, s2 = 高（int16）
 *     - 返回 BitmapImpl*
 *
 *   BitmapImpl 布局：
 *     +0x00 vtable   +0x04 field_4(52B)  +0x24 mutex  +0x40 cond
 *     +0x70 宽 +0x74 高 +0x78 格式/stride
 *
 *   field_4（52B）：
 *     +0x04 = 0(u16)  +0x08 = 宽(u16)  +0x0A = 高(u16)
 *
 *   vtable 槽位：
 *     slot4  [r3,#20] GetSubRectangle
 *     slot12 [r3,#48] GetPhysicalAddress
 *     slot19 [r3,#76] WriteLockBits
 *     slot20 [r3,#80] WriteUnlockBits
 *
 * 安全策略：
 *   1) 只在 STAGE_CREATE 阶段调用 bitmapCreate，检查返回值后立即停
 *   2) 后续阶段（lock/write/unlock/blit）默认关闭，需显式编译开关
 *   3) 全程不写帧缓冲，不改 UI 状态
 */
typedef unsigned int u32;

extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *name);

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

/* 阶段开关：默认只到 CREATE */
#ifndef STAGE
#define STAGE 1
#endif

static int lfd = -1;
static char obuf[320];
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
static void od(u32 v)
{
    char b[12]; int i = 11, n;
    if (!v) b[i--] = '0';
    while (v) { b[i--] = (char)('0' + v % 10); v /= 10; }
    for (n = i + 1; n < 12; n++) oput(b[n]);
}
static void onl(void) { oput('\n'); flush_out(); }

typedef u32 (*fn_create)(u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);
typedef u32 (*fn_1)(u32);
typedef u32 (*fn_2)(u32, u32);

__attribute__((visibility("default")))
int m3_grm_sequence_marker(void) { return 0x4d331500; }

__attribute__((constructor)) static void ctor(void)
{
    void *h;
    fn_create f_create;
    fn_1 f_phys, f_lock, f_unlock;
    static u32 ctx_a[64];
    static u32 ctx_s3[64];
    u32 bmp = 0;
    int i;
    lfd = m3o("/tmp/jiritsu/m3grmseq.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (lfd < 0) return;
    os("m3_grm_sequence STAGE="); od((u32)STAGE); onl();
    flush_out();
    h = dlopen("/usr/lib/libObj.so", 1);
    if (!h) { os("dlopen fail\n"); onl(); m3c(lfd); lfd = -1; return; }
    f_create = (fn_create)dlsym(h, "GRM_bitmapCreate");
    f_phys   = (fn_1)dlsym(h, "GRM_bitmapGetPhysicalAddress");
    f_lock   = (fn_1)dlsym(h, "GRM_bitmapWriteLockBits");
    f_unlock = (fn_1)dlsym(h, "GRM_bitmapWriteUnlockBits");
    os("fn create="); oh((u32)f_create);
    os(" phys="); oh((u32)f_phys);
    os(" lock="); oh((u32)f_lock);
    os(" unlock="); oh((u32)f_unlock); onl();
    flush_out();
    if (!f_create || !f_phys || !f_lock || !f_unlock) {
        os("symbol missing\n"); onl(); m3c(lfd); lfd = -1; return;
    }
    for (i = 0; i < 64; i++) { ctx_a[i] = 0; ctx_s3[i] = 0; }

    /* ---- STAGE 1: create ---- */
    os("[S1] bitmapCreate(a0=ctx, a1=1, a2=0, a3=0, s0=0, s1=16, s2=16, s3=ctx2, s4=0, s5=0)\n");
    flush_out();
    bmp = f_create((u32)ctx_a, 1u, 0u, 0u, 0u, 16u, 16u, (u32)ctx_s3, 0u, 0u);
    os("[S1] bmp="); oh(bmp); onl();
    flush_out();
    if (!bmp) { os("[S1] create FAILED\n"); onl(); m3c(lfd); lfd = -1; return; }
    {
        u32 *o = (u32 *)bmp;
        os("[S1] vtable="); oh(o[0]);
        os(" field4="); oh(o[1]);
        os(" w(+0x70)="); oh(o[0x70 / 4]);
        os(" h(+0x74)="); oh(o[0x74 / 4]);
        os(" fmt(+0x78)="); oh(o[0x78 / 4]);
        onl();
        if (o[1]) {
            u32 *f4 = (u32 *)o[1];
            os("[S1] field4: +0="); oh(f4[0]);
            os(" +4="); oh(f4[1]);
            os(" +8="); oh(f4[2]);
            os(" +12="); oh(f4[3]);
            onl();
        }
        flush_out();
    }
#if STAGE >= 2
    /* ---- STAGE 2: GetPhysicalAddress ---- */
    os("[S2] GetPhysicalAddress(bmp)\n"); flush_out();
    {
        u32 pa = f_phys(bmp);
        os("[S2] pa="); oh(pa); onl(); flush_out();
    }
#endif
#if STAGE >= 3
    /* ---- STAGE 3: WriteLockBits ---- */
    os("[S3] WriteLockBits(bmp)\n"); flush_out();
    {
        u32 pix = f_lock(bmp);
        os("[S3] pixels="); oh(pix); onl(); flush_out();
        if (pix) {
            /* 写 16x16 棋盘（RGBA4444） */
            volatile unsigned short *p = (volatile unsigned short *)pix;
            int x, y;
            for (y = 0; y < 16; y++)
                for (x = 0; x < 16; x++)
                    p[y * 16 + x] = (((x >> 2) + (y >> 2)) & 1) ? 0xFFFFu : 0xF00Fu;
            os("[S3] wrote 16x16 checker, first="); oh(p[0]); onl(); flush_out();
        }
        f_unlock(bmp);
        os("[S3] unlocked\n"); flush_out();
    }
#endif
    os("m3_grm_sequence done\n");
    onl();
    m3c(lfd);
    lfd = -1;
}
