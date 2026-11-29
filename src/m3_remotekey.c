/* m3_remotekey.c - 安全门控的远程按键注入器 v2（自主验收用）
 *
 * v1 教训：raw clone 线程里 osal_snd_msg 投递无效（osal 要求 osal 线程上下文；
 * keytest/touch 的成功投递都在引擎线程：ctor 劫持线程 / rcv 钩 / setText 钩）。
 * v2：deliberate 链挂在 osal_rcv_msg_tmo GOT（输入服务不停转 = 天然节拍），
 * 在钩上下文里读 /tmp/jiritsu/keycmd.txt（一行十进制键码）→ 投递 down/up 双消息
 * → 写 keyack.txt 应答。零线程、零钩子冲突（链式转发到既有钩）。
 *
 * 键码（doc 21）：UP=0x003 DOWN=0x030 LEFT=0x015 RIGHT=0x1af ENTER=0x1ac MENU=0x1ab
 * 红线：零 flash、零 .text；随时拔电恢复。
 */
#include "m3_sys.h"
#include "m3_log.h"

#define QID_MAIN      0x007a0020u
#define GOT_RCV       0x0126d3e4u
#define GOT_VALLOC    0x0126ce64u
#define GOT_SND       0x0126d5c8u
#define GOT_FREE      0x0126d2c0u
#define VU2_TEXT_GOT  0x8e5ae8u
#define KEYCMD_PATH   "/tmp/jiritsu/keycmd.txt"
#define KEYACK_PATH   "/tmp/jiritsu/keyack.txt"

static int lfd = -1;
static char mbuf[262144];
struct mrange { unsigned int start, end; };
static struct mrange segs[1024];
static int nseg = 0;
static unsigned int g_obj = 0;

