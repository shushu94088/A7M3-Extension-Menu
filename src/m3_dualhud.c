/* m3_dualhud.c - 水平仪+直方图同显（A7M3 4.04，A7R3 式记录替换路线）
 *
 * 机制（移植自 refs/a7r3-ram-extension-menu/src/modules/a7r3_dual_hud.c，见 docs/32）：
 *   钩住 libObj 的 RecordPtr::getResID / ~RecordPtr 两个 GOT：
 *   在 ResourceLayoutParser 解析「电子水平仪」外层布局资源 0x02008029 的瞬间，
 *   把 RecordPtr 对象首字临时换成本插件内的伪造记录（tag=0 + payload，含克隆的
 *   直方图主控件 0xd1153927）→ 原生 UI 自己画出「水平仪+直方图」双显；
 *   析构钩先恢复原首字再放行，一切归零。
 *   UserGetLayoutMode GOT 钩在互斥判定处（Gate1）把水平仪模式伪装成直方图模式。
 *
 * 载荷：/tmp_bt/dual_hud_payload.bin（DHUD 容器，由 tools/gen_dual_hud_payload_m3.py
 * 从 4.04 UXC 记录生成；SHA-256 双指纹 + FNV-1a 校验，缺失/不符 = 纯透传，菜单置灰）。
 *
 * A7M3 常量来源 docs/35（A 级 = ELF 可证；Gate1/Parser 返回点为候选集，运行期
 * 命中即计数、不命中则安全降级为"只有水平仪"）：
 *   getResID GOT libObj+0x0126b058 -> 0x00823901
 *   ~RecordPtr GOT libObj+0x0126afb4 -> 0x008238f3
 *   UserGetLayoutMode GOT vu2+0x008e5a34 -> 0x002a9049
 *   Parser 返回点候选 0x005b560e / 0x005b5ba6（LR 区间 [0x5b5000,0x5b6000) 兜底）
 *   Gate1 返回点候选 12 个（0x1b6e44..0x1b8fa6）
 *   资源/控件 ID 与 A7R3 同值：0x02008029 / 0xd1153927 / 0x984516c0 / 0xc96d8ddc
 *
 * 未定项（fail-closed 处理）：
 *   - Level 路由槽（MyLayoutGroupConverter::getLayoutMasterWidgetID）未定位 →
 *     本版不装第 4 钩；若直方图控件因此挂不上，屏幕只有水平仪（安全降级）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_cfg.h"
#include "m3_gate.h"  /* 安全件三件套：M3_OFF 门禁 + boot_guard 自熔断（docs/40 §5） */

/* ---- A7M3 4.04 常量（docs/35 §6） ---- */
#define LIBOBJ_GET_RESID_GOT   0x0126b058u
#define LIBOBJ_REC_DTOR_GOT    0x0126afb4u
#define LIBOBJ_GET_RESID_REAL  0x00823901u /* Thumb */
#define LIBOBJ_REC_DTOR_REAL   0x008238f3u /* Thumb */
#define VU2_GET_LAYOUT_GOT     0x008e5a34u
#define VU2_GET_LAYOUT_REAL    0x002a9049u /* Thumb */
#define LIBOBJ_PLT_LO          0x00100000u
#define LIBOBJ_PLT_HI          0x00108000u

#define RES_ID_LEVEL_OUTER     0x02008016u   /* v2.9: 真机探针实测——Parser 返回点被查询的 Level 外层记录 id（旧值 0x02008029 未出现） */
#define WID_NEW_MASTER         0xd1153927u

#define PAYLOAD_PATH  "/tmp_bt/dual_hud_payload.bin"
#define PAYLOAD_MAX   2048u
#define SAVED_SLOTS   8u

/* Parser 返回点候选（getResID 的 blx 返回处） */
static const unsigned int g_parser_lr[2] = { 0x005b560eu, 0x005b5ba6u };
/* Gate1 返回点候选（UserGetLayoutMode 的 blx 返回处，ViewStlrec 区）
 * v2.9: 换成 2026-12-01 真机探针实测的 A7M3 偏移（原表为 A7R3 猜测值） */
