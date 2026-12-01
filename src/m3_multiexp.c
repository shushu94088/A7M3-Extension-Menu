/* m3_multiexp.c - A7M3 4.04 多重曝光（Multiple Exposure）功能插件（Phase B 框架）
 * ============================================================================
 * 目标：菜单选叠加模式（平均/叠加/亮部）+ 张数（2/3/4/6/8）→ 连拍 N 张 →
 * 像素叠加合成 → 输出（文件/预览），合成失败安全回退（源图零改动）。
 *
 * 状态（2026-12-01，探测结论见 docs/41）：
 *   - 合成引擎：**完整实现**（平均=∑/N；叠加=饱和累加；亮部=逐像素 max；
 *     固定静态缓冲 = 内存硬上限 640×480×3×2B 累加 + 640×480×3B 输出）。
 *   - 帧来源 BACKEND_FB（已实现）：/dev/stream mmap 双帧 0x22A80000/0x22B16000
 *     （m3_pbfocus 实证路径）实时取帧合成——零风险演示/验证链路，
 *     源帧只读，不动任何拍摄产物。flags=2 时逐张贴回双翻转帧做
 *     **取景叠加预览**（增量合成），收尾贴最终合成（FB 后端预览有回馈，
 *     干净合成关 bit1 走落盘）。
 *   - 帧来源 BACKEND_JPEG（TODO，待 imgprobe 闭合）：拍摄 JPEG 管线候选已定位——
 *       libmpr 导出 MprIf::GetStillPixelInfo 0x8607a5 / EncodeStill 0x85ecdb /
 *       WriteStill 0x85ed3b / FlushWriteStill 0x85edad / MakeWriteStillImage 0x85ee15；
 *       [DCF] EncodeStillOnMemory（srcVirtAddr→dstBufVirtAddr 机内 JPEG 编码）；
 *       ParseStillDataPinCommand 0x9b8b94..0x9b9ba0（StillData 图像数据 PIN）；
 *       libBizFw SdfCh::decodeJpeg/paintImage/copyImage/resizeRotate（硬件图像通道）。
 *     需 imgprobe 真机日志确定缓冲描述符布局后接线 mxp_grab_jpeg()。
 *   - 快门触发（可选，flags bit0）：osal 消息注入（m3_bracket 同款），
 *     键码待 m3_afprobe 实测，0 = 不武装。
 *
 * 配置：/tmp/jiritsu/m3mxp.cfg（12B）：
 *   [0..3]='M','X','P','1'  [4]=模式 0=平均 1=叠加 2=亮部
 *   [5]=张数(2/3/4/6/8)  [6]=后端 0=FB 1=JPEG(TODO)  [7]=flags
 *     bit0=张间按快门（FB 后端默认 0）  bit1=取景叠加预览（合成贴回双帧）  bit2=落盘 m3mxp_out.bin
 *   [8..11]=快门键码 u32 LE（flags bit0 需要时必填）
 * 触发：echo M > /tmp/jiritsu/m3mxp_cmd.txt
 * 日志：/tmp/jiritsu/m3mxp.txt   输出：/tmp/jiritsu/m3mxp_out.bin
 *   （头 16B：'M','X','O','1', w:u16, h:u16, mode:u8, n:u8, rsv:u16, 后接 RGB888）
 *
 * 菜单集成（m3_tab7d.c v1.6 已落地，proc 0x7f14~0x7f16）：
 *   - 行「多重曝光模式」（平均/叠加/亮部，0x7f14）+「曝光张数」（2/3/4/6/8，
 *     0x7f15）+「执行多重曝光」（0x7f16）；取存值→m3mxp.cfg [4]/[5]（读-改-写，
 *     键码/flags 保留）；执行钩→写 m3mxp_cmd.txt='M'（sfx_cmd.txt 同构，零耦合）；
 *     持久化 = m3cfg2.bin v2.2 字段 [16]/[17]，重启由 tab7d 回写本 cfg。
 *
 * 安全：M3_OFF 门禁 + boot_guard；张数上限 8；张间 ≥500ms；任何 grab/合成/落盘
 * 失败即 ABORT 且不产生半成品输出文件；源（帧缓冲/照片）全程只读。
 * 红线：纯 RAM、零 .text 补丁、fail-closed、freestanding。
 * ============================================================================
 */
