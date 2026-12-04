/* m3_sfx13.c - 自定义快门音（完整版）：4 模式 + 3 档音量 + 试听 + 选曲
 *
 * 在 m3_sfx12（ADF 数据流播放，libBizFw 与 A7R3 同版本）基础上扩展：
 *   - 模式（m3cfg2 byte5）：0=关闭 1=机械快门启用 2=电子快门启用 3=均启用
 *     判定逻辑 sfx_should_trigger() 移植自 a7r3_shutter_sfx.c；
 *     「是否电子快门」默认按静音快门=开（docs/26 已验证配置），
 *     可用 /tmp/jiritsu/eshut.txt（'1'=电子/'0'=机械）覆盖，待 M3 Backup_read
 *     静音拍摄参数定位后替换为直读（见 docs/34 §6.2）。
 *   - 音量（m3cfg2 byte6）：0=低 1=中 2=高 → AdfCh::SysSetVolume {2,5,7}
 *     （A7R3 g_vol_bytes 同值；变化时热更新，不重启播放通道）。
 *   - 试听：/tmp/jiritsu/sfx_cmd.txt = 'P' → 立即播放当前音效一次（菜单"试听"行写入）。
 *   - 选曲：/tmp/jiritsu/sounds/cur.txt（"builtin" = 内置合成测试音）。
 *     2026-11-30 SD 导入：cur.txt 令牌支持 SD 卡条目 "sd:<盘符>:<文件名>"
 *     （m3_tab7d 选曲写入；文件位于 SD 卡 <盘符>:\SHUTTER_SFX\<文件名>），
 *     播放时经 libInfraFsys pf2/TNtfs 只读取出 → WAV 走机内编码 / ADF 直通，
 *     复用既有 ADF 管线。SD 读取失败安全回退 custom_shutter.adf（fail-closed）。
 *
 * 触发点（v2.2-rollback，用户交付行为 = burst 改造前语义）：
 *   MprIf::SetExifInfo GOT 槽（libObj+0x126b4f4）懒挂载 + **1.5s 簇内去重**
 *   （docs/26:99 同一张照片 EXIF 回调成簇；真机验证"每次拍照只响一声"）。
 *
 *   【burst 实验路（0x1003 消息钩）已编译期禁用，见 SFX_BURST_EXPERIMENTAL】
 *   禁用原因：v2.1 真机"注入就一直响（22 声/秒循环）"——判据 B（id==0x1003 +
 *   GetParam(0x1003,0x29) 子消息存在）在 UI/系统常规流量大量存在，0x1003 在
 *   A7M3 并非快门专用消息（与 A7R3 语义可能不同），45ms 闸被高频流量打满成循环发声。
 *   恢复条件：先做**只读 MSGHIT 密度测绘**（只打日志不发声）分出 0x1003 的真实快门
 *   子集（真 LR 窗 / 真 id / 真子参数组合），判据收敛后逐项放开；判据 B 禁止单独启用。
 * ADF 格式：每 32 字节一块 = [lo][31 个 int8 样本]，24000Hz 单声道。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_cfg.h"
#include "m3_gate.h"     /* 安全件三件套：M3_OFF 门禁 + boot_guard 自熔断（docs/40 §5） */
#include "m3_wav2adf.h"   /* SD 卡 WAV 机内编码（参考仓库 encode_wav_to_adf 移植） */

#define WAV_RAW_CAP      262144u

#define BIZ_ADF_CTOR     0x0003a9d0u
#define BIZ_ADF_DTOR     0x0003a398u
#define BIZ_ADF_SETTABLE 0x0003b29cu
#define BIZ_ADF_SETPATH  0x0003b3f4u
#define BIZ_ADF_REQUEST  0x0003b508u
#define BIZ_ADF_SETVOL   0x0003b62cu

#define BIZ_DMM_CTOR     0x00035ba8u
#define BIZ_DMM_DTOR     0x00035b54u
#define BIZ_DMM_ALLOC    0x00035c18u
#define BIZ_DMM_OPEN     0x00035f30u
#define BIZ_DMM_CLOSE    0x00036038u
#define BIZ_DMM_FREE     0x00036130u

#define BIZ_PHYC_CTOR    0x0003179cu
#define BIZ_PHYC_GETLOG  0x000315f4u
#define BIZ_PHYC_DTOR    0x00031714u

#define ADF_UNIT_ID      0x2bu
#define APP_UNIT_TYPE    0x00070817u
#define CUSTOM_KIND_ID   19u
#define TEXT_GOT         0x8e5ae8u
#define SFX_CMD_PATH     "/tmp/jiritsu/sfx_cmd.txt"
#define ESHUT_PATH       "/tmp/jiritsu/eshut.txt"

/* ---- SD 卡 SHUTTER_SFX/ 只读取出（libInfraFsys，A7M3 4.04 实测偏移 docs/29 §3.1） ----
 * pf2 族（FAT32/exFAT 通用入口）+ TNtfs 族兜底（exFAT，m3_shutprobe 真机实证）。
 * 参考 a7r3_shutter_sfx.c: load_sd_sound_into_adf / acquire_drive。 */
#define FSYS_GET_DRV       0x00016b51u   /* fsys_GetDriveInfoFromPath */
#define FSYS_GET_MUTEX     0x00016a71u   /* fsys_GetDeviceMutexId */
#define FSYS_UNLOCK_DEV    0x00024dfdu   /* fsysDep_UnlockDevice */
#define FSYS_SET_CONTEXT   0x00024f11u   /* fsysDep_SetContext */
#define FSYS_PF2_FOPEN     0x0002ca7du
#define FSYS_PF2_FREAD     0x0002cb29u
#define FSYS_PF2_FCLOSE    0x0002c8f1u
#define FSYS_TNTFS_FOPEN   0x0002a1d1u   /* fsysDepTNtfs_fopen(r0 忽略,path,mode) */
#define FSYS_TNTFS_FREAD   0x0002a9d1u   /* fsysDepTNtfs_fread(fp,buf,len) */
#define FSYS_TNTFS_FCLOSE  0x0002a221u

/* ---- 连拍每帧快门声：ObjMsg 0x1003 消息钩常量（docs/15a/40 §2d） ---- *
 * ====== SFX_BURST_EXPERIMENTAL：burst 实验路总开关（编译期） ======
 * 0 = v2.2-rollback 交付态：仅 SetExifInfo 触发 + 1.5s 簇内去重（旧"正常"行为）。
 *     msg 路/判据 A/B 全部编译期裁除，GOT 槽一个都不碰。
 * 1 = 实验态：0x1003 消息钩 + 判据 A/B + MSGHIT/WINHIT 诊断（仅限实验，
 *     不得交付用户——v2.1 真机回滚教训：判据 B 超触发 22 声/秒循环）。
 * 恢复条件：只读 MSGHIT 密度测绘定出 0x1003 的真实快门子集后，先单独放开
 * 判据 A（真窗），判据 B 禁止单独启用。 */
#define SFX_BURST_EXPERIMENTAL 0

