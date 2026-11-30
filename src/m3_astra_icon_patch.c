/* m3_astra_icon_patch.c - M2 视觉集成实验：把解出的 ASTRA 图标写进第 7 槽图标位图
 *
 * 结论依据（本阶段离线反汇编，docs/18 的补充修正）：
 *   libObj `BitmapImpl::BitmapImpl` @ VA 0x668014 里：
 *     0x66806a: ldr r2,[pc,#..] ; 0x668072: str r2,[r0,#0]   → BitmapIn+0x00 = magic
 *     字面量实测 = **0x00abcdef**（docs/18 记的 0xABEFCDEF 与实测不符，两个都兼容）
 *     BitmapIn+0x04 = rect(4×u16), +0x18 stride u16, +0x1a alignedHeight u16,
 *     +0x1c format u16, +0x20 rowBytes u32, +0x24 offset u32
 *     BitmapImpl+0x04 = in*, +0x08 pixels*, +0x1c refcount
 *
 * v4 扫描策略（安全：只做顺序读，不在热循环里做映射查找）：
 *   1) 第一遍：顺序扫「私有匿名可写」段，找 word == MAGIC 的 BitmapIn（记录 ≤40 个）；
 *   2) 第二遍：再顺序扫，找 word == 某个 BitmapIn 地址 → 该位置-4 即 BitmapImpl，
 *      读出 pixels/refcount（命中即记录，最多 40 条）；
 *   3) 总字数上限 8M（32MB），对 UI 线程约几百 ms 级。
 *
 * 仍然只调 setImage（与 m3_tabicon 一致，已真机验证）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_gate.h"
#include "astra_icon_data.h"

#define PAS_VT_BASE     0x8d5498u
#define PAS_SLOT_1AC    0x1acu
#define PAS_UPDATE_REAL 0x58308du
#define TAB_COUNT_OFF   0x1c8u
#define ICON_OFF        0x1840u
#define FG_OFF          0x2720u
#define SETIMG_GOT      0x0126c4acu
#define RECT_TABLE_A    0x790db4u
#define RECT_TABLE_B    0x790e34u
#define ICON_RES        0x020cc117u
#define FG_RES          0x0205c6bdu
#define BG_RES_OK       0x020cc146u

#define MAGIC_A         0x00abcdefu
#define MAGIC_B         0xABEFCDEFu
#define LOG_PATH        "/tmp/jiritsu/astra_icon_patch.txt"
#define SCAN_MAX_WORDS  8000000u
#define MAX_HITS        400

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, shared, anon; };
static struct mrange segs[2048];
static int nseg = 0;
static unsigned int g_vu2 = 0, g_obj = 0;
static unsigned int g_orig_upd = 0;
static int (*g_setimg)(void *, unsigned int, int) = 0;
static volatile unsigned int g_scanned = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open(LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        int w = 0, shared = 0;
        if (p + 4 < le && mbuf[p] == ' ') {
            w = (mbuf[p + 2] == 'w');
            shared = (mbuf[p + 4] == 's');
        }
        if (e > s) {
            segs[c].start = s; segs[c].end = e; segs[c].w = w;
            segs[c].shared = shared; segs[c].anon = 1; c++;
        }
        i = le + 1;
    }
    nseg = c;
}
static int in_seg_bs(unsigned int a, unsigned int len)
{
    int lo = 0, hi = nseg - 1;
    unsigned long ae = (unsigned long)a + len;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (a < segs[mid].start) hi = mid - 1;
        else if (a >= segs[mid].end) lo = mid + 1;
        else return (ae <= (unsigned long)segs[mid].end);
    }
    return 0;
}
static unsigned int rd(unsigned int a)
{
    if (!in_seg_bs(a, 4)) return 0xdeadbeefu;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static int patch_rect(unsigned int table, unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
    unsigned int a = table + 6u * 8u;
    if (!in_seg_bs(a, 8u)) return 0;
    if (mprotect_rw(a & ~0xFFFu, 0x1000u, 3) != 0) return 0;
    {
        volatile short *p = (volatile short *)a;
        p[0] = (short)x; p[1] = (short)y; p[2] = (short)w; p[3] = (short)h;
    }
    m3_cacheflush(a, a + 8);
    __asm__ volatile("dsb" ::: "memory");
    mprotect_rw(a & ~0xFFFu, 0x1000u, 1);
    return 1;
}

/* ---------------- v4 扫描 ---------------- */
static unsigned int g_ins[MAX_HITS];
static unsigned int g_inn = 0;
static unsigned int g_words = 0;
/* 记录找到的 impl（用于后续选目标位图） */
static unsigned int g_impl[MAX_HITS];
static unsigned int g_imm_n = 0;

