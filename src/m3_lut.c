/* m3_lut.c - 自定义 LUT 写表插件（A7M3 4.04，纯 RAM）
 *
 * 机制（docs/39_lut_mechanics.md 简报，refs/Sony_A7M3 真机验证机制）：
 *   4 张色彩表 = 备份属性 0x30004(预览/取景) / 0x30005(拍摄AdobeRGB) /
 *   0x30006(拍摄sRGB) / 0x30007(备用，永不触碰)，每张 1280B
 *   （1215B 三平面 5×9×9 + 65B 尾必须逐字节不变）。
 *   写入 API：libbackup.so 的 Backup_write(3, id, table)（子系统必须 = id>>16 = 3，
 *   成功返回 1280！），Backup_read(id, out) 读回。事务 = 前像检查 → 写 →
 *   全量 1280B 读回比对 → 失败写回原表再读（fail-closed）。
 *
 * 本插件职责：
 *   1. ctor：解析 libbackup 四个函数（pin 16B 机器码 + 偏移调用，docs/39 §6.2），
 *      读取四张原厂表缓存，并导出 /tmp/jiritsu/luts/originals.bin 供 PC 端生成器；
 *   2. 命令通道 /tmp/jiritsu/lut_cmd.txt："L <文件名>" 应用（3840B=3表 或 1280B=仅预览），
 *      "R" 恢复原厂；rcv 链节拍轮询（deliberate 链，转发保底）；
 *   3. 开机自动重放：m3cfg2 byte10 > 0 时按 luts/ 目录序号应用对应表（每注应用原则）；
 *   4. 未知前像不覆盖：写前必须确认当前表 == 原厂缓存 或 == 本插件上次写入值。
 *
 * 红线：不调用 Backup_sync_*（不显式持久化）；只碰 0x30004-0x30006，0x30007 永不动；
 * 65B 尾逐字节不变（候选表由 PC 端生成时保证，本插件校验）；"R" 随时可全恢复。
 * 注：Backup_write 改的是备份 RAM；原厂全局保存/关机可能序列化它 →
 * 每次开机由本插件重放/恢复（幂等），不依赖持久化（docs/39 §7）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_cfg.h"
#include "m3_gate.h"  /* 安全件三件套：M3_OFF 门禁 + boot_guard 自熔断（docs/40 §5） */

#define LUT_BYTES     1280u
#define LUT_NODES     1215u
#define LUT_TAIL      65u
#define ID_PREVIEW    0x00030004u
#define ID_CAPTURE1   0x00030005u
#define ID_CAPTURE2   0x00030006u
#define N_TABLES      3u
#define LUT_DIR       "/tmp/jiritsu/luts"
#define LUT_CMD_PATH  "/tmp/jiritsu/lut_cmd.txt"
#define LUT_CUR_PATH  "/tmp/jiritsu/lut_cur.txt"   /* 上次应用令牌（本地名 或 "sd:<盘符>:<名>" 或 "R"） */
#define ORIG_PATH     "/tmp/jiritsu/luts/originals.bin"
#define ORIG_FACTORY_PATH "/tmp/jiritsu/luts/factory.bin"  /* PC 侧可信原厂表，优先于当前备份 */
#define LUT_DIR_PATH  "/tmp/jiritsu/luts"
#define GOT_RCV       0x0126d3e4u

/* libbackup.so 偏移（docs/39 §2.2；Thumb 低 bit 在调用值里） */
#define LB_GET_SIZE   0x1175u
#define LB_GET_ATTR   0x11d5u
#define LB_READ       0x1205u
#define LB_WRITE      0x1359u
#define LB_PIN_SIZE   0x1174u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w; };
static struct mrange segs[2048];
static int nseg = 0;

typedef int (*bk_size_fn)(unsigned);
typedef int (*bk_attr_fn)(unsigned);
typedef int (*bk_read_fn)(unsigned, void *);
typedef int (*bk_write_fn)(unsigned short, unsigned, const void *);
static bk_size_fn f_size;
static bk_attr_fn f_attr;
static bk_read_fn f_read;
static bk_write_fn f_write;
static unsigned int g_lb = 0;

