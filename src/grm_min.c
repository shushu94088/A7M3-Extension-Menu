/*
 * grm_min.c —— 最小探针：只写一行日志，验证注入链路是否正常
 */
#include <unistd.h>

typedef unsigned char u8;
static void mcpy(void* d, const void* s, int n) {
    u8* p = (u8*)d; const u8* q = (const u8*)s; int i;
    for (i = 0; i < n; i++) p[i] = q[i];
}
static inline int sc3(int n, int a, int b, int c) {
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r7 __asm__("r7") = n;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

static char buf[512];

void __attribute__((constructor)) grm_min(void) {
    const char* msg = "GRM_MIN alive\n";
    int n = 0;
    while (msg[n]) n++;
    mcpy(buf, msg, n);
    int fd = sc3(5, (int)"/tmp_bt/grmin.txt", 0x241, 0644);
    if (fd >= 0) {
        sc3(4, fd, (int)buf, n);
        sc3(6, fd, 0, 0);
    }
    /* 同时写 /tmp/jiritsu 方便读取 */
    fd = sc3(5, (int)"/tmp/jiritsu/grmin.txt", 0x241, 0644);
    if (fd >= 0) {
        sc3(4, fd, (int)buf, n);
        sc3(6, fd, 0, 0);
    }
}