static const unsigned int g_gate1_lr[12] = {
    0x001bc5b6u, 0x001bc5d4u, 0x001b8f7au, 0x001b8fa6u,
    0x001b9110u, 0x001b8e34u, 0x001bb4e4u, 0x001bb104u,
    0x001b8e80u, 0x001ba92eu, 0x001bbc1cu, 0x001d3a18u
};

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_obj = 0, g_vu2 = 0;

typedef unsigned int (*get_res_id_fn)(void *);
typedef void *(*rec_dtor_fn)(void *);
typedef int (*get_layout_fn)(void *, int);

static get_res_id_fn g_real_getresid = 0;
static rec_dtor_fn g_real_dtor = 0;
static get_layout_fn g_real_layout = 0;

static volatile unsigned int g_parse_hits = 0, g_gate_hits = 0, g_dtor_hits = 0;
static volatile unsigned int g_calls_resid = 0, g_calls_layout = 0;
static volatile unsigned int g_lr_seen1 = 0, g_lr_seen2 = 0;
static volatile unsigned int g_miss_logged = 0, g_miss_logged2 = 0;
static volatile int g_has_payload = 0, g_enabled = 0;

/* 伪造记录：tag bit31=0 → RecordPtr 数据内联在 +4 */
static struct {
    unsigned int tag;
    unsigned char payload[PAYLOAD_MAX];
} __attribute__((aligned(4))) g_dual_level_rec;

struct saved_rec { void *volatile addr; void *orig_w0; };
static struct saved_rec g_saved[SAVED_SLOTS];

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7dual.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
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
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Lh2(v); }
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
        int w = 0;
        if (p + 3 < le && mbuf[p] == ' ') w = (mbuf[p + 2] == 'w');
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; c++; }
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
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void wr32(unsigned int a, unsigned int v)
{
    *(volatile unsigned int *)a = v;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
}

