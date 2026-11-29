/* m3_probe35.c - 只读探针：为「按 A7R3 参考项目重做原生第 7 类」收集数据
 *
 * 严格只读：不写任何节点、不装功能钩子、不改 GOT。
 * 只做两件“旁观”的事：
 *   1. 读 /proc/self/maps → viewUnified2 / libObj 基址、mgr 单例与虚表身份、根节点、第 1 大类的节点 vptr
 *   2. 临时把 setText(res) 的 GOT 指向本插件，记录 UI 线程里“行标题/行值”调用的 lr 与 sprite，
 *      记录完立刻原样还原 GOT（窗口极短）
 *
 * 输出：/tmp/jiritsu/tab7ref.txt
 */
#include "m3_sys.h"
#include "m3_log.h"

#define GOT_SETTEXT  0x8e5ae8u          /* viewUnified2 GOT: GEN_Label::setText(unsigned) */
#define ROOT_OFF     0xa673dcu          /* 静态菜单根节点 */
#define MGR_GUARD    0xa61c14u
#define MGR_INST     0xa61c18u
#define MGR_VT       0x87f720u
#define MLT_VT       0x8d5498u
#define MLT_SLOT1AC  0x1acu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0, g_obj = 0;
static unsigned int g_value_lr = 0x5829c7u;   /* 上次捕获的值标签返回点偏移 */
static unsigned int g_saved_got = 0;
static int g_hooked = 0;
static unsigned int g_calls = 0, g_logs = 0;
static void (*g_real)(void *, unsigned) = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7ref.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
        int w = 0;
        if (p + 2 < le && mbuf[p] == ' ') w = (mbuf[p + 2] == 'w');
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

/* ---- 旁观钩子：记录后立即还原 ---- */
static void restore_got(void)
{
    if (!g_hooked) return;
    g_hooked = 0;
    if (g_saved_got) {
        mprotect_rw((g_vu2 + GOT_SETTEXT) & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)(g_vu2 + GOT_SETTEXT) = g_saved_got;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
    }
}

static void watch_hook(void *sprite, unsigned id)
{
    unsigned int lr = (unsigned int)__builtin_return_address(0);
    g_calls++;
    if (g_logs < 120u) {
        g_logs++;
        Ls("LR id="); Lh2(id); Ls(" lr="); Lh2(lr - g_vu2);
        Ls(" sp="); Lh2((unsigned int)sprite); Lnl();
    }
    if (g_calls >= 6u) restore_got();
    if (g_real) g_real(sprite, id);
}

