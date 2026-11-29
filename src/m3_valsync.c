/* m3_valsync.c - 节点显示状态实时同步器（会话补丁，独立于 mgr）
 *
 * 背景（docs/37 §八）：mgr 托管已让取值/存值全通（日志实证 MGR get/set），
 * 但行右侧"当前值"显示由节点字段驱动（item[6] 1 基选中 + 选项 state 2/1 +
 * 0xf/0x10 值记录），会话补丁的 set 钩没有回写这些 → 显示不跟随。
 * 本插件从 /tmp/jiritsu/m3cfg2.bin 读当前值，周期性把整棵树的显示状态
 * 同步到值上（无钩子依赖：链挂 rcv 作节拍，转发保底）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_cfg.h"

#define GOT_RCV       0x0126d3e4u
#define ROOT_OFF      0xa673dcu

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w; };
static struct mrange segs[4096];
static int nseg = 0;
static unsigned int g_obj = 0;
static unsigned int g_vu2 = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static volatile unsigned int g_ticks = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7sync.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
    while (i < n && c < 4096) {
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
static void wr32(unsigned int a, unsigned int v)
{
    *(volatile unsigned int *)a = v;
    __asm__ volatile("dsb" ::: "memory");
}

static unsigned int node_proc(unsigned int node)
{
    unsigned int props, recs, last, k;
    if (!in_seg(node, 40u)) return 0;
    props = rd(node + 0x0cu);
    if (!in_seg(props, 8u)) return 0;
    recs = rd(props);
    last = rd(props + 4u);
    if (!in_seg(recs, 12u) || last > 20u) return 0;
    for (k = 0; k <= last; k++)
        if (rd(recs + k * 12u) == 0x0eu) return rd(recs + k * 12u + 8u);
    return 0;
}

static void patch_recs_val(unsigned int node, unsigned int val)
{
    unsigned int props, recs, last, k;
    if (!in_seg(node, 40u)) return;
    props = rd(node + 0x0cu);
    if (!in_seg(props, 8u)) return;
    recs = rd(props);
    last = rd(props + 4u);
    if (!in_seg(recs, 12u) || last > 20u) return;
    for (k = 0; k <= last; k++) {
        unsigned int key = rd(recs + k * 12u);
        if (key == 0x0fu || key == 0x10u) wr32(recs + k * 12u + 8u, val);
    }
}

/* proc → 值（0 基选项序号；开关 0=开 1=关） */
static unsigned int value_for_proc(unsigned int proc, const struct m3_cfg *c)
{
    switch (proc) {
    case 0x7f01u: return c->b[M3_CFGIDX_EV] ? 0u : 1u;
    case 0x7f02u: return c->b[M3_CFGIDX_DUAL] ? 0u : 1u;
    case 0x7f03u: return c->b[M3_CFGIDX_PBFOCUS] ? 0u : 1u;
    case 0x7f0au: return c->b[M3_CFGIDX_TOUCH] ? 0u : 1u;
    case 0x7f04u: return c->b[M3_CFGIDX_SFXMODE] & 3u;
    case 0x7f05u: return c->b[M3_CFGIDX_VOL] % 3u;
    case 0x7f07u: {
        /* 音效索引：从 cur.txt 匹配 */
        char b[40];
        long n = 0;
        unsigned int i;
        int fd = m3_open("/tmp/jiritsu/sounds/cur.txt", M3_O_RDONLY);
        if (fd >= 0) { n = m3_read(fd, b, 39); m3_close(fd); }
        if (n <= 0) return 0;
        b[n] = 0;
        while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) b[--n] = 0;
        if (n >= 7 && b[0] == 'b' && b[1] == 'u') return 0;
        {
            unsigned char dbuf[2048] __attribute__((aligned(8)));
            unsigned int cnt = 0, res = 0;
            fd = m3_open("/tmp/jiritsu/sounds", M3_O_RDONLY);
            if (fd < 0) return 0;
            for (int round = 0; round < 6 && cnt < 16; round++) {
                long m = m3_getdents64(fd, dbuf, sizeof(dbuf));
                long off = 0;
                if (m <= 0) break;
                while (off < m && cnt < 16) {
                    unsigned int reclen = *(unsigned short *)(dbuf + off + 16);
                    unsigned char dtype = dbuf[off + 18];
                    const char *name = (const char *)(dbuf + off + 19);
                    unsigned long l = slen(name);
                    if (dtype == 8u && name[0] != '.' && l > 4 &&
                        name[l - 4] == '.' &&
                        ((name[l - 3] | 0x20) == 'a' || (name[l - 3] | 0x20) == 'w')) {
                        unsigned long k = 0;
                        int match = 1;
                        while (name[k] && b[k] && name[k] == b[k]) k++;
                        if (name[k] != 0 || b[k] != 0) match = 0;
                        cnt++;
                        if (match) res = cnt;
                    }
                    if (!reclen) break;
                    off += reclen;
                }
            }
            m3_close(fd);
            return res;
        }
    }
    default: return 0;
    }
}

