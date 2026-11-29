/* injector.c - 静态 ARM 纯 RAM 注入器（freestanding，无 libc）
 *
 * 用法: injector <pid> <plugin.so 路径>
 * 流程:
 *   1. 读 /proc/<pid>/maps 找 libc / libdl 基址
 *   2. PTRACE_ATTACH
 *   3. 远程 mmap2(0, 0x10000, RWX, MAP_PRIVATE|MAP_ANON, -1, 0)
 *      （在 libc+0x24F78 的 svc #0 站点执行，PTRACE_SYSCALL 两停取 r0）
 *   4. 在映射页写 ARM 跳板: movw/movt r0=path; movw/movt r12=dlopen|1;
 *      movs r1,#2; blx r12; bkpt #0
 *   5. 设置寄存器 pc=映射页, 继续执行; SIGTRAP 停住后 r0=dlopen handle
 *   6. 恢复寄存器并 detach
 *
 * 只修改目标进程内存（RAM），不写任何文件/块设备。
 */
typedef unsigned int u32;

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
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3) : "memory");
    return r0;
}

#define SYS_exit   1
#define SYS_read   3
#define SYS_write  4
#define SYS_open   5
#define SYS_close  6
#define SYS_wait4  114
#define SYS_ptrace 26

#define PTRACE_PEEKDATA  2
#define PTRACE_POKETEXT  4
#define PTRACE_POKEDATA  5
#define PTRACE_GETREGS   12
#define PTRACE_SETREGS   13
#define PTRACE_ATTACH    16
#define PTRACE_DETACH    17
#define PTRACE_CONT      7
#define PTRACE_SYSCALL   24

#define WIFSTOPPED(s)  (((s) & 0xff) == 0x7f)
#define WSTOPSIG(s)    (((s) >> 8) & 0xff)

static unsigned int slen(const char *s) { unsigned int n = 0; while (s[n]) n++; return n; }

/* freestanding 运行库补丁（编译器会为结构体拷贝生成 memcpy/memset 调用） */
void *memcpy(void *dst, const void *src, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memset(void *dst, int c, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}
static void puts_(const char *s) { sc3(SYS_write, 1, (long)s, slen(s)); }
static void puthex(u32 v)
{
    char b[11]; int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 9; i >= 2; i--) { u32 d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    b[10] = ' ';
    sc3(SYS_write, 1, (long)b, 11);
}
static void putdec(u32 v)
{
    char b[12]; int i = 11;
    b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    sc3(SYS_write, 1, (long)(&b[i + 1]), (unsigned int)(11 - i));
}
static u32 atoi_(const char *s)
{
    u32 v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (u32)(*s - '0'); s++; }
    return v;
}

struct regs18 { u32 r[18]; };

static char maps_buf[131072];

static u32 find_base(const char *buf, unsigned int len, const char *name)
{
    unsigned int i = 0, nl = slen(name);
    while (i < len) {
        unsigned int le = i;
        while (le < len && buf[le] != '\n') le++;
        unsigned int j = i, k;
        int found = 0;
        while (j + nl <= le) {
            k = 0;
            while (k < nl && buf[j + k] == name[k]) k++;
            if (k == nl) { found = 1; break; }
            j++;
        }
        if (found) {
            u32 start = 0, off = 0;
            unsigned int p = i;
            while (p < le && buf[p] != '-') {
                int d = -1; char c = buf[p];
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                if (d < 0) break;
                start = (start << 4) | (u32)d; p++;
            }
            while (p < le && buf[p] != ' ') p++;
            while (p < le && buf[p] == ' ') p++;
            while (p < le && buf[p] != ' ') p++;
            while (p < le && buf[p] == ' ') p++;
            while (p < le && buf[p] != ' ') {
                int d = -1; char c = buf[p];
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                if (d < 0) break;
                off = (off << 4) | (u32)d; p++;
            }
            if (off == 0) return start;
        }
        i = le + 1;
    }
    return 0;
}

static u32 enc_movw(int rd, u32 imm)
{
    u32 imm16 = imm & 0xFFFFu;
    return 0xE3000000u | ((u32)(rd & 0xF) << 12) | (((imm16 >> 12) & 0xF) << 16) | (imm16 & 0xFFFu);
}
static u32 enc_movt(int rd, u32 imm)
{
    u32 imm16 = (imm >> 16) & 0xFFFFu;
    return 0xE3400000u | ((u32)(rd & 0xF) << 12) | (((imm16 >> 12) & 0xF) << 16) | (imm16 & 0xFFFu);
}
#define ENC_BLX_RM(rm) (0xE12FFF30u | ((u32)(rm) & 0xF))
#define ENC_BKPT0      0xE1200070u