#define MSG_GETID_GOT    0x0126cb40u  /* MWF::ObjMsg::GetMessageId() const GOT（docs/15a:196） */
#define GETPARAM_GOT     0x0126bf44u  /* GetParam(unsigned int,Param::Type) GOT（docs/15a:198） */
#define PLT_LO           0x000ffc24u  /* libObj .plt 起（PLT0 = 懒绑定槽初始值） */
#define PLT_HI           0x00107a0cu  /* .plt 止（+0x7de8，work-scripts/bmp_create_deps.py） */
#define RECCNT_LO        0x009b792cu  /* ObjStillRecorder::ParseRecCntInfoPinCommand 入口 */
#define RECCNT_HI        0x009b8878u  /* 入口+0xF4C；LR 过滤窗口（docs/15a:310） */
#define MSGID_SHUTTER    0x1003u      /* 快门计数消息 id（A7R3 同值，docs/34:334） */
#define PARAM_SUB_29     0x29u        /* 子参数类型（A7R3 过滤条件，docs/34:335） */
#define BURST_MIN_GAP_MS 45           /* ZVP_SHUTTER_BURST_MIN_GAP_MS（zvp_sound.h:108） */
#define EXIF_FALLBACK_MS 1500         /* exif 兜底（仅 msg 路从未命中时）簇内去重窗 */
#define MSGHIT_LOG_MAX   50u          /* 诊断：0x1003 命中 LR 分布只打前 50 条 */
#define WINHIT_LOG_MAX   50u          /* 诊断：窗内调用 id 分布只打前 50 条 */
#define DIAG_PATH        "/tmp/jiritsu/sfx_diag.txt"  /* '1' = 诊断日志不限量 */
/* TODO(菜单配合，需 m3_tab7d 侧实现——本插件不动 m3_tab7d.c)：
 * 如需把 BURST_MIN_GAP_MS / EXIF_FALLBACK_MS 做成可调项，需 m3cfg2 增字段 +
 * 第 7 类菜单加设置行；当前用编译期常量即可（45ms 覆盖 ≤20fps 全部连拍）。 */

struct dmm_alc_unit {
    unsigned short flag;
    short ret_code;
    unsigned short unit_handle;
    unsigned short rsv0;
    unsigned int phy_addr_hi;
    unsigned int rsv1;
    unsigned int phy_addr;
    unsigned int size;
};

typedef void (*adf_ctor_fn)(void *, unsigned short);
typedef void (*adf_dtor_fn)(void *);
typedef int (*adf_set_table_fn)(void *, unsigned int, unsigned short, unsigned int, unsigned int, unsigned char, unsigned char, unsigned char);
typedef int (*adf_set_path_fn)(void *, unsigned char);
typedef int (*adf_request_fn)(void *, unsigned char, unsigned char, unsigned char, unsigned int);
typedef int (*adf_set_vol_fn)(void *, unsigned char, unsigned char);
typedef void (*dmm_ctor_fn)(void *, unsigned short);
typedef void (*dmm_dtor_fn)(void *);
typedef int (*dmm_alloc_fn)(void *, void *, unsigned int, unsigned short, unsigned int);
typedef int (*dmm_open_fn)(void *, void *, unsigned short, unsigned short, unsigned int);
typedef int (*dmm_close_fn)(void *, void *, unsigned short);
typedef int (*dmm_free_fn)(void *, void *, unsigned short, unsigned short);
typedef void (*phyc_ctor_fn)(void *, unsigned int, unsigned int, int, unsigned int);
typedef void *(*phyc_getlog_fn)(void *);
typedef void (*phyc_dtor_fn)(void *);

/* libInfraFsys（SD 取出，docs/29 §3.1 偏移，值含 Thumb 位） */
typedef int (*fsys_get_drv_fn)(const char *, void **);
typedef int (*fsys_mutex_fn)(void *);
typedef void (*fsys_unlock_fn)(int);
typedef int (*fsys_set_ctx_fn)(void *);
typedef void *(*pf2_fopen_fn)(const char *, const char *);
typedef unsigned int (*pf2_fread_fn)(void *, unsigned int, unsigned int, void *);
typedef int (*pf2_fclose_fn)(void *);
typedef void *(*tn_fopen_fn)(unsigned int, const char *, const char *);
typedef int (*tn_fread_fn)(void *, void *, int);
typedef int (*tn_fclose_fn)(void *);

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_vu2 = 0, g_biz = 0;

static adf_ctor_fn f_adf_ctor; static adf_dtor_fn f_adf_dtor;
static adf_set_table_fn f_adf_settable; static adf_set_path_fn f_adf_setpath;
static adf_request_fn f_adf_request; static adf_set_vol_fn f_adf_setvol;
static dmm_ctor_fn f_dmm_ctor; static dmm_dtor_fn f_dmm_dtor;
static dmm_alloc_fn f_dmm_alloc; static dmm_open_fn f_dmm_open;
static dmm_close_fn f_dmm_close; static dmm_free_fn f_dmm_free;
static phyc_ctor_fn f_phyc_ctor; static phyc_getlog_fn f_phyc_getlog; static phyc_dtor_fn f_phyc_dtor;

static unsigned int g_dmm_handle = 0, g_phy = 0, g_size = 0;
static void *g_va = 0;
static unsigned int g_enc_len = 0;
/* v2.12: 换曲热重载状态（菜单改 cur.txt 后下一次发声自动重载 ADF） */
static unsigned int g_cap = 0;          /* ADF 数据区容量 */
static char g_cur_tok[56];              /* 当前曲目令牌快照 */
static int g_cur_known = 0;
static unsigned char g_adf_ch[0x40] __attribute__((aligned(16)));
static int g_ready = 0;
static volatile unsigned int g_plays = 0, g_text_calls = 0;
static int (*g_orig_exif)(unsigned int, unsigned int) = 0;
static volatile int g_hooked = 0;
static volatile unsigned int g_slot_addr = 0;
static volatile unsigned int g_shots = 0;
static volatile unsigned int g_shot_gen = 0, g_ui_seen = 0, g_mode_skip = 0;
static void (*g_real_st)(void *, unsigned) = 0;

static unsigned int g_fsys = 0;   /* libInfraFsys 基址（懒解析，SD 选曲才需要） */
static int g_fsys_tried = 0;

static volatile int g_play_busy = 0;
/* v2.2-rollback：1.5s 簇内去重基准（burst 改造前的唯一去重，真机"正常"行为） */
static volatile long g_last_play_ms = 0;
/* v2.13: 快门去重按"事件参数"而非死等 1.5s —— 同参数回调=同一张照片的簇 */
static volatile unsigned int g_exif_a_last = 0, g_exif_b_last = 0;
static volatile int g_exif_have_last = 0;
static volatile unsigned int g_play_retry = 0;
/* v2.15: LAT 探针（opt-in）——找 M3 的曝光起点消息 */
#define LATPROBE_PATH    "/tmp/jiritsu/latprobe.txt"
#define LAT_SEND_OFF     0x0126c0d8u   /* MWF::ObjPin::Send GOT */
#define LAT_MSGID_OFF    0x0126cb40u   /* MWF::ObjMsg::GetMessageId GOT */
static volatile unsigned int g_lat_on = 0, g_lat_hooked = 0, g_lat_logged = 0;
static int (*g_lat_send_orig)(void *, unsigned, void *) = 0;
static unsigned (*g_lat_msgid)(void *) = 0;
/* 探针2：接收侧 GetMessageId 钩 */
static unsigned (*g_lat_gm_orig)(void *) = 0;
static volatile unsigned int g_lat_gm_hooked = 0, g_lat_gm_logged = 0;

#if SFX_BURST_EXPERIMENTAL
/* ---- burst 去重状态机（ZV-E10 zvp_sound.c:1784-1851 移植，两处简化）----
 * 简化 1：原版三元组(seq/member/ordinal)去重键取自 OSAL 曝光包；A7M3 的
 *   ObjMsg 0x1003 路径在钩内取三元组需再调 GetParam（重入风险），改用
 *   "45ms 最小间隔"单调时钟去重（BURST_MIN_GAP_MS）替代三元组。
 * 简化 2：原版"按键后 75ms 首曝抑制"改为与 SetExifInfo 兜底路径互斥：
 *   两路共用 45ms 发声闸（同帧先后触发只响一次）；exif 兜底在 msg 路
 *   命中过一次后永久静默（绝不并存出声，v2.1 真机回归修正）。
 * 无锁 CAS（ldrex/strex）：两个钩点可能来自不同固件线程。
 * 断电可回滚：全部为 RAM 内状态，不写 flash。 */