static void scan_magic(void)
{
    int si;
    unsigned int a, end;
    Ls("SCAN1 start segs="); Ld2((unsigned int)nseg); Lnl();
    for (si = 0; si < nseg && g_inn < MAX_HITS && g_words < SCAN_MAX_WORDS; si++) {
        if (!segs[si].w || segs[si].shared) continue;
        a = segs[si].start & ~3u;
        end = segs[si].end & ~3u;
        if (end - a > 0x10000000u) continue;      /* 跳过 >256MB 的怪段 */
        for (; a + 0x34u <= end && g_inn < MAX_HITS && g_words < SCAN_MAX_WORDS; a += 4u) {
            unsigned int v = *(volatile unsigned int *)a;
            g_words++;
            if (v == MAGIC_A || v == MAGIC_B) {
                unsigned int stride = *(volatile unsigned short *)(a + 0x18);
                unsigned int ah = *(volatile unsigned short *)(a + 0x1a);
                unsigned int fmt = *(volatile unsigned short *)(a + 0x1c);
                unsigned int rb = *(volatile unsigned int *)(a + 0x20);
                unsigned int ofs = *(volatile unsigned int *)(a + 0x24);
                unsigned int rx = *(volatile unsigned short *)(a + 4);
                unsigned int ry = *(volatile unsigned short *)(a + 6);
                unsigned int rw = *(volatile unsigned short *)(a + 8);
                unsigned int rh = *(volatile unsigned short *)(a + 10);
                g_ins[g_inn++] = a;
                Ls("BMPIN @"); Lh2(a); Ls(" rect=("); Ld2(rx); Ls(","); Ld2(ry);
                Ls(","); Ld2(rw); Ls(","); Ld2(rh); Ls(")");
                Lkv(" fmt", fmt); Lkv(" stride", stride); Lkv(" ah", ah);
                Lkv(" rowbytes", rb); Lkh(" ofs", ofs); Lnl();
            }
        }
    }
    Ls("SCAN1 done ins="); Ld2(g_inn); Lkv(" words", g_words); Lnl();
}

