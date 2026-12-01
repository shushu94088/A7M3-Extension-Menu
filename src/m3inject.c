/* ---------------------------------------------------------------------------
 * m3inject.c - A7M3 (ILCE-7M3) firmware 4.04 userland ptrace RAM injector
 *
 * Freestanding ARM EABI (armv7-a, base AAPCS / soft-float), no libc, static
 * ELF.  It injects and dlopen()s a plugin .so into a running /usr/bin/im.elf
 * by hijacking one thread, running remote syscalls through libc's `svc #0`
 * site, executing a tiny ARM stub that calls libdl's dlopen(), and finally
 * restoring all 18 registers before detaching.
 *
 *   usage:
 *     m3inject <pid> <plugin.so> [-k] [-l]
 *     m3inject --selftest            offline stub + maps parser self test
 *
 *   options:
 *     -k   keep the injected RWX page (skip the remote munmap())
 *     -l   dlopen with RTLD_LAZY (1); default is RTLD_NOW (2)
 *
 * Design rules honoured by this file:
 *   - no libc: raw `svc #0` syscalls only, own memcpy/memset/itoa
 *   - never touches /proc/<pid>/mem (kernel 3.0 may lack it): PEEK/POKE only
 *   - module bases are always parsed from /proc/<pid>/maps (ASLR safe)
 *   - all module offsets are compile-time constants but every one of them is
 *     verified at runtime (instruction word fingerprints) before use
 *   - every failure path restores the saved registers and detaches
 *
 * Offsets (docs/15b_a7m3_404_injection.md, verified byte-exact against the
 * official 4.04 libc-2.11.2.so / libdl-2.11.2.so samples):
 *   libc  +0x00024F78 : ARM `svc #0`          (kill+8, word 0xEF000000)
 *   libc  +0x00024F74 : ARM `mov r7, #37`     (0xE3A07025, identity check)
 *   libc  +0x00024F7C : ARM `pop {r7}`        (0xE49D7004, identity check)
 *   libdl +0x00000BB0 : Thumb dlopen entry    (0x460BB510 0xB0844C0B)
 *   libdl +0x00000DEC : Thumb dlerror entry   (0x23004850 0x4478B5F0)
 * ------------------------------------------------------------------------- */

typedef unsigned int  u32;
typedef unsigned char u8;

/* ------------------------------------------------------------------ */
/* syscall numbers - Linux 3.0.27 armv7l, ARM EABI                     */
/* ------------------------------------------------------------------ */
#define SYS_exit          1
#define SYS_read          3
#define SYS_write         4
#define SYS_open          5
#define SYS_close         6
#define SYS_lseek         19
#define SYS_ptrace        26
#define SYS_wait4         114
#define SYS_nanosleep     162
#define SYS_rt_sigaction  174

/* O_RDONLY / O_WRONLY etc. (arm generic) */
#define O_RDONLY          0

/* ------------------------------------------------------------------ */
/* ptrace requests (arch/arm)                                          */
/* ------------------------------------------------------------------ */
#define PTRACE_PEEKDATA       2
#define PTRACE_POKEDATA       5
#define PTRACE_CONT           7
#define PTRACE_GETREGS        12
#define PTRACE_SETREGS        13
#define PTRACE_ATTACH         16
#define PTRACE_DETACH         17
#define PTRACE_SYSCALL        24
#define PTRACE_SETOPTIONS     0x4200
#define PTRACE_O_TRACESYSGOOD 0x00000001

/* wait4 options */
#define WNOHANG               0x00000001
#define WAIT_WALL             0x40000000

/* remote (executed inside the target) syscall numbers */
#define RSYS_munmap           91
#define RSYS_mmap2            192
#define RSYS_cacheflush       0x0F0002

/* signals */
#define SIGTRAP               5
#define SIGSTOP               19
#define SIGTRAP_SYSCALL       0x85     /* SIGTRAP | 0x80 (TRACESYSGOOD) */

/* ------------------------------------------------------------------ */
/* A7M3 4.04 injection constants                                       */
/* ------------------------------------------------------------------ */
#define LIBC_SVC_OFF          0x00024F78u
#define LIBC_SVC_WORD         0xEF000000u
#define LIBC_SVC_PREV_OFF     0x00024F74u
#define LIBC_SVC_PREV_WORD    0xE3A07025u
#define LIBC_SVC_NEXT_OFF     0x00024F7Cu
#define LIBC_SVC_NEXT_WORD    0xE49D7004u

#define LIBDL_DLOPEN_OFF      0x00000BB1u   /* Thumb st_value (bit0 = 1)    */
#define LIBDL_DLOPEN_FP0      0x460BB510u   /* bytes at base+0xBB0          */
#define LIBDL_DLOPEN_FP1      0xB0844C0Bu
#define LIBDL_DLERROR_OFF     0x00000DEDu
#define LIBDL_DLERROR_FP0     0x23004850u   /* bytes at base+0xDEC          */
#define LIBDL_DLERROR_FP1     0x4478B5F0u

/* CPSR bits to clear so the hijacked thread runs the svc in ARM state:
 * T (bit 5) + IT[7:0] (bits 15:10 and 26:25).  Same mask as the proven
 * a7R3/a7M3 remote-syscall trampoline. */
#define CPSR_FORCE_ARM        0x0600FC20u

/* ------------------------------------------------------------------ */
/* remote page layout (64 KiB RWX mapping)                             */
/* ------------------------------------------------------------------ */
#define PAGE_SIZE             0x1000u
#define MAP_LEN               0x10000u
#define STUB_OFF              0x0000u
#define PATH_OFF              0x0100u
#define RES_OFF               0x0200u
#define STACK_TOP_OFF         0xF000u
#define PATH_MAX              0xFFu
#define STUB_INSNS            11u
#define STUB_WORDS            (STUB_INSNS + 4u)   /* 15 words = 60 bytes */
#define STUB_TRAP_OFF         (10u * 4u)          /* bkpt #0 at +0x28    */

#define MAPS_CAP              (128u * 1024u)
#define WAIT_TRIES_DEFAULT    500      /* x 10 ms = 5 s per wait      */
#define WAIT_TRIES_MAX        12000    /* -T 120 -> 120 s             */
#define MAX_FWD_SIGNALS       8        /* signal-delivery stops bound */

/* dlopen() flag bits (arm glibc) that may be OR-ed into the stub's r1 */
#define RTLD_LAZY_            0x001
#define RTLD_NOW_             0x002
#define RTLD_GLOBAL_          0x100

/* exit codes */
#define X_OK                  0
#define X_USAGE               2
#define X_PREFLIGHT           3
#define X_MAPS                4
#define X_ATTACH              5
#define X_STOP                6
#define X_GETREGS             7
#define X_MODE                8
#define X_FP                  9
#define X_SETREGS             10
#define X_SYSCALL             11
#define X_MMAP                12
#define X_POKE                13
#define X_FLUSH               14
#define X_TRAP                15
#define X_RESTORE             16
#define X_DLOPEN              18
#define X_RAMPATCH            19

#define VER_STR "m3inject 1.2"

/* ------------------------------------------------------------------ */
/* raw syscalls (no libc)                                              */
/* ------------------------------------------------------------------ */
static inline long sc1(long n, long a)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return r0;
}

static inline long sc2(long n, long a, long b)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1) : "memory");
    return r0;
}

static inline long sc3(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}

static inline long sc4(long n, long a, long b, long c, long d)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3)
                     : "memory");
    return r0;
}

/* ------------------------------------------------------------------ */
/* freestanding runtime bits                                           */
/* ------------------------------------------------------------------ */
void *memcpy(void *dst, const void *src, unsigned int n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int c, unsigned int n)
{
    u8 *d = (u8 *)dst;
    while (n--) *d++ = (u8)c;
    return dst;
}