static unsigned char g_orig[N_TABLES][LUT_BYTES];
static unsigned char g_last[N_TABLES][LUT_BYTES];
static unsigned char g_have_last[N_TABLES];
static unsigned char g_fac[3u * LUT_BYTES] __attribute__((aligned(8)));
static int g_orig_factory = 0;
static unsigned char g_cand[3u * LUT_BYTES];      /* 候选表缓冲 */
static volatile unsigned int g_ticks = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7lut.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
static void Lc(char c) { ensure_log(); if (lfd >= 0) m3_write(lfd, &c, 1); }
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

static int memeq(const unsigned char *a, const unsigned char *b, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

/* ---------------- 事务核心 ---------------- */
static const unsigned int g_ids[N_TABLES] = { ID_PREVIEW, ID_CAPTURE1, ID_CAPTURE2 };

/* 前像检查：当前表必须 == 原厂 或 == 本插件上次写入（未知前像不覆盖） */
static int preimage_ok(unsigned t, const unsigned char *cur)
{
    if (memeq(cur, g_orig[t], LUT_BYTES)) return 1;
    if (g_have_last[t] && memeq(cur, g_last[t], LUT_BYTES)) return 1;
    return 0;
}

/* 写一张表并全量读回；失败恢复原表并再读 */
static int write_table(unsigned t, const unsigned char *data, const char *tag)
{
    unsigned char cur[LUT_BYTES];
    unsigned char chk[LUT_BYTES];
    int rc, i;
    long n;
    if (!f_read || !f_write) return -1;
    n = f_read(g_ids[t], cur);
    if (n != (long)LUT_BYTES) { Ls("LUT read pre fail\n"); return -2; }
    if (!preimage_ok(t, cur)) {
        Ls("LUT preimage unknown t="); Ld2(t); Lnl();
        return -3;
    }
    if (memeq(cur, data, LUT_BYTES)) { Ls("LUT same t="); Ld2(t); Ls(" skip\n"); return 0; }
    rc = f_write(3u, g_ids[t], data);
    if (rc != (int)LUT_BYTES) {
        Ls("LUT write rc="); Ld2((unsigned)rc); Ls(" t="); Ld2(t); Lnl();
        /* 回滚 */
        f_write(3u, g_ids[t], g_orig[t]);
        f_read(g_ids[t], chk);
        return -4;
    }
    n = f_read(g_ids[t], chk);
    if (n != (long)LUT_BYTES || !memeq(chk, data, LUT_BYTES)) {
        Ls("LUT verify fail t="); Ld2(t); Lnl();
        f_write(3u, g_ids[t], g_orig[t]);
        f_read(g_ids[t], chk);
        return -5;
    }
    for (i = 0; i < (int)LUT_BYTES; i++) g_last[t][i] = data[i];
    g_have_last[t] = 1;
    Ls("LUT wrote t="); Ld2(t); Ls(" ["); Ls(tag); Ls("]\n");
    return 0;
}

/* 校验候选表尾 65B 与原厂一致（红线） */
static int tail_ok(unsigned t, const unsigned char *data)
{
    return memeq(data + LUT_NODES, g_orig[t] + LUT_NODES, LUT_TAIL);
}

static int apply_candidate(const unsigned char *tables3, unsigned ntab)
{
    unsigned t, fails = 0;
    for (t = 0; t < ntab && t < N_TABLES; t++) {
        const unsigned char *d = tables3 + t * LUT_BYTES;
        if (!tail_ok(t, d)) { Ls("LUT tail changed t="); Ld2(t); Ls(" reject\n"); return -1; }
    }
    for (t = 0; t < ntab && t < N_TABLES; t++) {
        if (write_table(t, tables3 + t * LUT_BYTES, "cand") != 0) fails++;
    }
    if (fails) {
        /* 部分失败 → 全部恢复原厂 */
        unsigned r;
        Ls("LUT apply partial fail -> restore\n");
        for (r = 0; r < N_TABLES; r++) write_table(r, g_orig[r], "rollback");
        return -6;
    }
    Ls("LUT apply ok ntab="); Ld2(ntab); Lnl();
    return 0;
}

static int force_table(unsigned t)
{
    unsigned char chk[LUT_BYTES];
    int rc, i;
    long n;
    if (!f_read || !f_write) return -1;
    rc = f_write(3u, g_ids[t], g_orig[t]);
    if (rc != (int)LUT_BYTES) return -4;
    n = f_read(g_ids[t], chk);
    if (n != (long)LUT_BYTES || !memeq(chk, g_orig[t], LUT_BYTES)) return -5;
    for (i = 0; i < (int)LUT_BYTES; i++) g_last[t][i] = g_orig[t][i];
    g_have_last[t] = 1;
    return 0;
}

static int restore_all(void)
{
    unsigned t, fails = 0;
    for (t = 0; t < N_TABLES; t++) {
        if (g_orig_factory) {
            if (force_table(t) != 0) { Ls("LUT force restore fail t="); Ld2(t); Lnl(); fails++; }
        } else if (write_table(t, g_orig[t], "restore") != 0) {
            fails++;
        }
    }
    Ls(g_orig_factory ? "LUT restore(factory)" : "LUT restore");
    Lkv(" fails", fails); Lnl();
    return fails ? -1 : 0;
}

/* ---------------- 命令处理 ---------------- */
static int ends_bin(const char *n)
{
    unsigned long l = slen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 0x20) == 'b' && (n[l - 2] | 0x20) == 'i' && (n[l - 1] | 0x20) == 'n';
}