#include "m3_sys.h"
#include "m3_gate.h"

#define LOG_PATH        "/tmp/jiritsu/m3mxp.txt"
#define CFG_PATH        "/tmp/jiritsu/m3mxp.cfg"
#define CMD_PATH        "/tmp/jiritsu/m3mxp_cmd.txt"
#define OUT_PATH        "/tmp/jiritsu/m3mxp_out.bin"
#define QID_MAIN        0x007a0020u
#define GOT_RCV         0x0126d3e4u
#define GOT_VALLOC      0x0126ce64u
#define GOT_SND         0x0126d5c8u
#define GOT_FREE        0x0126d2c0u
#define PLT_LO          0x000ffc24u
#define PLT_HI          0x00107a0cu

/* 显存（docs/36 §5.2 / m3_pbfocus 实证的 /dev/stream 双帧） */
#define FB_DEV          "/dev/stream"
#define M3_PA_FLIP_A    0x22A80000u
#define M3_PA_FLIP_B    0x22B16000u   /* 双翻转帧 B：贴屏预览写双帧防闪 */
#define M3_FB_W         640u
#define M3_FB_H         480u
#define M3_FB_PIXELS    (M3_FB_W * M3_FB_H)
#define M3_FB_BYTES     (M3_FB_PIXELS * 2u)   /* RGBA4444 */

#define MXP_MAX_FRAMES  8u
#define MXP_GAP_MS      500u
#define MXP_POLL_MS     200u

#define MXP_ST_IDLE     0
#define MXP_ST_GRAB     1
#define MXP_ST_WAIT     2
#define MXP_ST_FINISH   3
#define MXP_ST_DONE     4
#define MXP_ST_ABORT    5

#define MXP_MODE_MEAN   0u
#define MXP_MODE_ADD    1u
#define MXP_MODE_LIGHT  2u