static int (*g_valloc)(unsigned int, void **, unsigned int, int) = 0;
static int (*g_snd)(unsigned int, void *) = 0;
static int (*g_free)(unsigned int, void *) = 0;
static int (*g_next_rcv)(unsigned int, void **, int) = 0;
static void (*g_next_text)(void *, unsigned) = 0;
static void (*g_next_direct)(void *, const char *) = 0;
static void (*g_next_setstr)(void *, const char *) = 0;
static volatile unsigned int g_ticks = 0;
static volatile unsigned int g_tid = 0;
static volatile unsigned int g_qlog = 0;
static volatile unsigned int g_strn = 0;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void ensure_log(void)
{
    if (lfd >= 0) return;
    lfd = m3_open("/tmp/jiritsu/tab7key.txt", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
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
static void Lkh(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
static void Lkv(const char *k, unsigned int v) { Ls(" "); Ls(k); Ls("="); Ld2(v); }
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
    if (!in_seg(a, 4)) return 0;
    return *(volatile unsigned int *)a;
}
static long mprotect_rw(unsigned long addr, unsigned long len, int prot)
{
    return m3_syscall3(125, (long)addr, (long)len, prot);
}

static volatile unsigned int g_slog = 0;
static void logline(const char *s)   /* 整行单次写，防多线程撕裂 */
{
    ensure_log();
    if (lfd >= 0) m3_write(lfd, s, slen(s));
}
static void send_msg4(unsigned int w0, unsigned int w1, unsigned int w2, unsigned int w3)
{
    void *msg = 0;
    if (!g_valloc || !g_snd) return;
    {
        int rcv = g_valloc(QID_MAIN, &msg, 16u, 100);
        int rcs = -99;
        if (rcv == 0 && msg) {
            unsigned int *w = (unsigned int *)msg;
            w[0] = w0; w[1] = w1; w[2] = w2; w[3] = w3;
            __asm__ volatile("dsb" ::: "memory");
            rcs = g_snd(QID_MAIN, msg);
            if (rcs != 0 && g_free) g_free(QID_MAIN, msg);
        }
        if (g_slog < 12u) {
            char line[80];
            unsigned k = 0;
            const char *p;
            g_slog++;
            p = "SND valloc=";
            while (*p) line[k++] = *p++;
            { unsigned v = (unsigned)rcv, rev = 0, c = 0;
              if (!v) line[k++] = '0';
              else { while (v) { rev = rev * 10 + (v % 10); v /= 10; c++; } while (c--) { line[k++] = (char)('0' + (rev % 10)); rev /= 10; } } }
            p = " snd=";
            while (*p) line[k++] = *p++;
            { int v = rcs; unsigned uv, rev = 0, c = 0;
              if (v < 0) { line[k++] = '-'; uv = (unsigned)(-v); } else uv = (unsigned)v;
              if (!uv) line[k++] = '0';
              else { while (uv) { rev = rev * 10 + (uv % 10); uv /= 10; c++; } while (c--) { line[k++] = (char)('0' + (rev % 10)); rev /= 10; } } }
            p = " w0=";
            while (*p) line[k++] = *p++;
            { unsigned v = w0, rev = 0, c = 0;
              if (!v) line[k++] = '0';
              else { while (v) { rev = rev * 10 + (v % 10); v /= 10; c++; } while (c--) { line[k++] = (char)('0' + (rev % 10)); rev /= 10; } } }
            line[k++] = '\n';
            logline(line);
        }
    }
}
static void send_key(unsigned int code)
{
    char line[32];
    unsigned k = 0;
    const char *p = "KEY sent code=";
    unsigned v = code, rev = 0, c = 0;
    send_msg4(code, 0u, 1u, 0u);
    send_msg4(code, 0u, 0u, 0u);
    while (*p) line[k++] = *p++;
    if (!v) line[k++] = '0';
    else { while (v) { rev = rev * 10 + (v % 10); v /= 10; c++; } while (c--) { line[k++] = (char)('0' + (rev % 10)); rev /= 10; } }
    line[k++] = '\n';
    logline(line);
}

static int parse_cmd(const char *buf, long n)
{
    long i = 0;
    unsigned v = 0;
    while (i < n && (buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\r')) i++;
    if (i >= n) return -1;
    while (i < n && buf[i] >= '0' && buf[i] <= '9') { v = v * 10u + (unsigned)(buf[i] - '0'); i++; }
    return (int)v;
}

/* 钩上下文（osal 线程）里服务命令：每 32 次 rcv 查一次命令文件 */
static void service_cmd(void)
{
    char buf[32];
    long n;
    g_ticks++;
    if ((g_ticks & 31u) != 1u) return;
    n = read_all(KEYCMD_PATH, buf, sizeof(buf) - 1u);
    if (n <= 0) return;
    {
        int code = parse_cmd(buf, n);
        int fd = m3_open(KEYCMD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
        if (fd >= 0) { m3_write(fd, "x", 1); m3_close(fd); }
        if (code > 0) {
            send_key((unsigned)code);
            fd = m3_open(KEYACK_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
            if (fd >= 0) { m3_write(fd, "ok\n", 3); m3_close(fd); }
        }
    }
}

static int rcv_chain(unsigned int qid, void **msg_out, int timeout)
{
    int rc = g_next_rcv ? g_next_rcv(qid, msg_out, timeout) : -1;
    if (g_qlog < 12u) { g_qlog++; Ls("RCV qid="); Lkh(" q", qid); Lnl(); }
    service_cmd();
    return rc;
}

/* 文本观测链（旁路诊断）：记录渲染的资源 ID（前 80 个），零按键"看屏" */
static void text_chain(void *sprite, unsigned id)
{
    if (g_tid < 80u) {
        g_tid++;
        Ls("TID"); Lkh(" id", id); Lnl();
    }
    if (g_next_text) g_next_text(sprite, id);
}

/* 字符串观测链：把屏上文字原文记进日志（运行时解码器） */
static void log_str(const char *s)
{
    unsigned i;
    if (g_strn >= 48u || !s) return;
    g_strn++;
    Ls("STR '");
    for (i = 0; i < 48u && s[i]; i++) {
        char c = s[i];
        if (c == '\n' || c == '\r') c = '|';
        Lc(c);
    }
    Ls("'\n");
}
static void direct_chain(void *sprite, const char *s)
{
    log_str(s);
    if (g_next_direct) g_next_direct(sprite, s);
}
static void setstr_chain(void *sprite, const char *s)
{
    log_str(s);
    if (g_next_setstr) g_next_setstr(sprite, s);
}

__attribute__((visibility("default")))
int m3_remotekey_marker(void) { return 0x4d330402; }

__attribute__((constructor)) static void ctor(void)
{
    unsigned int slot;
    ensure_log();
    Ls("m3_remotekey v2: enter\n");
    g_obj = find_base("libObj.so");
    if (!g_obj) { Ls("no libObj\n"); return; }
    parse_maps();
    g_valloc = (int (*)(unsigned int, void **, unsigned int, int))rd(g_obj + GOT_VALLOC);
    g_snd = (int (*)(unsigned int, void *))rd(g_obj + GOT_SND);
    g_free = (int (*)(unsigned int, void *))rd(g_obj + GOT_FREE);
    Lkv("valloc_ok", g_valloc ? 1u : 0u); Lkv("snd_ok", g_snd ? 1u : 0u); Lnl();
    if (!g_valloc || !g_snd) { Ls("osal missing\n"); return; }

    /* deliberate 链挂 rcv GOT（当前持有者是 touch 的钩或真身），转发保底 */
    slot = g_obj + GOT_RCV;
    if (in_seg(slot, 4u)) {
        unsigned int cur = rd(slot);
        g_next_rcv = (int (*)(unsigned int, void **, int))cur;
        mprotect_rw(slot & ~0xFFFu, 0x1000u, 3);
        *(volatile unsigned int *)slot = (unsigned int)&rcv_chain;
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
        Ls("rcv chain on"); Lkh(" next", cur); Lnl();
    } else {
        Ls("rcv slot unmap\n");
    }
    /* 文本观测链（链挂 vu2 TEXT_GOT，当前持有者为 tab7d 的钩） */
    {
        unsigned int vu2 = find_base("viewUnified2.so");
        unsigned int tslot = vu2 + VU2_TEXT_GOT;
        if (vu2 && in_seg(tslot, 4u)) {
            unsigned int cur = rd(tslot);
            g_next_text = (void (*)(void *, unsigned))cur;
            mprotect_rw(tslot & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)tslot = (unsigned int)&text_chain;
            __asm__ volatile("dsb" ::: "memory");
            __asm__ volatile("isb" ::: "memory");
            Ls("text chain on"); Lkh(" next", cur); Lnl();
        }
    }
    /* 字符串观测链（链挂 setTextDirect / TextSprite::setString(char*) 两个字符串入口） */
    {
        unsigned int s1 = g_obj + 0x126b428u;   /* GEN_Label::setTextDirect */
        unsigned int s2 = g_obj + 0x126b038u;   /* TextSprite::setString(char*) */
        if (in_seg(s1, 4u)) {
            unsigned int cur = rd(s1);
            g_next_direct = (void (*)(void *, const char *))cur;
            mprotect_rw(s1 & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)s1 = (unsigned int)&direct_chain;
            Ls("direct chain on"); Lkh(" next", cur); Lnl();
        }
        if (in_seg(s2, 4u)) {
            unsigned int cur = rd(s2);
            g_next_setstr = (void (*)(void *, const char *))cur;
            mprotect_rw(s2 & ~0xFFFu, 0x1000u, 3);
            *(volatile unsigned int *)s2 = (unsigned int)&setstr_chain;
            Ls("setstr chain on"); Lkh(" next", cur); Lnl();
        }
        __asm__ volatile("dsb" ::: "memory");
        __asm__ volatile("isb" ::: "memory");
    }
    /* ctor 上下文一次性发送（keytest 已证此路径可投递）：注入前先写 keycmd 即触发 */
    g_ticks = 1;
    service_cmd();
    Ls("ctor done\n");
}