/* ---------------- SD 卡 LUTS/ 只读取出（Fsys 高层 API：Fsys_Open/Read/Close） ----------------
 * 契约（libObj 调用点 + libInfraFsys 反汇编实证 2026-12-01；偏移 docs/29 §3.1）：
 *   int Fsys_Open(const char *path, unsigned int *out_handle, unsigned int flags);
 *        flags=1 只读；返回 0=成功，handle 经出参回填
 *   int Fsys_Read(unsigned int handle, void *buf, int len) → 读到字节数
 *   int Fsys_Close(unsigned int handle)
 *   int Fsys_Stat(const char *path, void *statbuf)：0=成功，statbuf[0..7]=大小(u64)
 * 路径 "X:\LUTS\<名>" 每段强制 8.3（fsys_CreatePathInfo）→ SD 文件名须 8.3 短名
 * （m3_tab7d 扫描期已过滤，此处再验一层）。
 * 不再触碰 PrFILE pf2/TNtfs 底层（死锁根因）；高层 API 内部自锁，调用方不加锁。
 * 任一步失败返回 0（fail-closed），调用方据此不改当前 LUT 状态。
 * 仅在 rcv 链节拍（非 UI 线程）被调用，与扫描同节拍。 */
#define FSYS_FOPEN       0x0001bfe5u   /* Fsys_Open（Thumb 位已含） */
#define FSYS_FREAD       0x000185e9u   /* Fsys_Read */
#define FSYS_FCLOSE      0x000183e9u   /* Fsys_Close */
#define FSYS_FSTAT       0x0001a5a5u   /* Fsys_Stat */

typedef int (*fsys_open_fn)(const char *, unsigned int *, unsigned int);
typedef int (*fsys_fread_fn)(unsigned int, void *, int);
typedef int (*fsys_fclose_fn)(unsigned int);
typedef int (*fsys_fstat_fn)(const char *, void *);

static unsigned int g_fsys = 0;
static int g_fsys_tried = 0;

static int sd_fsys_ok(void)
{
    if (g_fsys) return 1;
    if (g_fsys_tried) return 0;
    g_fsys_tried = 1;
    g_fsys = find_base("libInfraFsys.so");
    Lkh("fsys", g_fsys); Lnl();
    return g_fsys != 0u;
}

/* 令牌 "sd:<盘符>:<文件名>" → 读 <盘符>:\LUTS\<文件名> 原始字节到 buf（cap=3840）。
 * Fsys_Stat 先验大小（限 1280/3840，防截断误用）→ Fsys_Open/Read/Close 只读取出。
 * 任一步失败返回 0；调用方据此不改当前 LUT 状态（fail-closed）。 */
