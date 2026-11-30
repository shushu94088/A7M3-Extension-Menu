/* m3_shutprobe.c - 快门计数数据源探针（纯 RAM、只读、fail-closed）
 *
 * 任务：为「机内查询快门次数」菜单行定位数据源并取增量证据。
 *   1. SD 拉取：libInfraFsys 枚举 X:\DCIM\100MSDCF\*.JPG，pf2 读最新两张前 128KB，
 *      切 16KB 块落 /tmp/jiritsu/sh_sd{P}_{K}.bin（Jiritsu 单读上限 16KB）。
 *   2. 捕获钩：MprIf::SetExifInfo GOT(libObj+0x0126b4f4) 懒挂载（同 m3_sfx12 真机验证路线），
 *      回调第 2 参为 MPR::BufferArea*{va,size}（docs/36 反汇编实证）→ 解析 TIFF/EXIF/MakerNote
 *      IFD 标签表并落盘原始块 sh_ex{E}_{K}.bin。只读不动缓冲，异常直接放行。
 *   3. 日志：/tmp/jiritsu/m3shut.txt
 *
 * 红线：不写 SD、不动 flash、钩子失败即跳过（fail-closed）、可回滚（RAM 插件随注入消失）。
 */
#include "m3_sys.h"
#include "m3_log.h"

/* libInfraFsys（A7M3 4.04 实测偏移，docs/29 + ifs_syms.txt；值含 Thumb 位） */
#define FSYS_GET_DRV       0x00016b51u   /* fsys_GetDriveInfoFromPath */
#define FSYS_SET_CONTEXT   0x00024f11u   /* fsysDep_SetContext */
#define FSYS_PRFILE_FIRST  0x000203a1u   /* PrFILE_fsfirst */
#define FSYS_PRFILE_NEXT   0x00020595u   /* PrFILE_fsnext */
#define FSYS_PF2_FOPEN     0x0002ca7du   /* pf2_fopen */
#define FSYS_PF2_FREAD     0x0002cb29u   /* pf2_fread */
#define FSYS_PF2_FCLOSE    0x0002c8f1u   /* pf2_fclose */
#define FSYS_TNTFS_FIRST   0x0002a599u   /* fsysDepTNtfs_fsfirst(drv,pat,attr,fi) */
#define FSYS_TNTFS_NEXT    0x0002a7b1u   /* fsysDepTNtfs_fsnext */
#define FSYS_TNTFS_FOPEN   0x0002a1d1u   /* fsysDepTNtfs_fopen(r0_ignored,path,mode) */
#define FSYS_TNTFS_FREAD   0x0002a9d1u   /* fsysDepTNtfs_fread(fp,buf,len) */
#define FSYS_TNTFS_FCLOSE  0x0002a221u   /* fsysDepTNtfs_fclose(fp) */

/* libObj（docs/26/36） */
#define EXIF_SLOT      0x0126b4f4u   /* MprIf::SetExifInfo GOT */
#define GOT_RCV        0x0126d3e4u   /* osal_rcv_msg_tmo GOT（节拍） */
#define LIBOBJ_TXT_HI  0x011fd054u   /* libObj 映射上限（未解析判定） */

#define CHUNK      16384u
#define MAX_CHUNKS 8u

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end, w, a; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0, g_fsys = 0;

static unsigned char g_chunk[CHUNK] __attribute__((aligned(8)));
static unsigned char g_fi[0x900] __attribute__((aligned(8)));