static volatile int g_bt_lock = 0;
static volatile long g_bt_last_ms = 0;      /* 上次发声时刻（两路共用 45ms 闸） */
static volatile long g_bt_last_msg_ms = 0;  /* 上次 0x1003 路发声（诊断 d 值） */
static volatile long g_bt_last_exif_ms = 0; /* 上次 exif 兜底发声（簇内去重） */
static volatile unsigned int g_bt_fire = 0, g_bt_dup = 0, g_bt_msg = 0, g_bt_exif = 0;

/* ---- 路径 1 钩点状态 ---- */
static volatile unsigned int g_msgid_state = 0;  /* 0=待挂 1=已挂 2=身份校验失败(放弃) */
static volatile unsigned int g_msgid_slot = 0;
static unsigned int (*g_orig_getid)(void *) = 0;
/* GetParam(self,id,type) 只读调用（判据 B 用，不挂钩；身份校验后才可调用） */
static void *(*g_orig_getprm)(void *, unsigned int, unsigned int) = 0;
static volatile unsigned int g_prm_state = 0;    /* 0=未解析 1=可用 2=身份校验失败 */
static volatile unsigned int g_id_all = 0, g_id_win = 0, g_id_shutter = 0;
static volatile unsigned int g_hit_a = 0, g_hit_b = 0;   /* 判据 A/B 触发计数 */
static volatile unsigned int g_msghit_log = 0, g_winhit_log = 0;  /* 诊断条数 */
static volatile unsigned int g_diag = 0;         /* /tmp/jiritsu/sfx_diag.txt='1' 解限量 */
static volatile long g_diag_ms = 0;
static volatile int g_hook_lock = 0;
static volatile unsigned int g_msgid_log_once = 0;
static volatile long g_cfg_ms = 0;
#endif /* SFX_BURST_EXPERIMENTAL */

/* 配置状态（由 cfg_refresh 轮询更新） */
static volatile unsigned int g_sfx_mode = 0;   /* 0..3 */
static volatile unsigned int g_vol_level = 1;  /* 0..2 */
static volatile int g_applied_vol = -1;
static const unsigned char g_vol_bytes[3] = { 2u, 5u, 7u };

struct m3_timespec { long sec; long nsec; };
static long now_ms(void)
{
    struct m3_timespec ts;
    ts.sec = 0; ts.nsec = 0;
    m3_syscall2(263 /*clock_gettime*/, 1 /*CLOCK_MONOTONIC*/, (long)&ts);
    return ts.sec * 1000 + ts.nsec / 1000000;
}

/* ldrex/strex CAS：1=拿到锁。手写内联汇编而非 __sync builtin，
 * 保证 -nostdlib 下 UND 只有 __aeabi_*（ELF 冒烟红线）。 */
static int cas_try(volatile int *p)
{
    int old, tmp, one = 1;
    __asm__ volatile(
        "1: ldrex  %0, [%2]\n"
        "   cmp    %0, #0\n"
        "   bne    2f\n"
        "   strex  %1, %3, [%2]\n"
        "   cmp    %1, #0\n"
        "   bne    1b\n"
        "2:\n"
        : "=&r"(old), "=&r"(tmp)
        : "r"(p), "r"(one)
        : "cc", "memory");
    return old == 0;
}
static void cas_release(volatile int *p)
{
    __asm__ volatile("dmb" ::: "memory");
    *p = 0;
}

#if SFX_BURST_EXPERIMENTAL
/* 45ms 最小间隔发声闸（= ZV-E10 zvp_sound.c:1836 gap_ok；两路共用，
 * 同帧 msg/exif 先后触发只放行第一个）。*dout = 距上次发声间隔（首发 0）。 */
static int burst_gate(long now, long *dout)
{
    long last, d;
    if (!cas_try(&g_bt_lock)) { if (dout) *dout = -1; return 0; }
    last = g_bt_last_ms;
    d = (last != 0) ? (now - last) : 0;
    if (dout) *dout = d;
    if (last != 0 && d < (long)BURST_MIN_GAP_MS) {
        g_bt_dup++;
        cas_release(&g_bt_lock);
        return 0;
    }
    g_bt_last_ms = now;
    g_bt_fire++;
    cas_release(&g_bt_lock);
    return 1;
}
#endif /* SFX_BURST_EXPERIMENTAL */

static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7sfx13.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void memzero(void *p, unsigned n) { unsigned char *b = (unsigned char *)p; for (unsigned i = 0; i < n; i++) b[i] = 0; }

/* ---------------- 配置与模式判定（移植自 a7r3_shutter_sfx.c） ---------------- */
static void cfg_refresh(void)
{
    struct m3_cfg c;
    (void)m3_cfg_load(&c);   /* 无配置时 c=默认值，同样应用（保持与菜单侧一致） */
    g_sfx_mode = c.b[M3_CFGIDX_SFXMODE] & 3u;
    if (c.b[M3_CFGIDX_VOL] <= 2u) g_vol_level = c.b[M3_CFGIDX_VOL];
}

/* 电子（静音）快门状态：默认 1（docs/26 已验证"静音快门=开"配置）；
 * /tmp/jiritsu/eshut.txt '1'/'0' 可覆盖（待 M3 静音拍摄 Backup 参数定位后直读） */
static int is_eshutter(void)
{
    char b = 0;
    int fd = m3_open(ESHUT_PATH, M3_O_RDONLY);
    if (fd >= 0) { m3_read(fd, &b, 1); m3_close(fd); }
    if (b == '0') return 0;
    return 1;
}

static int sfx_should_trigger(unsigned int mode, int is_eshut)
{
    if (mode == 1u) return is_eshut ? 0 : 1;   /* 机械快门启用 */
    if (mode == 2u) return is_eshut ? 1 : 0;   /* 电子快门启用 */
    if (mode == 3u) return 1;                  /* 均启用 */
    return 0;                                  /* 关闭 */
}

/* ---------------- ADF 合成/装载 ---------------- */
static unsigned gen_click(unsigned char *out, unsigned cap)
{
    static short pcm[2048];
    unsigned n = 1440u;   /* 60ms @ 24000Hz */
    if (n > 2048u) n = 2048u;
    unsigned seed = 0x12345u;
    for (unsigned i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        int noise = (int)((seed >> 16) & 0x7ff) - 0x400;
        int amp = (int)(n - i);
        int v = (noise * amp) / (int)n;
        if (i < 60u) v = (int)((seed >> 20) & 0x7ff) - 0x400;
        pcm[i] = (short)v;
    }
    unsigned blk = (n + 30u) / 31u;
    if ((blk << 5) > cap) { blk = cap >> 5; }
    memzero(out, blk << 5);
    for (unsigned b = 0; b < blk; b++) {
        unsigned char *dst = out + (b << 5);
        int peak = 0;
        for (unsigned i = 0; i < 31u; i++) {
            unsigned idx = b * 31u + i;
            int v = (idx < n) ? pcm[idx] : 0;
            int a = v < 0 ? -v : v;
            if (a > peak) peak = a;
        }
        unsigned lo = 0;
        while (lo < 8u && peak > (127 << lo)) lo++;
        dst[0] = (unsigned char)lo;
        for (unsigned i = 0; i < 31u; i++) {
            unsigned idx = b * 31u + i;
            int v = (idx < n) ? pcm[idx] : 0;
            int q = (lo > 0) ? ((v >= 0) ? ((v + (1 << (lo - 1))) >> lo) : ((v - (1 << (lo - 1))) >> lo)) : v;
            if (q > 127) q = 127;
            if (q < -127) q = -127;
            dst[1u + i] = (unsigned char)(signed char)q;
        }
    }
    return blk << 5;
}

/* ---------------- SD 卡文件取出（只读，fail-closed） ----------------
 * 令牌 "sd:<盘符>:<文件名>" → 读 <盘符>:\SHUTTER_SFX\<文件名> 原始字节到 buf。
 * 参考 a7r3: load_sd_sound_into_adf（pf2 优先，exFAT TNtfs 兜底）+ acquire_drive
 * 安全语义（设备互斥锁 + 状态指针检查 + /dev/nflash 跳过）。任何一步失败返回 0，
 * 调用方回退 custom_shutter.adf。 */