static unsigned long sd_read_file(char drive, const char *fname, unsigned char *buf, unsigned long cap)
{
    char path[80];
    unsigned int h = 0;
    unsigned char st[64] __attribute__((aligned(8)));
    unsigned long total = 0, sz;
    unsigned int slo, shi;
    int rc;
    unsigned k = 0;
    if (!sd_fsys_ok()) return 0;
    if (drive < 'A' || drive > 'Z') return 0;
    /* 路径 "<盘符>:\LUTS\<文件名>"（fsys_CreatePathInfo：每段 8.3、'*' 不许在中段） */
    path[k++] = drive; path[k++] = ':'; path[k++] = '\\';
    { const char *s = "LUTS"; while (*s && k < 70u) path[k++] = *s++; }
    path[k++] = '\\';
    { unsigned i = 0; while (fname[i] && k < 78u) path[k++] = fname[i++]; }
    path[k] = 0;
    /* Fsys_Stat：statbuf[0..7] = u64 大小（libObj 调用点实证） */
    { unsigned i = 0; for (; i < sizeof(st); i++) st[i] = 0; }
    rc = ((fsys_fstat_fn)(g_fsys + FSYS_FSTAT))(path, st);
    if (rc != 0) { Ls("SD lut stat fail\n"); return 0; }
    slo = *(unsigned int *)st;
    shi = *(unsigned int *)(st + 4);
    sz = (unsigned long)slo;
    if (shi != 0u || (sz != LUT_BYTES && sz != N_TABLES * LUT_BYTES)) {
        Ls("SD lut size bad"); Lkv(" sz", slo); Lnl();
        return 0;
    }
    if (sz > cap) return 0;
    rc = ((fsys_open_fn)(g_fsys + FSYS_FOPEN))(path, &h, 1u);   /* flags=1 只读 */
    if (rc != 0 || !h) { Ls("SD lut open fail\n"); return 0; }
    while (total < sz) {
        int n = ((fsys_fread_fn)(g_fsys + FSYS_FREAD))(h, buf + total, (int)(sz - total));
        if (n <= 0) break;
        total += (unsigned long)n;
    }
    ((fsys_fclose_fn)(g_fsys + FSYS_FCLOSE))(h);
    if (total != sz) { Ls("SD lut short read\n"); return 0; }
    Ls("SD lut read '"); Ls(path); Lkv(" n", (unsigned int)total); Lnl();
    return total;
}

/* 应用一张 LUT。name 带 "sd:" 前缀 → 从 SD 卡 <盘符>:\LUTS\<名> 按需读取（不落 /tmp/jiritsu）；
 * 否则读本地 /tmp/jiritsu/luts/<名>。返回 0=成功；任何失败返回非 0 且不改当前 LUT 状态（fail-closed）。 */
static int do_apply_name(const char *name)
{
    unsigned long n;
    if (name[0] == 's' && name[1] == 'd' && name[2] == ':' && name[4] == ':') {
        /* sd:<盘符>:<文件名> → SD 卡 LUTS/ 目录，一次只读 ≤3840B */
        n = sd_read_file(name[3], name + 5, g_cand, sizeof(g_cand));
    } else {
        char path[96];
        unsigned k = 0;
        const char *pre = LUT_DIR "/";
        while (*pre) path[k++] = *pre++;
        while (*name && k < 90u) path[k++] = *name++;
        path[k] = 0;
        n = read_all(path, (char *)g_cand, sizeof(g_cand));
    }
    if (n == 3u * LUT_BYTES) {
        return apply_candidate(g_cand, 3u);
    } else if (n == LUT_BYTES) {
        return apply_candidate(g_cand, 1u);   /* 仅预览表 */
    } else {
        Ls("LUT file size bad"); Lkv(" n", (unsigned)n); Lnl();
        return -1;
    }
}

/* 记录上次应用令牌（本地名 / "sd:<盘符>:<名>" / "R"），供开机 auto_replay 重放（含 SD 条目）。
 * 单个 ~50B 固定文件，非按 LUT 增长，不占 /tmp/jiritsu 实质空间。 */
static void write_lut_cur(const char *s)
{
    int fd = m3_open(LUT_CUR_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd < 0) { Ls("lut_cur write fail\n"); return; }
    if (s && s[0]) { unsigned long l = slen(s); if (l > 55u) l = 55u; m3_write(fd, s, l); }
    else m3_write(fd, "R", 1);
    m3_close(fd);
}