static int poke(u32 pid, u32 addr, u32 word, int pokedata)
{
    long rc;
    if (pokedata)
        rc = sc4(SYS_ptrace, PTRACE_POKEDATA, pid, (long)addr, (long)word);
    else
        rc = sc4(SYS_ptrace, PTRACE_POKETEXT, pid, (long)addr, (long)word);
    return (rc == 0) ? 0 : -1;
}

static int poke_buf(u32 pid, u32 addr, const u32 *words, int n)
{
    for (int i = 0; i < n; i++)
        if (poke(pid, addr + (u32)i * 4u, words[i], 0) != 0) return -1;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) { puts_("usage: injector <pid> <plugin.so>\n"); return 2; }
    u32 pid = atoi_(argv[1]);
    const char *plugin = argv[2];
    puts_("pid: "); puthex(pid); puts_("\n");
    puts_("plugin: "); puts_(plugin); puts_("\n");

    /* 1. maps */
    char path[48];
    const char *pre = "/proc/";
    int n = 0, i;
    while (pre[n]) { path[n] = pre[n]; n++; }
    {
        char num[12]; int m = 0, j;
        u32 p = pid;
        while (p) { num[m++] = (char)('0' + p % 10); p /= 10; }
        for (j = m - 1; j >= 0; j--) path[n++] = num[j];
    }
    const char *suf = "/maps";
    { int j = 0; while (suf[j]) path[n++] = suf[j++]; }
    path[n] = 0;

    int fd = (int)sc3(SYS_open, (long)path, 0, 0);
    if (fd < 0) { puts_("open maps failed\n"); return 3; }
    long r = 0;
    while (r < (long)sizeof(maps_buf) - 1) {
        long m = sc3(SYS_read, fd, (long)(maps_buf + r), (long)(sizeof(maps_buf) - 1 - (unsigned long)r));
        if (m <= 0) break;
        r += m;
    }
    sc1(SYS_close, fd);
    maps_buf[r] = 0;
    puts_("maps bytes: "); putdec((u32)r);

    u32 libc_base = find_base(maps_buf, (u32)r, "libc-2.11.2.so");
    u32 libdl_base = find_base(maps_buf, (u32)r, "libdl-2.11.2.so");
    puts_("libc_base: "); puthex(libc_base); puts_("\n");
    puts_("libdl_base: "); puthex(libdl_base); puts_("\n");
    if (!libc_base || !libdl_base) { puts_("base not found\n"); return 4; }

    /* 2. attach */
    long rc = sc4(SYS_ptrace, PTRACE_ATTACH, pid, 0, 0);
    puts_("attach: "); puthex((u32)rc); puts_("\n");
    if (rc < 0) return 5;
    int status = 0;
    sc4(SYS_wait4, pid, (long)&status, 0, 0);
    puts_("attached status: "); puthex((u32)status); puts_("\n");

    struct regs18 saved;
    rc = sc4(SYS_ptrace, PTRACE_GETREGS, pid, 0, (long)&saved);
    if (rc < 0) { puts_("getregs failed\n"); sc4(SYS_ptrace, PTRACE_DETACH, pid, 0, 0); return 6; }
    puts_("saved pc: "); puthex(saved.r[15]); puts_("sp: "); puthex(saved.r[13]); puts_("\n");

    /* 3. 远程 mmap2(0, 0x10000, RWX, MAP_PRIVATE|MAP_ANON, -1, 0) */
    struct regs18 regs = saved;
    regs.r[0] = 0;
    regs.r[1] = 0x10000u;
    regs.r[2] = 7;              /* PROT_READ|WRITE|EXEC */
    regs.r[3] = 0x22;           /* MAP_PRIVATE|MAP_ANONYMOUS */
    regs.r[4] = 0xFFFFFFFFu;    /* fd = -1 */
    regs.r[5] = 0;
    regs.r[7] = 192;            /* mmap2 */
    regs.r[15] = libc_base + 0x24F78u; /* svc #0 站点 */
    rc = sc4(SYS_ptrace, PTRACE_SETREGS, pid, 0, (long)&regs);
    if (rc < 0) { puts_("setregs failed\n"); sc4(SYS_ptrace, PTRACE_DETACH, pid, 0, 0); return 7; }

    /* 第一次 PTRACE_SYSCALL: 停在 syscall-entry；第二次: syscall-exit */
    sc4(SYS_ptrace, PTRACE_SYSCALL, pid, 0, 0);
    status = 0;
    sc4(SYS_wait4, pid, (long)&status, 0, 0);
    puts_("sys entry status: "); puthex((u32)status); puts_("\n");
    sc4(SYS_ptrace, PTRACE_SYSCALL, pid, 0, 0);
    status = 0;
    sc4(SYS_wait4, pid, (long)&status, 0, 0);
    puts_("sys exit status: "); puthex((u32)status); puts_("\n");

    struct regs18 after;
    rc = sc4(SYS_ptrace, PTRACE_GETREGS, pid, 0, (long)&after);
    u32 map_addr = (rc == 0) ? after.r[0] : 0;
    puts_("mmap ret: "); puthex(map_addr); puts_("\n");
    if (!map_addr || map_addr >= 0xF0000000u) {
        puts_("mmap failed, restore & detach\n");
        sc4(SYS_ptrace, PTRACE_SETREGS, pid, 0, (long)&saved);
        sc4(SYS_ptrace, PTRACE_DETACH, pid, 0, 0);
        return 8;
    }

    /* 4. 写跳板 + 路径 */
    u32 path_addr = map_addr + 0x200u;
    u32 dlopen_addr = libdl_base + 0xBB0u + 1u;   /* Thumb */
    u32 stub[7];
    stub[0] = enc_movw(0, path_addr);
    stub[1] = enc_movt(0, path_addr);
    stub[2] = enc_movw(12, dlopen_addr);
    stub[3] = enc_movt(12, dlopen_addr);
    stub[4] = 0xE3B01002u;   /* movs r1, #2 (RTLD_NOW) */
    stub[5] = ENC_BLX_RM(12);
    stub[6] = ENC_BKPT0;
    if (poke_buf(pid, map_addr, stub, 7) != 0) { puts_("write stub failed\n"); goto fail_detach; }

    /* 路径字符串按字写入 */
    {
        unsigned int len = slen(plugin) + 1;
        unsigned int words = (len + 3) / 4;
        for (unsigned int k = 0; k < words; k++) {
            u32 w = 0;
            for (unsigned int q = 0; q < 4; q++) {
                unsigned int idx = k * 4 + q;
                char c = (idx < len) ? plugin[idx] : 0;
                w |= ((u32)(unsigned char)c) << (8 * q);
            }
            if (poke(pid, path_addr + k * 4, w, 0) != 0) { puts_("write path failed\n"); goto fail_detach; }
        }
    }

    /* 5. 调用 stub（使用新映射页顶部的独立栈，8 字节对齐） */
    regs = saved;
    regs.r[0] = 0;
    regs.r[1] = 0;
    regs.r[13] = (map_addr + 0x8000u) & ~7u;
    regs.r[15] = map_addr;      /* ARM 模式 */
    rc = sc4(SYS_ptrace, PTRACE_SETREGS, pid, 0, (long)&regs);
    if (rc < 0) { puts_("setregs2 failed\n"); goto fail_detach; }
    sc4(SYS_ptrace, PTRACE_CONT, pid, 0, 0);
    status = 0;
    sc4(SYS_wait4, pid, (long)&status, 0, 0);
    puts_("stub stop status: "); puthex((u32)status); puts_("\n");
    if (!WIFSTOPPED(status)) { puts_("target not stopped!\n"); return 9; }

    struct regs18 res;
    rc = sc4(SYS_ptrace, PTRACE_GETREGS, pid, 0, (long)&res);
    u32 handle = (rc == 0) ? res.r[0] : 0;
    puts_("dlopen handle: "); puthex(handle); puts_("\n");
    puts_("pc now: "); puthex(res.r[15]); puts_("\n");

    /* 6. 还原并 detach */
    sc4(SYS_ptrace, PTRACE_SETREGS, pid, 0, (long)&saved);
    rc = sc4(SYS_ptrace, PTRACE_DETACH, pid, 0, 0);
    puts_("detach: "); puthex((u32)rc); puts_("\n");
    if (handle == 0)
        puts_("RESULT: dlopen FAILED (handle=0)\n");
    else
        puts_("RESULT: dlopen OK\n");
    puts_("DONE\n");
    return 0;

fail_detach:
    sc4(SYS_ptrace, PTRACE_SETREGS, pid, 0, (long)&saved);
    sc4(SYS_ptrace, PTRACE_DETACH, pid, 0, 0);
    return 10;
}

__asm__(
".global _start\n"
"_start:\n"
"    ldr r0, [sp]\n"
"    add r1, sp, #4\n"
"    bl main\n"
"    mov r7, #1\n"
"    svc #0\n"
);