/* ---------------- 载荷（DHUD 容器，FNV-1a-32） ---------------- */
static unsigned int fnv1a32(const unsigned char *p, unsigned int n)
{
    unsigned int h = 2166136261u, i;
    for (i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}
static int load_payload(void)
{
    unsigned char hdr[12];
    unsigned int magic, plen, csum, got = 0;
    long n;
    int fd = m3_open(PAYLOAD_PATH, M3_O_RDONLY);
    if (fd < 0) { Ls("payload missing\n"); return 0; }
    n = m3_read(fd, hdr, 12);
    if (n != 12) { m3_close(fd); Ls("payload hdr short\n"); return 0; }
    magic = hdr[0] | (hdr[1] << 8) | (hdr[2] << 16) | (hdr[3] << 24);
    plen  = hdr[4] | (hdr[5] << 8) | (hdr[6] << 16) | (hdr[7] << 24);
    csum  = hdr[8] | (hdr[9] << 8) | (hdr[10] << 16) | (hdr[11] << 24);
    if (magic != 0x44554844u || plen == 0u || plen > PAYLOAD_MAX - 4u) {
        m3_close(fd); Ls("payload magic/plen bad\n"); return 0;
    }
    while (got < plen) {
        n = m3_read(fd, g_dual_level_rec.payload + got, plen - got);
        if (n <= 0) break;
        got += (unsigned int)n;
    }
    /* 精确 EOF（多 1 字节尾巴即失败） */
    {
        unsigned char extra;
        n = m3_read(fd, &extra, 1);
    }
    m3_close(fd);
    if (got != plen || n != 0) { Ls("payload truncated/oversize\n"); return 0; }
    if (fnv1a32(g_dual_level_rec.payload, plen) != csum) { Ls("payload fnv mismatch\n"); return 0; }
    g_dual_level_rec.tag = 0u;
    __asm__ volatile("dsb" ::: "memory");
    Lkv("payload ok plen", plen); Lnl();
    return 1;
}

/* ---------------- 配置轮询（菜单开关） ---------------- */
static void cfg_poll(void)
{
    struct m3_cfg c;
    (void)m3_cfg_load(&c);   /* 无配置时 c=默认值，同样应用（保持与菜单侧一致） */
    g_enabled = c.b[M3_CFGIDX_DUAL] ? 1 : 0;
}

/* ---------------- 钩子 ---------------- */
static unsigned int get_resid_hook(void *rec_ptr)
{
    unsigned int id;
    unsigned long lr;
    g_calls_resid++;
    if ((g_calls_resid & 255u) == 1u) cfg_poll();
    id = g_real_getresid ? g_real_getresid(rec_ptr) : 0u;
    if (!g_has_payload || !g_enabled || !rec_ptr) return id;
    if (id != RES_ID_LEVEL_OUTER) return id;
    lr = (unsigned long)__builtin_return_address(0);
    {
        unsigned int lrv = (unsigned int)(lr & ~1UL);
        /* v2.9: 表里存的是模块偏移，运行时 LR 是绝对地址 → 先归一化再比较
         * （旧版直接拿绝对 LR 比偏移 = 永远 miss，这是 CAL 校准一直失败的主因） */
        if (g_obj && lrv >= g_obj && lrv < g_obj + 0x011f6000u) lrv -= g_obj;
        int hit = 0;
        for (unsigned i = 0; i < 2u; i++) if (lrv == g_parser_lr[i]) hit = 1;
        if (!hit && lrv >= 0x005b5000u && lrv < 0x005b6000u) hit = 1; /* parser 区间兜底 */
        if (!hit) {
            /* 校准采样：记录前 8 个未命中的 LR，供回填 parser 返回点候选 */
            if (g_miss_logged < 8u) {
                g_miss_logged++;
                Ls("CAL resid miss lr="); Lh2(lrv); Lkv(" id", id); Lnl();
            }
            return id;
        }
        if (!g_lr_seen1) g_lr_seen1 = lrv;
        else if (lrv != g_lr_seen1 && !g_lr_seen2) g_lr_seen2 = lrv;
    }
    /* 保存原首字并重定向到伪造记录 */
    {
        unsigned int w0 = *(volatile unsigned int *)rec_ptr;
        unsigned int i, slot = 0xffffffffu;
        for (i = 0; i < SAVED_SLOTS; i++) {
            if (g_saved[i].addr == rec_ptr) { slot = i; break; }
            if (g_saved[i].addr == 0 && slot == 0xffffffffu) slot = i;
        }
        if (slot == 0xffffffffu) return id;   /* 表满 → 不动 */
        g_saved[slot].orig_w0 = (void *)(unsigned long)w0;
        __asm__ volatile("dsb" ::: "memory");
        g_saved[slot].addr = rec_ptr;
        *(volatile unsigned int *)rec_ptr = (unsigned int)&g_dual_level_rec;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
    }
    g_parse_hits++;
    return id;   /* 返回值不变 */
}

static void *rec_dtor_hook(void *rec_ptr)
{
    if (rec_ptr && *(volatile unsigned int *)rec_ptr == (unsigned int)&g_dual_level_rec) {
        unsigned int i;
        for (i = 0; i < SAVED_SLOTS; i++) {
            if (g_saved[i].addr == rec_ptr) {
                *(volatile unsigned int *)rec_ptr = (unsigned int)(unsigned long)g_saved[i].orig_w0;
                __asm__ volatile("dsb" ::: "memory");
                g_saved[i].addr = 0;
                g_dtor_hits++;
                break;
            }
        }
    }
    return g_real_dtor ? g_real_dtor(rec_ptr) : rec_ptr;
}

static int get_layout_hook(void *self, int dev)
{
    int mode;
    g_calls_layout++;
    if ((g_calls_layout & 255u) == 1u) cfg_poll();
    mode = g_real_layout ? g_real_layout(self, dev) : 0;
    if (g_has_payload && g_enabled && mode == 4) {
        unsigned int lrv = (unsigned int)((unsigned long)__builtin_return_address(0) & ~1UL);
        /* v2.9: 归一化成模块偏移再与候选表比较（旧版绝对地址比偏移=永远 miss） */
        if (g_vu2 && lrv >= g_vu2 && lrv < g_vu2 + 0x0790000u) lrv -= g_vu2;
        for (unsigned i = 0; i < 12u; i++) {
            if (lrv == g_gate1_lr[i]) {
                g_gate_hits++;
                return 5;   /* Gate1：把水平仪模式伪装成直方图模式，放行直方图控件 */
            }
        }
        /* 校准采样：水平仪模式下未命中的 LR，供回填 Gate1 候选 */
        if (g_miss_logged2 < 8u) {
            g_miss_logged2++;
            Ls("CAL gate miss lr="); Lh2(lrv); Lkv(" dev", (unsigned int)dev); Lnl();
        }
    }
    /* 每 4096 次布局调用输出一次计数器（诊断节拍） */
    if ((g_calls_layout & 4095u) == 0u) {
        Ls("STATS"); Lkv(" parse", g_parse_hits); Lkv(" gate", g_gate_hits);
        Lkv(" dtor", g_dtor_hits); Lkh(" lr1", g_lr_seen1); Lkh(" lr2", g_lr_seen2); Lnl();
    }
    return mode;
}

static int hook_slot(unsigned int slot, unsigned int expect_real, void *fn,
                     unsigned int plt_lo, unsigned int plt_hi, const char *name)
{
    unsigned int cur;
    if (!in_seg(slot, 4u) || !in_w(slot, 4u)) { Ls("slot unmap "); Ls(name); Lnl(); return 0; }
    cur = rd(slot);
    if (cur != expect_real && !(cur >= plt_lo && cur < plt_hi)) {
        Ls("slot identity fail "); Ls(name); Lkh(" cur", cur); Lkh(" want", expect_real); Lnl();
        return 0;
    }
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)fn);
    Ls("hook ok "); Ls(name); Lkh(" was", cur); Lnl();
    return 1;
}

