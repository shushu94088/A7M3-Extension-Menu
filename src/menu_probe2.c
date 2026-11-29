/* m3_menu_probe2.c - 菜单实例扫描（只读）
 * 在 im.elf 内扫描可写映射，找 PAS_MenuListTab / CmnViewProcessDataMgr vtable 指针，
 * 并读取 robinshie 文档给出的 A7M3 菜单数据根线索地址。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define VU2_BASE_OFF_PAS_VT   0x8d5498u
#define VU2_BASE_OFF_MGR_VT   0x87f720u
#define VU2_OFF_MENU_ROOT     0xa60c90u
#define VU2_OFF_MENU_ITEMS    0xa60998u
#define VU2_OFF_MGR_GUARD     0xa61c14u
#define VU2_OFF_MGR_SLOT      0xa61c18u

static int lfd = -1;
static char mbuf[65536];

static void L(const char *s) { if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10];
    b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[12]; int i = 11;
    b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(lfd, &b[i + 1], (unsigned long)(11 - i));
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

struct mrange { unsigned int start, end; };

/* 解析 maps 的 rw 映射段（最多 64 段） */
static int parse_rw_maps(struct mrange *out, int max)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    if (!n) return 0;
    int c = 0;
    unsigned long i = 0;
    while (i < n && c < max) {
        unsigned long le = i;
        while (le < n && mbuf[le] != '\n') le++;
        unsigned int s = 0, e = 0;
        unsigned long p = i;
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
        /* perms 在第 2 个字段 */
        while (p < le && mbuf[p] == ' ') p++;
        if (p + 1 < le && mbuf[p] == 'r' && mbuf[p + 1] == 'w' && e > s
            && (e - s) <= 8u * 1024u * 1024u) {
            out[c].start = s; out[c].end = e; c++;
        }
        i = le + 1;
    }
    return c;
}

static int scan_pattern(unsigned int pattern, unsigned int *hits, int max)
{
    struct mrange r[64];
    int nr = parse_rw_maps(r, 64);
    int c = 0;
    Ld("scan segments ", (unsigned int)nr);
    for (int k = 0; k < nr && c < max; k++) {
        unsigned int a = r[k].start & ~3u;
        for (; a + 4 <= r[k].end && c < max; a += 4) {
            if (*(volatile unsigned int *)a == pattern) hits[c++] = a;
        }
    }
    return c;
}

static void dump_at(unsigned int addr, int n)
{
    if (lfd < 0) return;
    Lh("dump @ ", addr);
    for (int i = 0; i < n; i++)
        Lh("   ", *(volatile unsigned int *)(addr + (unsigned int)i * 4u));
}

__attribute__((visibility("default")))
int m3_menu_probe2_marker(void) { return 0x4d330003; }

__attribute__((constructor)) static void ctor(void)
{
    m3_log_open();
    lfd = m3_log_fd;
    if (lfd < 0) {
        extern int m3_open(const char *, int);
        lfd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (lfd < 0) return;
    L("m3_menu_probe2: enter\n");

    /* 找 viewUnified2 / CautionConfig / libObj 基址 */
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    if (!n) { L("maps read fail\n"); return; }
    unsigned int vu2 = 0, cc = 0, obj = 0;
    {
        unsigned long i = 0;
        while (i < n) {
            unsigned long le = i;
            while (le < n && mbuf[le] != '\n') le++;
            unsigned long j = i;
            if (j + 13 <= le) {
                const char *names[3] = {"viewUnified2.so", "CautionConfig.so", "libObj.so"};
                unsigned int *bases[3] = {&vu2, &cc, &obj};
                for (int t = 0; t < 3; t++) {
                    unsigned long nl = m3_strlen(names[t]), k = 0, q = j;
                    while (q + nl <= le) {
                        k = 0;
                        while (k < nl && mbuf[q + k] == names[t][k]) k++;
                        if (k == nl) {
                            if (!*bases[t]) {
                                /* 解析起始地址 */
                                unsigned int s = 0; unsigned long p = i;
                                while (p < le && mbuf[p] != '-') {
                                    int d = -1; char ch = mbuf[p];
                                    if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                                    if (d < 0) break;
                                    s = (s << 4) | (unsigned int)d; p++;
                                }
                                *bases[t] = s;
                            }
                            break;
                        }
                        q++;
                    }
                }
            }
            i = le + 1;
        }
    }
    Lh("vu2 ", vu2); Lh("cc ", cc); Lh("obj ", obj);
    if (!vu2) { L("no vu2\n"); return; }

    unsigned int pas_vt = vu2 + VU2_BASE_OFF_PAS_VT;
    unsigned int mgr_vt = vu2 + VU2_BASE_OFF_MGR_VT;
    Lh("PAS vtable ", pas_vt);
    Lh("MGR vtable ", mgr_vt);

    /* 1) robinshie 线索地址 */
    dump_at(vu2 + VU2_OFF_MENU_ROOT, 12);
    dump_at(vu2 + VU2_OFF_MENU_ITEMS, 8);
    dump_at(vu2 + VU2_OFF_MGR_GUARD, 4);

    /* 2) 扫描 vtable 指针出现位置（找实例） */
    unsigned int hits[16];
    int nh = scan_pattern(pas_vt, hits, 16);
    Ld("PAS vt hits ", (unsigned int)nh);
    for (int i = 0; i < nh; i++) Lh("  hit ", hits[i]);
    nh = scan_pattern(mgr_vt, hits, 16);
    Ld("MGR vt hits ", (unsigned int)nh);
    for (int i = 0; i < nh; i++) Lh("  hit ", hits[i]);

    /* 3) 第一个 PAS 实例上的候选字段 */
    if (nh >= 0 && hits[0]) {
        /* 重新扫一次 PAS，取第一处 */
        unsigned int h2[4];
        int n2 = scan_pattern(pas_vt, h2, 4);
        if (n2 > 0) {
            Lh("PAS inst ", h2[0]);
            dump_at(h2[0], 8);
            dump_at(h2[0] + 0x1c8u, 2);
            unsigned int root = *(volatile unsigned int *)(h2[0] + 0x181acu);
            Lh("PAS root@181ac ", root);
            if (root) dump_at(root, 8);
        }
    }

    L("m3_menu_probe2: done\n");
    m3_log_close();
    lfd = -1;
}
