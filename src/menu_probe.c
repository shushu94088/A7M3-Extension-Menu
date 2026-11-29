/* m3_menu_probe.c - A7M3 4.04 菜单结构只读探针（纯 RAM 插件）
 *
 * 在 im.elf 内执行，读取（不修改）：
 *  - viewUnified2 基址；PAS_MenuListTab vtable（v2+0x8d5498，110 槽）
 *  - CmnViewProcessDataMgr vtable（v2+0x87f720，26 槽）与实例槽（v2+0xa61c18）
 *  - CautionConfig 基址与 CmnViewSettingNode 节点 vtable（cc+0x918ec8）
 *  - 关键函数地址（UserGetLayoutMode = v2+0x2a9049 等）
 *
 * 输出：/tmp_bt/addon.log（失败回退 /tmp/m3_probe_test.log）
 */
#include "m3_sys.h"
#include "m3_log.h"

__attribute__((visibility("default")))
int m3_menu_probe_marker(void) { return 0x4d330002; }

static int m3_log_fd_v = -1;

static void L(const char *s) { if (m3_log_fd_v >= 0) m3_write(m3_log_fd_v, s, m3_strlen(s)); }
static void Lhex(const char *p, unsigned int v)
{
    if (m3_log_fd_v < 0) return;
    m3_write(m3_log_fd_v, p, m3_strlen(p));
    char b[10];
    for (int i = 9; i >= 2; i--) { unsigned int d = v & 0xF; b[i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    b[0] = '0'; b[1] = 'x';
    m3_write(m3_log_fd_v, b, 10);
    m3_write(m3_log_fd_v, "\n", 1);
}
static void Ldec(const char *p, unsigned int v)
{
    if (m3_log_fd_v < 0) return;
    m3_write(m3_log_fd_v, p, m3_strlen(p));
    char b[12]; int i = 11;
    b[i--] = '\n';
    if (!v) b[i--] = '0';
    while (v && i >= 0) { b[i--] = (char)('0' + v % 10); v /= 10; }
    m3_write(m3_log_fd_v, &b[i + 1], (unsigned long)(11 - i));
}
static int streq(const char *a, const char *b)
{
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}

static char maps_buf[65536];

static unsigned long read_proc(const char *path, char *buf, unsigned long cap)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return 0;
    unsigned long total = 0;
    long n;
    while (total < cap && (n = m3_read(fd, buf + total, cap - total)) > 0)
        total += (unsigned long)n;
    m3_close(fd);
    return total;
}

static int map_range(const char *buf, unsigned long len, const char *name,
                     unsigned int *start_out, unsigned int *end_out)
{
    unsigned long i = 0, nl = m3_strlen(name);
    while (i < len) {
        unsigned long le = i;
        while (le < len && buf[le] != '\n') le++;
        unsigned long j = i, k;
        int found = 0;
        while (j + nl <= le) {
            k = 0;
            while (k < nl && buf[j + k] == name[k]) k++;
            if (k == nl) { found = 1; break; }
            j++;
        }
        if (found) {
            unsigned int s = 0, e = 0;
            unsigned long p = i;
            while (p < le && buf[p] != '-') {
                int d = -1; char c = buf[p];
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                if (d < 0) break;
                s = (s << 4) | (unsigned int)d; p++;
            }
            if (p < le && buf[p] == '-') p++;
            while (p < le && buf[p] != ' ') {
                int d = -1; char c = buf[p];
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                if (d < 0) break;
                e = (e << 4) | (unsigned int)d; p++;
            }
            if (s && e > s) { *start_out = s; *end_out = e; return 1; }
        }
        i = le + 1;
    }
    return 0;
}

static int mapped(const char *buf, unsigned long len, unsigned int addr)
{
    unsigned long i = 0;
    while (i < len) {
        unsigned long le = i;
        while (le < len && buf[le] != '\n') le++;
        unsigned int s = 0, e = 0;
        unsigned long p = i;
        while (p < le && buf[p] != '-') {
            int d = -1; char c = buf[p];
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            if (d < 0) break;
            s = (s << 4) | (unsigned int)d; p++;
        }
        if (p < le && buf[p] == '-') p++;
        while (p < le && buf[p] != ' ') {
            int d = -1; char c = buf[p];
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            if (d < 0) break;
            e = (e << 4) | (unsigned int)d; p++;
        }
        if (e > s && addr >= s && addr < e) return 1;
        i = le + 1;
    }
    return 0;
}

static void dump_words(const char *maps, unsigned long maps_len, const char *tag,
                       unsigned int addr, int n)
{
    L(tag);
    Lhex(" @ ", addr);
    if (!mapped(maps, maps_len, addr)) { L("  UNMAPPED\n"); return; }
    for (int i = 0; i < n; i++) {
        unsigned int a = addr + (unsigned int)i * 4u;
        unsigned int v = *(volatile unsigned int *)a;
        Lhex("  +", (unsigned int)i * 4u);
        Lhex("   ", v);
    }
}

static void probe(void)
{
    m3_log_open();
    m3_log_fd_v = m3_log_fd;
    if (m3_log_fd_v < 0) {
        extern int m3_open(const char *, int);
        m3_log_fd_v = m3_open("/tmp/m3_probe_test.log", M3_O_WRONLY | M3_O_CREAT | M3_O_APPEND);
        if (m3_log_fd_v < 0) return;
    }
    L("m3_menu_probe: enter\n");

    unsigned long n = read_proc("/proc/self/maps", maps_buf, sizeof(maps_buf));
    Ldec("maps bytes ", (unsigned int)n);
    if (!n) return;

    unsigned int vu2_s = 0, vu2_e = 0, cc_s = 0, cc_e = 0, obj_s = 0, obj_e = 0;
    int has_vu2 = map_range(maps_buf, n, "viewUnified2.so", &vu2_s, &vu2_e);
    int has_cc = map_range(maps_buf, n, "CautionConfig.so", &cc_s, &cc_e);
    int has_obj = map_range(maps_buf, n, "libObj.so", &obj_s, &obj_e);
    Ldec("has_viewUnified2 ", (unsigned int)has_vu2);
    Lhex("vu2_base ", vu2_s);
    Ldec("has_CautionConfig ", (unsigned int)has_cc);
    Lhex("cc_base ", cc_s);
    Ldec("has_libObj ", (unsigned int)has_obj);
    Lhex("obj_base ", obj_s);

    if (has_vu2) {
        dump_words(maps_buf, n, "PAS_MenuListTab vtable", vu2_s + 0x8d5498u, 10);
        dump_words(maps_buf, n, "CmnViewProcessDataMgr vtable", vu2_s + 0x87f720u, 8);
        /* 实例槽：读指针 -> 实例首字(vptr) */
        unsigned int slot = vu2_s + 0xa61c18u;
        if (mapped(maps_buf, n, slot)) {
            unsigned int inst = *(volatile unsigned int *)slot;
            Lhex("mgrslot ", slot);
            Lhex("mgrinst ", inst);
            if (inst && mapped(maps_buf, n, inst)) {
                dump_words(maps_buf, n, "mgrinst vptr", inst, 1);
                /* +0x1c8 大类数, +0x181ac 根指针（若实例是 PAS_MenuListTab 则有效） */
                dump_words(maps_buf, n, "PAS +0x1c8", inst + 0x1c8u, 1);
                unsigned int root_ptr_addr = inst + 0x181acu;
                if (mapped(maps_buf, n, root_ptr_addr)) {
                    unsigned int root = *(volatile unsigned int *)root_ptr_addr;
                    Lhex("PAS root ptr", root);
                    if (root && mapped(maps_buf, n, root)) dump_words(maps_buf, n, "root node", root, 8);
                }
            }
        }
        /* 已知函数入口校验 */
        Lhex("UserGetLayoutMode ", vu2_s + 0x2a9049u);
        Lhex("PAS_MenuListTab+1ac fn ", vu2_s + 0x58308du);
        Lhex("PAS_MenuListTab+1b0 fn ", vu2_s + 0x5827ebu);
        Lhex("PAS_MenuListTab+1b4 fn ", vu2_s + 0x5827a3u);
    }
    if (has_cc) {
        dump_words(maps_buf, n, "CmnViewSettingNode vtable", cc_s + 0x918ec8u, 8);
        Lhex("CmnViewSettingNode ctor ", cc_s + 0x68338du);
        Lhex("CmnViewSettingNode init ", cc_s + 0x682869u);
    }
    L("m3_menu_probe: done\n");
    m3_log_close();
    m3_log_fd_v = -1;
}

__attribute__((constructor)) static void m3_menu_probe_ctor(void)
{
    probe();
}
