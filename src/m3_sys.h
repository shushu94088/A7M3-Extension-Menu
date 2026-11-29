/* m3_sys.h - A7M3 纯 RAM 插件用最小系统调用封装（无 libc 依赖） */
#ifndef M3_SYS_H
#define M3_SYS_H

typedef unsigned int u32;
typedef int s32;

static inline long m3_syscall0(long n)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0");
    __asm__ volatile("svc #0" : "=r"(r0) : "r"(r7) : "memory");
    return r0;
}

static inline long m3_syscall1(long n, long a)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
    return r0;
}

static inline long m3_syscall2(long n, long a, long b)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1) : "memory");
    return r0;
}

static inline long m3_syscall3(long n, long a, long b, long c)
{
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}

/* ARM EABI 系统调用号（Linux 3.0.27 ARM） */
#define M3_SYS_exit        1
#define M3_SYS_read        3
#define M3_SYS_write       4
#define M3_SYS_open        5
#define M3_SYS_close       6
#define M3_SYS_getpid      20
#define M3_SYS_getdents64  217
#define M3_SYS_munmap      91
#define M3_SYS_mmap2       192
#define M3_SYS_cacheflush  0x0f0002

#define M3_O_RDONLY 0
#define M3_O_WRONLY 1
#define M3_O_CREAT  0100
#define M3_O_TRUNC  01000
#define M3_O_APPEND 02000

static inline int m3_open(const char *path, int flags)
{
    return (int)m3_syscall3(M3_SYS_open, (long)path, flags, 0);
}

static inline int m3_close(int fd)
{
    return (int)m3_syscall1(M3_SYS_close, fd);
}

static inline long m3_read(int fd, void *buf, unsigned long len)
{
    return m3_syscall3(M3_SYS_read, fd, (long)buf, (long)len);
}

static inline long m3_write(int fd, const void *buf, unsigned long len)
{
    return m3_syscall3(M3_SYS_write, fd, (long)buf, (long)len);
}

static inline int m3_getpid(void)
{
    return (int)m3_syscall0(M3_SYS_getpid);
}

/* Linux 3.x ARM：getdents64(fd, buf, len)；dirent64 = {u64 ino, s64 off, u16 reclen, u8 type, char name[]} */
static inline long m3_getdents64(int fd, void *buf, unsigned long len)
{
    return m3_syscall3(M3_SYS_getdents64, (long)fd, (long)buf, (long)len);
}

static inline int m3_open_dir(const char *path)
{
    return (int)m3_syscall3(M3_SYS_open, (long)path, 0x10000 /* O_DIRECTORY */, 0);
}

static inline long m3_mmap2(void *addr, unsigned long len, int prot, int flags, int fd, unsigned long off)
{
    return m3_syscall3(M3_SYS_mmap2, (long)addr, len, prot); /* 简化：仅探针不用 mmap */
}

static inline long m3_cacheflush(unsigned long start, unsigned long end)
{
    register long r7 __asm__("r7") = M3_SYS_cacheflush;
    register long r0 __asm__("r0") = start;
    register long r1 __asm__("r1") = end;
    register long r2 __asm__("r2") = 0;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
    return r0;
}

#endif