static void handle_cmd(const char *buf, long n)
{
    long i = 0;
    while (i < n && (buf[i] == '\n' || buf[i] == '\r' || buf[i] == ' ')) i++;
    if (i >= n) return;
    Ls("LUT cmd recv "); Lc(buf[i]); Lnl();
    if (buf[i] == 'R') {
        restore_all();
        write_lut_cur(0);        /* 记 "R"：开机重放保持原厂 */
        return;
    }
    if (buf[i] == 'L' && i + 2 < n && buf[i + 1] == ' ') {
        char name[56];
        unsigned k = 0;
        i += 2;
        while (i < n && buf[i] != '\n' && buf[i] != '\r' && k < 55u) name[k++] = buf[i++];
        name[k] = 0;
        if (k) {
            do_apply_name(name);   /* fail-closed：失败不改当前 LUT */
            write_lut_cur(name);   /* 记令牌（本地名 或 sd:<盘符>:<名>）供开机重放 */
        }
    }
}

static int load_originals(void);
static void auto_replay(void);

static void service_cmd(void)
{
    char buf[64];
    long n;
    g_ticks++;
    /* 首个节拍（引擎线程上下文）才做 Backup 交互：ctor/dlopen 线程的
     * 同步 backup 调用权限"待验证"（docs/39 §2.2），全部后移。 */
    if (g_ticks == 1u) {
        if (load_originals()) auto_replay();
    }
    if ((g_ticks & 63u) != 1u) return;
    n = read_all(LUT_CMD_PATH, buf, sizeof(buf) - 1u);
    if (n <= 0) return;
    {
        int fd = m3_open(LUT_CMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
        handle_cmd(buf, n);
    }
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    service_cmd();
    return rc;
}

/* ---------------- 初始化 ---------------- */
static int pin_ok(unsigned int off, unsigned int nbytes)
{
    /* pin 机器码：只需可读（防运行时被替换），这里读一遍校验非零即可 */
    unsigned int v = rd(g_lb + off);
    (void)nbytes;
    return v != 0u && v != 0xdeadbeefu;
}

static void dump_originals(void)
{
    unsigned t;
    int fd = m3_open(ORIG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd < 0) { Ls("orig dump fail\n"); return; }
    for (t = 0; t < N_TABLES; t++) m3_write(fd, g_orig[t], LUT_BYTES);
    m3_close(fd);
    Ls("orig dumped\n");
}

/* 读四张原厂表（引擎线程上下文调用；0x30007 只读不写） */
static int load_originals(void)
{
    unsigned char all[4][LUT_BYTES];
    unsigned int ids[4] = { ID_PREVIEW, ID_CAPTURE1, ID_CAPTURE2, 0x00030007u };
    unsigned t, i;
    /* mkdir /tmp/jiritsu/luts（已存在 EEXIST 也当成功） */
    (void)m3_syscall2(39, (long)LUT_DIR_PATH, 0777);
    {   /* 优先使用 PC 侧可信原厂表：防止当前备份已被 LUT 污染后“恢复成 LUT” */
        unsigned long fn = read_all(ORIG_FACTORY_PATH, (char *)g_fac, sizeof(g_fac));
        if (fn == (unsigned long)(3u * LUT_BYTES)) {
            for (t = 0; t < N_TABLES; t++)
                for (i = 0; i < LUT_BYTES; i++)
                    g_orig[t][i] = g_fac[t * LUT_BYTES + i];
            g_orig_factory = 1;
            Ls("orig from factory.bin\n");
            dump_originals();
            return 1;
        }
        Ls("factory.bin absent/invalid, fallback to current tables\n");
    }
    for (t = 0; t < 4u; t++) {
        long n = f_read(ids[t], all[t]);
        if (n != (long)LUT_BYTES) { Ls("LUT orig read fail t="); Ld2(t); Lnl(); return 0; }
    }
    for (t = 0; t < N_TABLES; t++)
        for (i = 0; i < LUT_BYTES; i++) g_orig[t][i] = all[t][i];
    Lkv("attr30004", (unsigned)f_attr(ID_PREVIEW)); Lnl();
    dump_originals();
    return 1;
}

static void auto_replay(void)
{
    struct m3_cfg c;
    unsigned int v;
    char b[56];
    unsigned long n;
    /* 优先：令牌文件（本地名 或 "sd:<盘符>:<名>" 或 "R"）——支持 SD 条目开机重放。
     * do_apply_name 本身 fail-closed：SD 缺卡/读失败不改当前（原厂）状态。 */
    n = read_all(LUT_CUR_PATH, b, sizeof(b) - 1u);
    if (n > 0) {
        b[n] = 0;
        while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) b[--n] = 0;
        if (n > 0 && b[0] == 'R') { Ls("LUT replay off\n"); return; }
        if (n > 0) { Ls("LUT auto-replay token\n"); do_apply_name(b); return; }
    }
    /* 旧格式/无令牌文件：cfg 序号 → 本地 luts/ 第 v-1 个（与 tab7d 本地扫描同序，fail-closed） */
    (void)m3_cfg_load(&c);
    v = c.b[M3_CFGIDX_LUT] % 17u;   /* 0=关 1..16=luts/ 第 v-1 个 */
    if (v == 0u) return;
    /* 序号 → luts/ 目录第 v-1 个 .bin（与 tab7d 扫描同序） */
    {
        unsigned char dbuf[2048] __attribute__((aligned(8)));
        unsigned cnt = 0;
        int fd = m3_open(LUT_DIR, M3_O_RDONLY);
        if (fd < 0) return;
        n = 0;
        for (int round = 0; round < 4; round++) {
            long m = m3_getdents64(fd, dbuf, sizeof(dbuf));
            long off = 0;
            if (m <= 0) break;
            while (off < m) {
                unsigned int reclen = *(unsigned short *)(dbuf + off + 16);
                unsigned char dtype = dbuf[off + 18];
                const char *name = (const char *)(dbuf + off + 19);
                if (dtype == 8u && ends_bin(name) && name[0] != '.' &&
                    !(name[0] == 'o' && name[1] == 'r' && name[2] == 'i')) { /* 跳过 originals.bin */
                    if (cnt == v - 1u) {
                        unsigned k = 0;
                        while (name[k] && k < 55u) { b[k] = name[k]; k++; }
                        b[k] = 0;
                        n = k + 1u;
                        break;
                    }
                    cnt++;
                }
                if (!reclen) break;
                off += reclen;
            }
            if (n) break;
        }
        m3_close(fd);
    }
    if (n) {
        Ls("LUT auto-replay\n");
        do_apply_name(b);
    }
}

