/* m3_pbfocus.c - A7M3 4.04「相册回放显示对焦点」纯 RAM 插件
 * ============================================================================
 * 机制（移植自 a7r3-ram-extension-menu/src/modules/a7r3_pb_focus.c + core/a7r3_fb.c）：
 *   1. 钩 MprIf::PlayStillSingle（libObj GOT）：固件本不带 EXIF → 注入 4×128KB
 *      MPR::BufferArea 环形缓冲，让固件把 EXIF 自己填进来；
 *   2. 换 FeaCore 实例 vptr（vtable 在 .rodata 只读，必须拷贝 14 字副本法）拦截
 *      SendCallback(vfunc[7], vptr+0x1c)：cb_id==0x40000022 时读 cb_data 的
 *      exif_va/exif_sz；若命中我们的 ring，先把 w[8..10] 还原成 stock 形态
 *      {0x2a,0,0} 再放行（原生零感知）；
 *   3. 纯算法解析 Sony MakerNote Tag 0x2027 → (fw,fh,fx,fy) + Orientation；
 *   4. 旋转归一（orient 1/3/6/8 + main_rot 兜底）+ 640x480 letterbox 坐标换算；
 *   5. 进/出回放：MprIf::EnterStillPb / ExitStillPb（libObj GOT）为主信号，
 *      ViewSinglePb vtable open/close/exit/dtor1/dtor2 为辅助（4K 变体
 *      ViewSinglePb4K 的 open/close/exit 一并钩，钩子按实例 vptr 分流真身）；
 *   6. 对焦框：逐像素台账（≤640 像素，记 orig/drawn），双帧（0x22A80000 /
 *      0x22B16000，/dev/stream mmap）同贴；hide 只在当前值==drawn 时回写 orig
 *      （绝不覆盖原生新内容）；双帧采样判定"被覆盖/弹窗已关"，300ms 抑制宽限；
 *   7. 抑制门（直接调用 viewUnified2 导出函数，已反汇编确认无需 this）：
 *      getCurrentViewPbBase()==0x10（单张回放）才画；getCautionModeStatus /
 *      getMenuExistenceStatus / getMoviePlaybackStatus 非零抑制；
 *      getDisplayTypeOfSinglePb()==2（连拍组等）抑制。
 *
 * 常量来源：docs/36_pb_focus_m3_offsets.md §6 对照表（A 级 = readelf/反汇编实证）。
 * 另经本轮反汇编确认：MPR::EntryId 为 4 字（r2/r3 + 栈 2 字），A7R3 的
 * play_still_single_hook 签名逐位对应；状态 getter 均经 GOT 间接读全局对象、
 * 不用 this，可安全按 int(*)(void) 直调。
 *
 * 未定项 / 降级行为（fail-closed，详见文末 TODO）：
 *   - 任一槽现值校验不过 → 只跳过该钩并记日志，其余功能不受影响；
 *   - /dev/stream 映射失败 → 不画框，钩子照常工作（解析结果进日志）；
 *   - 无 ioctl 提交钩（命令字未知）→ 重绘节拍由 send_cb/tick 组合兜底，
 *     原生 60fps 覆盖后由 tick 采样重贴；
 *   - FeaCore vptr/槽语义为 B 级 → 装钩前严格校验 vptr 现值，不符即整体跳过；
 *   - 常驻插件：无 remove/dlclose（M3 插件红线，防退栈线程跳进已卸载代码页）。
 *
 * 红线：零 flash 写入、零 .text 补丁；只改 GOT 槽 / 实例 vptr / 显存像素。
 * ============================================================================
 */
#include "m3_sys.h"
#include "m3_log.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "m3_cfg.h"   /* 仅用 m3_cfg_load；m3_cfg_save 不用（本插件只读配置） */
#include "m3_draw.h"  /* 用 M3_RGBA4444/M3_FB_W/M3_FB_H；绘制走像素台账 */
#include "m3_gate.h"  /* 安全件三件套：M3_OFF 门禁 + boot_guard 自熔断（docs/40 §5） */
#pragma GCC diagnostic pop

#define LOG_PATH      "/tmp/jiritsu/tab7pb.txt"

/* ---------------- A7M3 4.04 常量（docs/36 §6） ---------------- */
/* libmpr.so */
#define MPR_FEACORE_INST_OFF     0x00cb9f4cu /* FeaCore* 全局（单解引用） */
#define MPR_FEACORE_VPTR         0x00a07658u /* 实例首字期望值 */
#define MPR_FEACORE_VT_BASE      0x00a07650u /* 拷贝起点 = vptr-8 */
#define MPR_FEACORE_SENDCB_REAL  0x00508441u /* vfunc[7]，Thumb */
#define FEACORE_VT_COPY_WORDS    14u
#define FEACORE_VT_SLOT_SENDCB   7u
#define MPR_PLAY_SINGLE_REAL     0x008650e9u /* Thumb */
#define MPR_ENTER_PB_REAL        0x00866d8du /* Thumb */
#define MPR_EXIT_PB_REAL         0x0085eebdu /* Thumb */

/* libObj.so GOT 槽 */
#define LIBOBJ_PLAY_SINGLE_GOT   0x0126c2fcu
#define LIBOBJ_ENTER_PB_GOT      0x0126b5c8u
#define LIBOBJ_EXIT_PB_GOT       0x0126c554u

/* viewUnified2.so ViewSinglePb（slot[k] = vptr + 4k） */
#define VU2_VSPB_VPTR            0x008791b0u
#define VU2_VSPB_S_DTOR1         0x008791d0u /* real 0x001ed6bd */
#define VU2_VSPB_S_DTOR2         0x008791d4u /* real 0x001ed705 */
#define VU2_VSPB_S_OPEN          0x00879280u /* real 0x001f867b */
#define VU2_VSPB_S_CLOSE         0x00879284u /* real 0x001f8705 */
#define VU2_VSPB_S_EXIT          0x00879294u /* real 0x001fa5fd */
#define VU2_VSPB_DTOR1_REAL      0x001ed6bdu
#define VU2_VSPB_DTOR2_REAL      0x001ed705u
#define VU2_VSPB_OPEN_REAL       0x001f867bu
#define VU2_VSPB_CLOSE_REAL      0x001f8705u
#define VU2_VSPB_EXIT_REAL       0x001fa5fdu

/* 4K 变体 ViewSinglePb4K（vtable 0x0087c868 → vptr 0x0087c870，同槽位布局） */
#define VU2_VSPB4K_VPTR          0x0087c870u
#define VU2_VSPB4K_S_OPEN        0x0087c940u /* real 0x0023e61d */
#define VU2_VSPB4K_S_CLOSE       0x0087c944u /* real 0x00240715 */
#define VU2_VSPB4K_S_EXIT        0x0087c954u /* real 0x0023fc9f */
#define VU2_VSPB4K_OPEN_REAL     0x0023e61du
#define VU2_VSPB4K_CLOSE_REAL    0x00240715u
#define VU2_VSPB4K_EXIT_REAL     0x0023fc9fu

/* viewUnified2.so 回放状态导出函数（直接 blx base+off，不用 this） */
#define VU2_GET_PB_BASE          0x002f35a9u /* ==0x10 单张回放才画 */
#define VU2_GET_CAUTION          0x002f38f1u /* !=0 抑制 */
#define VU2_GET_MENU_EXIST       0x002f2fcdu /* !=0 抑制 */
#define VU2_GET_MOVIE_PB         0x002f3a95u /* !=0 抑制 */
#define VU2_GET_DISPTYPE_SPB     0x003dca81u /* ==2 抑制（连拍组/详细） */
#define PB_BASE_SINGLE           0x10

/* 回调号（与 A7R3 同值） */
#define CB_ID_PLAY_STILL_SINGLE  0x40000022u
#define CB_ID_READ_STILL_SINGLE  0x40000085u
#define EXIF_BUF_SIZE            0x20000u
#define EXIF_RING_SLOTS          4u