static int sd_fsys_ok(void)
{
    if (g_fsys) return 1;
    if (g_fsys_tried) return 0;
    g_fsys_tried = 1;
    g_fsys = find_base("libInfraFsys.so");
    Lkh("fsys", g_fsys); Lnl();
    return g_fsys != 0u;
}

static unsigned long sd_read_file(char drive, const char *fname, unsigned char *buf, unsigned long cap)
{
    char root[4], path[80];
    void *drv = 0;
    int rc, mutex_id, got = 0;
    unsigned long total = 0;
    unsigned k = 0;
    if (!sd_fsys_ok()) return 0;
    if (drive < 'A' || drive > 'Z') return 0;
    root[0] = drive; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    rc = ((fsys_get_drv_fn)(g_fsys + FSYS_GET_DRV))(root, &drv);
    if (rc != 0 || !drv) { Ls("SD no drv\n"); return 0; }
    if (!in_seg((unsigned int)drv, 0x1400u)) { Ls("SD drv unmap\n"); return 0; }
    /* /dev/nflash = 内置 flash，跳过（acquire_drive 同款） */
    if (in_seg((unsigned int)drv + 0x954u, 12u)) {
        const char *dev = (const char *)drv + 0x954;
        static const char nf[] = "/dev/nflash";
        int i, hit = 1;
        for (i = 0; i < 11; i++) if (dev[i] != nf[i]) { hit = 0; break; }
        if (hit) { Ls("SD skip nflash\n"); return 0; }
    }
    mutex_id = ((fsys_mutex_fn)(g_fsys + FSYS_GET_MUTEX))((char *)drv + 0x954);
    /* 状态指针检查（A7R3 布局 0x135c，M3 未反证；指针可读且错误位 → 拒绝） */
    if (in_seg((unsigned int)drv + 0x135cu, 4u)) {
        unsigned int sp = *(unsigned int *)((char *)drv + 0x135c);
        if (sp && in_seg(sp, 4u) && ((*(unsigned int *)sp) & 0x140u) != 0u) {
            Lkh("SD state bad", sp); Lnl();
            ((fsys_unlock_fn)(g_fsys + FSYS_UNLOCK_DEV))(mutex_id);
            return 0;
        }
    }
    /* v2.20 修复：扫描目录为 SFX/，播放优先 SFX/；旧版 SHUTTER_SFX/ 目录作为兜底 */
    {
        static const char *const dirs[2] = { "SFX", "SHUTTER_SFX" };
        int d;
        for (d = 0; d < 2 && !got; d++) {
            const char *s = dirs[d];
            total = 0;
            k = 0;
            path[k++] = drive; path[k++] = ':'; path[k++] = '\\';
            while (*s && k < 70u) path[k++] = *s++;
            path[k++] = '\\';
            { unsigned i2 = 0; while (fname[i2] && k < 78u) path[k++] = fname[i2++]; }
            path[k] = 0;
            {
                /* pf2 族（FAT 通用）：set_ctx → fopen/fread/fclose */
                void *ctx = in_seg((unsigned int)drv + 0x250u, 4u)
                            ? *(void *const *)((const char *)drv + 0x250) : 0;
                void *fp = 0;
                if (ctx) ((fsys_set_ctx_fn)(g_fsys + FSYS_SET_CONTEXT))(ctx);
                fp = ((pf2_fopen_fn)(g_fsys + FSYS_PF2_FOPEN))(path, "r");
                if (fp) {
                    while (total < cap) {
                        unsigned int n = ((pf2_fread_fn)(g_fsys + FSYS_PF2_FREAD))(buf + total, 1u,
                                                                                  (unsigned int)(cap - total), fp);
                        if (n == 0u) break;
                        total += n;
                    }
                    ((pf2_fclose_fn)(g_fsys + FSYS_PF2_FCLOSE))(fp);
                    got = 1;
                } else {
                    /* TNtfs 族兜底（exFAT，m3_shutprobe 真机实证：t_fopen(r0 忽略)） */
                    void *tfp = ((tn_fopen_fn)(g_fsys + FSYS_TNTFS_FOPEN))(0u, path, "r");
                    if (tfp) {
                        while (total < cap) {
                            int n = ((tn_fread_fn)(g_fsys + FSYS_TNTFS_FREAD))(tfp, buf + total,
                                                                               (int)(cap - total));
                            if (n <= 0) break;
                            total += (unsigned long)n;
                        }
                        ((tn_fclose_fn)(g_fsys + FSYS_TNTFS_FCLOSE))(tfp);
                        got = 1;
                    }
                }
            }
            if (!got) total = 0;
        }
    }
    ((fsys_unlock_fn)(g_fsys + FSYS_UNLOCK_DEV))(mutex_id);
    Ls("SD read '"); Ls(path); Lkd(" n", (unsigned int)total); Lkd(" ok", (unsigned)got); Lnl();
    return total;
}

/* 读 /tmp/jiritsu/sounds/cur.txt 选曲；"builtin" → 返回 0（走 gen_click 合成内置音）。
 * 支持 .adf（原始 ADF 块直通）与 .wav（机内编码，参考仓库 encode_wav_to_adf 移植）。
 * SD 条目令牌 "sd:<盘符>:<文件名>" → SD 卡 <盘符>:\SHUTTER_SFX\ 取出后同管线。 */
static unsigned char g_wav_raw[WAV_RAW_CAP];
static unsigned load_adf(unsigned char *out, unsigned cap)
{
    char path[96];
    int fd = -1;
    long raw_total = -1;   /* >=0 = 已有数据在 g_wav_raw（SD 路径） */
    fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_RDONLY);
    if (fd >= 0) {
        char name[56];
        long n = m3_read(fd, name, 55);
        m3_close(fd);
        if (n > 0) {
            name[n] = 0;
            while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == ' ')) name[--n] = 0;
            if (n >= 7 && name[0] == 'b' && name[1] == 'u' && name[2] == 'i' &&
                name[3] == 'l' && name[4] == 't' && name[5] == 'i' && name[6] == 'n') {
                Ls("ADF builtin\n");
                return 0;
            }
            /* SD 卡令牌 "sd:<盘符>:<文件名>"（m3_tab7d 选曲写入） */
            if (n > 5 && name[0] == 's' && name[1] == 'd' && name[2] == ':' && name[4] == ':') {
                unsigned long got = sd_read_file(name[3], name + 5, g_wav_raw, WAV_RAW_CAP);
                if (got >= 64u) {
                    Ls("ADF sd cur="); Ls(name); Lnl();
                    raw_total = (long)got;
                    fd = -1;   /* 不再走本地文件 */
                } else {
                    Ls("SD load fail -> fallback\n");
                }
            }
            if (raw_total < 0 && n > 0 && n < 48) {
                unsigned k = 0;
                const char *pre = "/tmp/jiritsu/sounds/";
                while (*pre) path[k++] = *pre++;
                for (int i = 0; i < n && k < 90; i++) path[k++] = name[i];
                path[k] = 0;
                fd = m3_open(path, M3_O_RDONLY);
                if (fd >= 0) { Ls("ADF cur="); Ls(name); Lnl(); }
            }
        }
    }
    if (raw_total < 0 && fd < 0) fd = m3_open("/tmp/jiritsu/custom_shutter.adf", M3_O_RDONLY);
    if (raw_total < 0 && fd < 0) { Ls("ADF open fail\n"); return 0; }
    /* 读入暂存后判定格式 */
    {
        long total = 0; long n;
        unsigned raw_len;
        if (raw_total >= 0) {
            total = raw_total;
        } else {
            while (total < (long)WAV_RAW_CAP && (n = m3_read(fd, g_wav_raw + total, (unsigned long)(WAV_RAW_CAP - total))) > 0) total += n;
            m3_close(fd);
        }
        raw_len = (unsigned)total;
        if (raw_len < 64u) { Ls("ADF too short\n"); return 0; }
        if (g_wav_raw[0] == 'R' && g_wav_raw[1] == 'I' && g_wav_raw[2] == 'F' && g_wav_raw[3] == 'F') {
            unsigned enc = 0;
            if (m3_encode_wav_to_adf(g_wav_raw, raw_len, out, cap, &enc) != 0 || enc < 64u) {
                Ls("WAV encode fail\n");
                return 0;
            }
            Ls("ADF from WAV"); Lkd(" wav", raw_len); Lkd(" len", enc); Lnl();
            return enc;
        }
        /* ADF / 原始块直通 */
        {
            unsigned m = (raw_len > cap) ? cap : raw_len;
            unsigned i;
            for (i = 0; i < m; i++) out[i] = g_wav_raw[i];
            Ls("ADF"); Lkd(" len", m); Lnl();
            return m;
        }
    }
}

