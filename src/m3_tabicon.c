/* m3_tabicon.c - 第 7 槽图标排版（顶部大类图标修正）
 *
 * 症状：第 7 个大类图标错位/异常 —— 根因是原厂 .rodata 坐标表只有 6 个大类的
 * 位置，第 7 项为全零（doc 15c §3.2），第 7 图标被摆在 (0,0,0,0)。
 *
 * 方案（tab7_icon4.c 真机探针实证，doc 24）：
 *   1. 补写两张坐标表（vu2+0x790db4 / 0x790e34）第 7 项 → {533,0,91,66}
 *      （MAP_PRIVATE COW 数据补写，与 GOT 补写同类：RAM 生效、断电无痕）；
 *   2. hook PAS_MenuListTab vtable +0x1ac（槽 0x8d5644 → 真身 0x58308d）：
 *      调原函数后给第 7 槽两个控件 setImage：
 *        self+0x1840 → 0x020cc117（图标）
 *        self+0x2720 → 0x0205c6bd（前景叠层）
 *      并置 tab 数 = 7。
 *
 * 红线：不改 .text（仅 GOT/数据表补写，COW RAM）、fail-closed 身份校验、
 * 断电重启即恢复；与 tab7d 的菜单树互补，独立插件可单独注入/撤除（重启）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_gate.h"  /* 安全件三件套：M3_OFF 门禁 + boot_guard 自熔断（docs/40 §5） */

#define PAS_VT_BASE   0x8d5498u   /* PAS_MenuListTab vtable（vu2 相对） */
#define PAS_SLOT_1AC  0x1acu
#define PAS_UPDATE_REAL 0x58308d   /* Thumb 真身 */
#define TAB_COUNT_OFF 0x1c8u
#define ICON_OFF      0x1840u      /* 第 7 槽图标控件（0xb80 + 6*0x220） */
#define FG_OFF        0x2720u      /* 第 7 槽前景叠层（0x1a60 + 6*0x220） */
#define SETIMG_GOT    0x0126c4acu  /* libObj setImage(res,int) */
#define RECT_TABLE_A  0x790db4u    /* vu2 .rodata 坐标表 A（7 项 × 8B int16[4]） */
#define RECT_TABLE_B  0x790e34u
#define ICON_RES      0x020cc117u  /* 第 7 槽图标资源（tab7_icon 探针实证） */
#define FG_RES        0x0205c6bdu  /* 第 7 槽前景资源 */
#define BG_RES_OK     0x020cc146u  /* 6 大类正常底框（doc 15c §3.3.2 [6]） */
#define BG_RES_BAD    0x0205cb44u  /* 7 大类自动切换的旧底框（5 条错位竖线）——分隔线错位根因 */

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w; };
static struct mrange segs[2048];
static int nseg = 0;
static unsigned int g_vu2 = 0, g_obj = 0;
static unsigned int g_orig_upd = 0;
static int (*g_setimg)(void *, unsigned int, int) = 0;
static volatile unsigned int g_hits = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7icon.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lkh(const char *k, unsigned int v)
{
    Ls(" "); Ls(k); Ls("=");
    if (lfd >= 0) {
        char b[10]; b[0] = '0'; b[1] = 'x';
        for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
        m3_write(lfd, b, 10);
    }
}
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
    while (i < n && c < 2048) {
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
static unsigned int rd(unsigned int a)
{
    if (!in_seg(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

/* 补写 .rodata 坐标表第 7 项（COW 数据补写；mprotect→写→cacheflush→复原） */
static int patch_rect(unsigned int table, unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
    unsigned int a = table + 6u * 8u;   /* 第 7 项（0 基 idx 6） */
    if (!in_seg(a, 8u)) { Ls("rect table unmapped\n"); return 0; }
    if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) { Ls("mprotect rect fail\n"); return 0; }
    {
        volatile short *p = (volatile short *)a;
        p[0] = (short)x; p[1] = (short)y; p[2] = (short)w; p[3] = (short)h;
    }
    m3_cacheflush(a, a + 8);
    __asm__ volatile("dsb" ::: "memory");
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
    Ls("rect patched"); Lkv(" at", a); Lnl();
    return 1;
}

static void fix_icons(unsigned int self)
{
    unsigned int tab_cnt = rd(self + TAB_COUNT_OFF);
    if (tab_cnt < 7u) return;
    if (g_setimg) {
        g_setimg((void *)(self + ICON_OFF), ICON_RES, 1);
        g_setimg((void *)(self + FG_OFF), FG_RES, 1);
        /* 底框修正：7 大类时框架自动切到 0x0205cb44（5 条错位竖线）→ 强制回正常底框 */
        g_setimg((void *)(self + 0x960u), BG_RES_OK, 0);
    }
    g_hits++;
}

/* （v1.2：移除活实例全段扫描——实测会把 dlopen 劫持线程挂死；实例修正
 * 全部走更新槽钩（实例创建时触发，A7R3 验证路径），坐标表补写即刻生效。） */

/* PAS_MenuListTab 更新槽钩（+0x1ac）：原函数 → 补排版。4 参透传。 */
static int upd_hook(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_upd)(a0, a1, a2, a3);
    if (a0) fix_icons(a0);
    return rc;
}

__attribute__((visibility("default")))
int m3_tabicon_marker(void) { return 0x4d330701; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot, cur, want;
    ensure_log();
    Ls("m3_tabicon: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("no base\n"); return; }
    parse_maps();
    Lkh("vu2", g_vu2); Lkh(" obj", g_obj); Lnl();

    /* setImage 解析（libObj GOT，fail-closed） */
    {
        unsigned int v = rd(g_obj + SETIMG_GOT);
        if (v != 0xdeadbeefu && v > 0x1000u) {
            g_setimg = (int (*)(void *, unsigned int, int))v;
            Lkh("setImage", v); Lnl();
        } else {
            Ls("setImage GOT fail\n");
        }
    }

    /* 坐标表补写（第 7 槽 → 533,0,91,66） */
    patch_rect(g_vu2 + RECT_TABLE_A, 533u, 0u, 91u, 66u);
    patch_rect(g_vu2 + RECT_TABLE_B, 533u, 0u, 91u, 66u);

    /* 更新槽钩（fail-closed：仅当槽内是 vu2 真身才接管） */
    slot = g_vu2 + PAS_VT_BASE + PAS_SLOT_1AC;
    cur = rd(slot);
    want = (g_vu2 + PAS_UPDATE_REAL) | 1u;
    if (cur == 0xdeadbeefu) { Ls("slot unmapped\n"); return; }
    Lkh("slot cur", cur); Lkh(" want", want); Lnl();
    if (cur == (unsigned int)(unsigned long)&upd_hook) {
        /* v1.27: 已是我们自己的钩（m3auto 延迟重注入）→ 只补坐标，不链式叠加 */
        Ls("already hooked -> refresh only\n");
    } else if (cur != want && !(cur > 0x10000000u && cur < 0x20000000u)) {
        Ls("slot identity fail (skip hook)\n");
    } else {
        /* cur == 真身（干净）或 插件内存（我们前一实例的钩 → deliberate 链） */
        if (cur != want) Ls("slot holds plugin hook -> chain\n");
        g_orig_upd = cur;
        if (mprotect_rw(slot & ~0xFFFu, 0x1000u, 3) == 0) {
            *(volatile unsigned int *)slot = (unsigned int)&upd_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 1);
            Ls("update hook ok\n");
        } else {
            Ls("mprotect slot fail\n");
        }
    }
    Ls("ctor done\n");
}
