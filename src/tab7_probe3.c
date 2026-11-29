/* m3_tab7_probe3.c - 通过 GEN_Icon vtable 反推图标字段
 * 1) hook PAS update(+0x1ac) 记录 PAS 实例；
 * 2) hook libObj GOT GEN_Icon::setImage，拿第一个图标对象的 vptr；
 * 3) 用该 vptr 找到 vtable +0x104（setImage 槽），换成我们的 wrapper；
 * 4) wrapper 记录 (self, res, self-PAS偏移) 并转发原函数。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define PAS_VT_OFF   0x8d5498u
#define PAS_SLOT_1AC 0x1acu
#define GOT_SETIMAGE 0x0126c4acu
#define ICON_SETIMG_VT_IDX 65u   /* 0x104/4 */

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_slot = 0, g_orig = 0, g_done = 0;
static unsigned int g_pas = 0;
static unsigned int g_icon_vptr = 0, g_icon_vt_slot = 0, g_icon_vt_orig = 0;
static int (*orig_setimg)(void *, unsigned, int) = 0;
static int g_n = 0, g_patched = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}
static void L(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, m3_strlen(s)); }
static void Lh(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[10]; b[0] = '0'; b[1] = 'x';
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    m3_write(lfd, b, 10); m3_write(lfd, "\n", 1);
}
static void Ld(const char *p, unsigned int v)
{
    ensure_log(); if (lfd < 0) return;
    m3_write(lfd, p, m3_strlen(p));
    char b[12]; int i = 11; b[i--] = '\n';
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
static int parse_all(unsigned long n)
{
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
    return c;
}
static int in_seg(unsigned int a, unsigned int len)
{
    for (int i = 0; i < nseg; i++)
        if (a >= segs[i].start && (unsigned long)a + len <= (unsigned long)segs[i].end) return 1;
    return 0;
}
static int rd_safe(unsigned int a, unsigned int *out)
{
    if (!in_seg(a, 4)) return 0;
    *out = *(volatile unsigned int *)a; return 1;
}

static int w_vt_setimg(void *self, unsigned int res, int flag)
{
    if (g_n < 80) {
        g_n++;
        Lh("VTIMG self ", (unsigned int)self);
        Lh("  res ", res);
        if (g_pas) {
            int off = (int)((unsigned int)self - g_pas);
            if (off < 0) { L("  off -"); Ld("", (unsigned int)(-off)); }
            else { L("  off +"); Ld("", (unsigned int)off); }
        }
    }
    return ((int (*)(void *, unsigned, int))g_icon_vt_orig)(self, res, flag);
}

static int w_got_setimg(void *self, unsigned int res, int flag)
{
    int rc = orig_setimg(self, res, flag);
    if (!g_patched && self && in_seg((unsigned int)self, 4)) {
        unsigned int vptr = 0;
        if (rd_safe((unsigned int)self, &vptr) && vptr && in_seg(vptr, 4)) {
            unsigned int slot = vptr + ICON_SETIMG_VT_IDX * 4u;
            unsigned int orig = 0;
            if (rd_safe(slot, &orig)) {
                g_icon_vptr = vptr; g_icon_vt_slot = slot; g_icon_vt_orig = orig;
                Lh("ICON vptr ", vptr);
                Lh("  vt_slot ", slot);
                Lh("  vt_orig ", orig);
                *(volatile unsigned int *)slot = (unsigned int)&w_vt_setimg;
                __asm__ volatile("dsb" ::: "memory");
                __asm__ volatile("isb" ::: "memory");
                g_patched = 1;
            }
        }
    }
    return rc;
}

static int w_update(unsigned int a0, unsigned int a1, unsigned int a2, unsigned int a3)
{
    if (!g_done) { g_done = 1; g_pas = a0; Lh("PAS self ", g_pas); }
    return ((int (*)(unsigned int, unsigned int, unsigned int, unsigned int))g_orig)(a0, a1, a2, a3);
}

__attribute__((visibility("default")))
int m3_tab7_probe3_marker(void) { return 0x4d330017; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    L("m3_tab7_probe3: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    unsigned int obj = find_base("libObj.so");
    Lh("vu2 ", vu2); Lh("obj ", obj);
    if (!vu2 || !obj) return;
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    nseg = parse_all(n);
    unsigned int s1 = 0, s2 = 0;
    rd_safe(obj + GOT_SETIMAGE, &s1);
    Lh("setImage got ", s1);
    if (s1) {
        orig_setimg = (int (*)(void *, unsigned, int))s1;
        *(volatile unsigned int *)(obj + GOT_SETIMAGE) = (unsigned int)&w_got_setimg;
    }
    g_slot = vu2 + PAS_VT_OFF + PAS_SLOT_1AC;
    if (!rd_safe(g_slot, &s2)) { L("slot unmapped\n"); return; }
    Lh("slot cur ", s2);
    if (!in_seg(s2, 4)) { L("slot not mapped\n"); return; }
    g_orig = s2;
    *(volatile unsigned int *)g_slot = (unsigned int)&w_update;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    L("hooks installed, waiting for menu...\n");
}