void *memmove(void *dst, const void *src, unsigned int n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        d += n; s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

static u32 slen(const char *s)
{
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

static int seq_n(const char *a, const char *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* stdout helpers (fd 1, unbuffered)                                   */
/* ------------------------------------------------------------------ */
static void out(const char *s)
{
    if (s && s[0]) sc3(SYS_write, 1, (long)s, (long)slen(s));
}

static void nl(void) { sc3(SYS_write, 1, (long)"\n", 1); }

static void puthex(u32 v)
{
    char b[11];
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 9; i >= 2; i--) {
        u32 d = v & 0xFu;
        b[i] = (char)(d < 10 ? ('0' + d) : ('a' + (d - 10)));
        v >>= 4;
    }
    sc3(SYS_write, 1, (long)b, 10);
}

static void putdec(u32 v)
{
    char b[11];
    int i = 10;
    b[10] = '\n';
    if (v == 0) b[--i] = '0';
    while (v && i > 0) {
        b[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    sc3(SYS_write, 1, (long)(b + i), (long)(11 - i));
}

static void puti(int v)
{
    if (v < 0) {
        out("-");
        puthex((u32)(-v));
    } else {
        puthex((u32)v);
    }
}

/* ------------------------------------------------------------------ */
/* saved register set: struct pt_regs of arm (18 words)                */
/*   r0..r12 = r[0..12], sp = r[13], lr = r[14], pc = r[15],            */
/*   cpsr = r[16], orig_r0 = r[17]                                      */
/* ------------------------------------------------------------------ */
struct regs18 { u32 r[18]; };

static const char *reg_name(int i)
{
    switch (i) {
    case 13: return "sp";
    case 14: return "lr";
    case 15: return "pc";
    case 16: return "cpsr";
    case 17: return "orig_r0";
    default: return "r";
    }
}

static void print_reg(int i, u32 v)
{
    out("  ");
    if (i < 13) {
        out("r");
        putdec((u32)i);
    } else {
        out(reg_name(i));
    }
    out(" = ");
    puthex(v);
    nl();
}

/* ------------------------------------------------------------------ */
/* global injection state                                              */
/* ------------------------------------------------------------------ */
struct inj {
    u32 pid;
    int attached;
    int have_saved;
    struct regs18 saved;
    u32 libc_base, libc_end;
    u32 libdl_base, libdl_end;
    u32 svc_addr;
    u32 dlopen_addr;
    u32 dlerror_addr;
    u32 map_addr;       /* 0 = nothing mapped yet */
    u32 rtld_flags;     /* dlopen mode passed in r1 of the stub       */
    int wait_tries;     /* wait_stop() iterations (x 10 ms)           */
    int do_rampatch;    /* apply the 4th-gen RAM patches before load  */
    int do_unpatch;     /* revert them instead                        */
    int do_rampatch_check;  /* dry read-only validation, no write     */
    int patched;        /* how many patches were applied              */
};

static struct inj g;
static char g_maps[MAPS_CAP];
static char g_path[64];
static char g_comm[64];
static u32 g_maps_len;

#define WIFSTOPPED(s) (((s) & 0xFFu) == 0x7Fu)
#define WSTOPSIG(s)   (((s) >> 8) & 0xFFu)

/* command line options */
static int g_opts_keep;     /* -k: keep the injected page            */
static int g_opts_lazy;     /* -l: RTLD_LAZY instead of RTLD_NOW     */
static int g_opts_global;   /* -g: add RTLD_GLOBAL (0x100)           */
static int g_opts_no_fp;    /* --no-fp: skip fingerprint checks      */
static int g_opts_timeout = -1;  /* -T <seconds>                     */

/* ------------------------------------------------------------------ */
/* ptrace / wait helpers                                               */
/* ------------------------------------------------------------------ */
static long ptrace4(u32 req, u32 pid, u32 addr, u32 data)
{
    return sc4(SYS_ptrace, (long)req, (long)pid, (long)addr, (long)data);
}

static int get_regs(u32 pid, struct regs18 *r)
{
    return (ptrace4(PTRACE_GETREGS, pid, 0, (u32)(unsigned long)r) == 0) ? 0 : -1;
}

static int set_regs(u32 pid, const struct regs18 *r)
{
    return (ptrace4(PTRACE_SETREGS, pid, 0, (u32)(unsigned long)r) == 0) ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* PEEK: the classic portability trap                                  */
/* ------------------------------------------------------------------ */
/* On ARM the kernel routes PEEKDATA to generic_ptrace_peekdata():
 *
 *     copied = ptrace_access_vm(tsk, addr, &tmp, sizeof(tmp));
 *     if (copied != sizeof(tmp)) return -EIO;
 *     return put_user(tmp, (unsigned long __user *) data);   <-- out pointer!
 *
 * i.e. the word is delivered through the 4th argument and the return value is
 * 0 or a negative errno.  With data == 0 the kernel reads the word fine and
 * then fails put_user() -> -EFAULT (-14).  That is exactly what m3inject 1.1
 * printed as "word 0xfffffff2" on the camera (kernel 3.0.27).
 *
 * Some other kernels/arches instead return the word in r0 and ignore `data`.
 * We support both: try the out-pointer form first, and if the return value is
 * outside the errno range ([-4095,-1]) treat it as the word itself.
 *
 * Addresses are always 4-byte aligned here, so a word never straddles a page.
 */
#define PEEK_TRIES 3

static void nap10ms(void);  /* defined below */

static long g_peek_errno;   /* last PEEK failure: negative errno, 0 = ok */

/* Pure classifier so --selftest can cover it without a target process. */
static int peek_classify(long rc, u32 *word)
{
    if (rc == 0) return 0;                 /* success, *word = out-pointer value */
    if (rc < -4095 || rc >= 0) { *word = (u32)rc; return 0; }  /* word in r0 */
    return (int)rc;                        /* negative errno */
}

static int peek_once(u32 pid, u32 addr, u32 *out_v)
{
    u32 buf = 0;
    long rc = ptrace4(PTRACE_PEEKDATA, pid, addr, (u32)(unsigned long)&buf);
    if (rc == 0) { *out_v = buf; return 0; }
    {
        u32 w = 0;
        int r = peek_classify(rc, &w);
        if (r == 0) { *out_v = w; return 0; }
        return r;
    }
}

static const char *errno_name(long e)
{
    switch (e) {
    case -1:   return "EPERM";
    case -3:   return "ESRCH";
    case -5:   return "EIO";
    case -14:  return "EFAULT";
    case -22:  return "EINVAL";
    case -38:  return "ENOSYS";
    default:   return "errno";
    }
}

/* PEEK one word with retries.  Returns 0 on success; on failure returns -1 and
 * leaves the negative errno in g_peek_errno (0 would mean "no errno known"). */
static int peek32(u32 pid, u32 addr, u32 *out_v)
{
    int i, err = 0;
    if (addr & 3u) {           /* defensive: the kernel requires a word address */
        g_peek_errno = -22;
        *out_v = 0xFFFFFFFFu;
        return -1;
    }
    for (i = 0; i < PEEK_TRIES; i++) {
        err = peek_once(pid, addr, out_v);
        if (err == 0) { g_peek_errno = 0; return 0; }
        nap10ms();             /* page-in right after attach can fail once */
    }
    g_peek_errno = (long)err;
    *out_v = 0xFFFFFFFFu;
    return -1;
}

static void put_peek_error(u32 addr, u32 word)
{
    out("  addr=");
    puthex(addr);
    out(" word=");
    puthex(word);
    out(" peek_errno=");
    puti((int)g_peek_errno);
    if (g_peek_errno) {
        out(" (");
        out(errno_name(g_peek_errno));
        out(")");
    }
    nl();
}

/* POKEDATA: the word travels in the 4th argument on every kernel, and the
 * return value is 0 / -EIO.  Retry once in case the page is being faulted. */
static int poke32(u32 pid, u32 addr, u32 word)
{
    int i;
    if (addr & 3u) return -1;
    for (i = 0; i < PEEK_TRIES; i++) {
        if (ptrace4(PTRACE_POKEDATA, pid, addr, word) == 0) return 0;
        nap10ms();
    }
    return -1;
}

static void nap10ms(void)
{
    /* struct timespec { long tv_sec; long tv_nsec; } */
    static long ts[2] = { 0, 10000000 };
    sc2(SYS_nanosleep, (long)ts, 0);
}

/* Wait for a ptrace stop of `pid`, polling with WNOHANG|__WALL.
 * Returns 0 on a stop, -1 on timeout/error (status contents undefined). */
static int wait_stop(u32 pid, u32 *status)
{
    int i;
    for (i = 0; i < g.wait_tries; i++) {
        long rc = sc4(SYS_wait4, (long)pid, (long)status,
                      (long)(WAIT_WALL | WNOHANG), 0);
        if (rc == (long)pid) return 0;
        if (rc == 0) { nap10ms(); continue; }
        if (rc == -4) { nap10ms(); continue; }   /* EINTR */
        out("FAIL: wait4 returned ");
        puti((int)rc);
        nl();
        return -1;
    }
    return -1;
}

static int resume(u32 pid, u32 req, u32 sig)
{
    long rc = ptrace4(req, pid, 0, sig);
    if (rc != 0) {
        out("FAIL: ptrace resume req=");
        puthex(req);
        out(" returned ");
        puti((int)rc);
        nl();
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* bounds-checked target memory access                                 */
/* ------------------------------------------------------------------ */
/* Read a NUL-terminated ASCII string from the target with PEEK only.
 * Safe on bad pointers: PEEK just fails and we stop. */
static int peek_str(u32 pid, u32 addr, char *buf, int cap)
{
    int n = 0;
    u32 a = addr & ~3u;
    while (n < cap - 1) {
        u32 w;
        int k;
        if (peek32(pid, a, &w) != 0) break;
        for (k = 0; k < 4 && n < cap - 1; k++) {
            char c = (char)((w >> (8 * k)) & 0xFFu);
            if (c == 0) { buf[n] = 0; return n; }
            buf[n++] = c;
        }
        a += 4u;
        if (a < addr) break;                 /* wrap */
    }
    buf[n] = 0;
    return n;
}

/* ------------------------------------------------------------------ */
/* /proc/<pid>/maps parsing                                            */
/* ------------------------------------------------------------------ */
static int hex_span(const char *s, u32 n, u32 *pos, u32 *out_v)
{
    u32 p = *pos, v = 0;
    int any = 0;
    while (p < n) {
        char c = s[p];
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0) break;
        v = (v << 4) | (u32)d;
        p++;
        any = 1;
    }
    if (!any) return 0;
    *pos = p;
    *out_v = v;
    return 1;
}

/* Does this maps line name `name` (allowing a trailing " (deleted)")? */
static int line_name_is(const char *l, u32 n, const char *name, u32 nl)
{
    u32 e = n;
    if (e > 10u && seq_n(l + e - 10u, " (deleted)", 10u)) e -= 10u;
    while (e > 0 && (l[e - 1] == '\r' || l[e - 1] == ' ')) e--;
    if (e < nl) return 0;
    return seq_n(l + e - nl, name, nl);
}

/* Parse "start-end perms offset ..." head of a maps line. */
static int parse_line_head(const char *l, u32 n, u32 *start, u32 *end,
                           u32 *off, int *is_rx)
{
    u32 p = 0;
    if (!hex_span(l, n, &p, start)) return -1;
    if (p >= n || l[p] != '-') return -1;
    p++;
    if (!hex_span(l, n, &p, end)) return -1;
    if (p >= n || l[p] != ' ') return -1;
    while (p < n && l[p] == ' ') p++;
    if (p + 4u > n) return -1;
    *is_rx = (l[p] == 'r' && l[p + 2u] == 'x') ? 1 : 0;
    p += 4u;
    while (p < n && l[p] == ' ') p++;
    if (!hex_span(l, n, &p, off)) return -1;
    return 0;
}

/* Find the load base of a shared object: first r-xp mapping with file offset
 * 0 (PT_LOAD#1 has p_offset == p_vaddr == 0 for these glibc libraries).
 * pass 0 = strict (r-xp), pass 1 = relaxed (any perms, offset 0). */
static int find_module(const char *buf, u32 len, const char *name,
                       u32 *base, u32 *end_out)
{
    u32 nl = slen(name);
    int pass;
    for (pass = 0; pass < 2; pass++) {
        u32 i = 0;
        while (i < len) {
            u32 le = i;
            u32 ln;
            while (le < len && buf[le] != '\n') le++;
            ln = le - i;
            if (line_name_is(buf + i, ln, name, nl)) {
                u32 start = 0, end = 0, off = 0;
                int is_rx = 0;
                if (parse_line_head(buf + i, ln, &start, &end, &off, &is_rx) == 0) {
                    int ok = (pass == 0) ? is_rx : 1;
                    if (ok && off == 0 && start != 0 && end > start) {
                        *base = start;
                        *end_out = end;
                        return 0;
                    }
                }
            }
            i = le + 1u;
        }
    }
    return -1;
}

static void make_proc_path(char *buf, u32 pid, const char *tail)
{
    static const char pre[] = "/proc/";
    u32 n = 0, i;
    for (i = 0; i < sizeof(pre) - 1u; i++) buf[n++] = pre[i];
    {
        char d[12];
        int m = 0;
        u32 p = pid;
        if (p == 0) d[m++] = '0';
        while (p) { d[m++] = (char)('0' + (p % 10u)); p /= 10u; }
        while (m > 0) buf[n++] = d[--m];
    }
    for (i = 0; tail[i]; i++) buf[n++] = tail[i];
    buf[n] = 0;
}

static long read_file(const char *path, char *buf, u32 cap)
{
    int fd;
    long total = 0;
    fd = (int)sc3(SYS_open, (long)path, O_RDONLY, 0);
    if (fd < 0) return -1;
    while ((u32)total < cap - 1u) {
        long n = sc3(SYS_read, fd, (long)(buf + total), (long)(cap - 1u - (u32)total));
        if (n <= 0) break;
        total += n;
    }
    sc1(SYS_close, fd);
    buf[total] = 0;
    return total;
}

/* ------------------------------------------------------------------ */
/* ARM instruction encoders for the dlopen stub                        */
/* ------------------------------------------------------------------ */
#define ENC_BKPT0      0xE1200070u
#define ENC_BLX_RM(rm) (0xE12FFF30u | ((u32)(rm) & 0xFu))

/* LDR Rt, [pc, #imm] : pc reads as (insn_addr + 8) in ARM state */
static int enc_ldr_pc(int rd, u32 insn_addr, u32 data_addr, u32 *out_w)
{
    long d = (long)data_addr - (long)(insn_addr + 8u);
    if (d < 0 || d > 4095) return -1;
    *out_w = 0xE59F0000u | (((u32)rd & 0xFu) << 12) | (u32)d;
    return 0;
}

/* MOVW r1, #imm16 - one 4-byte instruction for any 16-bit value, so the
 * stub keeps its 11-instruction / 60-byte layout (trap still at +0x28).
 * Encoding: cond=1110, 0011 0000, imm4[19:16], Rd[15:12], imm12[11:0]. */
static u32 enc_movw_r1(u32 imm16)
{
    return 0xE3001000u                      /* MOVW, Rd = r1              */
         | (((imm16 >> 12) & 0xFu) << 16)   /* imm4                       */
         | (imm16 & 0xFFFu);                /* imm12                      */
}

/* The stub (ARM state, 11 instructions + 4 literal words = 60 bytes):
 *
 *   +0x00  ldr   r0,  [pc, #36]   ; r0 = path string
 *   +0x04  movw  r1,  #mode       ; RTLD_LAZY/NOW [| RTLD_GLOBAL]
 *   +0x08  ldr   r12, [pc, #32]   ; r12 = dlopen (Thumb, bit0 = 1)
 *   +0x0c  blx   r12
 *   +0x10  ldr   r4,  [pc, #28]   ; r4 = result slot
 *   +0x14  str   r0,  [r4, #0]    ; save handle
 *   +0x18  ldr   r12, [pc, #24]   ; r12 = dlerror (Thumb, bit0 = 1)
 *   +0x1c  blx   r12
 *   +0x20  str   r0,  [r4, #4]    ; save dlerror() string pointer
 *   +0x24  ldr   r0,  [r4, #0]    ; r0 = handle again (visible at the trap)
 *   +0x28  bkpt  #0               ; SIGTRAP -> tracer reads r0
 *   +0x2c  .word path_addr
 *   +0x30  .word dlopen_addr
 *   +0x34  .word res_addr
 *   +0x38  .word dlerror_addr
 */
static int build_stub(u32 stub, u32 path, u32 dlopen_addr, u32 dlerror_addr,
                      u32 res, u32 mode, u32 *w)
{
    u32 d_path   = stub + 0x2Cu;
    u32 d_dlopen = stub + 0x30u;
    u32 d_res    = stub + 0x34u;
    u32 d_dlerr  = stub + 0x38u;

    if (mode > 0xFFFFu) return -1;
    if (enc_ldr_pc(0,  stub + 0x00u, d_path,   &w[0])  != 0) return -1;
    w[1]  = enc_movw_r1(mode);                             /* movw r1, #mode */
    if (enc_ldr_pc(12, stub + 0x08u, d_dlopen, &w[2])  != 0) return -1;
    w[3]  = ENC_BLX_RM(12);
    if (enc_ldr_pc(4,  stub + 0x10u, d_res,    &w[4])  != 0) return -1;
    w[5]  = 0xE5840000u;                                  /* str r0,[r4,#0] */
    if (enc_ldr_pc(12, stub + 0x18u, d_dlerr,  &w[6])  != 0) return -1;
    w[7]  = ENC_BLX_RM(12);
    w[8]  = 0xE5840004u;                                  /* str r0,[r4,#4] */
    w[9]  = 0xE5940000u;                                  /* ldr r0,[r4,#0] */
    w[10] = ENC_BKPT0;
    w[11] = path;
    w[12] = dlopen_addr;
    w[13] = res;
    w[14] = dlerror_addr;
    return 0;
}

/* ------------------------------------------------------------------ */
/* remote syscall: hijack the stopped thread onto libc's `svc #0`       */
/* ------------------------------------------------------------------ */
static int is_syscall_stop(u32 status, const struct regs18 *r)
{
    u32 sig = WSTOPSIG(status);
    if (!WIFSTOPPED(status)) return 0;
    if (sig == SIGTRAP_SYSCALL) return 1;
    if (sig == SIGTRAP &&
        (r->r[15] == g.svc_addr || r->r[15] == g.svc_addr + 4u)) return 1;
    return 0;
}

static int remote_syscall(u32 nr, const u32 *args, int nargs, u32 *result)
{
    struct regs18 r;
    u32 status = 0;
    int i, stops = 0, guard = 0, err = 0;

    r = g.saved;
    for (i = 0; i < 7; i++) r.r[i] = (i < nargs) ? args[i] : 0u;
    r.r[7]  = nr;
    r.r[15] = g.svc_addr;
    r.r[16] = g.saved.r[16] & ~CPSR_FORCE_ARM;
    r.r[17] = 0xFFFFFFFFu;

    if (set_regs(g.pid, &r) != 0) {
        out("FAIL: SETREGS (remote syscall)\n");
        return -1;
    }
    if (resume(g.pid, PTRACE_SYSCALL, 0) != 0) { err = -1; goto done; }

    for (;;) {
        if (wait_stop(g.pid, &status) != 0) {
            out("FAIL: timeout waiting for syscall stop (nr=");
            puthex(nr);
            out(")\n");
            err = -1;
            goto done;
        }
        if (!WIFSTOPPED(status)) {
            out("FAIL: target not stopped (status=");
            puthex(status);
            out(")\n");
            err = -1;
            goto done;
        }
        if (get_regs(g.pid, &r) != 0) { err = -1; goto done; }
        if (is_syscall_stop(status, &r)) {
            stops++;
            if (stops >= 2) break;
            if (resume(g.pid, PTRACE_SYSCALL, 0) != 0) { err = -1; goto done; }
            continue;
        }
        /* signal-delivery stop: forward the signal and keep going */
        if (++guard > MAX_FWD_SIGNALS) {
            out("FAIL: too many signal stops\n");
            err = -1;
            goto done;
        }
        out("note: forwarding signal ");
        puthex(WSTOPSIG(status));
        out(" (pc=");
        puthex(r.r[15]);
        out(") while running syscall nr=");
        puthex(nr);
        nl();
        if (resume(g.pid, PTRACE_SYSCALL, WSTOPSIG(status)) != 0) { err = -1; goto done; }
    }
    *result = r.r[0];

done:
    if (set_regs(g.pid, &g.saved) != 0)
        out("WARN: restore SETREGS failed inside remote_syscall\n");
    return err;
}

/* ------------------------------------------------------------------ */
/* 4th-gen RAM patches (COW poke into the target's private mapping)    */
/* ------------------------------------------------------------------ */
/* Only 2 of the 4 standard host patches (docs/49 §4.1) are needed by the
 * pure-RAM path; the other two (im.elf 0x175e, libIMDB 0x6a74) only serve
 * the flash boot chain (THREAD_APP -> libIMDB table -> appFwBoot.so).
 *
 *   libObj.so  .dynstr  Application_System_Init -> Application_G4Old_InitX
 *   libMWF.so  .text    0x2ad0c a0b1 -> 00bf   (InitRsrcMgr shadow)
 *
 * Both offsets are file offsets inside PT_LOAD#1, which has
 * p_offset == p_vaddr == 0 for these libraries, so the runtime address is
 * module_base + offset (module_base = start of the r-xp line in maps).
 * The mappings are MAP_PRIVATE (maps shows 'p'), so POKEDATA writes a COW
 * page and never touches flash. */

struct rampatch_ent {
    const char *mod;      /* file-name suffix in /proc/<pid>/maps       */
    u32 off;              /* offset inside PT_LOAD#1                    */
    const char *name;     /* description for the log                    */
    const u8 *old_b;
    const u8 *new_b;
    u32 len;
};

static const u8 k_libobj_old[] = "Application_System_Init";   /* 24 B with NUL */
static const u8 k_libobj_new[] = "Application_G4Old_InitX";
static const u8 k_libmwf_old[] = { 0xA0, 0xB1 };
static const u8 k_libmwf_new[] = { 0x00, 0xBF };

static const struct rampatch_ent k_rampatch[] = {
    { "libObj.so", 0x0003108Bu,
      "dynstr Application_System_Init->Application_G4Old_InitX",
      k_libobj_old, k_libobj_new, (u32)sizeof(k_libobj_old) },
    { "libMWF.so", 0x0002AD0Cu,
      "text 0x2ad0c a0b1->00bf (InitRsrcMgr shadow)",
      k_libmwf_old, k_libmwf_new, (u32)sizeof(k_libmwf_old) },
};
#define NRAMPATCH ((int)(sizeof(k_rampatch) / sizeof(k_rampatch[0])))

static int b_eq(const u8 *a, const u8 *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static void put_hexbytes(const u8 *p, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        static const char hx[] = "0123456789abcdef";
        char b[2];
        b[0] = hx[(p[i] >> 4) & 0xF];
        b[1] = hx[p[i] & 0xF];
        sc3(SYS_write, 1, (long)b, 2);
    }
}

/* Find the VMA that contains `addr`; returns start/end and its 4 perms chars. */
static int vma_of(u32 addr, u32 *vs, u32 *ve, char perms[4])
{
    u32 i = 0;
    while (i < g_maps_len) {
        u32 le = i;
        u32 p = 0, start = 0, end = 0;
        while (le < g_maps_len && g_maps[le] != '\n') le++;
        if (hex_span(g_maps + i, le - i, &p, &start) &&
            p < le - i && g_maps[i + p] == '-') {
            p++;
            if (hex_span(g_maps + i, le - i, &p, &end)) {
                while (p < le - i && g_maps[i + p] == ' ') p++;
                if (p + 4u <= le - i && addr >= start && addr < end) {
                    perms[0] = g_maps[i + p + 0u];
                    perms[1] = g_maps[i + p + 1u];
                    perms[2] = g_maps[i + p + 2u];
                    perms[3] = g_maps[i + p + 3u];
                    *vs = start;
                    *ve = end;
                    return 0;
                }
            }
        }
        i = le + 1u;
    }
    return -1;
}

/* Merge n bytes of src into `word` starting at byte offset off (LE). */
static u32 merge_word(u32 word, u32 off, const u8 *src, u32 n)
{
    u8 *bp = (u8 *)&word;
    u32 k;
    for (k = 0; k < n; k++) bp[(off + k) & 3u] = src[k];
    return word;
}

/* POKEDATA a byte string of any alignment (read-modify-write the edges). */
static int poke_bytes(u32 addr, const u8 *bytes, u32 n)
{
    u32 pos = 0;
    while (pos < n) {
        u32 a = (addr + pos) & ~3u;
        u32 off = (addr + pos) - a;
        u32 nw = 4u - off;
        u32 word = 0;
        if (nw > n - pos) nw = n - pos;
        if (peek32(g.pid, a, &word) != 0) return -1;
        word = merge_word(word, off, bytes + pos, nw);
        if (poke32(g.pid, a, word) != 0) return -1;
        pos += nw;
    }
    return 0;
}

static int read_bytes(u32 addr, u8 *dst, u32 n)
{
    u32 pos = 0;
    while (pos < n) {
        u32 a = (addr + pos) & ~3u;
        u32 off = (addr + pos) - a;
        u32 nr = 4u - off;
        u32 word = 0, k;
        if (nr > n - pos) nr = n - pos;
        if (peek32(g.pid, a, &word) != 0) return -1;
        for (k = 0; k < nr; k++) dst[pos + k] = (u8)((word >> (8u * (off + k))) & 0xFFu);
        pos += nr;
    }
    return 0;
}

/* Remote cacheflush over the page(s) that contain [addr, addr+len). */
static int ramp_flush(u32 addr, u32 len)
{
    u32 args[3];
    u32 rc = 0;
    args[0] = addr & ~(PAGE_SIZE - 1u);
    args[1] = (addr + len + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    args[2] = 0;
    if (remote_syscall(RSYS_cacheflush, args, 3, &rc) != 0) return -1;
    if (rc != 0) {
        out("FAIL: cacheflush returned ");
        puti((int)rc);
        nl();
        return -1;
    }
    return 0;
}

static int rampatch_apply(int revert)
{
    int i, done = 0;
    for (i = 0; i < NRAMPATCH; i++) {
        const struct rampatch_ent *e = &k_rampatch[i];
        u32 base = 0, mend = 0, addr = 0, vs = 0, ve = 0;
        char perms[4];
        u8 cur[64], back[64];
        const u8 *want, *to;

        if (e->len > sizeof(cur)) return -1;
        if (find_module(g_maps, g_maps_len, e->mod, &base, &mend) != 0) {
            out("FAIL: rampatch: ");
            out(e->mod);
            out(" not found in maps\n");
            return -1;
        }
        addr = base + e->off;
        if (addr < base || addr + e->len > mend) {
            out("FAIL: rampatch: ");
            out(e->mod);
            out("+0x");
            puthex(e->off);
            out(" is outside the r-xp mapping\n");
            return -1;
        }
        if (vma_of(addr, &vs, &ve, perms) != 0) {
            out("FAIL: rampatch: no VMA for ");
            puthex(addr);
            nl();
            return -1;
        }
        if (perms[3] != 'p') {
            out("FAIL: rampatch: refusing to write a NON-private mapping (");
            sc3(SYS_write, 1, (long)perms, 4);
            out(")\n");
            return -1;
        }
        want = revert ? e->new_b : e->old_b;
        to   = revert ? e->old_b : e->new_b;
        if (read_bytes(addr, cur, e->len) != 0) {
            out("FAIL: rampatch: PEEK failed\n");
            return -1;
        }
        if (!b_eq(cur, want, e->len)) {
            out("FAIL: rampatch: unexpected bytes at ");
            puthex(addr);
            out(" got ");
            put_hexbytes(cur, e->len);
            out(" expected ");
            put_hexbytes(want, e->len);
            nl();
            return -1;
        }
        if (poke_bytes(addr, to, e->len) != 0) {
            out("FAIL: rampatch: POKEDATA failed\n");
            return -1;
        }
        if (read_bytes(addr, back, e->len) != 0 || !b_eq(back, to, e->len)) {
            out("FAIL: rampatch: readback mismatch at ");
            puthex(addr);
            nl();
            return -1;
        }
        if (ramp_flush(addr, e->len) != 0) {
            out("FAIL: rampatch: cacheflush failed\n");
            return -1;
        }
        out(revert ? "unpatch: " : "rampatch: ");
        out(e->mod);
        out("+");
        puthex(e->off);
        out(" ");
        out(e->name);
        out(" OK\n");
        done++;
    }
    g.patched = done;
    return 0;
}

static int rampatch_check(void)
{
    int i, ok = 0;
    for (i = 0; i < NRAMPATCH; i++) {
        const struct rampatch_ent *e = &k_rampatch[i];
        u32 base = 0, mend = 0, addr = 0, vs = 0, ve = 0;
        char perms[4];
        u8 cur[64];

        if (e->len > sizeof(cur)) return -1;
        if (find_module(g_maps, g_maps_len, e->mod, &base, &mend) != 0) {
            out("FAIL: rampatch-check: ");
            out(e->mod);
            out(" not found in maps\n");
            return -1;
        }
        addr = base + e->off;
        if (addr < base || addr + e->len > mend) {
            out("FAIL: rampatch-check: ");
            out(e->mod);
            out("+");
            puthex(e->off);
            out(" outside the r-xp mapping\n");
            return -1;
        }
        if (vma_of(addr, &vs, &ve, perms) != 0) {
            out("FAIL: rampatch-check: no VMA for ");
            puthex(addr);
            nl();
            return -1;
        }
        out("rampatch-check: ");
        out(e->mod);
        out("+");
        puthex(e->off);
        out("  vma=[");
        puthex(vs);
        out(",");
        puthex(ve);
        out(") perms=");
        sc3(SYS_write, 1, (long)perms, 4);
        nl();
        if (perms[3] != 'p') {
            out("  FAIL: mapping is NOT private ('p' required); --rampatch would refuse\n");
            return -1;
        }
        if (read_bytes(addr, cur, e->len) != 0) {
            out("FAIL: rampatch-check: PEEK failed for ");
            puthex(addr);
            nl();
            put_peek_error(addr, 0xFFFFFFFFu);
            return -1;
        }
        out("  bytes now = ");
        put_hexbytes(cur, e->len);
        nl();
        out("  pristine  = ");
        put_hexbytes(e->old_b, e->len);
        nl();
        if (b_eq(cur, e->old_b, e->len)) {
            out("  => PRISTINE: --rampatch would apply cleanly\n");
            ok++;
        } else if (b_eq(cur, e->new_b, e->len)) {
            out("  => ALREADY PATCHED (bytes equal the target state)\n");
            ok++;
        } else {
            out("  => UNEXPECTED bytes (neither pristine nor patched) - do NOT patch\n");
            return -1;
        }
    }
    out("rampatch-check: ");
    putdec((u32)ok);
    return (ok == NRAMPATCH) ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* stub execution                                                      */
/* ------------------------------------------------------------------ */
static int run_stub(u32 stub_addr, u32 sp, u32 trap_addr, u32 *handle_out)
{
    struct regs18 r;
    u32 status = 0;
    u32 sig;

    r = g.saved;
    r.r[13] = sp;                     /* private 8-byte aligned stack     */
    r.r[15] = stub_addr;              /* ARM state, 4-byte aligned        */
    r.r[16] = g.saved.r[16] & ~CPSR_FORCE_ARM;
    r.r[17] = 0xFFFFFFFFu;

    out("exec: stub @");
    puthex(stub_addr);
    out(" sp=");
    puthex(sp);
    nl();

    if (set_regs(g.pid, &r) != 0) {
        out("FAIL: SETREGS (stub)\n");
        return -1;
    }
    if (resume(g.pid, PTRACE_CONT, 0) != 0) return -1;
    if (wait_stop(g.pid, &status) != 0) {
        out("FAIL: timeout waiting for stub trap\n");
        return -1;
    }
    if (!WIFSTOPPED(status)) {
        out("FAIL: target not stopped (status=");
        puthex(status);
        out(")\n");
        return -1;
    }
    if (get_regs(g.pid, &r) != 0) return -1;

    sig = WSTOPSIG(status);
    if (sig == SIGTRAP && r.r[15] == trap_addr) {
        *handle_out = r.r[0];
        return 0;
    }
    out("FAIL: unexpected stop in stub: signal=");
    puthex(sig);
    out(" pc=");
    puthex(r.r[15]);
    out(" (expected SIGTRAP at ");
    puthex(trap_addr);
    out(")\n");
    print_reg(15, r.r[15]);
    print_reg(0, r.r[0]);
    return -1;
}

/* ------------------------------------------------------------------ */
/* restore + detach helpers                                            */
/* ------------------------------------------------------------------ */
static int verify_restored(u32 pid, const struct regs18 *want)
{
    struct regs18 cur;
    int i, bad = 0;
    if (get_regs(pid, &cur) != 0) return -1;
    for (i = 0; i < 18; i++) {
        if (i == 16) continue;                 /* cpsr: kernel may mask bits */
        if (cur.r[i] != want->r[i]) {
            out("WARN: register mismatch after restore:\n");
            out("  want");
            print_reg(i, want->r[i]);
            out("  got ");
            print_reg(i, cur.r[i]);
            bad = 1;
        }
    }
    if (cur.r[16] != want->r[16]) {
        out("note: cpsr readback differs (masked by kernel): want=");
        puthex(want->r[16]);
        out(" got=");
        puthex(cur.r[16]);
        nl();
    }
    return bad ? -2 : 0;
}

/* Restore registers (if we have them) and detach.  Never leaves the target
 * in a ptrace-stop on purpose; reports every failure. */
static int detach_target(void)
{
    int rc = 0;
    if (!g.attached) return 0;
    if (g.have_saved) {
        if (set_regs(g.pid, &g.saved) != 0) {
            out("FAIL: SETREGS (restore) failed\n");
            rc = -1;
        } else if (verify_restored(g.pid, &g.saved) == 0) {
            out("restore: 18 registers written back and verified\n");
        } else {
            out("WARN: register readback verification failed\n");
            rc = -1;
        }
    }
    if (ptrace4(PTRACE_DETACH, g.pid, 0, 0) == 0) {
        out("detach: OK\n");
    } else {
        out("FAIL: PTRACE_DETACH failed (kernel auto-detaches when we exit)\n");
        rc = -1;
    }
    g.attached = 0;
    return rc;
}

/* ------------------------------------------------------------------ */
/* pre-flight checks                                                   */
/* ------------------------------------------------------------------ */
static int check_plugin_file(const char *path, u32 *size_out)
{
    int fd;
    char hdr[4];
    long n, size;
    fd = (int)sc3(SYS_open, (long)path, O_RDONLY, 0);
    if (fd < 0) {
        out("FAIL: cannot open plugin: ");
        out(path);
        nl();
        return -1;
    }
    n = sc3(SYS_read, fd, (long)hdr, 4);
    size = sc3(SYS_lseek, fd, 0, 2 /* SEEK_END */);
    sc1(SYS_close, fd);
    if (n != 4 || hdr[0] != 0x7F || hdr[1] != 'E' || hdr[2] != 'L' || hdr[3] != 'F') {
        out("FAIL: plugin is not an ELF file: ");
        out(path);
        nl();
        return -1;
    }
    if (size <= 0) {
        out("FAIL: plugin is empty\n");
        return -1;
    }
    *size_out = (u32)size;
    return 0;
}

/* ------------------------------------------------------------------ */
/* self test (offline, no ptrace)                                      */
/* ------------------------------------------------------------------ */
static const char k_sample_maps[] =
    "00400000-00401000 r-xp 00000000 00:0e 1000 /usr/bin/im.elf\n"
    "0406a000-0406c000 rw-p 00008000 00:0e 1234 /lib/libdl-2.11.2.so\n"
    "04062000-0406a000 r-xp 00000000 00:0e 1234 /lib/libdl-2.11.2.so\n"
    "042c0000-043b8000 r-xp 00000000 00:0e 1235 /lib/libc-2.11.2.so\n"
    "043b8000-043c0000 rw-p 000f8000 00:0e 1235 /lib/libc-2.11.2.so\n"
    "befff000-befff000 r-xp 00000000 00:00 0 [vdso]\n"
    "b6f00000-b6f01000 r-xp 00000000 00:0e 2000 /tmp/jiritsu/m3plugin.so (deleted)\n";

static int selftest(void)
{
    u32 base = 0, end = 0;
    u32 stub = 0x120c8000u;
    u32 w[STUB_WORDS];
    u32 i;
    int fails = 0;
    u32 len = (u32)(sizeof(k_sample_maps) - 1u);

    out(VER_STR " selftest (offline; no ptrace)\n");

    /* 1) maps parser */
    if (find_module(k_sample_maps, len, "libc-2.11.2.so", &base, &end) != 0 ||
        base != 0x042c0000u || end != 0x043b8000u) {
        out("FAIL: maps parser (libc) -> ");
        puthex(base);
        nl();
        fails++;
    } else {
        out("selftest: maps libc base=");
        puthex(base);
        out(" end=");
        puthex(end);
        nl();
    }
    base = 0; end = 0;
    if (find_module(k_sample_maps, len, "libdl-2.11.2.so", &base, &end) != 0 ||
        base != 0x04062000u || end != 0x0406a000u) {
        out("FAIL: maps parser (libdl) -> ");
        puthex(base);
        nl();
        fails++;
    } else {
        out("selftest: maps libdl base=");
        puthex(base);
        out(" end=");
        puthex(end);
        nl();
    }
    base = 0; end = 0;
    if (find_module(k_sample_maps, len, "m3plugin.so", &base, &end) != 0 ||
        base != 0xb6f00000u) {
        out("FAIL: maps parser (deleted suffix)\n");
        fails++;
    } else {
        out("selftest: maps deleted-name base=");
        puthex(base);
        nl();
    }

    /* 2) stub encoding */
    if (build_stub(stub, stub + PATH_OFF, 0x04062BB1u, 0x04062DEDu,
                   stub + RES_OFF, RTLD_NOW_, w) != 0) {
        out("FAIL: build_stub rejected the layout\n");
        fails++;
    } else {
        u32 imm;
        out("selftest: stub words (15, mode=RTLD_NOW):\n");
        for (i = 0; i < STUB_WORDS; i++) {
            out("  ");
            puthex(w[i]);
            nl();
        }
        /* structural checks */
        imm = w[0] & 0xFFFu;
        if ((w[0] & 0xFFFFF000u) != 0xE59F0000u || (stub + 8u + imm) != stub + 0x2Cu) {
            out("FAIL: stub ldr #0 encoding\n");
            fails++;
        }
        if ((w[2] & 0xFFFu) != 0x20u || (stub + 16u + (w[2] & 0xFFFu)) != stub + 0x30u) {
            out("FAIL: stub ldr #1 encoding\n");
            fails++;
        }
        if ((w[4] & 0xFFFu) != 0x1Cu || (stub + 24u + (w[4] & 0xFFFu)) != stub + 0x34u) {
            out("FAIL: stub ldr #2 encoding\n");
            fails++;
        }
        if ((w[6] & 0xFFFu) != 0x18u || (stub + 32u + (w[6] & 0xFFFu)) != stub + 0x38u) {
            out("FAIL: stub ldr #3 encoding\n");
            fails++;
        }
        if (w[10] != ENC_BKPT0 || STUB_TRAP_OFF != 0x28u || STUB_WORDS != 15u) {
            out("FAIL: stub bkpt word/offset\n");
            fails++;
        }
        if (w[1] != 0xE3001002u) {
            out("FAIL: stub movw r1,#RTLD_NOW (expect 0xe3001002)\n");
            fails++;
        }
        if (w[11] != stub + PATH_OFF || w[12] != 0x04062BB1u ||
            w[13] != stub + RES_OFF || w[14] != 0x04062DEDu) {
            out("FAIL: stub literal pool\n");
            fails++;
        }
    }

    /* 2b) movw encoding for the combined RTLD flags actually used on camera */
    {
        u32 m = RTLD_LAZY_ | RTLD_GLOBAL_;      /* 0x101 */
        u32 w2[STUB_WORDS];
        if (build_stub(stub, stub + PATH_OFF, 0x04062BB1u, 0x04062DEDu,
                       stub + RES_OFF, m, w2) != 0 || w2[1] != 0xE3001101u) {
            out("FAIL: stub movw r1,#0x101\n");
            fails++;
        }
        if (enc_movw_r1(0x0002u) != 0xE3001002u ||
            enc_movw_r1(0x0102u) != 0xE3001102u ||
            enc_movw_r1(0xAB02u) != 0xE30A1B02u) {
            out("FAIL: enc_movw_r1\n");
            fails++;
        } else {
            out("selftest: movw r1: 0x101 -> 0x");
            puthex(enc_movw_r1(RTLD_LAZY_ | RTLD_GLOBAL_));
            out(", 0x102 -> 0x");
            puthex(enc_movw_r1(RTLD_NOW_ | RTLD_GLOBAL_));
            nl();
        }
        /* every 16-bit value must encode and round-trip through the bit fields */
        {
            u32 v, bad = 0;
            for (v = 0; v < 0x10000u; v++) {
                u32 e = enc_movw_r1(v);
                u32 back = (((e >> 16) & 0xFu) << 12) | (e & 0xFFFu);
                if ((e & 0xFFF0F000u) != 0xE3001000u || back != v) { bad = 1; break; }
            }
            if (bad) { out("FAIL: enc_movw_r1 round-trip\n"); fails++; }
            else out("selftest: movw round-trip 65536/65536 OK\n");
        }
    }

    /* 2c) rampatch table self-consistency */
    {
        int k;
        for (k = 0; k < NRAMPATCH; k++) {
            const struct rampatch_ent *e = &k_rampatch[k];
            if (e->len == 0 || e->len > 64 || e->off == 0 || e->off > 0x1100000u) {
                out("FAIL: rampatch entry out of range\n");
                fails++;
            }
            if (b_eq(e->old_b, e->new_b, e->len)) {
                out("FAIL: rampatch entry with identical old/new bytes\n");
                fails++;
            }
            out("selftest: rampatch ");
            out(e->mod);
            out("+");
            puthex(e->off);
            out(" ");
            out(e->name);
            nl();
        }
        if (NRAMPATCH != 2) { out("FAIL: expect exactly 2 rampatch entries\n"); fails++; }
    }

    /* 2d) poke_bytes merge logic (unit test of merge_word) */
    {
        u8 src[3] = { 0xAA, 0xBB, 0xCC };
        u32 word = 0x11223344u;
        u32 m0 = merge_word(word, 0, src, 3);
        u32 m1 = merge_word(word, 1, src, 3);
        u32 m3 = merge_word(word, 3, src, 1);
        if (((m0 & 0xFFu) != 0xAAu) || (((m0 >> 8) & 0xFFu) != 0xBBu) ||
            (((m0 >> 16) & 0xFFu) != 0xCCu) || (((m0 >> 24) & 0xFFu) != 0x11u)) {
            out("FAIL: merge_word offset 0 bytes\n");
            fails++;
        }
        if (((m1 & 0xFFu) != 0x44u) || (((m1 >> 8) & 0xFFu) != 0xAAu) ||
            (((m1 >> 16) & 0xFFu) != 0xBBu) || (((m1 >> 24) & 0xFFu) != 0xCCu)) {
            out("FAIL: merge_word offset 1 bytes\n");
            fails++;
        }
        if (m3 != 0xAA223344u) {
            out("FAIL: merge_word offset 3 byte\n");
            fails++;
        }
        out("selftest: merge_word alignment 0/1/3 OK\n");
    }

    /* 3) misc helpers */
    if (slen("abc") != 3) { out("FAIL: slen\n"); fails++; }
    if (!line_name_is("/lib/libc-2.11.2.so", slen("/lib/libc-2.11.2.so"),
                      "libc-2.11.2.so", slen("libc-2.11.2.so"))) {
        out("FAIL: line_name_is\n");
        fails++;
    }

    /* 2e) PEEK return-value classifier (the S1 bug on the real camera) */
    {
        u32 w = 0;
        int bad = 0;
        if (peek_classify(0, &w) != 0) bad++;
        w = 0;
        if (peek_classify(-14, &w) != -14) bad++;          /* EFAULT  */
        if (peek_classify(-5, &w) != -5) bad++;            /* EIO     */
        if (peek_classify(-1, &w) != -1) bad++;            /* EPERM   */
        w = 0;
        if (peek_classify((long)0xEF000000u, &w) != 0 || w != 0xEF000000u) bad++;
        w = 0;
        if (peek_classify(-285212672L, &w) != 0 || w != 0xEF000000u) bad++;  /* same word, signed */
        w = 0;
        if (peek_classify(0x12345678L, &w) != 0 || w != 0x12345678u) bad++;
        w = 0;
        if (peek_classify(-4096, &w) != 0 || w != 0xFFFFF000u) bad++;        /* > MAX_ERRNO */
        if (bad) {
            out("FAIL: peek_classify conventions\n");
            fails++;
        } else {
            out("selftest: peek classifier ok (errno -1/-5/-14 vs word 0xef000000/0x12345678)\n");
        }
    }

    if (fails) {
        out("selftest: FAIL, failed checks=");
        putdec((u32)fails);
        return 1;
    }
    out("selftest: PASS\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/* offline maps dump parser (also useful on camera for pre-flight)     */
/* ------------------------------------------------------------------ */
static int parse_maps_file(const char *path)
{
    long n = read_file(path, g_maps, MAPS_CAP);
    u32 end = 0;
    if (n <= 0) {
        out("FAIL: cannot read ");
        out(path);
        nl();
        return X_MAPS;
    }
    out("maps: ");
    out(path);
    out(" = ");
    putdec((u32)n);

    if (find_module(g_maps, (u32)n, "libc-2.11.2.so", &g.libc_base, &end) != 0) {
        out("FAIL: libc-2.11.2.so r-xp offset-0 line not found\n");
        return X_MAPS;
    }
    out("libc-2.11.2.so  base=");
    puthex(g.libc_base);
    out(" end=");
    puthex(end);
    nl();
    if (find_module(g_maps, (u32)n, "libdl-2.11.2.so", &g.libdl_base, &end) != 0) {
        out("FAIL: libdl-2.11.2.so r-xp offset-0 line not found\n");
        return X_MAPS;
    }
    out("libdl-2.11.2.so base=");
    puthex(g.libdl_base);
    out(" end=");
    puthex(end);
    nl();
    out("=> svc    = ");
    puthex(g.libc_base + LIBC_SVC_OFF);
    out(" (expect ARM svc #0 = 0xef000000)\n");
    out("=> dlopen = ");
    puthex(g.libdl_base + LIBDL_DLOPEN_OFF);
    out("\n=> dlerror= ");
    puthex(g.libdl_base + LIBDL_DLERROR_OFF);
    nl();
    out("parse-maps: OK\n");
    return X_OK;
}

/* ------------------------------------------------------------------ */
/* attach                                                             */
/* ------------------------------------------------------------------ */
static int attach_target(void)
{
    u32 status = 0;
    struct regs18 r;
    long rc;

    rc = ptrace4(PTRACE_ATTACH, g.pid, 0, 0);
    if (rc != 0) {
        out("FAIL: PTRACE_ATTACH returned ");
        puti((int)rc);
        nl();
        return -1;
    }
    g.attached = 1;
    out("attach: PTRACE_ATTACH ok\n");
    if (wait_stop(g.pid, &status) != 0) {
        out("FAIL: timeout waiting for the initial stop\n");
        return -1;
    }
    if (!WIFSTOPPED(status)) {
        out("FAIL: target did not stop (status=");
        puthex(status);
        out(")\n");
        return -1;
    }
    out("attach: initial stop sig=");
    puthex(WSTOPSIG(status));
    nl();
    if (WSTOPSIG(status) != SIGSTOP) {
        out("FAIL: initial stop is not SIGSTOP\n");
        return -1;
    }
    if (get_regs(g.pid, &r) != 0) {
        out("FAIL: PTRACE_GETREGS\n");
        return -1;
    }
    g.saved = r;
    g.have_saved = 1;
    out("regs: pc=");
    puthex(r.r[15]);
    out(" sp=");
    puthex(r.r[13]);
    out(" lr=");
    puthex(r.r[14]);
    out(" cpsr=");
    puthex(r.r[16]);
    nl();
    if ((r.r[16] & 0x1Fu) != 0x10u) {
        out("FAIL: thread is not in USR mode (cpsr mode bits=");
        puthex(r.r[16] & 0x1Fu);
        out(")\n");
        return -1;
    }
    out("regs: USR mode, ");
    out((r.r[16] & 0x20u) ? "Thumb" : "ARM");
    out(" state at attach\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/* fingerprint helpers (word + errno reported separately)              */
/* ------------------------------------------------------------------ */
static int fp_word(u32 addr, u32 expect, const char *what)
{
    u32 w = 0;
    if (peek32(g.pid, addr, &w) != 0) {
        out("FAIL: PEEK failed for ");
        out(what);
        put_peek_error(addr, w);
        out("       (attach state is fine, the kernel refuses the read)\n");
        return -1;
    }
    if (w != expect) {
        out("FAIL: ");
        out(what);
        out(" mismatch:  addr=");
        puthex(addr);
        out(" word=");
        puthex(w);
        out(" expected=");
        puthex(expect);
        nl();
        return -1;
    }
    out("fp: ");
    out(what);
    out(" @");
    puthex(addr);
    out(" = ");
    puthex(w);
    out(" OK\n");
    return 0;
}

static int fp_pair(u32 addr, u32 expect0, u32 expect1, const char *what)
{
    u32 w0 = 0, w1 = 0;
    if (peek32(g.pid, addr, &w0) != 0) {
        out("FAIL: PEEK failed for ");
        out(what);
        put_peek_error(addr, w0);
        return -1;
    }
    if (peek32(g.pid, addr + 4u, &w1) != 0) {
        out("FAIL: PEEK failed for ");
        out(what);
        put_peek_error(addr + 4u, w1);
        return -1;
    }
    if (w0 != expect0 || w1 != expect1) {
        out("FAIL: ");
        out(what);
        out(" mismatch:  addr=");
        puthex(addr);
        out(" words=");
        puthex(w0);
        out(" ");
        puthex(w1);
        out(" expected=");
        puthex(expect0);
        out(" ");
        puthex(expect1);
        nl();
        return -1;
    }
    out("fp: ");
    out(what);
    out(" @");
    puthex(addr);
    out(" = ");
    puthex(w0);
    out(" ");
    puthex(w1);
    out(" OK\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/* main injection sequence                                             */
/* ------------------------------------------------------------------ */
static int inject(const char *plugin)
{
    u32 v = 0;
    u32 map = 0;
    u32 stub_addr, path_addr, res_addr, trap_addr, sp;
    u32 args[6];
    u32 w[STUB_WORDS];
    u32 handle = 0, errp = 0;
    u32 plen;
    int i, rc;
    char errbuf[96];

    /* ---- fingerprints -------------------------------------------- */
    if (g_opts_no_fp) {
        out("WARN: --no-fp: fingerprint checks SKIPPED (diagnostic mode)\n");
    } else {
        if (fp_word(g.svc_addr, LIBC_SVC_WORD,
                    "libc svc (kill+8, svc #0)") != 0) return X_FP;
        if (fp_word(g.libc_base + LIBC_SVC_PREV_OFF, LIBC_SVC_PREV_WORD,
                    "libc svc-4 (mov r7,#37)") != 0) return X_FP;
        if (fp_word(g.libc_base + LIBC_SVC_NEXT_OFF, LIBC_SVC_NEXT_WORD,
                    "libc svc+4 (pop {r7})") != 0) return X_FP;
        if (fp_pair(g.libdl_base + (LIBDL_DLOPEN_OFF & ~1u),
                    LIBDL_DLOPEN_FP0, LIBDL_DLOPEN_FP1,
                    "libdl dlopen entry") != 0) return X_FP;
        if (fp_pair(g.libdl_base + (LIBDL_DLERROR_OFF & ~1u),
                    LIBDL_DLERROR_FP0, LIBDL_DLERROR_FP1,
                    "libdl dlerror entry") != 0) return X_FP;
    }

    /* ---- tracing options (optional) ------------------------------- */
    rc = (int)ptrace4(PTRACE_SETOPTIONS, g.pid, 0, PTRACE_O_TRACESYSGOOD);
    if (rc == 0) out("ptrace: SETOPTIONS TRACESYSGOOD ok\n");
    else out("note: PTRACE_SETOPTIONS(TRACESYSGOOD) unsupported, continuing\n");

    /* ---- rampatch dry read (no write) ---------------------------- */
    if (g.do_rampatch_check) {
        if (rampatch_check() != 0) return X_RAMPATCH;
        out("rampatch-check: all entries readable; nothing was written\n");
        return X_OK;                       /* diagnostic run: no dlopen */
    }

    /* ---- optional 4th-gen RAM patches (must precede the dlopen) --- */
    if (g.do_rampatch || g.do_unpatch) {
        if (rampatch_apply(g.do_unpatch) != 0) return X_RAMPATCH;
    }

    /* ---- remote mmap2 -------------------------------------------- */
    args[0] = 0;                 /* addr                             */
    args[1] = MAP_LEN;           /* length                           */
    args[2] = 7;                 /* PROT_READ|WRITE|EXEC             */
    args[3] = 0x22;              /* MAP_PRIVATE|MAP_ANONYMOUS        */
    args[4] = 0xFFFFFFFFu;       /* fd = -1                          */
    args[5] = 0;                 /* offset (pages)                   */
    if (remote_syscall(RSYS_mmap2, args, 6, &map) != 0) {
        out("FAIL: remote mmap2\n");
        return X_SYSCALL;
    }
    out("remote: mmap2(0,0x10000,7,0x22,-1,0) -> ");
    puthex(map);
    nl();
    if (map == 0 || map == 0xFFFFFFFFu || (map & (PAGE_SIZE - 1u)) != 0 ||
        map >= 0xBF000000u) {
        out("FAIL: mmap2 returned an unusable address\n");
        return X_MMAP;
    }
    g.map_addr = map;

    /* ---- build + write the stub payload -------------------------- */
    stub_addr = map + STUB_OFF;
    path_addr = map + PATH_OFF;
    res_addr  = map + RES_OFF;
    trap_addr = stub_addr + STUB_TRAP_OFF;
    sp        = (map + STACK_TOP_OFF) & ~7u;

    plen = slen(plugin) + 1u;      /* max length already checked in main() */
    if (build_stub(stub_addr, path_addr, g.dlopen_addr, g.dlerror_addr,
                   res_addr, g.rtld_flags, w) != 0) {
        out("FAIL: stub layout does not fit\n");
        return X_POKE;
    }

    for (i = 0; i < (int)STUB_WORDS; i++) {
        if (poke32(g.pid, stub_addr + (u32)i * 4u, w[i]) != 0) {
            out("FAIL: POKEDATA stub word ");
            putdec((u32)i);
            return X_POKE;
        }
    }
    /* path string, padded to whole words */
    for (i = 0; i < (int)((plen + 3u) / 4u); i++) {
        u32 word = 0;
        u32 k;
        for (k = 0; k < 4u; k++) {
            u32 idx = (u32)i * 4u + k;
            u8 c = (idx < plen) ? (u8)plugin[idx] : (u8)0;
            word |= ((u32)c) << (8u * k);
        }
        if (poke32(g.pid, path_addr + (u32)i * 4u, word) != 0) {
            out("FAIL: POKEDATA path word ");
            putdec((u32)i);
            return X_POKE;
        }
    }
    /* result slot: clear handle + dlerror pointer */
    if (poke32(g.pid, res_addr, 0) != 0 || poke32(g.pid, res_addr + 4u, 0) != 0) {
        out("FAIL: POKEDATA result slot\n");
        return X_POKE;
    }
    out("poke: stub 60 B @");
    puthex(stub_addr);
    out(", path ");
    putdec(plen);
    out("poke: (cont) bytes @");
    puthex(path_addr);
    out(", res @");
    puthex(res_addr);
    nl();

    /* read back and compare */
    for (i = 0; i < (int)STUB_WORDS; i++) {
        u32 rb = 0;
        if (peek32(g.pid, stub_addr + (u32)i * 4u, &rb) != 0 || rb != w[i]) {
            out("FAIL: stub readback mismatch at word ");
            putdec((u32)i);
            out("  wrote ");
            puthex(w[i]);
            out(" read ");
            puthex(rb);
            nl();
            return X_POKE;
        }
    }
    {
        u32 rb = 0;
        if (peek32(g.pid, path_addr, &rb) != 0) {
            out("FAIL: path readback failed\n");
            return X_POKE;
        }
        /* first word of the path must match the first 4 chars */
        {
            u32 expect = 0;
            u32 k;
            for (k = 0; k < 4u; k++) {
                u8 c = ((u32)k < plen) ? (u8)plugin[k] : (u8)0;
                expect |= ((u32)c) << (8u * k);
            }
            if (rb != expect) {
                out("FAIL: path readback mismatch\n");
                return X_POKE;
            }
        }
    }
    out("verify: stub and path readback OK\n");

    /* ---- remote cacheflush -------------------------------------- */
    args[0] = map;
    args[1] = map + MAP_LEN;
    args[2] = 0;
    if (remote_syscall(RSYS_cacheflush, args, 3, &v) != 0) {
        out("FAIL: remote cacheflush\n");
        return X_SYSCALL;
    }
    out("remote: cacheflush [");
    puthex(map);
    out(",");
    puthex(map + MAP_LEN);
    out(") -> ");
    puthex(v);
    nl();
    if (v != 0) {
        out("FAIL: cacheflush did not return 0\n");
        return X_FLUSH;
    }

    /* ---- run the stub ------------------------------------------- */
    if (run_stub(stub_addr, sp, trap_addr, &handle) != 0) return X_TRAP;
    out("exec: SIGTRAP at ");
    puthex(trap_addr);
    out(" OK\n");

    /* ---- collect results ---------------------------------------- */
    out("dlopen: handle=");
    puthex(handle);
    nl();
    if (peek32(g.pid, res_addr, &v) == 0 && v != handle) {
        out("note: handle in memory is ");
        puthex(v);
        nl();
    }
    if (handle == 0) {
        errp = 0;
        if (peek32(g.pid, res_addr + 4u, &errp) == 0 && errp >= PAGE_SIZE &&
            errp < 0xC0000000u) {
            out("dlopen: dlerror=");
            puthex(errp);
            out(" text=\"");
            peek_str(g.pid, errp, errbuf, (int)sizeof(errbuf));
            out(errbuf);
            out("\"\n");
        } else {
            out("dlopen: no dlerror string\n");
        }
    }

    /* ---- restore the thread before cleaning up ------------------ */
    if (set_regs(g.pid, &g.saved) != 0) {
        out("FAIL: SETREGS (restore after stub)\n");
        return X_RESTORE;
    }

    /* ---- optional remote munmap --------------------------------- */
    if (g.map_addr && !g_opts_keep) {
        args[0] = g.map_addr;
        args[1] = MAP_LEN;
        if (remote_syscall(RSYS_munmap, args, 2, &v) == 0) {
            out("remote: munmap(");
            puthex(g.map_addr);
            out(",0x10000) -> ");
            puti((int)v);
            nl();
        } else {
            out("WARN: remote munmap failed (page leaked, harmless)\n");
        }
        g.map_addr = 0;
    }

    if (handle == 0) {
        out("RESULT: dlopen FAILED (handle=0)\n");
        return X_DLOPEN;
    }
    out("RESULT: OK (dlopen handle=");
    puthex(handle);
    out(")\n");
    return X_OK;
}

/* ------------------------------------------------------------------ */
/* option parsing / usage                                             */
/* ------------------------------------------------------------------ */
static void usage(void)
{
    out("usage: m3inject <pid> <plugin.so> [options]\n");
    out("       m3inject --selftest\n");
    out("       m3inject --parse-maps <maps.txt>\n");
    out("\n");
    out("  <pid>        pid of the running im.elf (tgid; main thread)\n");
    out("  <plugin.so>  absolute path of the plugin, as seen by im.elf\n");
    out("  -k           keep the injected RWX page (skip remote munmap)\n");
    out("  -l           dlopen with RTLD_LAZY (default RTLD_NOW)\n");
    out("  -g           add RTLD_GLOBAL (0x100) to the dlopen mode\n");
    out("               (required when the shim must export symbols to the\n");
    out("                Gen5 closure, e.g. appFwBoot_real.so)\n");
    out("  -T <sec>     ptrace wait timeout per stop, 1..120 (default 5)\n");
    out("  --rampatch   patch libObj.so/.dynstr + libMWF.so/.text in RAM\n");
    out("               (COW POKEDATA, private mappings only) before dlopen\n");
    out("  --rampatch-check  DRY RUN: only PEEK + verify the two sites (no write)\n");
    out("  --unpatch    revert those two patches instead\n");
    out("  --no-fp      skip the libc/libdl fingerprint checks (diagnostic only)\n");
    out("  --selftest   offline stub/maps/patch self test (no ptrace)\n");
    out("  --parse-maps parse a saved /proc/<pid>/maps dump and print bases\n");
    out("\n");
    out("exit codes: 0 ok, 2 usage, 3 preflight, 4 maps, 5 attach, 6 stop,\n");
    out("            7 getregs, 8 usr-mode, 9 fingerprint, 10 setregs,\n");
    out("            11 syscall, 12 mmap, 13 poke, 14 cacheflush, 15 trap,\n");
    out("            16 restore, 18 dlopen failed, 19 rampatch\n");
}

static int parse_u32(const char *s, u32 *out_v)
{
    u32 v = 0;
    int any = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (u32)(*s - '0');
        s++;
        any = 1;
        if (v > 1000000u) return -1;
    }
    if (!any || *s) return -1;
    *out_v = v;
    return 0;
}

/* ------------------------------------------------------------------ */
/* entry point                                                        */
/* ------------------------------------------------------------------ */
int main(int argc, char **argv)
{
    u32 pid = 0;
    u32 fsize = 0;
    long n;
    int i;
    int rc;
    const char *plugin = 0;

    if (argc >= 2 && argv[1] && argv[1][0] == '-' && argv[1][1] == '-') {
        if (seq_n(argv[1], "--selftest", 11)) return selftest();
        if (seq_n(argv[1], "--parse-maps", 13)) {
            if (argc < 3) { usage(); return X_USAGE; }
            return parse_maps_file(argv[2]);
        }
        usage();
        return X_USAGE;
    }

    out(VER_STR " / A7M3 4.04 ptrace RAM injector (freestanding)\n");

    if (argc < 3) {
        usage();
        return X_USAGE;
    }
    if (parse_u32(argv[1], &pid) != 0 || pid == 0) {
        out("FAIL: bad pid: ");
        out(argv[1]);
        nl();
        usage();
        return X_USAGE;
    }
    plugin = argv[2];
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-') {
            out("FAIL: unknown argument: ");
            out(a);
            nl();
            usage();
            return X_USAGE;
        }
        if (a[1] == 'k' && a[2] == 0) g_opts_keep = 1;
        else if (a[1] == 'l' && a[2] == 0) g_opts_lazy = 1;
        else if (a[1] == 'g' && a[2] == 0) g_opts_global = 1;
        else if (a[1] == 'T' && a[2] == 0) {
            u32 sec = 0;
            if (i + 1 >= argc || parse_u32(argv[i + 1], &sec) != 0 ||
                sec < 1 || sec > 120) {
                out("FAIL: -T needs a value in 1..120 seconds\n");
                return X_USAGE;
            }
            g_opts_timeout = (int)sec;
            i++;
        } else if (a[1] == '-' && seq_n(a, "--rampatch", 11)) g.do_rampatch = 1;
        else if (a[1] == '-' && seq_n(a, "--rampatch-check", 17)) g.do_rampatch_check = 1;
        else if (a[1] == '-' && seq_n(a, "--unpatch", 10)) g.do_unpatch = 1;
        else if (a[1] == '-' && seq_n(a, "--no-fp", 8)) g_opts_no_fp = 1;
        else {
            out("FAIL: unknown option: ");
            out(a);
            nl();
            usage();
            return X_USAGE;
        }
    }
    if (g.do_rampatch && g.do_unpatch) {
        out("FAIL: --rampatch and --unpatch are mutually exclusive\n");
        return X_USAGE;
    }
    g.rtld_flags = (g_opts_lazy ? RTLD_LAZY_ : RTLD_NOW_) |
                   (g_opts_global ? RTLD_GLOBAL_ : 0u);
    g.wait_tries = (g_opts_timeout > 0) ? g_opts_timeout * 100
                                        : WAIT_TRIES_DEFAULT;
    g.pid = pid;

    out("pid=");
    putdec(pid);
    out("plugin: ");
    out(plugin);
    nl();
    out("rtld: mode=");
    puthex(g.rtld_flags);
    out(" (");
    out(g_opts_lazy ? "RTLD_LAZY" : "RTLD_NOW");
    out(g_opts_global ? "|RTLD_GLOBAL" : "");
    out(")\n");
    if (g.do_rampatch || g.do_unpatch) {
        out("rampatch: ");
        out(g.do_unpatch ? "revert 2 patches" : "apply 2 patches");
        out(" (libObj/libMWF, private COW only)\n");
    }

    /* ---- pre-flight --------------------------------------------- */
    if (slen(plugin) + 1u > PATH_MAX) {
        out("FAIL: plugin path too long (max 255 bytes)\n");
        return X_PREFLIGHT;
    }
    if (check_plugin_file(plugin, &fsize) != 0) return X_PREFLIGHT;
    out("preflight: plugin is an ELF file, size=");
    putdec(fsize);

    /* signals: go away - the shell may drop while we are inside ptrace */
    {
        static u32 ignore_act[5] = { 1u, 0u, 0u, 0u, 0u };  /* SIG_IGN */
        int sigs[3];
        sigs[0] = 1;    /* SIGHUP  */
        sigs[1] = 2;    /* SIGINT  */
        sigs[2] = 15;   /* SIGTERM */
        for (i = 0; i < 3; i++)
            sc4(SYS_rt_sigaction, (long)sigs[i], (long)ignore_act, 0, 8);
    }

    /* ---- maps --------------------------------------------------- */
    make_proc_path(g_path, pid, "/maps");
    n = read_file(g_path, g_maps, MAPS_CAP);
    if (n <= 0) {
        out("FAIL: cannot read ");
        out(g_path);
        nl();
        return X_MAPS;
    }
    out("maps: ");
    out(g_path);
    out(" = ");
    putdec((u32)n);
    if ((u32)n >= MAPS_CAP - 1u) out("WARN: maps buffer full\n");
    g_maps_len = (u32)n;

    if (find_module(g_maps, (u32)n, "libc-2.11.2.so", &g.libc_base, &g.libc_end) != 0) {
        out("FAIL: libc-2.11.2.so not found in maps\n");
        return X_MAPS;
    }
    if (find_module(g_maps, (u32)n, "libdl-2.11.2.so", &g.libdl_base, &g.libdl_end) != 0) {
        out("FAIL: libdl-2.11.2.so not found in maps\n");
        return X_MAPS;
    }
    g.svc_addr    = g.libc_base + LIBC_SVC_OFF;
    g.dlopen_addr = g.libdl_base + LIBDL_DLOPEN_OFF;      /* Thumb, bit0 = 1 */
    g.dlerror_addr = g.libdl_base + LIBDL_DLERROR_OFF;

    out("libc-2.11.2.so  base=");
    puthex(g.libc_base);
    out(" r-xp end=");
    puthex(g.libc_end);
    nl();
    out("libdl-2.11.2.so base=");
    puthex(g.libdl_base);
    out(" r-xp end=");
    puthex(g.libdl_end);
    nl();
    if (g.svc_addr + 4u >= g.libc_end) {
        out("FAIL: svc address outside the libc text mapping\n");
        return X_MAPS;
    }
    if ((g.dlopen_addr & ~1u) + 4u >= g.libdl_end ||
        (g.dlerror_addr & ~1u) + 4u >= g.libdl_end) {
        out("FAIL: libdl entry outside the libdl text mapping\n");
        return X_MAPS;
    }
    out("dlopen=");
    puthex(g.dlopen_addr);
    out(" (Thumb) dlerror=");
    puthex(g.dlerror_addr);
    out(" (Thumb) svc=");
    puthex(g.svc_addr);
    nl();

    /* ---- target name (informational) ---------------------------- */
    make_proc_path(g_path, pid, "/comm");
    n = read_file(g_path, g_comm, (u32)sizeof(g_comm));
    if (n > 0) {
        while (n > 0 && (g_comm[n - 1] == '\n' || g_comm[n - 1] == '\r')) g_comm[--n] = 0;
        out("comm: ");
        out(g_comm);
        nl();
        if (!seq_n(g_comm, "im.elf", 6) || g_comm[6] != 0)
            out("WARN: target comm is not im.elf - continuing anyway\n");
    }

    /* ---- inject ------------------------------------------------- */
    if (attach_target() != 0) {
        /* attach failed: nothing to restore, but make sure we detach if the
         * kernel did attach us (e.g. the initial stop timed out). */
        detach_target();
        return X_ATTACH;
    }

    rc = inject(plugin);

    if (detach_target() != 0 && rc == X_OK) rc = X_RESTORE;
    out(rc == X_OK ? "DONE: success\n" : "DONE: failed\n");
    return rc;
}

/* ------------------------------------------------------------------ */
/* freestanding entry point                                           */
/* ------------------------------------------------------------------ */
__asm__(
    ".text\n"
    ".global _start\n"
    ".type _start, %function\n"
    "_start:\n"
    "    ldr r0, [sp]\n"          /* argc                       */
    "    add r1, sp, #4\n"        /* argv                       */
    "    bic sp, sp, #7\n"        /* keep the AAPCS 8-byte stack */
    "    bl main\n"
    "    mov r7, #1\n"            /* exit(r0)                    */
    "    svc #0\n"
    ".size _start, .-_start\n"
);
