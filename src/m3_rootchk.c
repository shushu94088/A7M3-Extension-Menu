/* m3_rootchk.c - 只读：检查 root->count 是否为 6（干净状态） */
#include "m3_sys.h"
#include "m3_log.h"

#define ROOT_OFF 0xa673dcu
static int lfd = -1;
static char mbuf[262144];

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void) { if (lfd >= 0) return; extern int m3_open(const char *, int); lfd = m3_open("/tmp/jiritsu/tab7chk.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND); }
static void Ls(const char *s) { ensure_log(); if (lfd >= 0) m3_write(lfd, s, slen(s)); }
static void Ld2(unsigned int v) { if (lfd < 0) return; char b[12]; int i = 11; if (!v) b[i--] = '0'; while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; } m3_write(lfd, &b[i + 1], (unsigned long)(11 - i)); }
static void Lh2(unsigned int v) { if (lfd < 0) return; char b[10]; b[0] = '0'; b[1] = 'x'; for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; } m3_write(lfd, b, 10); }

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

__attribute__((visibility("default")))
int m3_rootchk_marker(void) { return 0x4d330191; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("rootchk: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    if (!vu2) { Ls("no vu2\n"); return; }
    unsigned int root = vu2 + ROOT_OFF;
    unsigned int *r = (unsigned int *)root;
    Ls("root="); Lh2(root); Ls(" ch="); Lh2(r[1]); Ls(" count="); Ld2(r[2]); Ls("\n");
    if (r[2] == 6u) Ls("CLEAN\n"); else Ls("DIRTY (need reboot)\n");
    Ls("done\n");
}
