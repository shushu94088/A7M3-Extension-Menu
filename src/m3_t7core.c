/* m3_t7core.c - 严格按 A7R3 参考项目实现「原生开关行」
 *
 * 参考：refs/a7r3-ram-extension-menu/src/modules/a7r3_native_tab7.c
 *   1) 自建 40B CmnViewSettingNode 树：Tab → Page → Item → Option(on/off)
 *   2) CmnViewProcessDataMgr 虚表拷贝，托管自定义 proc_id
 *      +0x0c getValue  +0x24/+0x2c isGrayout  +0x34/+0x38 isDisable
 *      +0x44 setValue  +0x54 exec
 *   3) setText(res) GOT 钩子 → 合成 UTF-8 字符串
 *
 * A7M3 差异：
 *   - 节点 vptr 每次开机不同 → 从原生 item 读
 *   - 属性容器第二字段是「含末索引」→ 记录条数取偶数（last = count-1）
 *   - mgr 单例在 viewUnified2 的 .bss（guard/inst/vptr 与 A7R3 不同址，已探针确认）
 *
 * 安装位置：第 1 大类第 1 页第 1 行（便于同屏对比原生行）
 */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF      0xa673dcu
#define TEXT_GOT      0x8e5ae8u
#define LIBOBJ_SETTEXT        0x10dcc5u
#define LIBOBJ_SETTEXT_DIRECT 0x10d26bu
#define MGR_GUARD     0xa61c14u
#define MGR_INST      0xa61c18u
#define MGR_VT        0x87f720u
#define VT_WORDS      28u

#define KEYB_GOT      0x8e3e58u          /* InputService::setPhysicalKeyInh(int,bool) */

#define STR_TITLE_ID 0x7f010001u
#define STR_GUIDE_ID 0x7f010011u
#define STR_ON       0x0204e109u
#define STR_OFF      0x0204e0d2u

#define PROC_ID      0x7f01
#define STYLE_OFF    1u                   /* 状态字节 0 = 关闭 */

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; int w; };
static struct mrange segs[1024];
static int nseg = 0;

static unsigned int g_vu2 = 0;
static void (*g_real_st)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static void (*g_key_inh)(int, int) = 0;
static unsigned int g_state = STYLE_OFF;
static unsigned int g_logs = 0;

/* ---- 自建节点（全局常驻） ---- */
static unsigned int N_ITEM[10] __attribute__((aligned(4)));
static unsigned int N_OPT[2][10] __attribute__((aligned(4)));
static unsigned int A_ITEM_CH[2] __attribute__((aligned(4)));
static unsigned int A_R_ITEM[16] __attribute__((aligned(4)));
static unsigned int A_R_OPT[2][16] __attribute__((aligned(4)));
static unsigned int A_P_ITEM[2] __attribute__((aligned(4)));
static unsigned int A_P_OPT[2][2] __attribute__((aligned(4)));

/* ---- mgr 虚表拷贝 ---- */
static unsigned int MGR_VT_COPY[VT_WORDS] __attribute__((aligned(4)));
static unsigned int g_orig_vptr = 0;
static volatile unsigned int *g_inst_slot = 0;
static unsigned int g_orig_get = 0, g_orig_set = 0, g_orig_exec = 0;
static unsigned int g_orig_gray1 = 0, g_orig_gray2 = 0, g_orig_dis1 = 0, g_orig_dis2 = 0;

static unsigned long m3_slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7core.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_slen(s)); }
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
    unsigned long nl = m3_slen(name), i = 0;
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

/* ---------------- mgr 钩子 ---------------- */
typedef int (*get_fn)(void *, int, int *);
typedef int (*set_fn)(void *, int, int);
typedef int (*exec_fn)(void *, int);
typedef int (*q_fn)(void *, int);
typedef int (*qv_fn)(void *, int, int);

static void apply_ev(void)
{
    if (g_key_inh) {
        g_key_inh(0x70d2, (int)g_state);
        g_key_inh(0x70d3, (int)g_state);
    }
}