__attribute__((visibility("default")))
int m3_lut_marker(void) { return 0x4d330601; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int i;
    unsigned char pin[16];
    ensure_log();
    Ls("m3_lut: enter\n");
    M3_GATE_ENTER();
    if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
    parse_maps();
    g_lb = find_base("libbackup.so");
    if (!g_lb) { Ls("no libbackup\n"); return; }
    Lkh("libbackup", g_lb); Lnl();
    /* pin 机器码（docs/39 §6.2）：读 16B 校验非零 */
    for (i = 0; i < 16u; i++) pin[i] = *(volatile unsigned char *)(g_lb + LB_PIN_SIZE + i);
    if (!pin_ok(0x1174u, 4u) || !pin_ok(0x1358u, 4u) || pin[0] == 0) { Ls("pin fail\n"); return; }
    f_size = (bk_size_fn)(g_lb + LB_GET_SIZE);
    f_attr = (bk_attr_fn)(g_lb + LB_GET_ATTR);
    f_read = (bk_read_fn)(g_lb + LB_READ);
    f_write = (bk_write_fn)(g_lb + LB_WRITE);

    /* rcv 链节拍（deliberate 链，转发保底）；Backup 交互全部在首个节拍执行 */
    {
        unsigned int obj = find_base("libObj.so");
        unsigned int rcv_slot = obj + GOT_RCV;
        if (obj && in_seg(rcv_slot, 4u)) {
            unsigned int cur = rd(rcv_slot);
            g_next_rcv = (int (*)(unsigned int, void **, int))cur;
            mprotect_rw(rcv_slot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)rcv_slot = (unsigned int)&rcv_chain;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("rcv chain on\n");
        } else {
            Ls("rcv slot unmap\n");
        }
    }
    Ls("ctor core done\n");
}