static void dump_root(void)
{
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cnt = rd(root + 8u);
    Ls("ROOT"); Lkh(" addr", root); Lkh(" ch", ch); Lkv(" count", cnt);
    Lkh(" vptr", rd(root)); Lnl();
    if (!in_seg(ch, 6u * 4u)) { Ls("ROOT ch unmapped\n"); return; }
    for (unsigned int i = 0; i < cnt && i < 8u; i++) {
        unsigned int c = rd(ch + i * 4u);
        if (!in_seg(c, 40u)) { Ls("CAT bad\n"); continue; }
        unsigned int cc = rd(c + 4u);
        unsigned int cn = rd(c + 8u);
        unsigned int cp = rd(c + 0x0cu);
        unsigned int page0 = in_seg(cc, 4u) ? rd(cc) : 0;
        unsigned int item0 = in_seg(page0, 40u) ? (in_seg(rd(page0 + 4u), 4u) ? rd(rd(page0 + 4u)) : 0) : 0;
        Ls("CAT"); Lkv(" i", i); Lkh(" n", c); Lkv(" cnt", cn);
        Lkh(" vptr", rd(c)); Lkh(" props", cp); Lkv(" pn", rd(cp + 4u));
        Lkh(" page0", page0); Lkh(" item0", item0); Lnl();
        if (in_seg(cp, 8u) && in_seg(rd(cp), 12u)) {
            unsigned int r = rd(cp);
            unsigned int n = rd(cp + 4u);
            for (unsigned int k = 0; k < n && k < 8u; k++) {
                Ls("   CATPROP"); Lkv(" key", rd(r + k * 12u));
                Lkv(" kind", rd(r + k * 12u + 4u));
                Lkh(" val", rd(r + k * 12u + 8u)); Lnl();
            }
        }
        if (i == 0u && in_seg(item0, 40u)) {
            Ls("   ITEM0"); Lkv(" cnt", rd(item0 + 8u)); Lkh(" props", rd(item0 + 0x0cu));
            Lkv(" sel", rd(item0 + 0x18u)); Lkv(" idx", rd(item0 + 0x20u)); Lkv(" st", rd(item0 + 0x24u)); Lnl();
            unsigned int ip = rd(item0 + 0x0cu);
            if (in_seg(ip, 8u) && in_seg(rd(ip), 12u)) {
                unsigned int r = rd(ip);
                unsigned int n = rd(ip + 4u);
                for (unsigned int k = 0; k < n && k < 8u; k++) {
                    Ls("   ITEMPROP"); Lkv(" key", rd(r + k * 12u));
                    Lkv(" kind", rd(r + k * 12u + 4u));
                    Lkh(" val", rd(r + k * 12u + 8u)); Lnl();
                }
            }
            unsigned int ich = rd(item0 + 4u);
            if (in_seg(ich, 4u)) {
                unsigned int o0 = rd(ich);
                Ls("   OPT0"); Lkh(" n", o0); Lkh(" props", in_seg(o0, 40u) ? rd(o0 + 0x0cu) : 0);
                if (in_seg(o0, 40u)) {
                    unsigned int op = rd(o0 + 0x0cu);
                    if (in_seg(op, 8u) && in_seg(rd(op), 12u)) {
                        unsigned int r = rd(op);
                        unsigned int n = rd(op + 4u);
                        for (unsigned int k = 0; k < n && k < 10u; k++) {
                            Ls("   OPT0PROP"); Lkv(" key", rd(r + k * 12u));
                            Lkv(" kind", rd(r + k * 12u + 4u));
                            Lkh(" val", rd(r + k * 12u + 8u)); Lnl();
                        }
                    }
                }
                Lnl();
            }
        }
    }
}

static void dump_mgr(void)
{
    unsigned int guard = g_vu2 + MGR_GUARD;
    unsigned int inst = g_vu2 + MGR_INST;
    unsigned int vt = g_vu2 + MGR_VT;
    Ls("MGR"); Lkh(" guard", guard); Lkv(" guard_byte", rd(guard) & 0xffu);
    Lkh(" inst", inst); Lkh(" vt_expected", vt); Lkh(" inst_vptr", rd(inst)); Lnl();
    if (!in_seg(vt - 8u, 28u * 4u)) { Ls("MGR vt unmapped\n"); return; }
    Ls("MGRVT");
    for (unsigned int k = 0; k < 28u; k++) Lkh("", rd(vt - 8u + k * 4u));
    Lnl();
}

static void dump_mlt_slot(void)
{
    unsigned int slot = g_vu2 + MLT_VT + MLT_SLOT1AC;
    Ls("MLTSLOT"); Lkh(" slot", slot); Lkh(" cur", rd(slot));
    Ls(" off="); Lh2(rd(slot) - g_vu2); Lnl();
    Ls("SETTEXT_GOT"); Lkh(" slot", g_vu2 + GOT_SETTEXT); Lkh(" cur", rd(g_vu2 + GOT_SETTEXT));
    Ls(" off="); Lh2(rd(g_vu2 + GOT_SETTEXT) - g_vu2); Lnl();
    Lkh(" VALUE_LR", g_vu2 + g_value_lr); Lnl();
}

__attribute__((visibility("default")))
int m3_probe35_marker(void) { return 0x4d3300a5; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_probe35: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    g_obj = find_base("libObj.so");
    if (!g_vu2 || !g_obj) { Ls("no base\n"); return; }
    parse_maps();
    Lkh("vu2", g_vu2); Lkh("obj", g_obj); Lkv("segs", (unsigned int)nseg); Lnl();

    dump_root();
    dump_mgr();
    dump_mlt_slot();

    unsigned int slot = g_vu2 + GOT_SETTEXT;
    if (in_seg(slot, 4u) && in_w(slot, 4u)) {
        g_saved_got = *(volatile unsigned int *)slot;
        g_real = (void (*)(void *, unsigned))g_saved_got;
        mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
        g_hooked = 1;
        *(volatile unsigned int *)slot = (unsigned int)&watch_hook;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("watch installed (few calls)\n");
    } else {
        Ls("settext got not writable\n");
    }
    Ls("ctor done\n");
}
