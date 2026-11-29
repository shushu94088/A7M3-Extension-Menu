/* m3_loadcheck.c - 检查插件是否真的被 dlopen 并执行构造函数
 *
 * 用最简单的写文件 + 一个导出符号验证。
 */
typedef unsigned int u32;

static inline long m3m_sys(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}

#define SYS_write 4
#define SYS_open 5
#define SYS_close 6

static void W(const char *s)
{
    int fd = (int)m3m_sys(SYS_open, (long)"/tmp/jiritsu/loadcheck.txt",
                         1 | 0100 | 02000 | 010000, 0644);
    if (fd >= 0) {
        long n = 0;
        while (s[n]) n++;
        m3m_sys(SYS_write, fd, (long)s, n);
        m3m_sys(SYS_close, fd, 0, 0);
    }
}

__attribute__((visibility("default")))
int m3_loadcheck_marker(void) { return 0x4d331c00; }

__attribute__((constructor)) static void ctor(void)
{
    W("m3_loadcheck constructor RAN\n");
}
