/* m3_sfx12.c - 自定义快门音：ADF 数据流播放（libBizFw 与 A7R3 同版本）
 *
 * 流程：DmmCh 分配 → AvbbcPhycMem 映射得到逻辑地址 → 写入 ADF 编码 PCM
 *       → AdfCh set_table 注册自定义 kind(9) → set_vol/set_path/request 播放
 * ADF 格式：每 32 字节一块 = [lo][31 个 int8 样本]，目标 24000Hz 单声道
 */
#include "m3_sys.h"
#include "m3_log.h"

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
#define RATE_HZ          24000u
#define TEXT_GOT         0x8e5ae8u
#define LIBOBJ_SETTEXT   0x10dcc5u
#define GOT_RCV          0x0126d3e4u
#define PLT_LO           0x00100000u
#define PLT_HI           0x00107a10u
#define QID_MAIN         0x007a0020u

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
static unsigned char g_adf_ch[0x40] __attribute__((aligned(16)));
static int g_ready = 0;
static volatile unsigned int g_plays = 0, g_text_calls = 0;
static int (*g_orig_rcv)(unsigned int, void **, int) = 0;
static volatile unsigned int g_key_seen[40];
static volatile unsigned int g_key_cnt[40];
static volatile int g_nkeys = 0;
static volatile unsigned int g_trig = 0, g_trig_code = 0;
static int (*g_orig_exif)(unsigned int, unsigned int) = 0;
static volatile int g_hooked = 0;
static volatile unsigned int g_slot_addr = 0;
static volatile unsigned int g_shots = 0;
static volatile int g_sfx_on = 0;

static void cfg_refresh(void)
{
    extern int m3_open(const char *, int);
    int fd = m3_open("/tmp/jiritsu/m3cfg.bin", M3_O_RDONLY);
    if (fd < 0) return;
    unsigned char b[3] = { 0, 0, 0 };
    long n = m3_read(fd, b, 3);
    m3_close(fd);
    if (n >= 2) g_sfx_on = (b[1] & 1u);
}
static volatile long g_last_play_ms = 0;

struct m3_timespec { long sec; long nsec; };
static long now_ms(void)
{
    struct m3_timespec ts;
    ts.sec = 0; ts.nsec = 0;
    m3_syscall2(263 /*clock_gettime*/, 1 /*CLOCK_MONOTONIC*/, (long)&ts);
    return ts.sec * 1000 + ts.nsec / 1000000;
}
static volatile unsigned int g_shot_gen = 0, g_ui_seen = 0, g_dup_skip = 0;
static void (*g_real_st)(void *, unsigned) = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7sfx12.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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