/* 显存（docs/36 §5.2：只写这一对，禁碰 0x23E 对与 0x202E0000 命令流区） */
#undef M3_PA_FLIP_A   /* m3_draw.h 默认是 0x23E 对（docs/25 早期采样），本插件按 docs/36 §5.2 用 /dev/stream 实证的 0x22A8 对 */
#undef M3_PA_FLIP_B
#define M3_PA_FLIP_A             0x22A80000u
#define M3_PA_FLIP_B             0x22B16000u
#define FB_DEV                   "/dev/stream"

/* GOT 槽现值校验区间（模块内偏移）：未解析 PLT 桩 */
#define LIBOBJ_PLT_LO            0x00100000u
#define LIBOBJ_PLT_HI            0x00108000u

#define PB_PX_MAX                640u
#define PB_SUPPRESS_GRACE_MS     300u
#define PB_HALF                  18

/* 对焦框颜色：红框 + 黑描边（用户指定红框） */
#define COL_FG                   M3_RGBA4444(15, 0, 0, 15)
#define COL_BG                   M3_RGBA4444(0, 0, 0, 14)

typedef unsigned char u8;
typedef unsigned short u16;

/* ---------------- 附加系统调用（m3_sys.h 未覆盖） ---------------- */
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
#define M3_O_RDWR 2
static void *mmap2_full(unsigned long len, int prot, int flags, int fd, unsigned long pgoff)
{
    long r = m3_syscall6(192 /*mmap2*/, 0, (long)len, prot, flags, fd, (long)pgoff);
    if ((unsigned long)r >= 0xFFFFF000UL) return 0;
    return (void *)r;
}
static void dsb(void)
{
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

struct m3_timespec { long sec; long nsec; };
static long now_ms(void)
{
    struct m3_timespec ts;
    ts.sec = 0; ts.nsec = 0;
    m3_syscall2(263 /*clock_gettime*/, 1 /*CLOCK_MONOTONIC*/, (long)&ts);
    return ts.sec * 1000 + ts.nsec / 1000000;
}


/* ---------------- 日志（/tmp/jiritsu/tab7pb.txt） ---------------- */
static int lfd = -1;
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open(LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
    for (int i = 9; i >= 2; i--) {
        unsigned int d = v & 0xF;
        b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v >>= 4;
    }
    m3_write(lfd, b, 10);
}
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
static void Lnl(void) { Ls("\n"); }

/* ---------------- 映射解析（与 m3_tab7d.c 同款） ---------------- */
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;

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
                    if (ch >= '0' && ch <= '9') d = ch - '0';
                    else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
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
            if (ch >= '0' && ch <= '9') d = ch - '0';
            else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (d < 0) break;
            s = (s << 4) | (unsigned int)d; p++;
        }
        if (p < le && mbuf[p] == '-') p++;
        while (p < le && mbuf[p] != ' ') {
            int d = -1; char ch = mbuf[p];
            if (ch >= '0' && ch <= '9') d = ch - '0';
            else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            if (d < 0) break;
            e = (e << 4) | (unsigned int)d; p++;
        }
        int w = 0, acc = 0;
        if (p + 3 < le && mbuf[p] == ' ') { w = (mbuf[p + 2] == 'w'); acc = (mbuf[p + 3] == 'x'); }
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; segs[c].a = acc; c++; }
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
static int in_w(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return segs[i].w;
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

/* ---------------- 纯算法：EXIF/MakerNote 0x2027 解析（逐字移植） ---------------- */
static unsigned rd16(const u8 *p, int big_endian)
{
    if (big_endian)
        return ((unsigned)p[0] << 8) | (unsigned)p[1];
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}
static unsigned rd32(const u8 *p, int big_endian)
{
    if (big_endian)
        return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
               ((unsigned)p[2] << 8) | (unsigned)p[3];
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}
static int range_ok(unsigned off, unsigned need, unsigned total)
{
    return (off <= total) && (need <= total - off);
}
static unsigned find_tiff_header(const u8 *buf, unsigned len, int *out_be)
{
    unsigned limit = (len < 512u) ? len : 512u;
    unsigned i;
    if (len < 8u) return ~0u;
    for (i = 0u; i + 8u <= limit; i++) {
        if (buf[i] == 'I' && buf[i + 1u] == 'I' &&
            buf[i + 2u] == 0x2au && buf[i + 3u] == 0x00u) {
            *out_be = 0;
            return i;
        }
        if (buf[i] == 'M' && buf[i + 1u] == 'M' &&
            buf[i + 2u] == 0x00u && buf[i + 3u] == 0x2au) {
            *out_be = 1;
            return i;
        }
    }
    return ~0u;
}
/* 返回解析阶段：5=成功（out_* 有效）；1..4=失败阶段（docs/33 §1.3 语义） */
static int parse_sony_focus_exif(const u8 *buf, unsigned len,
                                 unsigned *out_w, unsigned *out_h,
                                 unsigned *out_x, unsigned *out_y,
                                 unsigned *out_orient)
{
    int be = 0;
    unsigned tiff_off, ifd0_rel, n0, i;
    unsigned orient = 1u;
    unsigned exif_ifd_rel = 0u;
    unsigned mn_rel = 0u, mn_len = 0u;
    unsigned mn_abs, mn_ifd, mn_cnt, tiff_avail;

    if (!buf || len < 16u) return 0;

    tiff_off = find_tiff_header(buf, len, &be);
    if (tiff_off == ~0u || !range_ok(tiff_off, 8u, len)) return 1;

    tiff_avail = len - tiff_off;
    ifd0_rel = rd32(buf + tiff_off + 4u, be);
    if (!range_ok(ifd0_rel, 2u, tiff_avail)) return 1;

    n0 = rd16(buf + tiff_off + ifd0_rel, be);
    if (n0 > 64u) n0 = 64u;
    for (i = 0u; i < n0; i++) {
        unsigned eoff = ifd0_rel + 2u + i * 12u;
        unsigned tag;
        if (!range_ok(eoff, 12u, tiff_avail)) break;
        tag = rd16(buf + tiff_off + eoff, be);
        if (tag == 0x0112u) {
            orient = rd16(buf + tiff_off + eoff + 8u, be);
        } else if (tag == 0x8769u) {
            exif_ifd_rel = rd32(buf + tiff_off + eoff + 8u, be);
        }
    }
    if (out_orient) *out_orient = orient;
    if (exif_ifd_rel == 0u || !range_ok(exif_ifd_rel, 2u, tiff_avail)) return 2;

    n0 = rd16(buf + tiff_off + exif_ifd_rel, be);
    if (n0 > 128u) n0 = 128u;
    for (i = 0u; i < n0; i++) {
        unsigned eoff = exif_ifd_rel + 2u + i * 12u;
        unsigned tag;
        if (!range_ok(eoff, 12u, tiff_avail)) break;
        tag = rd16(buf + tiff_off + eoff, be);
        if (tag == 0x927cu) {
            mn_len = rd32(buf + tiff_off + eoff + 4u, be);
            mn_rel = rd32(buf + tiff_off + eoff + 8u, be);
            break;
        }
    }
    if (mn_rel == 0u || !range_ok(mn_rel, 14u, tiff_avail)) return 3;

    mn_abs = tiff_off + mn_rel;
    if (mn_len < 16u || !range_ok(mn_abs, mn_len, len))
        mn_len = len - mn_abs;

    /* Sony MakerNote 通常以 "SONY DSC \0\0\0"（12 字节）开头 */
    if (mn_len >= 14u &&
        buf[mn_abs + 0u] == 'S' && buf[mn_abs + 1u] == 'O' &&
        buf[mn_abs + 2u] == 'N' && buf[mn_abs + 3u] == 'Y') {
        mn_ifd = mn_abs + 12u;
    } else {
        mn_ifd = mn_abs;
    }
    if (!range_ok(mn_ifd, 2u, len)) return 3;

    mn_cnt = rd16(buf + mn_ifd, be);
    if (mn_cnt == 0u || mn_cnt > 256u) {
        if (range_ok(mn_abs, 14u, len)) {
            mn_ifd = mn_abs + 12u;
            mn_cnt = rd16(buf + mn_ifd, be);
        }
    }
    if (mn_cnt == 0u || mn_cnt > 256u) return 3;

    for (i = 0u; i < mn_cnt; i++) {
        unsigned eoff = mn_ifd + 2u + i * 12u;
        unsigned tag, typ, cnt, val_rel, voff, elem_sz, need_bytes;
        unsigned fw, fh, fx, fy;
        if (!range_ok(eoff, 12u, len)) break;
        tag = rd16(buf + eoff, be);
        if (tag != 0x2027u) continue;
        typ = rd16(buf + eoff + 2u, be);
        cnt = rd32(buf + eoff + 4u, be);
        val_rel = rd32(buf + eoff + 8u, be);
        if (cnt < 4u || (typ != 3u && typ != 4u)) return 4;
        elem_sz = (typ == 3u) ? 2u : 4u;
        need_bytes = 4u * elem_sz;
        if (range_ok(val_rel, need_bytes, tiff_avail))
            voff = tiff_off + val_rel;
        else if (range_ok(val_rel, need_bytes, len - mn_abs))
            voff = mn_abs + val_rel;
        else
            return 4;

        if (typ == 3u) {
            fw = rd16(buf + voff + 0u, be);
            fh = rd16(buf + voff + 2u, be);
            fx = rd16(buf + voff + 4u, be);
            fy = rd16(buf + voff + 6u, be);
        } else {
            fw = rd32(buf + voff + 0u, be);
            fh = rd32(buf + voff + 4u, be);
            fx = rd32(buf + voff + 8u, be);
            fy = rd32(buf + voff + 12u, be);
        }
        if (fw == 0u || fh == 0u || fw > 32768u || fh > 32768u || fx >= fw || fy >= fh)
            return 4;
        *out_w = fw;
        *out_h = fh;
        *out_x = fx;
        *out_y = fy;
        return 5;
    }
    return 4;
}

/* ---------------- Sony MakerNote 0x9050 快门计数（Tag9050b / ILCE-7M3） ----------------
 * 数据源：照片 EXIF MakerNote tag 0x9050（CameraInfo）载荷经字节代换加密：
 *   密文 c = (b*b*b) % 249，249..255 原样（exiftool Sony.pm Decipher 公式逆向）。
 * 解密后（LittleEndian）：
 *   0x3a ShutterCount  int32u & 0xffffff = 总曝光次数（exiftool Tag9050b）
 *   0x52 ShutterCount2 int32u（ILCE-7M3 专用，交叉验证）
 * 提取成功写缓存 /tmp/jiritsu/m3shutter.txt（8B：'S','H','T','C' + u32 LE），
 * 由 m3_tab7d「快门次数」菜单行读取显示。fail-closed：任何一步失败都不写缓存。
 */
#define SHUTTER_CACHE_PATH "/tmp/jiritsu/m3shutter.txt"
static unsigned char g_dec[256];
static int g_dec_ready = 0;
static volatile unsigned g_shut_cnt = 0;

static void dec_init(void)
{
    unsigned b;
    if (g_dec_ready) return;
    for (b = 0; b < 256u; b++) g_dec[b] = (unsigned char)b;
    for (b = 0; b < 249u; b++) {
        unsigned c = (b * b * b) % 249u;   /* 立方映射是 Z/249 上的置换 */
        g_dec[c] = (unsigned char)b;
    }
    g_dec_ready = 1;
}

static void write_shutter_cache(unsigned int cnt)
{
    char b[8];
    b[0] = 'S'; b[1] = 'H'; b[2] = 'T'; b[3] = 'C';
    b[4] = (char)(cnt & 0xffu);
    b[5] = (char)((cnt >> 8) & 0xffu);
    b[6] = (char)((cnt >> 16) & 0xffu);
    b[7] = (char)((cnt >> 24) & 0xffu);
    int fd = m3_open(SHUTTER_CACHE_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, b, 8); m3_close(fd); }
}