static int h_get(void *m, int proc, int *out)
{
    if (proc == PROC_ID) {
        if (out) *out = (int)g_state;
        if (g_logs++ < 80u) { Ls("GET p="); Ld2((unsigned int)proc); Lkv(" v", g_state); Lnl(); }
        return 1;
    }
    return ((get_fn)g_orig_get)(m, proc, out);
}
static int h_set(void *m, int proc, int val)
{
    if (proc == PROC_ID) {
        g_state = (val == 0) ? 0u : 1u;
        apply_ev();
        if (g_logs++ < 80u) { Ls("SET p="); Ld2((unsigned int)proc); Lkv(" v", (unsigned int)val); Lkv(" ->", g_state); Lnl(); }
        return 1;
    }
    return ((set_fn)g_orig_set)(m, proc, val);
}
static int h_exec(void *m, int proc)
{
    if (proc == PROC_ID) {
        if (g_logs++ < 80u) { Ls("EXEC p="); Ld2((unsigned int)proc); Lnl(); }
        return 1;
    }
    return ((exec_fn)g_orig_exec)(m, proc);
}
static int h_gray1(void *m, int proc)
{
    if (proc == PROC_ID) return 0;
    return ((q_fn)g_orig_gray1)(m, proc);
}
static int h_gray2(void *m, int proc, int val)
{
    if (proc == PROC_ID) return 0;
    return ((qv_fn)g_orig_gray2)(m, proc, val);
}
static int h_dis1(void *m, int proc)
{
    if (proc == PROC_ID) return 0;
    return ((q_fn)g_orig_dis1)(m, proc);
}
static int h_dis2(void *m, int proc, int val)
{
    if (proc == PROC_ID) return 0;
    return ((qv_fn)g_orig_dis2)(m, proc, val);
}

/* ---------------- 树 ---------------- */
static unsigned int rec(unsigned int *arr, unsigned int i, unsigned int key, unsigned int kind, unsigned int val)
{
    arr[i * 3u] = key;
    arr[i * 3u + 1u] = kind;
    arr[i * 3u + 2u] = val;
    return i + 1u;
}
static void node_init(unsigned int *n, unsigned int vptr, unsigned int children, unsigned int count,
                      unsigned int props, unsigned int parent, unsigned int depth,
                      unsigned int idx, unsigned int state)
{
    n[0] = vptr; n[1] = children; n[2] = count; n[3] = props; n[4] = parent;
    n[5] = depth; n[6] = 0xffffffffu; n[7] = idx; n[8] = idx; n[9] = state;
}

static const char *lookup(unsigned int id)
{
    if (id == STR_TITLE_ID) return "EV 拨盘屏蔽";
    if (id == STR_GUIDE_ID) return "屏蔽EV拨盘防误触";
    return 0;
}
static void settext_hook(void *sprite, unsigned id)
{
    const char *cs = lookup(id);
    if (cs && g_direct) { g_direct(sprite, cs); return; }
    if (g_real_st) g_real_st(sprite, id);
}

