/* probe.c - A7M3 纯 RAM 只读探针（不安装任何钩子）
 *
 * 构造时：
 *  1. 校验当前进程名（fail-closed，不是 im.elf 直接退出）；
 *  2. 打开日志（/tmp_bt/addon.log，失败则 /tmp/m3_probe_test.log）；
 *  3. 解析 /proc/self/maps，记录关键模块基址；
 *  4. 返回（不修改任何 GOT/虚表）。
 */
#include "m3_sys.h"
#include "m3_log.h"
#include "m3_hook.h"

#define M3_PROBE_VERSION "m3_probe 0.2"

struct m3_got_ent {
    const char *lib;      /* 模块名（maps 里出现） */
    unsigned int off;     /* 模块内 GOT 偏移 */
    const char *sym;      /* 符号 */
};

/* A7M3 4.04 关键 GOT 槽（见 docs/15d，待运行期回读校验） */
static const struct m3_got_ent g_got_table[] = {
    /* libObj.so */
    {"libObj.so", 0x0126d3e4u, "osal_rcv_msg_tmo"},
    {"libObj.so", 0x0126d5c8u, "osal_snd_msg"},
    {"libObj.so", 0x0126d2c0u, "osal_free_msg"},
    {"libObj.so", 0x0126ce64u, "osal_valloc_msg_wait"},
    {"libObj.so", 0x0126cbc0u, "Backup_read"},
    {"libObj.so", 0x0126cc5cu, "Backup_read_4Byte"},
    {"libObj.so", 0x0126d098u, "Backup_read_multi"},
    {"libObj.so", 0x0126cc14u, "dlopen"},
    {"libObj.so", 0x0126d0b8u, "dlerror"},
    {"libObj.so", 0x0126d604u, "ioctl"},
    {"libObj.so", 0x0126c2fcu, "MprIf::PlayStillSingle"},
    {"libObj.so", 0x0126b038u, "TextSprite::setString(const char*)"},
    {"libObj.so", 0x0126b544u, "TextSprite::setString(unsigned)"},
    {"libObj.so", 0x0126d254u, "GEN_Label::setText(unsigned)"},
    {"libObj.so", 0x0126b428u, "GEN_Label::setTextDirect"},
    {"libObj.so", 0x0126c4acu, "GEN_Icon::setImage"},
    {"libObj.so", 0x0126e264u, "InputService::m_orientation_event"},
    {"libObj.so", 0x0126e5f8u, "InputService::m_inh_orientation"},
    {"libObj.so", 0x0126f020u, "InputService::m_last_orientation_event_in_inh"},
    {"libObj.so", 0x01274984u, "InputService::m_chg_orientation_in_inh"},
    /* viewUnified2.so */
    {"viewUnified2.so", 0x008e3844u, "libra::ImageData::getResID"},
    {"viewUnified2.so", 0x008e3a30u, "libra::RecordPtr::getResID"},
    {"viewUnified2.so", 0x008e3ad4u, "InputService::startOrientationRollNotify_new"},
    {"viewUnified2.so", 0x008e3aa8u, "GEN_Label::getText"},
    {"viewUnified2.so", 0x008e53e8u, "CmnViewSettingNode::ctor"},
    {"viewUnified2.so", 0x008e5194u, "CmnViewSettingNode::initSettingNode"},
    {"viewUnified2.so", 0x008e7888u, "CmnViewSettingNode::dtor"},
    {"viewUnified2.so", 0x008e3ed8u, "CmnViewSettingNode::props_ctor"},
    {"viewUnified2.so", 0x008e5a34u, "UserGetLayoutMode"},
    {"viewUnified2.so", 0x008e5ae8u, "GEN_Label::setText(hook)"},
    {"viewUnified2.so", 0x008e3dd8u, "GEN_Label::setTextDirect(hook)"},
};

__attribute__((visibility("default")))
int m3_probe_marker(void)
{
    return 0x4d330001;
}

static unsigned long m3_strlen_local(const char *s)
{
    unsigned long n = 0;
    while (s[n]) n++;
    return n;
}

static int m3_streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static void log_line(const char *s)
{
    m3_puts(s);
}

static void log_hex(const char *prefix, unsigned int v)
{
    m3_puts(prefix);
    m3_puthex(v);
}

/* 在 maps 缓冲里找一行包含 name 的映射，返回起始地址（十六进制解析） */
static unsigned int find_map_base(const char *buf, unsigned long len, const char *name)
{
    unsigned long i = 0;
    unsigned long name_len = m3_strlen_local(name);
    while (i < len) {
        unsigned long line_end = i;
        while (line_end < len && buf[line_end] != '\n') line_end++;
        /* 行内找 name 子串 */
        unsigned long j = i;
        int found = 0;
        while (j + name_len <= line_end) {
            unsigned long k = 0;
            while (k < name_len && buf[j + k] == name[k]) k++;
            if (k == name_len) { found = 1; break; }
            j++;
        }
        if (found) {
            /* 行首 hex 地址 */
            unsigned int v = 0;
            unsigned long p = i;
            while (p < line_end) {
                char c = buf[p];
                int d = -1;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                if (d < 0) break;
                v = (v << 4) | (unsigned int)d;
                p++;
            }
            return v;
        }
        i = line_end + 1;
    }
    return 0;
}

