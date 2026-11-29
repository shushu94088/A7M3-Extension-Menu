/* m3_valfix.c - 只改右侧值文本（不动菜单树）
 *
 * 真机捕获（tab7cap.txt）：
 *   标题 0x7f010001 lr=...b9b9  →  值 0x0204e0e1 lr=...b9c7
 *   三行依次各一对；值标签 sprite 每次构建都相同。
 *
 * 做法：hook GEN_Label::setText GOT；
 *   - 看到页标题 0x7f010010 → 开始一次构建计数；
 *   - 紧接着 lr==vu2+0x5829c7 的三次调用就是三行的值标签：
 *     记录 sprite，并直接 setTextDirect("开"/"关")；
 *   - 之后同一 sprite 再被设值（不经过构建）也走覆盖。
 * 状态从 /tmp/jiritsu/m3cfg.bin 实时读，不动 m3_menu 的树。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define TEXT_GOT        0x8e5ae8u
#define PAGE_TITLE_ID   0x7f010010u
#define VALUE_LR_OFF    0x5829c7u
#define DIRECT_OFF      0x10d26bu

static int lfd = -1;
static char mbuf[262144];

static unsigned int g_vu2 = 0, g_value_lr = 0;
static void (*g_real)(void *, unsigned) = 0;
static void (*g_direct)(void *, const char *) = 0;
static unsigned int g_val_sp[3];
static int g_n = -1;
static int g_logs = 0;

static void ensure_log(void)
{
    if (lfd >= 0) return;
    extern int m3_open(const char *, int);
    lfd = m3_open("/tmp/jiritsu/tab7val.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static int in_map(unsigned int a)
{
    unsigned long n = read_all("/proc/self/maps", mbuf, sizeof(mbuf));
    unsigned long i = 0;
    while (i < n) {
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
        if (e > s && a >= s && a < e) return 1;
        i = le + 1;
    }
    return 0;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}
static void read_state(unsigned char st[3])
{
    st[0] = st[1] = st[2] = 0;
    int fd = m3_open("/tmp/jiritsu/m3cfg.bin", M3_O_RDONLY);
    if (fd < 0) return;
    m3_read(fd, st, 3);
    m3_close(fd);
}

static void settext_hook(void *sprite, unsigned id)
{
    unsigned int lr = (unsigned int)__builtin_return_address(0);
    if (id == PAGE_TITLE_ID) g_n = 0;

    if (g_n >= 0 && g_n < 3 && lr == g_value_lr) {
        int i = g_n++;
        g_val_sp[i] = (unsigned int)sprite;
        unsigned char st[3]; read_state(st);
        if (g_logs++ < 24) {
            Ls("VAL"); Ld2((unsigned int)i); Ls(" sp="); Lh2((unsigned int)sprite);
            Ls(" st="); Ld2(st[i]); Ls("\n");
        }
        if (g_direct) g_direct(sprite, st[i] ? "开" : "关");
        return;
    }
    for (int i = 0; i < 3; i++) {
        if (g_val_sp[i] && (unsigned int)sprite == g_val_sp[i]) {
            unsigned char st[3]; read_state(st);
            if (g_direct) g_direct(sprite, st[i] ? "开" : "关");
            return;
        }
    }
    if (g_real) g_real(sprite, id);
}

__attribute__((visibility("default")))
int m3_valfix_marker(void) { return 0x4d330077; }

__attribute__((constructor)) static void ctor(void)
{
    ensure_log();
    Ls("m3_valfix: enter\n");
    unsigned int vu2 = find_base("viewUnified2.so");
    unsigned int obj = find_base("libObj.so");
    g_vu2 = vu2;
    if (!vu2 || !obj) { Ls("no base\n"); return; }
    g_value_lr = vu2 + VALUE_LR_OFF;
    g_direct = (void (*)(void *, const char *))(obj + DIRECT_OFF);
    unsigned int slot = vu2 + TEXT_GOT;
    if (!in_map(slot)) { Ls("text got unmapped\n"); return; }
    g_real = (void (*)(void *, unsigned))*(volatile unsigned int *)slot;
    mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
    *(volatile unsigned int *)slot = (unsigned int)&settext_hook;
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    Ls("text hook ok val_lr="); Lh2(g_value_lr); Ls("\n");
}