static volatile unsigned g_ticks = 0;
static volatile unsigned g_shots = 0;
static volatile unsigned g_hooked = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static int (*g_orig_exif)(unsigned int, unsigned int) = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
/* 字典序比较：>0 a>b，<0 a<b */
static int cmp_str(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/m3shut.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lhex16(const unsigned char *p, unsigned n)
{
    for (unsigned i = 0; i < n && i < 16u; i++) {
        unsigned d = p[i] >> 4, e = p[i] & 0xF;
        Lc((char)(d < 10 ? '0' + d : 'a' + d - 10));
        Lc((char)(e < 10 ? '0' + e : 'a' + e - 10));
        Lc(' ');
    }
}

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
        if (e > s) { segs[c].start = s; segs[c].end = e; segs[c].w = w; segs[c].a = 0; c++; }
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
    if (!in_seg(a, 4u)) return 0xdeadbeefu;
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

/* ---------------- 16KB 分块落盘（Jiritsu 单读上限 16KB） ---------------- */
static void dump_chunks(const unsigned char *buf, unsigned int len, const char *prefix, unsigned int ev)
{
    unsigned int off = 0, k = 0;
    while (off < len && k < MAX_CHUNKS) {
        unsigned int n = len - off;
        if (n > CHUNK) n = CHUNK;
        char path[64]; unsigned q = 0;
        const char *a = "/tmp/jiritsu/"; while (*a) path[q++] = *a++;
        const char *p = prefix; while (*p) path[q++] = *p++;
        path[q++] = (char)('0' + (ev % 10u));
        path[q++] = '_';
        path[q++] = (char)('0' + (k % 10u));
        const char *s = ".bin"; while (*s) path[q++] = *s++;
        path[q] = 0;
        int fd = m3_open(path, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (fd >= 0) { m3_write(fd, buf + off, n); m3_close(fd); }
        Ls("  chunk "); Ls(path); Lkv(" n", n); Lnl();
        off += n; k++;
    }
}

/* ---------------- TIFF/EXIF/MakerNote IFD 标签扫描（只读） ---------------- */
static unsigned rd16(const unsigned char *p, int be)
{ return be ? (((unsigned)p[0] << 8) | p[1]) : ((unsigned)p[0] | ((unsigned)p[1] << 8)); }
static unsigned rd32(const unsigned char *p, int be)
{
    return be ? (((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3])
              : ((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
}

static void log_ifd(const unsigned char *buf, unsigned int len, unsigned int base, unsigned int ifd,
                    int be, const char *tag_name, unsigned int max_entries)
{
    if (ifd + 2u > len) { Ls("  "); Ls(tag_name); Ls(" ifd oob\n"); return; }
    unsigned cnt = rd16(buf + ifd, be);
    Ls("  "); Ls(tag_name); Lkv(" cnt", cnt); Lnl();
    if (cnt > max_entries) cnt = max_entries;
    for (unsigned i = 0; i < cnt; i++) {
        unsigned eoff = ifd + 2u + i * 12u;
        if (eoff + 12u > len) break;
        unsigned tag = rd16(buf + eoff, be);
        unsigned typ = rd16(buf + eoff + 2u, be);
        unsigned n1 = rd32(buf + eoff + 4u, be);
        unsigned val_rel = rd32(buf + eoff + 8u, be);
        unsigned esz = (typ == 1u || typ == 2u || typ == 6u || typ == 7u) ? 1u :
                       (typ == 3u || typ == 8u) ? 2u : (typ == 4u || typ == 9u || typ == 11u) ? 4u : 8u;
        unsigned nbytes = n1 * esz;
        const unsigned char *vp;
        if (nbytes <= 4u) vp = buf + eoff + 8u;
        else if ((unsigned long)base + val_rel + nbytes <= len) vp = buf + base + val_rel;
        else if (val_rel + nbytes <= len) vp = buf + val_rel;
        else vp = 0;
        Ls("   t="); Lh2(tag); Ls(" ty="); Ld2(typ); Lkv(" n", n1); Ls(" ");
        if (vp) Lhex16(vp, nbytes); else Ls("(val oob)");
        Lnl();
    }
}

static unsigned int find_tiff(const unsigned char *buf, unsigned int len, int *out_be)
{
    unsigned int limit = (len < 512u) ? len : 512u;
    if (len < 8u) return ~0u;
    for (unsigned int i = 0; i + 8u <= limit; i++) {
        if (buf[i] == 'I' && buf[i + 1] == 'I' && buf[i + 2] == 0x2au && buf[i + 3] == 0x00u) { *out_be = 0; return i; }
        if (buf[i] == 'M' && buf[i + 1] == 'M' && buf[i + 2] == 0x00u && buf[i + 3] == 0x2au) { *out_be = 1; return i; }
    }
    return ~0u;
}

static void scan_exif(const unsigned char *buf, unsigned int len)
{
    int be = 0;
    unsigned int tiff = find_tiff(buf, len, &be);
    if (tiff == ~0u) { Ls("  no tiff header\n"); return; }
    Lkv("tiff", tiff); Lkv(" be", (unsigned)be); Lnl();
    unsigned int avail = len - tiff;
    unsigned int ifd0 = rd32(buf + tiff + 4u, be);
    log_ifd(buf, len, tiff, tiff + ifd0, be, "IFD0", 32u);
    /* 找 0x8769 → EXIF IFD */
    if (ifd0 + 2u <= avail) {
        unsigned cnt = rd16(buf + tiff + ifd0, be);
        if (cnt > 32u) cnt = 32u;
        for (unsigned i = 0; i < cnt; i++) {
            unsigned eoff = ifd0 + 2u + i * 12u;
            if (eoff + 12u > avail) break;
            if (rd16(buf + tiff + eoff, be) == 0x8769u) {
                unsigned int exif_rel = rd32(buf + tiff + eoff + 8u, be);
                log_ifd(buf, len, tiff, tiff + exif_rel, be, "EXIF", 64u);
                /* MakerNote 0x927C */
                unsigned ecnt = rd16(buf + tiff + exif_rel, be);
                if (ecnt > 64u) ecnt = 64u;
                for (unsigned j = 0; j < ecnt; j++) {
                    unsigned e2 = exif_rel + 2u + j * 12u;
                    if (e2 + 12u > avail) break;
                    if (rd16(buf + tiff + e2, be) != 0x927cu) continue;
                    unsigned mn_len = rd32(buf + tiff + e2 + 4u, be);
                    unsigned mn_rel = rd32(buf + tiff + e2 + 8u, be);
                    unsigned mn_abs = tiff + mn_rel;
                    Lkv("MN off", mn_abs); Lkv(" len", mn_len); Lnl();
                    if (mn_abs >= len) break;
                    unsigned int mn_ifd;
                    if (mn_abs + 14u <= len && buf[mn_abs] == 'S' && buf[mn_abs + 1] == 'O' &&
                        buf[mn_abs + 2] == 'N' && buf[mn_abs + 3] == 'Y')
                        mn_ifd = mn_abs + 12u;
                    else
                        mn_ifd = mn_abs;
                    log_ifd(buf, len, tiff, mn_ifd, be, "MNOTE", 256u);
                }
                break;
            }
        }
    }
}

/* ---------------- 捕获钩（SetExifInfo，懒挂载） ---------------- */
static int exif_hook(unsigned int a, unsigned int b)
{
    g_shots++;
    if (g_shots <= 3u) {
        Ls("EXIF hook"); Lkv(" n", g_shots); Lkv(" a", a); Lkh(" b", b); Lnl();
        if (in_seg(b, 8u)) {
            unsigned va = rd(b), sz = rd(b + 4u);
            Lkh(" va", va); Lkv(" sz", sz); Lnl();
            if (va > 0x10000u && sz >= 16u && sz <= 4u * 1024u * 1024u && in_seg(va, sz)) {
                const unsigned char *eb = (const unsigned char *)va;
                scan_exif(eb, sz);
                dump_chunks(eb, sz, "ex", g_shots);
            } else {
                Ls("  buf invalid -> skip\n");
            }
        } else {
            Ls("  b unmapped -> skip\n");
        }
    }
    return g_orig_exif ? g_orig_exif(a, b) : 1;
}

static void try_hook_exif(void)
{
    if (g_hooked || !g_obj) return;
    unsigned int slot = g_obj + EXIF_SLOT;
    if (!in_seg(slot, 4u)) return;
    unsigned int cur = rd(slot);
    if (!cur || cur == 0xdeadbeefu) return;
    if (cur >= g_obj && cur < g_obj + LIBOBJ_TXT_HI) return;   /* 仍是 PLT 桩，未解析 */
    g_orig_exif = (int (*)(unsigned int, unsigned int))cur;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    wr32(slot, (unsigned int)&exif_hook);
    g_hooked = 1;
    Ls("EXIF hook installed"); Lkh(" was", cur); Lnl();
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    g_ticks++;
    if ((g_ticks & 63u) == 1u) try_hook_exif();
    return rc;
}

/* ---------------- SD 拉取（只读） ---------------- */
typedef int (*get_drv_fn)(const char *path, void **out_drv);
typedef int (*set_ctx_fn)(void *ctx);
typedef int (*fsfirst_fn)(void *drv, const char *pattern, unsigned char attr, void *fi);
typedef int (*fsnext_fn)(void *drv, void *fi);
typedef void *(*fopen_fn)(const char *path, const char *mode);
typedef unsigned int (*fread_fn)(void *buf, unsigned int sz, unsigned int cnt, void *fp);
typedef int (*fclose_fn)(void *fp);
typedef void *(*tn_fopen_fn)(unsigned int r0, const char *path, const char *mode);
typedef int (*tn_fread_fn)(void *fp, void *buf, int len);
typedef int (*tn_fclose_fn)(void *fp);

static void strcpy_cap(char *dst, const char *src, unsigned int cap)
{
    unsigned int i = 0;
    for (; src[i] && i + 1u < cap; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* 枚举一个 pattern：family 0=PrFILE 1=TNtfs；收集 .JPG 名字到全局 g_names */
static char g_names[12][32];
static char g_name_dir[12][40];   /* 发现时的目录（如 "B:/DCIM/100MSDCF"） */
static char g_name_drv[12];
static int g_nn = 0;

static int enumerate(fsfirst_fn first, fsnext_fn next, void *drv, const char *pat,
                     int family, const char *dir, char letter)
{
    for (unsigned int z = 0; z < sizeof(g_fi); z++) g_fi[z] = 0;
    int rc = (family == 0) ? first(drv, pat, 0x80u, g_fi) : ((fsfirst_fn)first)(drv, pat, 0x80u, g_fi);
    Ls("  ["); Lc(letter); Ls(family ? " tn] " : " pf] ");
    Ls(pat); Ls(" rc="); Lh2((unsigned int)(rc < 0 ? -rc : rc)); Lnl();
    int n = 0;
    while (rc == 0 && n < 12) {
        const char *fn = *(const char *const *)g_fi;
        unsigned int sz = *(unsigned int *)(g_fi + 0x08);
        if (fn) {
            Ls("    '"); for (int k = 0; k < 28 && fn[k]; k++) Lc(fn[k]); Ls("'");
            Lkv(" sz", sz); Lnl();
            unsigned long l = slen(fn);
            if (l > 4 && fn[l - 4] == '.' &&
                ((fn[l - 3] | 0x20) == 'j') && ((fn[l - 2] | 0x20) == 'p') && ((fn[l - 1] | 0x20) == 'g') &&
                g_nn < 12) {
                strcpy_cap(g_names[g_nn], fn, 32u);
                strcpy_cap(g_name_dir[g_nn], dir, 40u);
                g_name_drv[g_nn] = letter;
                g_nn++;
            }
        }
        n++;
        rc = next(drv, g_fi);
    }
    return n;
}

static void write_chunks(const unsigned char *buf, unsigned int got, unsigned int *pk, unsigned int pic)
{
    char cpath[64]; unsigned q = 0;
    const char *a = "/tmp/jiritsu/"; while (*a) cpath[q++] = *a++;
    const char *p = "sd"; while (*p) cpath[q++] = *p++;
    cpath[q++] = (char)('0' + (pic % 10u));
    cpath[q++] = '_';
    cpath[q++] = (char)('0' + (*pk % 10u));
    const char *s = ".bin"; while (*s) cpath[q++] = *s++;
    cpath[q] = 0;
    int fd = m3_open(cpath, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) { m3_write(fd, buf, got); m3_close(fd); }
    Ls("  "); Ls(cpath); Lkv(" n", got); Lnl();
    (*pk)++;
}

static void pull_one(get_drv_fn get_drv, set_ctx_fn set_ctx,
                     fopen_fn xopen, fread_fn xread, fclose_fn xclose,
                     tn_fopen_fn t_open, tn_fread_fn t_read, tn_fclose_fn t_close,
                     const char *dir, char letter, const char *name, unsigned int pic)
{
    char path[96]; unsigned q = 0;
    path[q++] = letter; path[q++] = ':';
    const char *d = dir + 2;               /* 跳过 "X:" */
    while (*d) path[q++] = *d++;
    if (q && path[q - 1] != '/' && path[q - 1] != '\\') path[q++] = '/';
    while (*name) path[q++] = *name++;
    path[q] = 0;

    void *drv = 0;
    char root[4]; root[0] = letter; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    if (get_drv(root, &drv) != 0 || !drv) { Ls("PULL no drv\n"); return; }
    void *ctx = *(void *const *)((const char *)drv + 0x250);
    if (set_ctx) set_ctx(ctx);

    Ls("PULL '"); Ls(path); Ls("'"); Lnl();
    unsigned int total = 0, k = 0;

    /* 尝试 pf2（FAT 路线；签名 (path,mode)/(buf,sz,cnt,fp)） */
    void *fp = xopen(path, "r");
    Ls("  pf2 fp="); Lkh(" fp", (unsigned int)fp); Lnl();
    if (fp) {
        while (total < MAX_CHUNKS * CHUNK && k < MAX_CHUNKS) {
            unsigned int got = xread(g_chunk, 1u, CHUNK, fp);
            if (!got) break;
            write_chunks(g_chunk, got, &k, pic);
            total += got;
        }
        xclose(fp);
        Lkv("  pf2 total", total); Lnl();
        return;
    }
    /* 兜底 TNtfs（exFAT 路线；签名 (0,path,mode)/(fp,buf,len)/(fp)） */
    if (t_open && t_read && t_close) {
        void *tfp = t_open(0u, path, "r");
        Ls("  tn fp="); Lkh(" fp", (unsigned int)tfp); Lnl();
        if (!tfp) return;
        while (total < MAX_CHUNKS * CHUNK && k < MAX_CHUNKS) {
            int got = t_read(tfp, g_chunk, (int)CHUNK);
            if (got <= 0) break;
            write_chunks(g_chunk, (unsigned int)got, &k, pic);
            total += (unsigned int)got;
        }
        t_close(tfp);
        Lkv("  tn total", total); Lnl();
    }
}

static void sd_pull(void)
{
    if (!g_fsys) return;
    get_drv_fn get_drv = (get_drv_fn)(g_fsys + FSYS_GET_DRV);
    set_ctx_fn set_ctx = (set_ctx_fn)(g_fsys + FSYS_SET_CONTEXT);
    fsfirst_fn fsfirst = (fsfirst_fn)(g_fsys + FSYS_PRFILE_FIRST);
    fsnext_fn fsnext = (fsnext_fn)(g_fsys + FSYS_PRFILE_NEXT);
    fsfirst_fn tn_first = (fsfirst_fn)(g_fsys + FSYS_TNTFS_FIRST);
    fsnext_fn tn_next = (fsnext_fn)(g_fsys + FSYS_TNTFS_NEXT);
    fopen_fn xopen = (fopen_fn)(g_fsys + FSYS_PF2_FOPEN);
    fread_fn xread = (fread_fn)(g_fsys + FSYS_PF2_FREAD);
    fclose_fn xclose = (fclose_fn)(g_fsys + FSYS_PF2_FCLOSE);
    tn_fopen_fn t_open = (tn_fopen_fn)(g_fsys + FSYS_TNTFS_FOPEN);
    tn_fread_fn t_read = (tn_fread_fn)(g_fsys + FSYS_TNTFS_FREAD);
    tn_fclose_fn t_close = (tn_fclose_fn)(g_fsys + FSYS_TNTFS_FCLOSE);

    for (int d = 0; d < 26; d++) {
        char root[4];
        root[0] = (char)('A' + d); root[1] = ':'; root[2] = '\\'; root[3] = 0;
        void *drv = 0;
        int rc = get_drv(root, &drv);
        if (rc != 0 || !drv) continue;
        char letter = root[0];
        Ls("DRV "); Lc(letter); Ls(":");
        Ls(" fs="); Lh2(*(unsigned char *)((char *)drv + 0x920));
        Ls(" pf="); Ld2(*(unsigned char *)((char *)drv + 0x0a));
        Ls(" dev='");
        for (int k = 0; k < 18 && *(char *)((char *)drv + 0x954 + k); k++) Lc(*(char *)((char *)drv + 0x954 + k));
        Ls("'"); Lnl();

        char pat[48];
        static const char *subs[6] = { "\\", "\\DCIM\\*", "\\DCIM\\100MSDCF\\*", "/", "/DCIM/*", "/DCIM/100MSDCF/*" };
        static const char *dirs[6] = { "", "\\DCIM", "\\DCIM\\100MSDCF", "", "/DCIM", "/DCIM/100MSDCF" };
        for (int s = 0; s < 6; s++) {
            unsigned q = 0;
            pat[q++] = letter; pat[q++] = ':';
            const char *u = subs[s]; while (*u) pat[q++] = *u++;
            pat[q] = 0;
            char dir[40]; unsigned dq = 0;
            dir[dq++] = letter; dir[dq++] = ':';
            const char *v = dirs[s]; while (*v) dir[dq++] = *v++;
            dir[dq] = 0;
            enumerate(fsfirst, fsnext, drv, pat, 0, dir, letter);
            enumerate(tn_first, tn_next, drv, pat, 1, dir, letter);
        }
    }

    /* 取名字最大两张（DSC 序号单调） */
    int i0 = -1, i1 = -1;
    for (int i = 0; i < g_nn; i++)
        if (i0 < 0 || cmp_str(g_names[i], g_names[i0]) > 0) i0 = i;
    for (int i = 0; i < g_nn; i++) {
        if (i == i0) continue;
        if (i1 < 0 || cmp_str(g_names[i], g_names[i1]) > 0) i1 = i;
    }
    if (i0 < 0) { Ls("no jpg found\n"); return; }
    pull_one(get_drv, set_ctx, xopen, xread, xclose, t_open, t_read, t_close,
             g_name_dir[i0], g_name_drv[i0], g_names[i0], 0);
    if (i1 >= 0)
        pull_one(get_drv, set_ctx, xopen, xread, xclose, t_open, t_read, t_close,
                 g_name_dir[i1], g_name_drv[i1], g_names[i1], 1);
}

__attribute__((visibility("default")))
int m3_shutprobe_marker(void) { return 0x4d330199; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_shutprobe: enter\n");
    g_obj = find_base("libObj.so");
    g_fsys = find_base("libInfraFsys.so");
    parse_maps();
    Lkh("obj", g_obj); Lkh("fsys", g_fsys); Lnl();

    sd_pull();

    if (g_obj && in_seg(g_obj + GOT_RCV, 4u)) {
        unsigned int slot = g_obj + GOT_RCV;
        unsigned int cur = rd(slot);
        if (cur && cur != 0xdeadbeefu) {
            g_next_rcv = (int (*)(unsigned int, void **, int))cur;
            mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
            wr32(slot, (unsigned int)&rcv_chain);
            Ls("rcv chain on\n");
        }
    }
    try_hook_exif();
    Ls("m3_shutprobe: ctor done\n");
}