static void sync_item(unsigned int item, unsigned int val)
{
    unsigned int ch = rd(item + 4u), cnt = rd(item + 8u), i;
    wr32(item + 0x18u, val + 1u);            /* item[6] = 1 基选中 */
    if (!in_seg(ch, 4u) || cnt == 0u || cnt > 32u) return;
    for (i = 0; i < cnt; i++) {
        unsigned int opt = rd(ch + i * 4u);
        if (!in_seg(opt, 40u)) continue;
        wr32(opt + 0x24u, (i == val) ? 2u : 1u);   /* opt[9] = state */
        patch_recs_val(opt, i);                    /* 选项值记录 = 序号 */
    }
    patch_recs_val(item, val);                     /* 行值记录 = 当前值 */
}

static void sync_tree(void)
{
    struct m3_cfg c;
    unsigned int root = g_vu2 + ROOT_OFF;
    unsigned int ch, cnt, tch, tcnt, p;
    (void)m3_cfg_load(&c);
    ch = rd(root + 4u);
    cnt = rd(root + 8u);
    if (!in_seg(ch, 4u) || cnt < 7u) {
        Ls("SYNC bail1"); Ld2(ch); Ls(" "); Ld2(cnt); Ls(" segs="); Ld2((unsigned)nseg); Lnl();
        return;
    }
    {
        unsigned int tab = rd(ch + 6u * 4u);
        if (!in_seg(tab, 40u)) { Ls("SYNC bail2\n"); return; }
        tch = rd(tab + 4u);
        tcnt = rd(tab + 8u);
        if (!in_seg(tch, 4u) || tcnt == 0u || tcnt > 4u) { Ls("SYNC bail3\n"); return; }
        for (p = 0; p < tcnt; p++) {
            unsigned int page = rd(tch + p * 4u);
            unsigned int pch, pcnt, r;
            if (!in_seg(page, 40u)) continue;
            pch = rd(page + 4u);
            pcnt = rd(page + 8u);
            if (!in_seg(pch, 4u) || pcnt == 0u || pcnt > 16u) continue;
            for (r = 0; r < pcnt; r++) {
                unsigned int item = rd(pch + r * 4u);
                unsigned int proc;
                if (!in_seg(item, 40u)) continue;
                proc = node_proc(item);
                if (proc >= 0x7f01u && proc <= 0x7f0au)
                    sync_item(item, value_for_proc(proc, &c));
            }
        }
    }
    Ls("SYNC tree\n");
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    g_ticks++;
    if ((g_ticks & 127u) == 1u) sync_tree();
    return rc;
}

static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

__attribute__((visibility("default")))
int m3_valsync_marker(void) { return 0x4d330501; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot;
    ensure_log();
    Ls("m3_valsync: enter\n");
    g_obj = find_base("libObj.so");
    g_vu2 = find_base("viewUnified2.so");
    if (!g_obj || !g_vu2) { Ls("no base\n"); return; }
    parse_maps();
    sync_tree();   /* 启动即同步一次 */
    slot = g_obj + GOT_RCV;
    if (in_seg(slot, 4u)) {
        unsigned int cur = rd(slot);
        g_next_rcv = (int (*)(unsigned int, void **, int))cur;
        mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)slot = (unsigned int)&rcv_chain;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("rcv chain on\n");
    }
    Ls("ctor done\n");
}