/* v2.12: 读 /tmp/jiritsu/sounds/cur.txt 令牌；返回长度（0=无文件/空） */
static int read_cur_tok(char *out, unsigned cap)
{
    long n;
    int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_RDONLY);
    out[0] = 0;
    if (fd < 0) return 0;
    n = m3_read(fd, out, (unsigned long)(cap - 1u));
    m3_close(fd);
    if (n <= 0) return 0;
    out[n] = 0;
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) out[--n] = 0;
    return (int)n;
}

static int tok_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

/* v2.12: cur.txt 变化 → 重新载入 ADF 并重注册（菜单换曲立即生效）
 * 只换数据不重建通道：沿用 g_adf_ch + g_dmm_handle，重注册长度即可。 */
static void reload_if_changed(void)
{
    char tok[56];
    unsigned char adf[0x40];
    unsigned char *buf;
    unsigned cap, len, k;
    int rc;

    if (!g_ready || !g_va) return;
    if (read_cur_tok(tok, sizeof(tok)) == 0) return;      /* 无 cur.txt：保持当前音 */
    if (g_cur_known && tok_eq(tok, g_cur_tok)) return;    /* 未变化 */

    k = 0;
    while (tok[k] && k < 55u) { g_cur_tok[k] = tok[k]; k++; }
    g_cur_tok[k] = 0;
    g_cur_known = 1;

    buf = (unsigned char *)g_va;
    cap = g_cap;
    len = load_adf(buf, cap);
    if (len < 64u) len = gen_click(buf, cap);
    if (len < 64u) { Ls("RELOAD fail\n"); return; }

    memzero(adf, sizeof(adf));
    f_adf_ctor(adf, ADF_UNIT_ID);
    rc = f_adf_settable(adf, APP_UNIT_TYPE, (unsigned short)g_dmm_handle, 0u, len,
                        (unsigned char)CUSTOM_KIND_ID, 6u, 1u);
    f_adf_dtor(adf);
    g_enc_len = len;
    Ls("RELOAD '"); Ls(g_cur_tok); Ls("' len="); Lkd("", len); Lkh(" rc", (unsigned int)rc); Lnl();
}

static void apply_volume(void)
{
    unsigned int lv = g_vol_level % 3u;
    int v;
    if (!g_ready) return;
    if ((int)lv == g_applied_vol) return;
    v = f_adf_setvol(g_adf_ch, g_vol_bytes[lv], CUSTOM_KIND_ID);
    g_applied_vol = (int)lv;
    Ls("VOL"); Lkd(" lv", lv); Lkh(" rc", (unsigned int)v); Lnl();
}

static void play(const char *src, long d)
{
    if (!g_ready) return;
    reload_if_changed();   /* v2.12: 菜单换曲后第一次发声前重载 */
    if (!cas_try(&g_play_busy)) { Ls("PLAY busy drop src="); Ls(src); Lnl(); return; }
    apply_volume();
    {
        int rc_r;
        Ls("PRE req src="); Ls(src); Lnl();
        rc_r = f_adf_request(g_adf_ch, 1u, 0u, CUSTOM_KIND_ID, 0u);
        if (rc_r != 0) {
            /* v2.13: 偶发 r=1（通道忙/请求被拒）→ 等 20ms 重试一次 */
            long t0 = now_ms();
            g_play_retry++;
            while (now_ms() - t0 < 20) { }
            rc_r = f_adf_request(g_adf_ch, 1u, 0u, CUSTOM_KIND_ID, 0u);
            Ls("PLAY RETRY r="); Lkh("", (unsigned int)rc_r); Lkd(" cnt", g_play_retry); Lnl();
        }
        Ls("POST req\n");
        g_plays++;
        Ls("PLAY src="); Ls(src); Lkd(" d", (unsigned int)(d < 0 ? 0 : d));
        Lkd(" n", g_plays); Lkh(" r", (unsigned int)rc_r);
        Lkd(" mode", g_sfx_mode); Lkd(" vol", g_vol_level); Lnl();
    }
    cas_release(&g_play_busy);
}

/* 试听命令轮询：'P' = 播放一次并消费 */
static void poll_cmd(void)
{
    char b = 0;
    int fd = m3_open(SFX_CMD_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    m3_read(fd, &b, 1);
    m3_close(fd);
    if (b != 'P') return;
    cfg_refresh();   /* v2.7: 试听前刷新配置（不再依赖菜单文本节拍） */
    Ls("PREVIEW\n");
    play("preview", 0);
    fd = m3_open(SFX_CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
}

static int exif_hook(unsigned int, unsigned int);
static void exif_ensure_hook(void);   /* v2.7b 前向声明 */
static void lat_try_hook(void);       /* v2.15 前向声明 */
static void lat_try_hook_gm(void);    /* v2.16 前向声明 */
#if SFX_BURST_EXPERIMENTAL
static void try_hook_msgid(void);
static void try_resolve_getprm(void);
#endif

static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    g_ui_seen = g_shot_gen;
    if ((g_text_calls % 17u) == 0u) { exif_ensure_hook(); lat_try_hook(); lat_try_hook_gm(); }   /* v2.7b/v2.15 */
    if ((g_text_calls % 31u) == 0u) poll_cmd();
    if ((g_text_calls % 97u) == 0u) cfg_refresh();
#if SFX_BURST_EXPERIMENTAL
    if ((g_text_calls % 17u) == 0u) {
        if (g_msgid_state == 0u) try_hook_msgid();
        if (g_prm_state == 0u) try_resolve_getprm();
    }
#endif
    if (g_real_st) g_real_st(sprite, id);
}

/* v2.15: LAT 探针 —— ObjPin::Send 观察器（只记录，不改行为） */
static int lat_send_hook(void *self, unsigned pin, void *msg)
{
    unsigned id = 0, lr;
    int r;
    if (g_lat_msgid && msg) id = g_lat_msgid(msg);
    lr = (unsigned)(unsigned long)__builtin_return_address(0) & ~1u;
    r = g_lat_send_orig ? g_lat_send_orig(self, pin, msg) : 0;
    if (g_lat_logged < 800u && id) {
        g_lat_logged++;
        Ls("LAT"); Lkd(" ms", (unsigned int)now_ms());
        Lkh(" id", id); Lkh(" pin", pin);
        Lkh(" lr", lr); Lkh(" off", lr - g_obj); Lnl();
    }
    return r;
}

static void lat_try_hook(void)
{
    unsigned slot, cur, mid;
    if (!g_lat_on || g_lat_hooked || !g_obj) return;
    slot = g_obj + LAT_SEND_OFF;
    if (!in_seg(slot, 4u)) return;
    cur = rd(slot);
    if (!cur || (cur >= g_obj && cur < g_obj + 0x011fd054u)) return;   /* PLT 未解析 */
    mid = rd(g_obj + LAT_MSGID_OFF);
    if (mid && !(mid >= g_obj && mid < g_obj + 0x011fd054u))
        g_lat_msgid = (unsigned (*)(void *))mid;
    g_lat_send_orig = (int (*)(void *, unsigned, void *))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned)(unsigned long)&lat_send_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    g_lat_hooked = 1;
    Ls("LAT hook send ok\n");
    lat_try_hook_gm();
}