/* ---------------- 基础设施 ---------------- */
static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open(LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
static void Lhx8(unsigned int v)
{
    char b[8]; int i;
    for (i = 7; i >= 0; i--) { unsigned d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    if (lfd >= 0) m3_write(lfd, b, 8);
}
static void Ld2(unsigned int v)
{
    if (lfd < 0) return;
    char b[12]; int i = 11;
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
}
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("=0x"); Lhx8(v); }
static void Lkd(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lnl(void) { Ls("\n"); }

struct m3_timespec { long sec; long nsec; };
static long now_ms(void)
{
    struct m3_timespec ts;
    ts.sec = 0; ts.nsec = 0;
    m3_syscall2(263, 1, (long)&ts);
    return ts.sec * 1000 + ts.nsec / 1000000;
}
static long m3_syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d;
    register long r4 __asm__("r4") = e;
    register long r5 __asm__("r5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
                     : "memory");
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
    unsigned long nl = slen(name), i = 0;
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
    int i;
    for (i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void memzero(void *p, unsigned n) { unsigned char *b = (unsigned char *)p; unsigned i; for (i = 0; i < n; i++) b[i] = 0; }

/* ---------------- OSAL 快门投递（可选） ---------------- */
static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static void (*g_free)(unsigned int, void *) = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;

static int send_msg4(unsigned int w0, unsigned int w1, unsigned int w2, unsigned int w3)
{
    void *msg = 0;
    int rcv, rcs = -99;
    if (!g_valloc || !g_snd) return -1;
    rcv = g_valloc(QID_MAIN, &msg, 16u, 100);
    if (rcv == 0 && msg) {
        unsigned int *w = (unsigned int *)msg;
        w[0] = w0; w[1] = w1; w[2] = w2; w[3] = w3;
        __asm__ volatile("dsb" ::: "memory");
        rcs = g_snd(QID_MAIN, msg);
        if (rcs != 0 && g_free) g_free(QID_MAIN, msg);
    }
    return (rcv == 0 && rcs == 0) ? 0 : -1;
}
static int fire_shutter(unsigned int code)
{
    if (!code) return -1;
    if (send_msg4(code, 0u, 1u, 0u) != 0) return -1;
    if (send_msg4(code, 0u, 0u, 0u) != 0) return -1;
    return 0;
}

/* ---------------- 合成引擎（完整实现；源只读） ---------------- */
/* 累加器：RGB888 三通道 u16（N≤8 → max 2040，不溢出）；输出 RGB888。 */
static unsigned short g_acc[M3_FB_PIXELS * 3u] __attribute__((aligned(4)));
static unsigned char g_out[M3_FB_PIXELS * 3u] __attribute__((aligned(4)));

static void mxp_reset(void)
{
    memzero(g_acc, sizeof(g_acc));
}
/* RGBA4444 源帧（只读）→ 累加。通道扩位 4→8：v8 = (v4<<4)|v4 */
static void mxp_add_frame(const unsigned short *fb)
{
    unsigned int i;
    if (!fb) return;
    for (i = 0; i < M3_FB_PIXELS; i++) {
        unsigned short p = fb[i];
        unsigned r4 = (p >> 12) & 0xFu, g4 = (p >> 8) & 0xFu, b4 = (p >> 4) & 0xFu;
        unsigned r8 = (r4 << 4) | r4, g8 = (g4 << 4) | g4, b8 = (b4 << 4) | b4;
        unsigned o = i * 3u;
        g_acc[o] = (unsigned short)(g_acc[o] + r8);
        g_acc[o + 1u] = (unsigned short)(g_acc[o + 1u] + g8);
        g_acc[o + 2u] = (unsigned short)(g_acc[o + 2u] + b8);
    }
}
/* 模式合成 → g_out。n=实际帧数(≥1)。返回 0=ok */
static int mxp_compose(unsigned n, unsigned mode)
{
    unsigned int i;
    if (n == 0u || n > MXP_MAX_FRAMES) return -1;
    for (i = 0; i < M3_FB_PIXELS; i++) {
        unsigned o = i * 3u, c;
        for (c = 0; c < 3u; c++) {
            unsigned v;
            unsigned sum = g_acc[o + c];
            if (mode == MXP_MODE_ADD) v = (sum > 255u) ? 255u : sum;
            else v = sum / n;   /* MEAN */
            g_out[o + c] = (unsigned char)v;
        }
    }
    return 0;
}
/* 亮部（max）逐帧增量维护：在 mxp_add_frame 后用 g_light 单独跟踪 max */
static unsigned char g_light[M3_FB_PIXELS * 3u] __attribute__((aligned(4)));
static void mxp_light_reset(void) { memzero(g_light, sizeof(g_light)); }
static void mxp_light_frame(const unsigned short *fb)
{
    unsigned int i;
    if (!fb) return;
    for (i = 0; i < M3_FB_PIXELS; i++) {
        unsigned short p = fb[i];
        unsigned r4 = (p >> 12) & 0xFu, g4 = (p >> 8) & 0xFu, b4 = (p >> 4) & 0xFu;
        unsigned r8 = (r4 << 4) | r4, g8 = (g4 << 4) | g4, b8 = (b4 << 4) | b4;
        unsigned o = i * 3u;
        if (r8 > g_light[o]) g_light[o] = (unsigned char)r8;
        if (g8 > g_light[o + 1u]) g_light[o + 1u] = (unsigned char)g8;
        if (b8 > g_light[o + 2u]) g_light[o + 2u] = (unsigned char)b8;
    }
}
static void mxp_light_finish(void)
{
    unsigned int i;
    for (i = 0; i < M3_FB_PIXELS * 3u; i++) g_out[i] = g_light[i];
}

/* ---------------- 帧来源 ---------------- */
static unsigned short *g_fb_a = 0;
static unsigned short *g_fb_b = 0;

static int mxp_map_fb(void)
{
    int fd;
    if (g_fb_a) return 0;
    fd = m3_open(FB_DEV, M3_O_RDONLY);
    if (fd < 0) return -1;
    g_fb_a = (unsigned short *)m3_syscall6(192 /*mmap2*/, 0, (long)M3_FB_BYTES,
                                           3 /*RW*/, 0x01 /*MAP_SHARED*/, fd,
                                           (long)(M3_PA_FLIP_A >> 12));
    /* 双翻转帧 B：预览写双帧才不闪；映射失败降级单帧（预览仍可用） */
    g_fb_b = (unsigned short *)m3_syscall6(192, 0, (long)M3_FB_BYTES,
                                           3, 0x01, fd,
                                           (long)(M3_PA_FLIP_B >> 12));
    m3_close(fd);
    if ((long)g_fb_b <= 0 || !in_seg((unsigned int)(unsigned long)g_fb_b, M3_FB_BYTES)) {
        g_fb_b = 0;
    }
    if ((long)g_fb_a <= 0 || !in_seg((unsigned int)(unsigned long)g_fb_a, M3_FB_BYTES)) {
        g_fb_a = 0;
        return -1;
    }
    return 0;
}

/* BACKEND_JPEG TODO（imgprobe 闭合后接线）：
 *   1) SetExifInfo 钩位（libObj+0x0126b4f4）取每张拍摄完成时序；
 *   2) 经 MprIf::GetStillPixelInfo / PlayStillSingle 的 BufferArea 描述符取像素；
 *      或 SdfCh::decodeJpeg 把 JPEG 解到自有缓冲；
 *   3) 送 mxp_add_frame() 重载（RGB888 版）；输出走 MprIf::EncodeStillOnMemory +
 *      WriteStill/FlushWriteStill 存卡。
 *   当前：fail-closed 返回 -1。 */
static int mxp_grab_jpeg(void)
{
    return -1;
}

/* ---------------- 配置（输出区引用 g_cfg_flags，置于输出前） ---------------- */
static unsigned char g_cfg_mode = 0, g_cfg_count = 2, g_cfg_backend = 0, g_cfg_flags = 4u;
static unsigned int g_cfg_key = 0;
static int g_cfg_ok = 0;

static unsigned int converge_n(unsigned int v)
{
    if (v <= 2u) return 2u;
    if (v <= 3u) return 3u;
    if (v <= 4u) return 4u;
    if (v <= 6u) return 6u;
    return 8u;
}
static int load_cfg(void)
{
    unsigned char b[12];
    long n;
    int fd = m3_open(CFG_PATH, M3_O_RDONLY);
    memzero(b, sizeof(b));
    g_cfg_ok = 0;
    if (fd < 0) return 0;
    n = m3_read(fd, b, sizeof(b));
    m3_close(fd);
    if (n < 12 || b[0] != 'M' || b[1] != 'X' || b[2] != 'P' || b[3] != '1') return 0;
    g_cfg_mode = (b[4] > 2u) ? 0u : b[4];
    g_cfg_count = (unsigned char)converge_n(b[5]);
    g_cfg_backend = (b[6] == 1u) ? 1u : 0u;
    g_cfg_flags = b[7];
    g_cfg_key = (unsigned int)b[8] | ((unsigned int)b[9] << 8) |
                ((unsigned int)b[10] << 16) | ((unsigned int)b[11] << 24);
    if (g_cfg_count > MXP_MAX_FRAMES) g_cfg_count = MXP_MAX_FRAMES;
    g_cfg_ok = 1;
    return 1;
}

/* ---------------- 输出 ---------------- */
static int mxp_write_out(unsigned n, unsigned mode)
{
    unsigned char hdr[16];
    long w;
    int fd;
    if (!(g_cfg_flags & 4u)) return 0;   /* 未开落盘 = 只做预览 */
    hdr[0] = 'M'; hdr[1] = 'X'; hdr[2] = 'O'; hdr[3] = '1';
    hdr[4] = (unsigned char)(M3_FB_W & 0xFF); hdr[5] = (unsigned char)(M3_FB_W >> 8);
    hdr[6] = (unsigned char)(M3_FB_H & 0xFF); hdr[7] = (unsigned char)(M3_FB_H >> 8);
    hdr[8] = (unsigned char)mode; hdr[9] = (unsigned char)n;
    hdr[10] = 0; hdr[11] = 0;
    hdr[12] = 0; hdr[13] = 0; hdr[14] = 0; hdr[15] = 0;
    fd = m3_open(OUT_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd < 0) return -1;
    w = m3_write(fd, hdr, 16);
    if (w != 16) { m3_close(fd); return -1; }
    w = m3_write(fd, g_out, M3_FB_PIXELS * 3u);
    m3_close(fd);
    return (w == (long)(M3_FB_PIXELS * 3u)) ? 0 : -1;
}

/* 预览贴回显存双帧（RGBA4444；只在 flags bit1=2 打开时）——写 A+B 双翻转帧防闪 */
static void mxp_blit_fb(unsigned short *fb)
{
    unsigned int i;
    if (!fb) return;
    for (i = 0; i < M3_FB_PIXELS; i++) {
        unsigned o = i * 3u;
        unsigned r = g_out[o] >> 4, g = g_out[o + 1u] >> 4, b = g_out[o + 2u] >> 4;
        fb[i] = (unsigned short)((r << 12) | (g << 8) | (b << 4) | 0xFu);
    }
}
static void mxp_preview_fb(void)
{
    if (!(g_cfg_flags & 2u)) return;
    mxp_blit_fb(g_fb_a);
    mxp_blit_fb(g_fb_b);
}
/* 取景叠加预览：每张取帧后把「当前部分合成」贴回取景屏（增量叠加），
 * 收尾再贴最终合成。n=已取帧数。注意：FB 后端源=屏，预览会回馈到后续
 * 取帧（演示特性）；需要干净合成时关 flags bit1、走落盘 m3mxp_out.bin。 */
static void mxp_preview_live(unsigned int n)
{
    if (!(g_cfg_flags & 2u) || n == 0u) return;
    if (g_cfg_mode == MXP_MODE_LIGHT) mxp_light_finish();
    else if (mxp_compose(n, g_cfg_mode) != 0) return;
    mxp_preview_fb();
}

/* ---------------- 状态机 ---------------- */
static volatile int g_state = MXP_ST_IDLE;
static volatile unsigned int g_frame = 0;
static volatile long g_t_mark = 0;
static volatile long g_t_poll = 0;
static volatile unsigned int g_runs = 0;

static void mxp_abort(const char *why)
{
    g_state = MXP_ST_ABORT;
    Ls("MXP abort: "); Ls(why); Ls(" frame="); Ld2(g_frame); Lnl();
}

static void mxp_start(void)
{
    if (!g_cfg_ok && !load_cfg()) { mxp_abort("no cfg"); return; }
    if ((g_cfg_flags & 1u) && !g_cfg_key) { mxp_abort("shutter needed but key code=0"); return; }
    if (g_cfg_backend == 1u) {
        if (mxp_grab_jpeg() != 0) { mxp_abort("BACKEND_JPEG not wired (imgprobe pending)"); return; }
    }
    if (mxp_map_fb() != 0) { mxp_abort("fb mmap fail"); return; }
    mxp_reset();
    mxp_light_reset();
    g_frame = 0;
    g_runs++;
    g_state = MXP_ST_GRAB;
    Ls("MXP start"); Lkd(" run", g_runs); Lkd(" n", g_cfg_count);
    Lkd(" mode", g_cfg_mode); Lkd(" be", g_cfg_backend);
    Lkd(" flags", g_cfg_flags); Lnl();
}

static void mxp_tick(long t)
{
    if (g_state == MXP_ST_GRAB) {
        if (g_frame >= g_cfg_count) { g_state = MXP_ST_FINISH; return; }
        if (g_cfg_backend == 0u) {
            if (!g_fb_a) { mxp_abort("fb lost"); return; }
            mxp_add_frame(g_fb_a);
            if (g_cfg_mode == MXP_MODE_LIGHT) mxp_light_frame(g_fb_a);
        } else {
            if (mxp_grab_jpeg() != 0) { mxp_abort("jpeg grab fail"); return; }
        }
        g_frame++;
        Ls("MXP grab"); Lkd(" i", g_frame); Ls("/"); Ld2(g_cfg_count); Lnl();
        mxp_preview_live(g_frame);   /* flags bit1：取景叠加预览（增量合成贴屏） */
        if ((g_cfg_flags & 1u) && g_frame < g_cfg_count) {
            if (fire_shutter(g_cfg_key) != 0) { mxp_abort("shutter fire fail"); return; }
        }
        g_t_mark = t;
        g_state = MXP_ST_WAIT;
        return;
    }
    if (g_state == MXP_ST_WAIT) {
        if (t - g_t_mark < (long)MXP_GAP_MS) return;
        g_state = MXP_ST_GRAB;
        return;
    }
    if (g_state == MXP_ST_FINISH) {
        int rc;
        if (g_cfg_mode == MXP_MODE_LIGHT)
            mxp_light_finish();
        else {
            rc = mxp_compose(g_frame, g_cfg_mode);
            if (rc != 0) { mxp_abort("compose fail"); return; }
        }
        rc = mxp_write_out(g_frame, g_cfg_mode);
        if (rc != 0) { mxp_abort("write out fail"); return; }
        mxp_preview_fb();
        g_state = MXP_ST_DONE;
        Ls("MXP done"); Lkd(" n", g_frame); Lkd(" mode", g_cfg_mode); Lnl();
        return;
    }
    if (g_state == MXP_ST_DONE || g_state == MXP_ST_ABORT) g_state = MXP_ST_IDLE;
}

static void poll_cmd(long t)
{
    char b = 0;
    int fd;
    if (g_t_poll != 0 && (t - g_t_poll) < (long)MXP_POLL_MS) return;
    g_t_poll = t;
    fd = m3_open(CMD_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    m3_read(fd, &b, 1);
    m3_close(fd);
    if (b == 'X') {
        if (g_state == MXP_ST_GRAB || g_state == MXP_ST_WAIT) mxp_abort("user abort");
        fd = m3_open(CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
        return;
    }
    if (b != 'M') return;
    fd = m3_open(CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
    if (g_state == MXP_ST_IDLE) mxp_start();
    else Ls("MXP cmd busy, drop\n");
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    long t = now_ms();
    (void)qid; (void)msg_out;
    poll_cmd(t);
    mxp_tick(t);
    return rc;
}

__attribute__((visibility("default")))
int m3_multiexp_marker(void) { return 0x4d33d701; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot, cur, obj;
    ensure_log();
    Ls("m3_multiexp v1: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    obj = find_base("libObj.so");
    if (!obj) { Ls("no libObj\n"); return; }
    parse_maps();

    g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd(obj + GOT_VALLOC);
    g_snd = (int (*)(unsigned int, void *))rd(obj + GOT_SND);
    g_free = (void (*)(unsigned int, void *))rd(obj + GOT_FREE);
    Lkh("valloc", (unsigned int)(unsigned long)g_valloc);
    Lkh("snd", (unsigned int)(unsigned long)g_snd); Lnl();

    slot = obj + GOT_RCV;
    if (in_seg(slot, 4u)) {
        cur = rd(slot);
        if (!cur || (cur >= obj + PLT_LO && cur < obj + PLT_HI)) {
            Ls("rcv slot unresolved -> no beat (fail-closed, inert)\n");
            return;
        }
        g_next_rcv = (int (*)(unsigned int, void **, int))cur;
        mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)slot = (unsigned int)&rcv_chain;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("rcv beat on"); Lkh(" next", cur); Lnl();
    } else {
        Ls("rcv slot unmap -> inert\n");
        return;
    }

    if (load_cfg()) {
        Ls("cfg ok"); Lkd(" mode", g_cfg_mode); Lkd(" n", g_cfg_count);
        Lkd(" be", g_cfg_backend); Lkd(" flags", g_cfg_flags); Lnl();
    } else {
        Ls("cfg missing (write /tmp/jiritsu/m3mxp.cfg then 'M' cmd)\n");
    }
    Ls("ctor done\n");
}