/* 返回 1=成功（*out_cnt 有效）；解析任何一步失败返回 0（fail-closed） */
static int parse_sony_count_exif(const u8 *buf, unsigned len,
                                 unsigned *out_cnt, unsigned *out_cnt2)
{
    int be = 0;
    unsigned tiff_off, ifd0_rel, n0, i;
    unsigned exif_ifd_rel = 0u, mn_rel = 0u, mn_len = 0u;
    unsigned mn_abs, mn_ifd, mn_cnt, tiff_avail;

    if (!buf || len < 16u) return 0;
    tiff_off = find_tiff_header(buf, len, &be);
    if (tiff_off == ~0u || !range_ok(tiff_off, 8u, len)) return 0;
    tiff_avail = len - tiff_off;
    ifd0_rel = rd32(buf + tiff_off + 4u, be);
    if (!range_ok(ifd0_rel, 2u, tiff_avail)) return 0;
    n0 = rd16(buf + tiff_off + ifd0_rel, be);
    if (n0 > 64u) n0 = 64u;
    for (i = 0; i < n0; i++) {
        unsigned eoff = ifd0_rel + 2u + i * 12u;
        if (!range_ok(eoff, 12u, tiff_avail)) break;
        if (rd16(buf + tiff_off + eoff, be) == 0x8769u) {
            exif_ifd_rel = rd32(buf + tiff_off + eoff + 8u, be);
            break;
        }
    }
    if (exif_ifd_rel == 0u || !range_ok(exif_ifd_rel, 2u, tiff_avail)) return 0;
    n0 = rd16(buf + tiff_off + exif_ifd_rel, be);
    if (n0 > 128u) n0 = 128u;
    for (i = 0; i < n0; i++) {
        unsigned eoff = exif_ifd_rel + 2u + i * 12u;
        if (!range_ok(eoff, 12u, tiff_avail)) break;
        if (rd16(buf + tiff_off + eoff, be) == 0x927cu) {
            mn_len = rd32(buf + tiff_off + eoff + 4u, be);
            mn_rel = rd32(buf + tiff_off + eoff + 8u, be);
            break;
        }
    }
    if (mn_rel == 0u || !range_ok(mn_rel, 14u, tiff_avail)) return 0;
    mn_abs = tiff_off + mn_rel;
    if (mn_len < 16u || !range_ok(mn_abs, mn_len, len))
        mn_len = len - mn_abs;
    if (mn_len >= 14u &&
        buf[mn_abs + 0u] == 'S' && buf[mn_abs + 1u] == 'O' &&
        buf[mn_abs + 2u] == 'N' && buf[mn_abs + 3u] == 'Y')
        mn_ifd = mn_abs + 12u;
    else
        mn_ifd = mn_abs;
    if (!range_ok(mn_ifd, 2u, len)) return 0;
    mn_cnt = rd16(buf + mn_ifd, be);
    if (mn_cnt == 0u || mn_cnt > 256u) {
        if (range_ok(mn_abs, 14u, len)) {
            mn_ifd = mn_abs + 12u;
            mn_cnt = rd16(buf + mn_ifd, be);
        }
    }
    if (mn_cnt == 0u || mn_cnt > 256u) return 0;

    dec_init();
    for (i = 0; i < mn_cnt; i++) {
        unsigned eoff = mn_ifd + 2u + i * 12u;
        unsigned tag, typ, cnt, val_rel, voff, esz, need;
        if (!range_ok(eoff, 12u, len)) break;
        tag = rd16(buf + eoff, be);
        if (tag != 0x9050u) continue;
        typ = rd16(buf + eoff + 2u, be);
        cnt = rd32(buf + eoff + 4u, be);
        val_rel = rd32(buf + eoff + 8u, be);
        esz = (typ == 3u) ? 2u : (typ == 4u) ? 4u : 1u;   /* 0x9050 通常 undef(7) */
        need = cnt * esz;
        if (need < 0x60u || need > 2048u) return 0;
        if (range_ok(val_rel, need, tiff_avail))
            voff = tiff_off + val_rel;
        else if (range_ok(val_rel, need, len - mn_abs))
            voff = mn_abs + val_rel;
        else
            return 0;
        {
            unsigned char pb[1024];
            unsigned k, lim = need;
            if (lim > sizeof(pb)) lim = sizeof(pb);
            for (k = 0; k < lim; k++) pb[k] = g_dec[buf[voff + k]];
            if (out_cnt2 && lim > 0x56u) {
                *out_cnt2 = ((unsigned)pb[0x52] | ((unsigned)pb[0x53] << 8) |
                             ((unsigned)pb[0x54] << 16) | ((unsigned)pb[0x55] << 24)) & 0x00ffffffu;
            }
            if (lim > 0x3eu) {
                unsigned c1 = ((unsigned)pb[0x3a] | ((unsigned)pb[0x3b] << 8) |
                               ((unsigned)pb[0x3c] << 16) | ((unsigned)pb[0x3d] << 24)) & 0x00ffffffu;
                if (c1 == 0u || c1 > 50000000u) return 0;   /* 合理性闸 */
                if (out_cnt) *out_cnt = c1;
                return 1;
            }
        }
        return 0;
    }
    return 0;
}