static unsigned lat_gm_hook(void *msg)
{
    unsigned id = g_lat_gm_orig ? g_lat_gm_orig(msg) : 0;
    unsigned lr = (unsigned)(unsigned long)__builtin_return_address(0) & ~1u;
    if (g_lat_gm_logged < 800u) {
        g_lat_gm_logged++;
        Ls("GM"); Lkd(" ms", (unsigned int)now_ms()); Lkh(" id", id);
        Lkh(" off", lr - g_obj); Lnl();
    }
    return id;
}

static void lat_try_hook_gm(void)
{
    unsigned slot, cur;
    if (!g_lat_on || g_lat_gm_hooked || !g_obj) return;
    slot = g_obj + LAT_MSGID_OFF;
    if (!in_seg(slot, 4u)) return;
    cur = rd(slot);
    if (!cur || (cur >= g_obj && cur < g_obj + 0x011fd054u)) return;   /* PLT 未解析 */
    g_lat_gm_orig = (unsigned (*)(void *))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned)(unsigned long)&lat_gm_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    g_lat_gm_hooked = 1;
    Ls("LAT hook getid ok\n");
}

static int lat_probe_enabled(void)
{
    char b = 0;
    int fd = m3_open(LATPROBE_PATH, M3_O_RDONLY);
    if (fd < 0) return 0;
    m3_read(fd, &b, 1);
    m3_close(fd);
    return (b == '1') ? 1 : 0;
}

/* v2.2-rollback：burst 改造前的原始触发语义（用户真机确认"正常"的版本）。
 * 仅 SetExifInfo 触发 + 1.5s 簇内去重（docs/26:99 同一张照片 EXIF 回调成簇）。
 * 注意：该语义下连拍会合并为一声（已知限制，burst 改造正是为此——
 * 但 0x1003 判据未收敛前维持此安全行为）。 */
static int exif_hook(unsigned int a, unsigned int b)
{
    int rv;
    Ls("EXIF enter\n");
    /* v2.7c: 先透传真身（保持调用方寄存器原样），再放音，避免破坏真身参数 */
    rv = g_orig_exif ? g_orig_exif(a, b) : 1;
    Ls("EXIF real ret\n");
    g_shots++;
    cfg_refresh();
    {
        long t = now_ms();
        long d = (g_last_play_ms != 0) ? (t - g_last_play_ms) : -1;
        int es = is_eshutter();
        int same_evt = (g_exif_have_last && a == g_exif_a_last && b == g_exif_b_last);
        g_exif_a_last = a; g_exif_b_last = b; g_exif_have_last = 1;
        if (!sfx_should_trigger(g_sfx_mode, es)) {
            g_mode_skip++;
            if (g_mode_skip < 40u) { Ls("SKIP mode"); Lkd(" mode", g_sfx_mode); Lkd(" es", (unsigned int)es); Lnl(); }
        } else if (g_last_play_ms != 0 && (d < 300 || (d < 1500 && same_evt))) {
            /* v2.13: <300ms 视为同一张照片的回调簇；300ms~1.5s 仅在"
             * 事件参数完全相同"时才判重 —— 快速连按/1s 间隔不再被吞 */
            Ls("SKIP"); Lkd(" ms", (unsigned int)now_ms()); Lkd(" d", (unsigned int)d); Lkd(" same", (unsigned int)same_evt); Lkd(" shots", g_shots); Lnl();
        } else {
            g_last_play_ms = t;
            play("exif", d);
            Ls("SHOT"); Lkd(" ms", (unsigned int)now_ms()); Lkd(" d", (unsigned int)(d < 0 ? 0 : d)); Lkd(" same", (unsigned int)same_evt); Lkd(" shots", g_shots); Lnl();
        }
    }
    return rv;
}

#if SFX_BURST_EXPERIMENTAL
/* ---- 路径 1：ObjMsg 0x1003 消息钩（连拍每帧发声，docs/40 §2d） ---- *
 * v2.1：命中条件 A（LR 窗 0x9b792c..0x9b8878 + id==0x1003）或
 * 判据 B（id==0x1003 + GetParam(0x1003,0x29) 子消息存在，A7R3 全条件，
 * 无 LR 过滤）。v2 真机回归：LR 窗疑似非真窗（20 张仅 1 次命中）→
 * MSGHIT/WINHIT 诊断日志实测 LR 与 id 分布后定真窗。
 * fail-closed：g_orig_getid 未过身份校验则钩不装；GetParam 槽未过
 * 身份校验则判据 B 自动禁用（只留 A）。 */

/* 诊断开关轮询：/tmp/jiritsu/sfx_diag.txt='1' 解除 50 条上限（≤2 次/秒 I/O） */
static void diag_refresh(long t)
{
    char b = 0;
    int fd;
    if (g_diag_ms != 0 && t - g_diag_ms < 500) return;
    g_diag_ms = t;
    fd = m3_open(DIAG_PATH, M3_O_RDONLY);
    if (fd >= 0) { m3_read(fd, &b, 1); m3_close(fd); }
    g_diag = (b == '1') ? 1u : 0u;
}

/* 每帧曝光命中 → 连拍每帧发声。via 位掩码：1=A(LR窗) 2=B(子消息) */
static void on_exposure_frame(int via_a, int via_b)
{
    long t = now_ms();
    long d = 0;
    if (!g_ready) return;
    diag_refresh(t);
    if (t - g_cfg_ms >= 500) { cfg_refresh(); g_cfg_ms = t; }  /* 节流刷配置 */
    if (!sfx_should_trigger(g_sfx_mode, is_eshutter())) {
        g_mode_skip++;
        if (g_mode_skip < 40u) { Ls("SKIP mode msg"); Lkd(" mode", g_sfx_mode); Lnl(); }
        return;
    }
    if (via_a) g_hit_a++;
    if (via_b) g_hit_b++;
    if (!burst_gate(t, &d)) {
        Ls("SKIP burst src=msg"); Lkd(" d", (unsigned int)(d < 0 ? 0 : d)); Lkd(" dup", g_bt_dup); Lnl();
        return;
    }
    g_bt_msg++;
    g_bt_last_msg_ms = t;
    play(via_a ? (via_b ? "msg-ab" : "msg-a") : "msg-b", d);
}

static unsigned int msgid_hook(void *self)
{
    unsigned int id = g_orig_getid ? g_orig_getid(self) : 0u;
    unsigned int ra = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1u);
    g_id_all++;
    {
        int win = (ra >= g_obj + RECCNT_LO && ra <= g_obj + RECCNT_HI);
        if (win) {
            g_id_win++;
            /* 诊断：窗内 GetMessageId 调用的 id 分布（v2 疑似窗内并非每帧 0x1003） */
            if (g_winhit_log < WINHIT_LOG_MAX || g_diag) {
                g_winhit_log++;
                Ls("WINHIT"); Lkh(" lr", ra); Lkh(" id", id); Lnl();
            }
        }
        if (id == MSGID_SHUTTER) {
            unsigned int sid = 0;
            int sub = 0;
            if (g_orig_getprm) {
                void *p = g_orig_getprm(self, MSGID_SHUTTER, PARAM_SUB_29);
                if (p) { sid = g_orig_getid(p); sub = 1; }
            }
            g_id_shutter++;
            /* 诊断：每条 0x1003 命中的 LR/判据分布（定真窗/判据用） */
            if (g_msghit_log < MSGHIT_LOG_MAX || g_diag) {
                g_msghit_log++;
                Ls("MSGHIT"); Lkh(" lr", ra); Lkd(" win", (unsigned int)win);
                Lkd(" sub", (unsigned int)sub); Lkh(" sid", sid);
                Lkd(" n", g_id_shutter); Lnl();
            }
            if (win || sub) on_exposure_frame(win, sub);
        }
    }
    return id;
}

