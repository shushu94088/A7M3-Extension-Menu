/* m3_log.h - 极简日志（/tmp_bt/addon.log 或环境给定路径） */
#ifndef M3_LOG_H
#define M3_LOG_H

#include "m3_sys.h"

#define M3_LOG_PATH "/tmp_bt/addon.log"

static int m3_log_fd = -1;

static inline void m3_log_open(void)
{
    if (m3_log_fd < 0)
        m3_log_fd = m3_open(M3_LOG_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
}

static inline unsigned long m3_strlen(const char *s)
{
    unsigned long n = 0;
    while (s[n]) n++;
    return n;
}

static inline void m3_puts(const char *s)
{
    if (m3_log_fd < 0) return;
    m3_write(m3_log_fd, s, m3_strlen(s));
}

static inline void m3_puthex(unsigned int v)
{
    char buf[11];
    int i;
    buf[0] = '0';
    buf[1] = 'x';
    for (i = 9; i >= 2; i--) {
        unsigned int d = v & 0xF;
        buf[i] = (char)(d < 10 ? ('0' + d) : ('a' + d - 10));
        v >>= 4;
    }
    buf[10] = '\n';
    if (m3_log_fd >= 0) m3_write(m3_log_fd, buf, sizeof(buf));
}

static inline void m3_putdec(unsigned int v)
{
    char buf[12];
    int i = 11;
    buf[i--] = '\n';
    if (v == 0) buf[i--] = '0';
    while (v && i >= 0) {
        buf[i--] = (char)('0' + (v % 10));
        v /= 10;
    }
    if (m3_log_fd >= 0) m3_write(m3_log_fd, &buf[i + 1], (unsigned long)(11 - i));
}

static inline void m3_log_close(void)
{
    if (m3_log_fd >= 0) {
        m3_close(m3_log_fd);
        m3_log_fd = -1;
    }
}

#endif