/* ---------------- 纯算法：坐标换算（逐字移植） ---------------- */
static unsigned udiv32(unsigned num, unsigned den)
{
    unsigned q = 0u, r = 0u;
    int b;
    if (den == 0u) return 0u;
    for (b = 31; b >= 0; b--) {
        r = (r << 1) | ((num >> (unsigned)b) & 1u);
        if (r >= den) {
            r -= den;
            q |= (1u << (unsigned)b);
        }
    }
    return q;
}
static void compute_osd_coords(unsigned iw, unsigned ih,
                               unsigned fx, unsigned fy,
                               unsigned orient, unsigned main_rot,
                               int *out_cx, int *out_cy)
{
    unsigned eff = 1u;
    unsigned rx, ry, rw, rh;
    unsigned disp_w, disp_h, off_x, off_y;

    if (orient == 1u || orient == 3u || orient == 6u || orient == 8u) {
        eff = orient;
    } else if (main_rot == 1u || main_rot == 90u) {
        eff = 6u;
    } else if (main_rot == 2u || main_rot == 180u) {
        eff = 3u;
    } else if (main_rot == 3u || main_rot == 270u) {
        eff = 8u;
    }

    switch (eff) {
    case 6u: /* 90 deg CW */
        rx = (ih - 1u) - fy; ry = fx; rw = ih; rh = iw; break;
    case 8u: /* 270 deg CW */
        rx = fy; ry = (iw - 1u) - fx; rw = ih; rh = iw; break;
    case 3u: /* 180 deg */
        rx = (iw - 1u) - fx; ry = (ih - 1u) - fy; rw = iw; rh = ih; break;
    default:
        rx = fx; ry = fy; rw = iw; rh = ih; break;
    }

    if (rw * M3_FB_H >= rh * M3_FB_W) {
        disp_w = M3_FB_W;
        disp_h = udiv32(M3_FB_W * rh, rw);
        if (disp_h == 0u) disp_h = 1u;
        if (disp_h > M3_FB_H) disp_h = M3_FB_H;
        off_x = 0u;
        off_y = (M3_FB_H - disp_h) >> 1;
    } else {
        disp_h = M3_FB_H;
        disp_w = udiv32(M3_FB_H * rw, rh);
        if (disp_w == 0u) disp_w = 1u;
        if (disp_w > M3_FB_W) disp_w = M3_FB_W;
        off_x = (M3_FB_W - disp_w) >> 1;
        off_y = 0u;
    }

    {
        int cx = (int)(off_x + udiv32(rx * disp_w, rw));
        int cy = (int)(off_y + udiv32(ry * disp_h, rh));
        if (cx < 0) cx = 0;
        else if (cx >= (int)M3_FB_W) cx = (int)M3_FB_W - 1;
        if (cy < 0) cy = 0;
        else if (cy >= (int)M3_FB_H) cy = (int)M3_FB_H - 1;
        *out_cx = cx;
        *out_cy = cy;
    }
}

/* ---------------- EXIF ring 注入 ---------------- */
struct m3_buf_area {           /* MPR::BufferArea，16B {va, size, rsv, rsv} */
    unsigned virt_addr;
    unsigned size;
    unsigned rsv0;
    unsigned rsv1;
};
static u8 g_exif_ring[EXIF_RING_SLOTS][EXIF_BUF_SIZE] __attribute__((aligned(16)));
static struct m3_buf_area g_exif_areas[EXIF_RING_SLOTS];
static volatile unsigned g_exif_slot_idx;

/* ---------------- 显存与对焦框像素台账 ---------------- */
static u16 *g_flip_va = 0;   /* 0x22A80000 */
static u16 *g_flip_vb = 0;   /* 0x22B16000 */
static volatile int g_fb_ok = 0;
static volatile int g_fb_busy = 0;

struct pb_px { u16 x, y, orig, drawn; };
static struct pb_px g_pb_px[PB_PX_MAX];
static unsigned g_pb_px_cnt = 0;
static volatile int g_box_active = 0;
static volatile int g_box_updating = 0;
static int g_box_cx = -1, g_box_cy = -1, g_box_hw = -1, g_box_hh = -1;
static volatile int g_suppress = 0;
static long g_suppress_ms = 0;

/* 简单自旋互斥：1=拿到 */
static int fb_lock(void)
{
    int spin;
    for (spin = 0; spin < 500; spin++) {
        if (!g_fb_busy) {
            g_fb_busy = 1;
            dsb();
            return 1;
        }
    }
    return 0;
}
static void fb_unlock(void)
{
    dsb();
    g_fb_busy = 0;
}

static int fb_open(void)
{
    int fd;
    if (g_fb_ok) return 0;
    fd = m3_open(FB_DEV, M3_O_RDWR);
    if (fd < 0) { Ls("FB open fail\n"); return -1; }
    g_flip_va = (u16 *)mmap2_full(M3_FB_BYTES, 3 /*RW*/, 0x01 /*MAP_SHARED*/, fd,
                                  M3_PA_FLIP_A >> 12);
    g_flip_vb = (u16 *)mmap2_full(M3_FB_BYTES, 3, 0x01, fd, M3_PA_FLIP_B >> 12);
    if (!g_flip_va || !g_flip_vb) {
        Ls("FB mmap fail\n");
        g_flip_va = 0; g_flip_vb = 0;
        return -2;
    }
    g_fb_ok = 1;
    Ls("FB ok\n");
    return 0;
}

static void pb_set_px(int x, int y, u16 color)
{
    unsigned i, n = g_pb_px_cnt;
    if (x < 0 || x >= (int)M3_FB_W || y < 0 || y >= (int)M3_FB_H) return;
    for (i = 0u; i < n; i++) {
        if ((int)g_pb_px[i].x == x && (int)g_pb_px[i].y == y) {
            g_pb_px[i].drawn = color;
            return;
        }
    }
    if (n < PB_PX_MAX) {
        g_pb_px[n].x = (u16)x;
        g_pb_px[n].y = (u16)y;
        g_pb_px[n].orig = 0u;
        g_pb_px[n].drawn = color;
        g_pb_px_cnt = n + 1u;
    }
}
static void pb_fill_rect_list(int x0, int y0, int w, int h, u16 color)
{
    int dx, dy;
    for (dy = 0; dy < h; dy++)
        for (dx = 0; dx < w; dx++)
            pb_set_px(x0 + dx, y0 + dy, color);
}