static void scan_impls(void)
{
    int si, k;
    unsigned int a, end;
    int found = 0;
    unsigned int lo = 0xffffffffu, hi = 0;
    for (k = 0; k < (int)g_inn; k++) {
        if (g_ins[k] < lo) lo = g_ins[k];
        if (g_ins[k] > hi) hi = g_ins[k];
    }
    Lkh("ins range", lo); Lkh("..", hi); Lnl();
    Ls("SCAN2 start (find impl pointing to BitmapIn)");
    Lnl();
    for (si = 0; si < nseg && found < MAX_HITS && g_words < SCAN_MAX_WORDS * 2u; si++) {
        if (!segs[si].w || segs[si].shared) continue;
        a = segs[si].start & ~3u;
        end = segs[si].end & ~3u;
        if (end - a > 0x10000000u) continue;
        for (; a + 4u <= end && found < MAX_HITS && g_words < SCAN_MAX_WORDS * 2u; a += 4u) {
            unsigned int v = *(volatile unsigned int *)a;
            g_words++;
            /* 先做范围过滤（几乎排除全部），再逐一精确比较 */
            if (v < lo || v > hi) continue;
            for (k = 0; k < (int)g_inn; k++) {
                if (v != g_ins[k]) continue;
                {
                    unsigned int impl = a - 4u;
                    unsigned int pix = *(volatile unsigned int *)(impl + 8u);
                    unsigned int refc = *(volatile unsigned int *)(impl + 0x1cu);
                    unsigned int rw = *(volatile unsigned short *)(v + 8);
                    unsigned int rh = *(volatile unsigned short *)(v + 10);
                    unsigned int fmt = *(volatile unsigned short *)(v + 0x1c);
                    Ls("IMPL @"); Lh2(impl); Ls(" in"); Lh2(v);
                    Ls(" rect="); Ld2(rw); Ls("x"); Ld2(rh);
                    Lkv(" fmt", fmt); Lkh(" pix", pix); Lkv(" refc", refc); Lnl();
                    if (g_imm_n < MAX_HITS && rw >= 8 && rh >= 8 && rw <= 128 && rh <= 128) g_impl[g_imm_n++] = impl;
                    found++;
                }
                break;
            }
        }
    }
    Ls("SCAN2 done impl="); Ld2((unsigned int)found); Lkv(" words", g_words); Lnl();
}

/* 诊断模式：把每个 70x55 候选位图涂成不同颜色/花纹，日志记录 index→ofs→颜色。
 * 用户看第 7 槽图标的颜色，即可反查是第几个候选（下一版改成只改它）。 */
static const char *g_color_names[8] = { "RED", "GREEN", "BLUE", "YELLOW",
                                        "MAGENTA", "CYAN", "WHITE", "ORANGE" };
static const unsigned short g_colors[8] = { 0xF800, 0x07E0, 0x001F, 0xFFE0,
                                            0xF81F, 0x07FF, 0xFFFF, 0xFD20 };

static void fill_candidate(unsigned int impl, int idx)
{
    unsigned int in = *(volatile unsigned int *)(impl + 4u);
    unsigned int pix = *(volatile unsigned int *)(impl + 8u);
    unsigned int stride = *(volatile unsigned short *)(in + 0x18u);
    unsigned int ofs = *(volatile unsigned int *)(in + 0x24u);
    unsigned int c1 = g_colors[idx & 7], c2 = g_colors[(idx >> 3) & 7];
    unsigned int y, x;
    unsigned short *d;
    unsigned int rh2 = *(volatile unsigned short *)(in + 0x0au);
    unsigned int rw2 = *(volatile unsigned short *)(in + 0x08u);
    if (rw2 > 128u) rw2 = 128u;
    if (rh2 > 128u) rh2 = 128u;
    if (!in_seg_bs(pix, stride * rh2 * 2u)) {
        Ls("FILL skip unmapped idx="); Ld2((unsigned int)idx); Lkh(" pix", pix); Lnl();
        return;
    }
    d = (unsigned short *)pix;
    for (y = 0; y < rh2; y++) {
        for (x = 0; x < rw2; x++) {
            /* idx<8：纯色；idx>=8：两色 8px 棋盘 */
            unsigned int c = (idx < 8) ? c1 : ((((x >> 3) + (y >> 3)) & 1u) ? c1 : c2);
            d[y * stride + x] = (unsigned short)c;
        }
    }
    m3_cacheflush(pix, pix + stride * rh2 * 2u);
    __asm__ volatile("dsb" ::: "memory");
    Ls("FILL idx="); Ld2((unsigned int)idx); Lkh(" impl", impl); Lkh(" ofs", ofs);
    Ls(" rect="); Ld2(rw2); Ls("x"); Ld2(rh2);
    Ls(" color="); Ls(g_color_names[idx & 7]);
    if (idx >= 8) { Ls("+"); Ls(g_color_names[(idx >> 3) & 7]); }
    Lnl();
}