__attribute__((visibility("default")))
int m3_dualhud_marker(void) { return 0x4d330201; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_dualhud: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj || !g_vu2) { Ls("no base\n"); return; }
    parse_maps();

    g_has_payload = load_payload();
    cfg_poll();
    Lkv("has_payload", (unsigned int)g_has_payload); Lkv("enabled", (unsigned int)g_enabled); Lnl();

    g_real_getresid = (get_res_id_fn)(g_obj + LIBOBJ_GET_RESID_REAL);
    g_real_dtor = (rec_dtor_fn)(g_obj + LIBOBJ_REC_DTOR_REAL);
    g_real_layout = (get_layout_fn)(g_vu2 + VU2_GET_LAYOUT_REAL);

    /* 安装顺序：先析构钩（保证重定向必能还原），再 getResID，最后 layout */
    hook_slot(g_obj + LIBOBJ_REC_DTOR_GOT, g_obj + LIBOBJ_REC_DTOR_REAL, (void *)&rec_dtor_hook,
              LIBOBJ_PLT_LO, LIBOBJ_PLT_HI, "rec_dtor");
    if (g_has_payload) {
        hook_slot(g_obj + LIBOBJ_GET_RESID_GOT, g_obj + LIBOBJ_GET_RESID_REAL, (void *)&get_resid_hook,
                  LIBOBJ_PLT_LO, LIBOBJ_PLT_HI, "getResID");
    } else {
        Ls("no payload -> getResID hook skipped (passthrough)\n");
    }
    hook_slot(g_vu2 + VU2_GET_LAYOUT_GOT, g_vu2 + VU2_GET_LAYOUT_REAL, (void *)&get_layout_hook,
              0x00150000u, 0x00160000u, "GetLayoutMode");

    Ls("ctor done (route hook: not installed, slot TBD - docs/35 §3.3)\n");
}