/* 四角括号 + 中心点（红框黑描边），逐像素入台账 */
static void pb_build_reticle(int cx, int cy, int hw, int hh)
{
    u16 col_fg = COL_FG;
    u16 col_bg = COL_BG;
    int x0 = cx - hw, y0 = cy - hh;
    int x1 = cx + hw, y1 = cy + hh;
    int arm = 9;
    int t = 2;

    if (arm > hw) arm = hw;
    if (arm > hh) arm = hh;
    g_pb_px_cnt = 0u;

    /* 1px 黑色描边 */
    pb_fill_rect_list(x0 - 1, y0 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y0 - 1, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(x1 - arm, y0 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x1 - 1, y0 - 1, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y1 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y1 - arm, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(x1 - arm, y1 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x1 - 1, y1 - arm, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(cx - 2, cy - 2, 4, 4, col_bg);

    /* 红色 2px 角括号 + 2x2 中心点 */
    pb_fill_rect_list(x0, y0, arm, t, col_fg);
    pb_fill_rect_list(x0, y0, t, arm, col_fg);
    pb_fill_rect_list(x1 - arm + 1, y0, arm, t, col_fg);
    pb_fill_rect_list(x1 - 1, y0, t, arm, col_fg);
    pb_fill_rect_list(x0, y1 - 1, arm, t, col_fg);
    pb_fill_rect_list(x0, y1 - arm + 1, t, arm, col_fg);
    pb_fill_rect_list(x1 - arm + 1, y1 - 1, arm, t, col_fg);
    pb_fill_rect_list(x1 - 1, y1 - arm + 1, t, arm, col_fg);
    pb_fill_rect_list(cx - 1, cy - 1, 2, 2, col_fg);
}

/* 双帧同贴；refresh_orig 时以"不含 drawn 的帧"为照片基准 */
static void pb_stamp_pixels(int refresh_orig)
{
    unsigned i, n = g_pb_px_cnt;
    if (!g_fb_ok || !n) return;
    for (i = 0u; i < n; i++) {
        unsigned x = g_pb_px[i].x;
        unsigned y = g_pb_px[i].y;
        unsigned off = y * M3_FB_W + x;
        u16 cur = g_flip_va[off];
        u16 curb = g_flip_vb[off];
        u16 drawn = g_pb_px[i].drawn;
        if (refresh_orig) {
            if (cur != drawn) g_pb_px[i].orig = cur;
            else if (curb != drawn) g_pb_px[i].orig = curb;
        }
        g_flip_va[off] = drawn;
        g_flip_vb[off] = drawn;
    }
    dsb();
}

/* RGBA4444 逐 nibble 比较，容忍重解码照片的轻微差异 */
static int pb_px_nibble_close(u16 a, u16 b, int tol)
{
    unsigned shift;
    for (shift = 0u; shift < 16u; shift += 4u) {
        int d = (int)((a >> shift) & 0x0fu) - (int)((b >> shift) & 0x0fu);
        if (d < 0) d = -d;
        if (d > tol) return 0;
    }
    return 1;
}

/*
 * 双帧采样（A7R3 三缓冲降级为双帧，docs/36 §5.1）：
 *   0 = 无可采样；1 = 双帧都完好；2 = 双帧回到照片（弹窗已关）；3 = 被原生覆盖
 */
static int pb_box_sample_state(void)
{
    unsigned n = g_pb_px_cnt;
    unsigned off0, off1;
    u16 d0, d1, o0, o1;
    int intact = 1, overlay = 0, restored = 0;
    int buf;

    if (!g_fb_ok || !g_box_active || n == 0u) return 0;
    off0 = (unsigned)g_pb_px[0].y * M3_FB_W + (unsigned)g_pb_px[0].x;
    off1 = (unsigned)g_pb_px[n - 1u].y * M3_FB_W + (unsigned)g_pb_px[n - 1u].x;
    d0 = g_pb_px[0].drawn;
    d1 = g_pb_px[n - 1u].drawn;
    o0 = g_pb_px[0].orig;
    o1 = g_pb_px[n - 1u].orig;

    for (buf = 0; buf < 2; buf++) {
        u16 c0, c1;
        if (buf == 0) { c0 = g_flip_va[off0]; c1 = g_flip_va[off1]; }
        else { c0 = g_flip_vb[off0]; c1 = g_flip_vb[off1]; }
        if (c0 == d0 && c1 == d1) continue;
        intact = 0;
        if (pb_px_nibble_close(c0, o0, 1) && pb_px_nibble_close(c1, o1, 1)) {
            restored = 1;
            continue;
        }
        overlay = 1;
    }
    if (intact) return 1;
    if (overlay) return 3;
    if (restored) return 2;
    return 3;
}

/* 300ms 抑制宽限：按键/弹窗后不立即重贴 */
static int pb_suppress_hold(int st)
{
    if (!g_suppress) return 0;
    if ((unsigned)(now_ms() - g_suppress_ms) < PB_SUPPRESS_GRACE_MS) return 1;
    if (st == 1 || st == 2) {
        g_suppress = 0;
        dsb();
        return 0;
    }
    return 1;
}
static void pb_box_suppress(void)
{
    if (!g_fb_ok || !g_box_active) return;
    g_suppress = 1;
    g_suppress_ms = now_ms();
    dsb();
}


/* v2.9.1: 校验 [base, base+len) 是否仍在当前进程已映射且可写的区域里（单次读 /proc/self/maps）。
   VSPB 关闭/重映射后旧帧缓冲会失效，直接写会崩 im.elf —— 擦框前 fail-closed。 */
static int range_mapped_w(const void *base, unsigned len)
{
    static char mapbuf[65536];
    unsigned long a = (unsigned long)base;
    unsigned long want_end = a + (unsigned long)len;
    int fd;
    long n;
    unsigned long i = 0;
    int found = 0;
    if (!a || !len) return 0;
    fd = m3_open("/proc/self/maps", M3_O_RDONLY);
    if (fd < 0) return 0;
    n = m3_read(fd, mapbuf, sizeof(mapbuf) - 1);
    m3_close(fd);
    if (n <= 0) return 0;
    mapbuf[n] = 0;
    while (i < (unsigned long)n) {
        unsigned long le = i, p = i, s = 0, m = 0;
        int perm_w = 0;
        while (le < (unsigned long)n && mapbuf[le] != '\n') le++;
        while (p < le && mapbuf[p] != '-') {
            char c = mapbuf[p++]; int d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            if (d < 0) break;
            s = (s << 4) | (unsigned long)d;
        }
        if (p < le && mapbuf[p] == '-') p++;
        while (p < le && mapbuf[p] != ' ') {
            char c = mapbuf[p++]; int d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            if (d < 0) break;
            m = (m << 4) | (unsigned long)d;
        }
        if (p + 1 < le && mapbuf[p] == ' ') {
            p++;
            if (mapbuf[p] == 'w') perm_w = 1;
            else if (p + 1 < le && mapbuf[p + 1] == 'w') perm_w = 1;
            else if (p + 2 < le && mapbuf[p + 2] == 'w') perm_w = 1;
        }
        if (m > s && a >= s && want_end <= m) {
            found = perm_w;
            if (found) return 1;
        }
        i = le + 1;
    }
    return 0;
}

/* 精确还原：只在当前值==drawn 时回写 orig，绝不覆盖原生新内容 */
static void pb_box_hide(void)
{
    unsigned i, n;
    if (!g_box_active && g_pb_px_cnt == 0u) return;
    g_suppress = 0;
    g_box_updating = 1;
    g_box_active = 0;
    dsb();
    n = g_pb_px_cnt;
    if (g_fb_ok && n) {
        /* v2.9.1: 先校验旧 flip 缓冲映射，失效则跳过写入（防崩） */
        const unsigned fb_bytes = M3_FB_W * M3_FB_H * 2u;
        int va_ok = range_mapped_w(g_flip_va, fb_bytes);
        int vb_ok = range_mapped_w(g_flip_vb, fb_bytes);
        if (!va_ok && !vb_ok) {
            Ls("BOX hide SKIP (fb unmapped)\n");
        } else {
            for (i = 0u; i < n; i++) {
                unsigned x = g_pb_px[i].x;
                unsigned y = g_pb_px[i].y;
                unsigned off = y * M3_FB_W + x;
                u16 drawn = g_pb_px[i].drawn;
                u16 orig = g_pb_px[i].orig;
                if (va_ok && g_flip_va[off] == drawn) g_flip_va[off] = orig;
                if (vb_ok && g_flip_vb[off] == drawn) g_flip_vb[off] = orig;
            }
            dsb();
        }
    }
    g_pb_px_cnt = 0u;
    g_box_cx = -1; g_box_cy = -1; g_box_hw = -1; g_box_hh = -1;
    dsb();
    g_box_updating = 0;
    dsb();
    if (n) { Ls("BOX hide n="); Ld2(n); Lnl(); }
}

static void pb_box_show(int cx, int cy, int half_w, int half_h)
{
    if (cx < 0) cx = 0;
    else if (cx >= (int)M3_FB_W) cx = (int)M3_FB_W - 1;
    if (cy < 0) cy = 0;
    else if (cy >= (int)M3_FB_H) cy = (int)M3_FB_H - 1;
    if (half_w < 4) half_w = 4;
    if (half_h < 4) half_h = 4;
    if (!g_fb_ok) return;

    if (g_suppress &&
        (g_box_cx != cx || g_box_cy != cy ||
         g_box_hw != half_w || g_box_hh != half_h)) {
        /* 焦点移动 = 新照片顶替了弹窗场景 */
        g_suppress = 0;
        dsb();
    }

    if (g_box_active &&
        g_box_cx == cx && g_box_cy == cy &&
        g_box_hw == half_w && g_box_hh == half_h) {
        int st = pb_box_sample_state();
        if (pb_suppress_hold(st)) return;
        if (st == 1) return;
        g_box_updating = 1;
        dsb();
        pb_stamp_pixels(1);
        g_box_updating = 0;
        dsb();
        return;
    }

    pb_box_hide();
    g_box_updating = 1;
    dsb();
    pb_build_reticle(cx, cy, half_w, half_h);
    pb_stamp_pixels(1);
    g_box_cx = cx; g_box_cy = cy;
    g_box_hw = half_w; g_box_hh = half_h;
    dsb();
    g_box_active = 1;
    dsb();
    Ls("BOX show"); Lkv(" x", (unsigned)cx); Lkv(" y", (unsigned)cy); Lnl();
    g_box_updating = 0;
    dsb();
}

/* ---------------- 全局状态（钩子与状态门共用） ---------------- */
static volatile int g_pb_installed = 0;
static volatile int g_in_still_pb = 0;
static volatile int g_focus_valid = 0;
static volatile int g_osd_cx = 0, g_osd_cy = 0;
static volatile unsigned g_evt_cnt = 0;
static volatile unsigned g_parse_stage = 0;
static volatile unsigned g_floc_w = 0, g_floc_h = 0, g_floc_x = 0, g_floc_y = 0;
static volatile unsigned g_exif_orient = 0;
static volatile unsigned g_shots = 0, g_shown = 0, g_hide_cnt = 0;
static struct m3_cfg g_cfg;
static volatile unsigned g_enabled = 0;

static void poll_cfg(void)
{
    if (m3_cfg_load(&g_cfg))
        g_enabled = g_cfg.b[M3_CFGIDX_PBFOCUS] & 1u;
    else
        g_enabled = 0;
}

static void event_show(void);

/* ---------------- 回放状态门（viewUnified2 导出函数直调） ---------------- */
typedef int (*vu2_status_fn)(void);
static unsigned g_vu2 = 0, g_obj = 0, g_mpr = 0;

static int st_pb_base(void)   { return ((vu2_status_fn)(g_vu2 + VU2_GET_PB_BASE))(); }
static int st_caution(void)   { return ((vu2_status_fn)(g_vu2 + VU2_GET_CAUTION))(); }
static int st_menu(void)      { return ((vu2_status_fn)(g_vu2 + VU2_GET_MENU_EXIST))(); }
static int st_movie(void)     { return ((vu2_status_fn)(g_vu2 + VU2_GET_MOVIE_PB))(); }
static int st_disptype(void)  { return ((vu2_status_fn)(g_vu2 + VU2_GET_DISPTYPE_SPB))(); }

static int allow_stamp(void)
{
    if (!g_fb_ok || !g_in_still_pb || !g_focus_valid) return 0;
    if (st_pb_base() != PB_BASE_SINGLE) return 0;   /* 非单张回放顶层 */
    if (st_caution()) return 0;                     /* 原生警告弹窗 */
    if (st_menu()) return 0;                        /* 菜单打开 */
    if (st_movie()) return 0;                       /* 视频回放 */
    if (st_disptype() == 2) return 0;               /* 直方图/详细信息等 */
    return 1;
}

/* ---------------- 钩子 ---------------- */
typedef int (*feacore_send_cb_fn)(void *self, unsigned cb_id, void *cb_data, unsigned cb_len);
typedef int (*play_still_single_fn)(void *self, unsigned long media,
                                    unsigned e0, unsigned e1, unsigned e2, unsigned e3,
                                    unsigned long opt, void *ctrl, void *exif_buf,
                                    unsigned flag, void *raw_info);
typedef int (*enter_pb_fn)(void *self, unsigned long a, unsigned long b, int c);
typedef int (*exit_pb_fn)(void *self);
typedef int (*vspb_fn3)(void *self, unsigned a1, unsigned a2, unsigned a3);
typedef int (*vspb_fn1)(void *self);
typedef void *(*vspb_dtor_fn)(void *self);

static feacore_send_cb_fn g_real_send_cb = 0;
static play_still_single_fn g_real_play_single = 0;
static enter_pb_fn g_real_enter_pb = 0;
static exit_pb_fn g_real_exit_pb = 0;

static unsigned g_vspb_main_vptr = 0, g_vspb_4k_vptr = 0;
static vspb_fn3 g_real_open_main = 0, g_real_open_4k = 0;
static vspb_fn3 g_real_close_main = 0, g_real_close_4k = 0;
static vspb_fn1 g_real_exit_main = 0, g_real_exit_4k = 0;
static vspb_dtor_fn g_real_dtor1 = 0, g_real_dtor2 = 0;

__attribute__((noinline))
static int feacore_send_cb_hook(void *self, unsigned cb_id, void *cb_data, unsigned cb_len)
{
    if (cb_id == CB_ID_PLAY_STILL_SINGLE && cb_data != 0 && cb_len >= 0x40u) {
        unsigned *w = (unsigned *)cb_data;
        unsigned err_cd   = w[0];
        unsigned main_w   = w[2];
        unsigned main_h   = w[3];
        unsigned main_rot = w[4];
        unsigned err_exif = w[8];
        unsigned exif_va  = w[9];
        unsigned exif_sz  = w[10];
        int is_ours = 0;
        int no_exif_req;
        unsigned fw = 0u, fh = 0u, fx = 0u, fy = 0u, orient = 1u;
        unsigned s;
        int stage = 0;

        (void)main_w; (void)main_h;
        g_shots++;
        for (s = 0u; s < EXIF_RING_SLOTS; s++) {
            if (exif_va == (unsigned)g_exif_ring[s]) { is_ours = 1; break; }
        }
        no_exif_req = (!is_ours && err_exif == 0x2au && exif_va == 0u && exif_sz == 0u);

        if (err_cd == 0u && err_exif == 0u && exif_va > 0x10000u &&
            exif_sz >= 16u && exif_sz <= (4u * 1024u * 1024u)) {
            const u8 *ebuf = (const u8 *)exif_va;
            stage = parse_sony_focus_exif(ebuf, exif_sz, &fw, &fh, &fx, &fy, &orient);
            /* 快门计数提取：MakerNote 0x9050 Tag9050b → 缓存（m3_tab7d 菜单行读取） */
            {
                unsigned c1 = 0, c2 = 0;
                if (parse_sony_count_exif(ebuf, exif_sz, &c1, &c2)) {
                    if (g_shots <= 32u || c1 != g_shut_cnt) {
                        Ls("SHUT"); Lkv(" c1", c1); Lkv(" c2", c2); Lnl();
                    }
                    write_shutter_cache(c1);
                    g_shut_cnt = c1;
                }
            }
        }

        if (is_ours) {
            /* 放行给原生前还原 stock 无 EXIF 形态（原生零感知） */
            w[8] = 0x2au;
            w[9] = 0u;
            w[10] = 0u;
            dsb();
        }

        g_parse_stage = (unsigned)stage;
        g_floc_w = fw; g_floc_h = fh; g_floc_x = fx; g_floc_y = fy;
        g_exif_orient = orient;

        if (g_shots <= 32u || (g_shots & 0x0fu) == 0u) {
            Ls("CB"); Lkv(" n", g_shots); Lkv(" sz", exif_sz); Lkv(" st", (unsigned)stage);
            Lkv(" ours", (unsigned)is_ours); Lkv(" fx", fx); Lkv(" fy", fy);
            Lkv(" rot", main_rot); Lkv(" or", orient); Lnl();
        }

        if (err_cd == 0u) {
            if (stage == 5) {
                int cx = 320, cy = 240;
                compute_osd_coords(fw, fh, fx, fy, orient, main_rot, &cx, &cy);
                g_osd_cx = cx;
                g_osd_cy = cy;
                g_focus_valid = 1;
                dsb();
                event_show();
            } else if (!no_exif_req) {
                g_focus_valid = 0;
            }
        }
        dsb();
        g_evt_cnt++;
        if ((g_evt_cnt & 0x0Fu) == 0u) poll_cfg();   /* v2.7: 16 次回调刷新一次 */
    }
    return g_real_send_cb ? g_real_send_cb(self, cb_id, cb_data, cb_len) : 0;
}

__attribute__((noinline))
static int play_still_single_hook(void *self, unsigned long media,
                                  unsigned e0, unsigned e1, unsigned e2, unsigned e3,
                                  unsigned long opt, void *ctrl, void *exif_buf,
                                  unsigned flag, void *raw_info)
{
    g_in_still_pb = 1;
    if (g_enabled && exif_buf == 0) {
        unsigned slot = g_exif_slot_idx;
        g_exif_slot_idx = slot + 1u;
        exif_buf = (void *)&g_exif_areas[slot & (EXIF_RING_SLOTS - 1u)];
    }
    dsb();
    return g_real_play_single(self, media, e0, e1, e2, e3,
                              opt, ctrl, exif_buf, flag, raw_info);
}

__attribute__((noinline))
static int enter_pb_hook(void *self, unsigned long a, unsigned long b, int c)
{
    g_in_still_pb = 1;
    Ls("EVT enter_pb\n");
    poll_cfg();   /* v2.7: 进回放立即刷配置（菜单里刚开启也能生效） */
    dsb();
    return g_real_enter_pb(self, a, b, c);
}

__attribute__((noinline))
static int exit_pb_hook(void *self)
{
    /* v2.8: 该钩子实为「当前图片显示结束」而非退出回放（每张都会调）→ 不能在这里 hide，
     * 否则红框刚画上就被清掉（闪一下）。真正的回放视图退出由 vspb_close_hook 处理。 */
    Ls("EVT exit_pb (keep box)\n");
    dsb();
    return g_real_exit_pb(self);
}

/* ViewSinglePb 生命周期钩（4K 变体共用，按实例 vptr 分流真身） */
static unsigned inst_vptr(void *self)
{
    return self ? rd((unsigned)self) : 0;
}
__attribute__((noinline))
static int vspb_open_hook(void *self, unsigned a1, unsigned a2, unsigned a3)
{
    vspb_fn3 real = g_real_open_main;
    if (inst_vptr(self) == g_vspb_4k_vptr && g_real_open_4k) real = g_real_open_4k;
    {
        int rc = real(self, a1, a2, a3);
        g_in_still_pb = 1;
        Ls("VSPB open\n");
        dsb();
        return rc;
    }
}
__attribute__((noinline))
static int vspb_close_hook(void *self, unsigned a1, unsigned a2, unsigned a3)
{
    vspb_fn3 real = g_real_close_main;
    if (inst_vptr(self) == g_vspb_4k_vptr && g_real_close_4k) real = g_real_close_4k;
    Ls("VSPB close\n");
    if (fb_lock()) { pb_box_hide(); fb_unlock(); }
    g_in_still_pb = 0;
    g_focus_valid = 0;
    dsb();
    return real(self, a1, a2, a3);
}
__attribute__((noinline))
static int vspb_exit_hook(void *self)
{
    vspb_fn1 real = g_real_exit_main;
    if (inst_vptr(self) == g_vspb_4k_vptr && g_real_exit_4k) real = g_real_exit_4k;
    if (fb_lock()) { pb_box_hide(); fb_unlock(); }
    g_in_still_pb = 0;
    g_focus_valid = 0;
    dsb();
    return real(self);
}
__attribute__((noinline))
static void *vspb_dtor1_hook(void *self)
{
    if (fb_lock()) { pb_box_hide(); fb_unlock(); }
    g_in_still_pb = 0;
    g_focus_valid = 0;
    dsb();
    return g_real_dtor1(self);
}
__attribute__((noinline))
static void *vspb_dtor2_hook(void *self)
{
    if (fb_lock()) { pb_box_hide(); fb_unlock(); }
    g_in_still_pb = 0;
    g_focus_valid = 0;
    dsb();
    return g_real_dtor2(self);
}

/* ---------------- 绘制节拍 ---------------- */
static void event_show(void)
{
    if (!g_enabled) {
        if (g_box_active && fb_lock()) { pb_box_hide(); g_hide_cnt++; fb_unlock(); }
        return;
    }
    if (!g_in_still_pb || !g_focus_valid) {
        if (g_box_active && fb_lock()) { pb_box_hide(); g_hide_cnt++; fb_unlock(); }
        return;
    }
    if (st_caution() || st_menu()) { pb_box_suppress(); return; }
    if (!allow_stamp()) return;
    if (fb_lock()) {
        pb_box_show(g_osd_cx, g_osd_cy, PB_HALF, PB_HALF);
        if (g_box_active) g_shown++;
        fb_unlock();
    }
}

/* 统一 worker 节拍入口（留待上层 worker 周期调用；本插件不自建线程） */
__attribute__((visibility("default")))
void m3_pbfocus_tick(void)
{
    poll_cfg();
    if (!g_pb_installed) return;
    event_show();
}

__attribute__((visibility("default")))
int m3_pbfocus_marker(void) { return 0x4d330202; }

/* ---------------- 安装：先全部只读校验，后一次写入 ---------------- */

/* GOT 槽现值校验：= 期望 real（|1 容忍）或未解析 PLT 桩 */
static int got_val_ok(unsigned cur, unsigned mpr_real_off)
{
    unsigned want = (g_mpr + mpr_real_off) & ~1u;
    if ((cur & ~1u) == want) return 1;
    if (cur >= g_obj + LIBOBJ_PLT_LO && cur < g_obj + LIBOBJ_PLT_HI) return 1;
    return 0;
}
/* vtable 槽现值校验：= 期望 real（|1 容忍），不允许 PLT */
static int slot_val_ok(unsigned cur, unsigned vu2_real_off)
{
    return ((cur & ~1u) == ((g_vu2 + vu2_real_off) & ~1u));
}

__attribute__((constructor)) static void ctor(void)
{
    unsigned i;
    unsigned core_ptr, core_vptr, vt_base;
    unsigned *vt_copy;
    int fea_ok = 0;

    ensure_log();
    Ls("m3_pbfocus: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }

    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    g_mpr = find_base("libmpr.so");
    if (!g_obj || !g_vu2 || !g_mpr) { Ls("M3_PB_NO_MOD\n"); return; }
    parse_maps();
    Lkh("obj", g_obj); Lkh("vu2", g_vu2); Lkh("mpr", g_mpr); Lnl();

    poll_cfg();
    Lkv("enabled", g_enabled);

    /* ---- 只读校验 1：FeaCore 实例与 vptr（B 级语义，严格校验） ---- */
    core_ptr = rd(g_mpr + MPR_FEACORE_INST_OFF);      /* 单解引用 */
    Lkh("feacore", core_ptr);
    if (core_ptr && in_seg(core_ptr, 4u)) {
        core_vptr = rd(core_ptr);
        Lkh("corevptr", core_vptr);
        if (core_vptr == g_mpr + MPR_FEACORE_VPTR) {
            vt_base = g_mpr + MPR_FEACORE_VT_BASE;
            if (in_seg(vt_base, FEACORE_VT_COPY_WORDS * 4u)) {
                fea_ok = 1;
            } else {
                Ls("M3_PB_VT_UNREADABLE\n");
            }
        } else {
            Ls("M3_PB_VPTR_MISMATCH\n");
        }
    } else {
        Ls("M3_PB_NO_CORE\n");
    }

    /* ---- 只读校验 2：libObj GOT 槽（PlayStillSingle / EnterStillPb / ExitStillPb） ---- */
    {
        unsigned ps = g_obj + LIBOBJ_PLAY_SINGLE_GOT;
        unsigned en = g_obj + LIBOBJ_ENTER_PB_GOT;
        unsigned ex = g_obj + LIBOBJ_EXIT_PB_GOT;
        if (!in_seg(ps, 4u) || !in_w(ps, 4u)) { Ls("M3_PB_BAD_GOT_PS\n"); ps = 0; }
        else if (!got_val_ok(rd(ps), MPR_PLAY_SINGLE_REAL)) {
            Lkh("M3_PB_GOT_PS_MISMATCH", rd(ps)); ps = 0;
        }
        if (!in_seg(en, 4u) || !in_w(en, 4u)) { Ls("M3_PB_BAD_GOT_EN\n"); en = 0; }
        else if (!got_val_ok(rd(en), MPR_ENTER_PB_REAL)) {
            Lkh("M3_PB_GOT_EN_MISMATCH", rd(en)); en = 0;
        }
        if (!in_seg(ex, 4u) || !in_w(ex, 4u)) { Ls("M3_PB_BAD_GOT_EX\n"); ex = 0; }
        else if (!got_val_ok(rd(ex), MPR_EXIT_PB_REAL)) {
            Lkh("M3_PB_GOT_EX_MISMATCH", rd(ex)); ex = 0;
        }

        /* ---- 只读校验 3：ViewSinglePb vtable 槽（主表 5 槽 + 4K 表 3 槽） ---- */
        {
            struct { unsigned slot, real; int kind; } v[8];
            int n = 0;
            unsigned s_dtor1 = g_vu2 + VU2_VSPB_S_DTOR1, s_dtor2 = g_vu2 + VU2_VSPB_S_DTOR2;
            unsigned s_open = g_vu2 + VU2_VSPB_S_OPEN, s_close = g_vu2 + VU2_VSPB_S_CLOSE;
            unsigned s_exit = g_vu2 + VU2_VSPB_S_EXIT;
            unsigned s4_open = g_vu2 + VU2_VSPB4K_S_OPEN, s4_close = g_vu2 + VU2_VSPB4K_S_CLOSE;
            unsigned s4_exit = g_vu2 + VU2_VSPB4K_S_EXIT;
            unsigned ok_mask = 0;   /* bit0..7 对应 v[] */

            v[n].slot = s_dtor1; v[n].real = VU2_VSPB_DTOR1_REAL; v[n].kind = 0; n++;
            v[n].slot = s_dtor2; v[n].real = VU2_VSPB_DTOR2_REAL; v[n].kind = 1; n++;
            v[n].slot = s_open; v[n].real = VU2_VSPB_OPEN_REAL; v[n].kind = 2; n++;
            v[n].slot = s_close; v[n].real = VU2_VSPB_CLOSE_REAL; v[n].kind = 3; n++;
            v[n].slot = s_exit; v[n].real = VU2_VSPB_EXIT_REAL; v[n].kind = 4; n++;
            v[n].slot = s4_open; v[n].real = VU2_VSPB4K_OPEN_REAL; v[n].kind = 5; n++;
            v[n].slot = s4_close; v[n].real = VU2_VSPB4K_CLOSE_REAL; v[n].kind = 6; n++;
            v[n].slot = s4_exit; v[n].real = VU2_VSPB4K_EXIT_REAL; v[n].kind = 7;

            for (i = 0; i < (unsigned)n; i++) {
                if (!in_seg(v[i].slot, 4u) || !in_w(v[i].slot, 4u)) {
                    Lkv("slot unmap kind", (unsigned)v[i].kind); Lnl();
                    continue;
                }
                if (!slot_val_ok(rd(v[i].slot), v[i].real)) {
                    Ls("slot mismatch kind="); Ld2((unsigned)v[i].kind);
                    Lkh(" cur", rd(v[i].slot)); Lnl();
                    continue;
                }
                ok_mask |= (1u << v[i].kind);
            }

            /* ---- 一次写入（dsb 之间） ---- */
            dsb();
            if (fea_ok) {
                static unsigned fea_vt[16] __attribute__((aligned(8)));
                vt_copy = fea_vt;
                for (i = 0; i < FEACORE_VT_COPY_WORDS; i++)
                    vt_copy[i] = rd(g_mpr + MPR_FEACORE_VT_BASE + i * 4u);
                g_real_send_cb = (feacore_send_cb_fn)(g_mpr + MPR_FEACORE_SENDCB_REAL);
                vt_copy[2u + FEACORE_VT_SLOT_SENDCB] = (unsigned)&feacore_send_cb_hook;
                mprotect_rw((core_ptr & ~0xFFFu), 0x2000u, 3);
                *(volatile unsigned *)core_ptr = (unsigned)&vt_copy[2];
                dsb();
                Ls("hook feacore ok\n");
            }

            if (ps) {
                g_real_play_single = (play_still_single_fn)(g_mpr + MPR_PLAY_SINGLE_REAL);
                mprotect_rw((ps & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)ps = (unsigned)&play_still_single_hook;
                Ls("hook play_single ok\n");
            }
            if (en) {
                g_real_enter_pb = (enter_pb_fn)(g_mpr + MPR_ENTER_PB_REAL);
                mprotect_rw((en & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)en = (unsigned)&enter_pb_hook;
                Ls("hook enter_pb ok\n");
            }
            if (ex) {
                g_real_exit_pb = (exit_pb_fn)(g_mpr + MPR_EXIT_PB_REAL);
                mprotect_rw((ex & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)ex = (unsigned)&exit_pb_hook;
                Ls("hook exit_pb ok\n");
            }

            g_vspb_main_vptr = g_vu2 + VU2_VSPB_VPTR;
            g_vspb_4k_vptr = g_vu2 + VU2_VSPB4K_VPTR;

            if (ok_mask & (1u << 0)) {
                g_real_dtor1 = (vspb_dtor_fn)(g_vu2 + VU2_VSPB_DTOR1_REAL);
                mprotect_rw((s_dtor1 & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s_dtor1 = (unsigned)&vspb_dtor1_hook;
            }
            if (ok_mask & (1u << 1)) {
                g_real_dtor2 = (vspb_dtor_fn)(g_vu2 + VU2_VSPB_DTOR2_REAL);
                mprotect_rw((s_dtor2 & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s_dtor2 = (unsigned)&vspb_dtor2_hook;
            }
            if (ok_mask & (1u << 2)) {
                g_real_open_main = (vspb_fn3)(g_vu2 + VU2_VSPB_OPEN_REAL);
                mprotect_rw((s_open & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s_open = (unsigned)&vspb_open_hook;
            }
            if (ok_mask & (1u << 3)) {
                g_real_close_main = (vspb_fn3)(g_vu2 + VU2_VSPB_CLOSE_REAL);
                mprotect_rw((s_close & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s_close = (unsigned)&vspb_close_hook;
            }
            if (ok_mask & (1u << 4)) {
                g_real_exit_main = (vspb_fn1)(g_vu2 + VU2_VSPB_EXIT_REAL);
                mprotect_rw((s_exit & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s_exit = (unsigned)&vspb_exit_hook;
            }
            if (ok_mask & (1u << 5)) {
                g_real_open_4k = (vspb_fn3)(g_vu2 + VU2_VSPB4K_OPEN_REAL);
                mprotect_rw((s4_open & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s4_open = (unsigned)&vspb_open_hook;
            }
            if (ok_mask & (1u << 6)) {
                g_real_close_4k = (vspb_fn3)(g_vu2 + VU2_VSPB4K_CLOSE_REAL);
                mprotect_rw((s4_close & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s4_close = (unsigned)&vspb_close_hook;
            }
            if (ok_mask & (1u << 7)) {
                g_real_exit_4k = (vspb_fn1)(g_vu2 + VU2_VSPB4K_EXIT_REAL);
                mprotect_rw((s4_exit & ~0xFFFu), 0x1000u, 3);
                *(volatile unsigned *)s4_exit = (unsigned)&vspb_exit_hook;
            }
            Lkh("vspb ok_mask", ok_mask);
            dsb();
        }
    }

    /* ---- EXIF ring 描述符（安装期一次初始化） ---- */
    for (i = 0u; i < EXIF_RING_SLOTS; i++) {
        g_exif_areas[i].virt_addr = (unsigned)g_exif_ring[i];
        g_exif_areas[i].size = EXIF_BUF_SIZE;
        g_exif_areas[i].rsv0 = 0u;
        g_exif_areas[i].rsv1 = 0u;
    }

    fb_open();   /* 失败只降级为"不画框" */

    g_pb_installed = 1;
    dsb();
    Ls("m3_pbfocus: installed\n");
}