static unsigned long read_proc_file(const char *path, char *buf, unsigned long cap)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return 0;
    unsigned long total = 0;
    while (total < cap) {
        long n = m3_read(fd, buf + total, cap - total);
        if (n <= 0) break;
        total += (unsigned long)n;
    }
    m3_close(fd);
    return total;
}

static int proc_name_is(const char *want)
{
    char buf[64];
    unsigned long n = read_proc_file("/proc/self/comm", buf, sizeof(buf) - 1);
    if (!n) return 0;
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) n--;
    buf[n] = 0;
    return m3_streq(buf, want);
}

/* 检查地址是否落在 maps 里某个已映射区间内（避免探针访问未映射页导致 SIGSEGV） */
static int map_contains(const char *buf, unsigned long len, unsigned int addr)
{
    unsigned long i = 0;
    while (i < len) {
        unsigned long line_end = i;
        while (line_end < len && buf[line_end] != '\n') line_end++;
        unsigned int start = 0, end = 0;
        unsigned long p = i;
        while (p < line_end && buf[p] != '-') {
            char c = buf[p];
            int d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            if (d < 0) break;
            start = (start << 4) | (unsigned int)d;
            p++;
        }
        if (p < line_end && buf[p] == '-') {
            p++;
            while (p < line_end && buf[p] != ' ') {
                char c = buf[p];
                int d = -1;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                if (d < 0) break;
                end = (end << 4) | (unsigned int)d;
                p++;
            }
        }
        if (end > start && addr >= start && addr < end) return 1;
        i = line_end + 1;
    }
    return 0;
}

static void probe_got_values(const char *maps, unsigned long maps_len,
                             unsigned int libobj_base, unsigned int vu2_base)
{
    unsigned int n = sizeof(g_got_table) / sizeof(g_got_table[0]);
    for (unsigned int i = 0; i < n; i++) {
        const struct m3_got_ent *e = &g_got_table[i];
        unsigned int base = 0;
        if (m3_streq(e->lib, "libObj.so")) base = libobj_base;
        else if (m3_streq(e->lib, "viewUnified2.so")) base = vu2_base;
        if (!base) continue;
        unsigned int slot = base + e->off;
        if (!map_contains(maps, maps_len, slot)) {
            m3_puts("got ");
            m3_puts(e->sym);
            m3_puthex(slot);
            m3_puts("  UNMAPPED\n");
            continue;
        }
        unsigned int val = m3_rd32(slot);
        m3_puts("got ");
        m3_puts(e->sym);
        m3_puthex(slot);
        m3_puts("  value ");
        m3_puthex(val);
    }
}

static void probe_main(void)
{
    m3_log_open();
    if (m3_log_fd < 0) {
        /* 相机上 /tmp_bt 不存在时允许写 /tmp */
        extern int m3_open(const char *, int);
        m3_log_fd = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
    }
    if (m3_log_fd < 0) return;

    log_line("m3_probe: constructor enter\n");

    /* fail-closed：只在 im.elf 进程内工作；本机冒烟测试允许 host_test */
    if (!proc_name_is("im.elf") && !proc_name_is("host_test") && !proc_name_is("qemu-arm-static")) {
        log_line("m3_probe: 非 im.elf 进程，跳过\n");
        m3_log_close();
        return;
    }

    log_line("m3_probe: version ");
    log_line(M3_PROBE_VERSION);
    log_line("\n");
    log_line("m3_probe: pid ");
    m3_putdec((unsigned int)m3_getpid());

    static char maps[65536];
    unsigned long n = read_proc_file("/proc/self/maps", maps, sizeof(maps));
    if (!n) {
        log_line("m3_probe: 读取 maps 失败\n");
        m3_log_close();
        return;
    }
    log_line("m3_probe: maps bytes ");
    m3_putdec((unsigned int)n);

    const char *names[] = {
        "libObj.so",
        "viewUnified2.so",
        "viewUnified7.so",
        "libmpr.so",
        "libBizFw.so",
        "im.elf",
        "libc-2.11.2.so",
        "libdl-2.11.2.so",
    };
    unsigned int libobj_base = 0, vu2_base = 0;
    for (unsigned int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        unsigned int base = find_map_base(maps, n, names[i]);
        if (base) {
            log_hex("m3_probe: base ", base);
        }
        if (i == 0) libobj_base = base;
        if (i == 1) vu2_base = base;
    }
    probe_got_values(maps, n, libobj_base, vu2_base);
    log_line("m3_probe: done（只读，无钩子）\n");
    m3_log_close();
}

__attribute__((constructor)) static void m3_probe_ctor(void)
{
    probe_main();
}