__attribute__((visibility("default")))
int m3_t7core_marker(void) { return 0x4d3300c1; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_t7core: enter\n");
    g_vu2 = find_base("viewUnified2.so");
    unsigned int obj = find_base("libObj.so");
    if (!g_vu2 || !obj) { Ls("no base\n"); return; }
    parse_maps();

    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch = rd(root + 4u);
    unsigned int cat0 = in_seg(ch, 4u) ? rd(ch) : 0;
    unsigned int cch = in_seg(cat0, 40u) ? rd(cat0 + 4u) : 0;
    unsigned int page0 = in_seg(cch, 4u) ? rd(cch) : 0;
    unsigned int pch = in_seg(page0, 40u) ? rd(page0 + 4u) : 0;
    unsigned int item0 = in_seg(pch, 4u) ? rd(pch) : 0;
    if (!in_seg(page0, 40u) || !in_seg(item0, 40u) || !in_w(pch, 4u)) { Ls("layout mismatch\n"); return; }

    unsigned int vptr = rd(item0);
    Lkh("vptr", vptr); Lkh("page0", page0); Lkh("item0", item0); Lnl();

    /* ---- 1. 自建节点 ---- */
    for (unsigned int i = 0; i < 2u; i++) {
        unsigned int n = 0;
        n = rec(A_R_OPT[i], n, 0x00u, 0u, i == 0u ? STR_ON : STR_OFF);
        n = rec(A_R_OPT[i], n, 0x0bu, 1u, 0u);
        n = rec(A_R_OPT[i], n, 0x0cu, 1u, 1u);
        n = rec(A_R_OPT[i], n, 0x0fu, 1u, i);
        n = rec(A_R_OPT[i], n, 0x10u, 1u, i);
        A_P_OPT[i][0] = (unsigned int)&A_R_OPT[i][0];
        A_P_OPT[i][1] = n - 1u;
        node_init(N_OPT[i], vptr, 0u, 0u, (unsigned int)&A_P_OPT[i][0],
                  (unsigned int)&N_ITEM[0], 5u, 1u, (i == 0u) ? 2u : 1u);
    }
    {
        unsigned int n = 0;
        n = rec(A_R_ITEM, n, 0x00u, 0u, STR_TITLE_ID);
        n = rec(A_R_ITEM, n, 0x06u, 0u, STR_GUIDE_ID);
        n = rec(A_R_ITEM, n, 0x0bu, 1u, 2u);
        n = rec(A_R_ITEM, n, 0x0cu, 1u, 0u);       /* 样式 0：二级选项列表 */
        n = rec(A_R_ITEM, n, 0x0eu, 1u, PROC_ID);
        n = rec(A_R_ITEM, n, 0x20u, 1u, 0u);
        A_P_ITEM[0] = (unsigned int)&A_R_ITEM[0];
        A_P_ITEM[1] = n - 1u;
    }
    A_ITEM_CH[0] = (unsigned int)&N_OPT[0][0];
    A_ITEM_CH[1] = (unsigned int)&N_OPT[1][0];
    node_init(N_ITEM, vptr, (unsigned int)&A_ITEM_CH[0], 2u, (unsigned int)&A_P_ITEM[0], 0u, 4u, 1u, 1u);

    /* ---- 2. setText 钩子 ---- */
    g_direct = (void (*)(void *, const char *))(obj + LIBOBJ_SETTEXT_DIRECT);
    {
        unsigned int slot = g_vu2 + TEXT_GOT;
        if (in_seg(slot, 4u) && in_w(slot, 4u)) {
            g_real_st = (void (*)(void *, unsigned))rd(slot);
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)slot = (unsigned int)&settext_hook;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text hook ok\n");
        } else {
            Ls("text got bad\n");
        }
    }

    /* ---- 3. 按键屏蔽 API ---- */
    {
        unsigned int s = g_vu2 + KEYB_GOT;
        if (in_seg(s, 4u)) { g_key_inh = (void (*)(int, int))rd(s); }
        Lkh("key_inh", (unsigned int)g_key_inh); Lnl();
    }

    /* ---- 4. mgr 虚表拷贝 ---- */
    {
        unsigned int guard = g_vu2 + MGR_GUARD;
        unsigned int inst = g_vu2 + MGR_INST;
        unsigned int vt = g_vu2 + MGR_VT;
        unsigned int gb = rd(guard) & 0xffu;
        unsigned int iv = rd(inst);
        Lkh("guard_b", gb); Lkh("inst_vptr", iv); Lkh("vt", vt); Lnl();
        if (gb != 1u || iv != vt || !in_seg(vt - 8u, VT_WORDS * 4u) || !in_w(inst, 4u)) {
            Ls("mgr identity mismatch -> skip\n");
        } else {
            for (unsigned int k = 0; k < VT_WORDS; k++) MGR_VT_COPY[k] = rd(vt - 8u + k * 4u);
            g_orig_get  = MGR_VT_COPY[3];
            g_orig_gray1 = MGR_VT_COPY[9];
            g_orig_gray2 = MGR_VT_COPY[11];
            g_orig_dis1 = MGR_VT_COPY[13];
            g_orig_dis2 = MGR_VT_COPY[14];
            g_orig_set  = MGR_VT_COPY[17];
            g_orig_exec = MGR_VT_COPY[21];
            Lkh("get", g_orig_get); Lkh("set", g_orig_set); Lkh("exec", g_orig_exec); Lnl();
            MGR_VT_COPY[3] = (unsigned int)&h_get;
            MGR_VT_COPY[9] = (unsigned int)&h_gray1;
            MGR_VT_COPY[11] = (unsigned int)&h_gray2;
            MGR_VT_COPY[13] = (unsigned int)&h_dis1;
            MGR_VT_COPY[14] = (unsigned int)&h_dis2;
            MGR_VT_COPY[17] = (unsigned int)&h_set;
            MGR_VT_COPY[21] = (unsigned int)&h_exec;
            g_orig_vptr = iv;
            g_inst_slot = (volatile unsigned int *)inst;
            mprotect_rw(inst & ~0xFFFu, 0x1000u, 3);
            *g_inst_slot = (unsigned int)&MGR_VT_COPY[2];
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("mgr hook ok\n");
        }
    }

    /* ---- 5. 换行 ---- */
    *(volatile unsigned int *)pch = (unsigned int)&N_ITEM[0];
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("swap ok\n");
    Ls("ctor done\n");
}