/* 身份校验 + 懒挂载：槽现值必须是 PLT stub（0xFFC24 区间）或外部真身。
 * - PLT stub：身份合法但未解析——不挂（docs/24:760 教训：保存 PLT stub 作
 *   原值再调用会经 GOT 跳回钩子自身无限递归），等解析后重试；
 * - 外部真身（GetMessageId 真身在外部模块，docs/15a:465）：thumb 位/对齐 +
 *   映射段校验通过才挂钩；
 * - 其它（libObj 映射内非 PLT / 未映射 / 空）：fail-closed 跳过并打日志。 */
static void try_hook_msgid(void)
{
    unsigned int slot, cur;
    if (g_msgid_state != 0u) return;
    if (!g_obj) return;
    slot = g_obj + MSG_GETID_GOT;
    if (!in_seg(slot, 4u)) return;
    cur = rd(slot);
    if (cur == 0u) {
        if ((g_msgid_log_once++ % 64u) == 0u) Ls("msgid slot empty -> skip\n");
        return;
    }
    if (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI) {
        /* 身份=懒绑定 PLT stub（未解析）：不挂，等真身出现后重试 */
        if ((g_msgid_log_once++ % 64u) == 0u) Ls("msgid slot PLT stub -> defer (lazy)\n");
        return;
    }
    if (cur >= g_obj && cur < g_obj + 0x011fd054u) {
        Ls("msgid identity fail in-lib"); Lkh(" cur", cur); Lnl();
        g_msgid_state = 2;   /* 非预期真身（可能已被他人挂钩）→ 放弃，fail-closed */
        return;
    }
    if ((cur & 1u) ? !in_seg(cur - 1u, 4u) : ((cur & 3u) != 0u || !in_seg(cur, 4u))) {
        Ls("msgid identity fail unmapped"); Lkh(" cur", cur); Lnl();
        g_msgid_state = 2;
        return;
    }
    if (!cas_try(&g_hook_lock)) return;   /* 并发安装互斥（st_hook 重试 vs ctor） */
    g_orig_getid = (unsigned int (*)(void *))cur;
    g_msgid_slot = slot;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&msgid_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    g_msgid_state = 1;
    cas_release(&g_hook_lock);
    Ls("msgid hook ok"); Lkh(" cur", cur); Lkh(" slot", slot); Lnl();
}

/* GetParam(self,id,type) 解析（判据 B 用）：只读 GOT 不挂钩，但调用前
 * 必须过与 GetMessageId 同款 fail-closed 身份校验——槽现值是 PLT stub
 * （懒绑定未解析，直接调用会进 PLT0 崩溃）则禁用判据 B 待重试；
 * libObj 映射内非 PLT / 未映射 → 判据 B 永久禁用。 */
static void try_resolve_getprm(void)
{
    unsigned int slot, cur;
    if (g_prm_state != 0u) return;
    if (!g_obj) return;
    slot = g_obj + GETPARAM_GOT;
    cur = rd(slot);
    if (cur == 0u) return;
    if (cur >= g_obj + PLT_LO && cur < g_obj + PLT_HI) {
        if ((g_msgid_log_once++ % 64u) == 0u) Ls("getprm slot PLT stub -> defer\n");
        return;
    }
    if (cur >= g_obj && cur < g_obj + 0x011fd054u) {
        Ls("getprm identity fail in-lib"); Lkh(" cur", cur); Lnl();
        g_prm_state = 2;
        return;
    }
    if ((cur & 1u) ? !in_seg(cur - 1u, 4u) : ((cur & 3u) != 0u || !in_seg(cur, 4u))) {
        Ls("getprm identity fail unmapped"); Lkh(" cur", cur); Lnl();
        g_prm_state = 2;
        return;
    }
    g_orig_getprm = (void *(*)(void *, unsigned int, unsigned int))cur;
    g_prm_state = 1;
    Ls("getprm ready"); Lkh(" cur", cur); Lnl();
}
#endif /* SFX_BURST_EXPERIMENTAL */

__attribute__((visibility("default")))
int m3_sfx13_marker(void) { return 0x4d33012c; }


/* ---------------- v2.7b：SetExifInfo 钩子持续重挂 ----------------
 * 问题：GOT 槽首次真实调用时，动态链接器会把「已解析真身」写回槽位，覆盖我们的钩子
 *   → 只有第一张照片有声音，之后钩子丢失。
 * 修复：rcv 节拍（每 32 tick）+ 文本节拍（每 17 次）持续检查，发现槽位不是我们
 *   就重新挂上；若槽位已是解析后的真身（不在 libObj 映射内），顺手更新 g_orig_exif。
 * 安全：只写 GOT 槽（可写页已 mprotect），不改任何 .text；失败静默。 */
#define SFX_RCV_GOT 0x0126d3e4u
static int (*g_next_rcv2)(unsigned int, void **, int) = 0;
static volatile unsigned int g_rcv_ticks2 = 0;
static volatile unsigned int g_rehook_logs = 0;

static void exif_ensure_hook(void)
{
    unsigned int cur;
    if (!g_slot_addr || !in_seg(g_slot_addr, 4u)) return;
    cur = rd(g_slot_addr);
    if (!cur) return;
    if (cur == (unsigned int)(unsigned long)&exif_hook) return;
    /* v2.7d: 仍指向 libObj 内（PLT 桩/未解析）→ 等真身解析后再挂，绝不挂桩 */
    if (cur >= g_obj && cur < g_obj + 0x011fd054u) return;
    /* 槽位已是真身（不在 libObj 映射范围）→ 更新原函数地址 */
    if (!(cur >= g_obj && cur < g_obj + 0x011fd054u))
        g_orig_exif = (int (*)(unsigned int, unsigned int))cur;
    mprotect_rw(g_slot_addr & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)g_slot_addr = (unsigned int)&exif_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    g_hooked = 1;
    if (g_rehook_logs < 12u) {
        g_rehook_logs++;
        Ls("exif rehook"); Lkh(" cur", cur); Lnl();
    }
}

static int sfx_rcv_hook(unsigned int qid, void **msg_out, int timeout)
{
    g_rcv_ticks2++;
    if ((g_rcv_ticks2 & 31u) == 0u) { exif_ensure_hook(); lat_try_hook(); lat_try_hook_gm(); }
    return g_next_rcv2 ? g_next_rcv2(qid, msg_out, timeout) : -1;
}