static void write_icon(void)
{
    unsigned int i, j;
    Lkv("CANDIDATES(<=128px)", g_imm_n); Lnl();
    if (g_imm_n == 0u) { Ls("NO ICON BITMAP"); Lnl(); return; }
    /* 按物理偏移（创建顺序）升序 */
    for (i = 0; i < g_imm_n; i++) {
        unsigned int best = i;
        for (j = i + 1u; j < g_imm_n; j++) {
            unsigned int pa = *(volatile unsigned int *)(*(volatile unsigned int *)(g_impl[j] + 4u) + 0x24u);
            unsigned int pb = *(volatile unsigned int *)(*(volatile unsigned int *)(g_impl[best] + 4u) + 0x24u);
            if (pa < pb) best = j;
        }
        if (best != i) { unsigned int t = g_impl[i]; g_impl[i] = g_impl[best]; g_impl[best] = t; }
    }
    for (i = 0; i < g_imm_n; i++) fill_candidate(g_impl[i], (int)i);
}

static void fix_icons(unsigned int self)
{
    unsigned int tab_cnt;
    static unsigned int upd_logs = 0;
    if (upd_logs < 4u) {
        unsigned int i;
        upd_logs++;
        Ls("UPD self"); Lh2(self); Lnl();
        for (i = 0; i < 8u; i++) { Ls("  self["); Ld2(i); Ls("]="); Lh2(rd(self + i * 4u)); Lnl(); }
        Lkh("  tabs_raw", rd(self + TAB_COUNT_OFF));
        Lkh("  icon_w", rd(self + ICON_OFF));
        Lkh("  fg_w", rd(self + FG_OFF));
        Lnl();
    }
    tab_cnt = rd(self + TAB_COUNT_OFF);
    if (tab_cnt == 0xdeadbeefu) tab_cnt = 7u;
    if (tab_cnt < 7u) return;
    if (g_setimg) {
        g_setimg((void *)(self + ICON_OFF), ICON_RES, 1);
        g_setimg((void *)(self + FG_OFF), FG_RES, 1);
        g_setimg((void *)(self + 0x960u), BG_RES_OK, 0);
    }
    if (g_scanned == 0u) {
        g_scanned = 1u;
        scan_magic();
        if (g_inn) scan_impls();
        write_icon();
    }
}

static int upd_hook(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    int rc = ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig_upd)(a0, a1, a2, a3);
    if (a0) fix_icons(a0);
    return rc;
}

__attribute__((visibility("default")))
int m3_astra_icon_patch_marker(void) { return 0x4d334905; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot, cur, want;
    ensure_log();
    M3_GATE_ENTER();
    Ls("m3_astra_icon_patch: enter\n");
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("no base\n"); return; }
    parse_maps();
    Lkh("vu2", g_vu2); Lkh(" obj", g_obj); Lkv(" segs", (unsigned int)nseg); Lnl();

    {
        unsigned int v = rd(g_obj + SETIMG_GOT);
        if (v != 0xdeadbeefu && v > 0x1000u) {
            g_setimg = (int (*)(void *, unsigned int, int))v;
            Lkh("setImage", v); Lnl();
        } else {
            Ls("setImage GOT fail\n");
        }
    }
    patch_rect(g_vu2 + RECT_TABLE_A, 533u, 0u, 91u, 66u);
    patch_rect(g_vu2 + RECT_TABLE_B, 533u, 0u, 91u, 66u);

    slot = g_vu2 + PAS_VT_BASE + PAS_SLOT_1AC;
    cur = rd(slot);
    want = (g_vu2 + PAS_UPDATE_REAL) | 1u;
    Lkh("slot cur", cur); Lkh(" want", want); Lnl();
    if (cur != want && !(cur > 0x10000000u && cur < 0x20000000u)) {
        Ls("slot identity fail (skip hook)\n");
    } else {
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