/* 合成一声"咔嗒"：短促噪声 + 快速指数衰减 */
static unsigned gen_click(unsigned char *out, unsigned cap)
{
    static short pcm[2048];
    unsigned n = 1440u;   /* 60ms @ 24000Hz */
    if (n > 2048u) n = 2048u;
    unsigned seed = 0x12345u;
    for (unsigned i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        int noise = (int)((seed >> 16) & 0x7ff) - 0x400;   /* -1024..1023 */
        int amp = (int)(n - i);
        int v = (noise * amp) / (int)n;
        if (i < 60u) v = (int)((seed >> 20) & 0x7ff) - 0x400;  /* 起始更硬 */
        pcm[i] = (short)v;
    }
    /* 编码成 ADF：31 样本/块 */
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

/* 从相机文件读取 ADF；失败返回 0
 * 优先读 /tmp/jiritsu/sounds/cur.txt（内容是 ADF 文件名），这样换音效只需改这一个文件；
 * 其次退回旧路径 /tmp/jiritsu/custom_shutter.adf */
static unsigned load_adf(unsigned char *out, unsigned cap)
{
    char path[96];
    int fd = -1;
    /* 1) 尝试从索引选中的文件名加载 */
    fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_RDONLY);
    if (fd >= 0) {
        char name[48];
        long n = m3_read(fd, name, 47);
        m3_close(fd);
        if (n > 0) {
            name[n] = 0;
            /* 去掉换行/空白 */
            while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == ' ')) name[--n] = 0;
            if (n > 0 && n < 40) {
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
    if (fd < 0) fd = m3_open("/tmp/jiritsu/custom_shutter.adf", M3_O_RDONLY);
    if (fd < 0) { Ls("ADF open fail\n"); return 0; }
    long total = 0; long n;
    while (total < (long)cap && (n = m3_read(fd, out + total, (unsigned long)(cap - total))) > 0) total += n;
    m3_close(fd);
    Ls("ADF"); Lkd(" len", (unsigned int)total); Lnl();
    if (total < 64) return 0;
    return (unsigned int)total;
}

static void play(void)
{
    if (!g_ready) return;
    if (!g_sfx_on) { Ls("PLAY off\n"); return; }
    int rc_v = 0, rc_p = 0;
    int rc_r = f_adf_request(g_adf_ch, 1u, 0u, CUSTOM_KIND_ID, 0u);
    g_plays++;
    Ls("PLAY"); Lkd("n", g_plays);
    Lkh(" v", (unsigned int)rc_v); Lkh(" p", (unsigned int)rc_p); Lkh(" r", (unsigned int)rc_r);
    Lnl();
}

static void dump_trig(void)
{
    Ls("SHOTS"); Lkd(" n", g_shots); Lkd(" plays", g_plays); Lkd(" dup", g_dup_skip); Lnl();
}

static void dump_keys(void)
{
    for (int i = 0; i < g_nkeys; i++) {
        Ls("KEY"); Lkh(" c", g_key_seen[i]); Lkd(" n", g_key_cnt[i]); Lnl();
    }
    Ls("TRIG"); Lkd(" n", g_trig); Lkh(" code", g_trig_code); Lnl();
}

static int exif_hook(unsigned int, unsigned int);

static void st_hook(void *sprite, unsigned id)
{
    g_text_calls++;
    g_ui_seen = g_shot_gen;
    if (!g_hooked && g_slot_addr && (g_text_calls % 17u) == 0u) {
        unsigned int cur = rd(g_slot_addr);
        /* 解析后应指向 libmpr（不在 libObj 映射范围内） */
        if (cur && !(cur >= g_obj && cur < g_obj + 0x011fd054u)) {
            g_orig_exif = (int (*)(unsigned int, unsigned int))cur;
            mprotect_rw(g_slot_addr & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)g_slot_addr = (unsigned int)&exif_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            g_hooked = 1;
            Ls("capture hook late"); Lkh(" cur", cur); Lnl();
        }
    }
    if ((g_text_calls % 233u) == 0u) { dump_trig(); }
    if ((g_text_calls % 97u) == 0u) cfg_refresh();
    if (g_real_st) g_real_st(sprite, id);
}

static int is_known_key(unsigned int c)
{
    return c == 0x1abu || c == 0x1acu || c == 0x1afu || c == 0x015u || c == 0x003u || c == 0x030u ||
           c == 0x70d2u || c == 0x70d3u || c == 0x7095u;
}

static void play(void);

static int exif_hook(unsigned int a, unsigned int b)
{
    g_shots++;
    long t = now_ms();
    long d = (g_last_play_ms != 0) ? (t - g_last_play_ms) : -1;
    if (g_last_play_ms != 0 && d < 1500) {
        g_dup_skip++;              /* 1500ms 内的重复回调（同一张照片）忽略 */
        Ls("SKIP"); Lkd(" d", (unsigned int)d); Lkd(" shots", g_shots); Lnl();
    } else {
        g_last_play_ms = t;
        play();
        Ls("SHOT"); Lkd(" d", (unsigned int)(d < 0 ? 0 : d)); Lkd(" shots", g_shots); Lnl();
    }
    return g_orig_exif ? g_orig_exif(a, b) : 1;
}

__attribute__((visibility("default")))
int m3_sfx12_marker(void) { return 0x4d33012b; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_sfx12: enter\n");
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
    g_enc_len = load_adf(buf, cap);
    if (g_enc_len == 0u) {
        g_enc_len = gen_click(buf, cap);
        Ls("ENC fallback click"); Lkd(" len", g_enc_len); Lnl();
    } else {
        Ls("ENC custom adf\n");
    }
    if (g_enc_len < 64u) { f_phyc_dtor(pmem); return; }

    unsigned char adf[0x40]; memzero(adf, sizeof(adf));
    f_adf_ctor(adf, ADF_UNIT_ID);
    rc = f_adf_settable(adf, APP_UNIT_TYPE, (unsigned short)g_dmm_handle, 0u, g_enc_len,
                        (unsigned char)CUSTOM_KIND_ID, 6u, 1u);
    f_adf_dtor(adf);
    Ls("REG"); Lkh(" rc", (unsigned int)rc); Lnl();
    if (rc != 0) { f_phyc_dtor(pmem); return; }

    memzero(g_adf_ch, sizeof(g_adf_ch));
    f_adf_ctor(g_adf_ch, ADF_UNIT_ID);
    {
        int v = f_adf_setvol(g_adf_ch, 7u, CUSTOM_KIND_ID);
        int p = f_adf_setpath(g_adf_ch, 3u);
        if (p != 0) p = f_adf_setpath(g_adf_ch, 2u);
        if (p != 0) p = f_adf_setpath(g_adf_ch, 0u);
        Ls("INIT"); Lkh(" vol", (unsigned int)v); Lkh(" path", (unsigned int)p); Lnl();
    }
    g_ready = 1;
    cfg_refresh();
    Ls("cfg on="); Lkd("v", (unsigned int)g_sfx_on); Lnl();
    play();

    g_slot_addr = g_obj + 0x0126b4f4u;
    Lkh("exif slot", g_slot_addr); Lkh("cur", rd(g_slot_addr)); Lnl();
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