static void install_rcv(void)
{
    unsigned int slot = g_obj + SFX_RCV_GOT;
    if (!in_seg(slot, 4u)) { Ls("rcv slot unmap\n"); return; }
    g_next_rcv2 = (int (*)(unsigned int, void **, int))rd(slot);
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&sfx_rcv_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("rcv hook ok\n");
}

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_sfx13 v2.2-rollback: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    g_biz = find_base("libBizFw.so");
    if (!g_obj || !g_vu2 || !g_biz) { Ls("no libs\n"); return; }
    parse_maps();
    Lkh("obj", g_obj); Lkh("vu2", g_vu2); Lkh("biz", g_biz); Lnl();

    f_adf_ctor    = (adf_ctor_fn)(g_biz + BIZ_ADF_CTOR + 1u);
    f_adf_dtor    = (adf_dtor_fn)(g_biz + BIZ_ADF_DTOR + 1u);
    f_adf_settable= (adf_set_table_fn)(g_biz + BIZ_ADF_SETTABLE + 1u);
    f_adf_setpath = (adf_set_path_fn)(g_biz + BIZ_ADF_SETPATH + 1u);
    f_adf_request = (adf_request_fn)(g_biz + BIZ_ADF_REQUEST + 1u);
    f_adf_setvol  = (adf_set_vol_fn)(g_biz + BIZ_ADF_SETVOL + 1u);
    f_dmm_ctor    = (dmm_ctor_fn)(g_biz + BIZ_DMM_CTOR + 1u);
    f_dmm_dtor    = (dmm_dtor_fn)(g_biz + BIZ_DMM_DTOR + 1u);
    f_dmm_alloc   = (dmm_alloc_fn)(g_biz + BIZ_DMM_ALLOC + 1u);
    f_dmm_open    = (dmm_open_fn)(g_biz + BIZ_DMM_OPEN + 1u);
    f_dmm_close   = (dmm_close_fn)(g_biz + BIZ_DMM_CLOSE + 1u);
    f_dmm_free    = (dmm_free_fn)(g_biz + BIZ_DMM_FREE + 1u);
    f_phyc_ctor   = (phyc_ctor_fn)(g_biz + BIZ_PHYC_CTOR + 1u);
    f_phyc_getlog = (phyc_getlog_fn)(g_biz + BIZ_PHYC_GETLOG + 1u);
    f_phyc_dtor   = (phyc_dtor_fn)(g_biz + BIZ_PHYC_DTOR + 1u);

    unsigned char dmm[0x40]; memzero(dmm, sizeof(dmm));
    struct dmm_alc_unit alc; memzero(&alc, sizeof(alc));
    f_dmm_ctor(dmm, ADF_UNIT_ID);
    int rc = f_dmm_alloc(dmm, &alc, APP_UNIT_TYPE, 1u, 0u);
    Ls("ALC"); Lkh(" rc", (unsigned int)rc); Lkh(" ret", (unsigned int)(unsigned short)alc.ret_code);
    Lkh(" h", (unsigned int)alc.unit_handle); Lkh(" phy", alc.phy_addr);
    Lkd(" size", alc.size); Lnl();
    if (rc != 0 || alc.ret_code != 0 || alc.phy_addr == 0u || alc.size < 4096u) {
        f_dmm_dtor(dmm); Ls("alloc fail\n"); return;
    }
    unsigned char open_resp[0x20]; memzero(open_resp, sizeof(open_resp));
    rc = f_dmm_open(dmm, open_resp, alc.unit_handle, 0u, 0u);
    f_dmm_dtor(dmm);
    Ls("OPEN"); Lkh(" rc", (unsigned int)rc); Lnl();
    if (rc != 0) return;
    g_dmm_handle = alc.unit_handle;
    g_phy = alc.phy_addr;
    g_size = alc.size;

    unsigned char pmem[0x30]; memzero(pmem, sizeof(pmem));
    f_phyc_ctor(pmem, alc.phy_addr, alc.size, 1, ADF_UNIT_ID);
    g_va = f_phyc_getlog(pmem);
    Ls("MAP"); Lkh(" va", (unsigned int)(unsigned long)g_va); Lnl();
    if (!g_va) { f_phyc_dtor(pmem); return; }

    unsigned char *buf = (unsigned char *)g_va;
    unsigned cap = (alc.size > 65536u) ? 65536u : alc.size;
    g_cap = cap;                                        /* v2.12: 记容量供换曲重载 */
    g_enc_len = load_adf(buf, cap);
    if (g_enc_len == 0u) {
        g_enc_len = gen_click(buf, cap);
        Ls("ENC builtin click"); Lkd(" len", g_enc_len); Lnl();
    } else {
        Ls("ENC custom adf\n");
    }
    if (g_enc_len < 64u) { f_phyc_dtor(pmem); return; }
    {   /* v2.12: 启动时快照当前曲目令牌 */
        char t[56];
        if (read_cur_tok(t, sizeof(t)) > 0) {
            unsigned k = 0;
            while (t[k] && k < 55u) { g_cur_tok[k] = t[k]; k++; }
            g_cur_tok[k] = 0;
            g_cur_known = 1;
            Ls("CUR tok='"); Ls(g_cur_tok); Ls("'\n");
        }
    }

    unsigned char adf[0x40]; memzero(adf, sizeof(adf));
    f_adf_ctor(adf, ADF_UNIT_ID);
    rc = f_adf_settable(adf, APP_UNIT_TYPE, (unsigned short)g_dmm_handle, 0u, g_enc_len,
                        (unsigned char)CUSTOM_KIND_ID, 6u, 1u);
    f_adf_dtor(adf);
    Ls("REG"); Lkh(" rc", (unsigned int)rc); Lnl();
    if (rc != 0) { f_phyc_dtor(pmem); return; }

    memzero(g_adf_ch, sizeof(g_adf_ch));
    f_adf_ctor(g_adf_ch, ADF_UNIT_ID);
    cfg_refresh();
    {
        int v = f_adf_setvol(g_adf_ch, g_vol_bytes[g_vol_level % 3u], CUSTOM_KIND_ID);
        int p = f_adf_setpath(g_adf_ch, 3u);
        if (p != 0) p = f_adf_setpath(g_adf_ch, 2u);
        if (p != 0) p = f_adf_setpath(g_adf_ch, 0u);
        g_applied_vol = (int)(g_vol_level % 3u);
        Ls("INIT"); Lkh(" vol", (unsigned int)v); Lkh(" path", (unsigned int)p); Lnl();
    }
    g_ready = 1;
    Ls("cfg mode="); Ld2(g_sfx_mode); Ls(" vol="); Ld2(g_vol_level); Lnl();
    if (g_sfx_mode != 0u) play("init", 0);   /* v2.7: 关闭模式注入时不发声 */

    g_lat_on = (unsigned int)lat_probe_enabled();
    if (g_lat_on) Ls("LAT probe ON\n");
    lat_try_hook();
    g_slot_addr = g_obj + 0x0126b4f4u;
    Lkh("exif slot", g_slot_addr); Lkh("cur", rd(g_slot_addr)); Lnl();
    /* v2.7: 立即挂 SetExifInfo 钩。旧版懒挂载要求 GOT 已解析 + 文本节拍，实测实拍时
     * 往往一次都没挂上 → 快门音效完全没触发。PLT 桩也可安全透传（首次调用完成惰性绑定）。 */
    if (in_seg(g_slot_addr, 4u)) {
        unsigned int cur = rd(g_slot_addr);
        /* v2.7d: 只有 GOT 已解析成真身（不在 libObj 的 PLT 范围）才允许挂钩。
         * 挂未解析的 PLT 桩 = 死循环：改写 GOT 后桩会再跳回我们的钩子 → 栈溢出重启。 */
        if (cur && !(cur >= g_obj && cur < g_obj + 0x011fd054u)) {
            g_orig_exif = (int (*)(unsigned, unsigned))cur;
            mprotect_rw(g_slot_addr & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)g_slot_addr = (unsigned int)&exif_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            g_hooked = 1;
            Ls("exif hook now\n");
        } else {
            Ls("exif hook pending (GOT unresolved)\n");
        }
    }
    install_rcv();   /* v2.7b: rcv 节拍持续重挂 exif 钩 */
#if SFX_BURST_EXPERIMENTAL
    g_msgid_slot = g_obj + MSG_GETID_GOT;
    Lkh("msgid slot", g_msgid_slot); Lkh("cur", rd(g_msgid_slot)); Lnl();
    Lkh("getprm slot", g_obj + GETPARAM_GOT); Lkh("cur", rd(g_obj + GETPARAM_GOT)); Lnl();
    try_hook_msgid();
    if (g_msgid_state == 0u) Ls("msgid hook pending (lazy)\n");
    try_resolve_getprm();
    if (g_prm_state == 0u) Ls("getprm pending (lazy)\n");
#else
    Ls("burst=off (v2.2-rollback: 0x1003 路禁用，仅 SetExifInfo+1.5s)\n");
#endif
    if (g_vu2 && in_seg(g_vu2 + TEXT_GOT, 4u)) {
        g_real_st = (void (*)(void *, unsigned))rd(g_vu2 + TEXT_GOT);
        mprotect_rw((g_vu2 + TEXT_GOT) & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)(g_vu2 + TEXT_GOT) = (unsigned int)&st_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("text hook ok\n");
    }
    Ls("done\n");
}
