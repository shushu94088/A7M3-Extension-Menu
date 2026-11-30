/* m3_gate.h - 「安全件三件套」共享门禁（吸收 ZV-E10-Plugin zvp_gate/zvp_abi，docs/40 §5）
 *
 * freestanding：仅内联 svc 系统调用（m3_sys.h），零 .text 修改、零 NEEDED、纯 RAM。
 *
 * 各插件 ctor 顶部接入（每处 2 行，插件可自行决定日志文案）：
 *     M3_GATE_ENTER();
 *     if (m3_gate_disabled()) { Ls("GATE OFF\n"); return; }
 * M3_GATE_ENTER() 在 ctor 作用域放一个 cleanup 观察变量：ctor 任何正常 return
 * （含 fail-closed 早退）自动收尾记 'ok' 健康标记；ctor 中途崩溃（SIGSEGV 等）则
 * 不收尾 → 下次注入计 1 次「无健康标记」，连续 ≥2 次自动熔断休眠（防注入死循环）。
 *
 * 1. SD 卡紧急停车门禁（M3_OFF，对应 zvp_gate.c ZVP_OFF/ZVP_UNINSTALL 通道）：
 *    /tmp/jiritsu/M3_OFF 或 /setting/M3_OFF（含 .TXT 大小写兼容）任一存在即整体
 *    休眠——不装任何钩、日志一行 GATE OFF。默认无文件 = 全速工作，绝不误触发。
 *    紧急停车方法（二选一，随后重新注入或重启）：
 *      echo > /tmp/jiritsu/M3_OFF        （USB shell：cam_shell.py "echo > ..."）
 *      或把空文件 M3_OFF 放到 /setting/
 *    恢复：删除该文件即可。
 *    TODO(完整 SD 扫描)：Fsys_GetMountDrives 位掩码扫 SD 盘符根目录 M3_OFF
 *    （docs/34:381、m3_sdprobe.c/m3_fsys1.c 已实证该函数），当前降级为上述两处探针。
 *
 * 2. boot_guard 自熔断（对应 zvp_abi.h ZVP_BOOT_GUARD_* 机制的轻量骨架）：
 *    /tmp/jiritsu/m3bootguard.txt 单行 "s pid count"（ASCII）：
 *      'p' pid cnt = 本会话未收尾（进行中或中途崩溃）
 *      'o' pid cnt = 本会话健康收尾（ctor 正常 return）
 *      'x' pid cnt = 已熔断锁存（删除本文件即恢复）
 *    每次 ctor 进入按 pid 判会话：新会话（pid 变化）时上一会话非 'o' → count+1，
 *    连续 M3_GATE_MAX_FAILS(2) 次无健康标记 → 写 'x' 熔断，本次及后续注入全部休眠；
 *    健康收尾写 'o' 并清零计数。故意 M3_OFF 停用也记 'o'（不算失败）。
 *    注意（骨架局限，TODO）：健康标记粒度 = ctor 正常收尾，尚无 ZV-E10 的
 *    HEALTHY_MS=5000 存活窗口校验与 dmode/preload 自动清除；如需覆盖「钩子安装后
 *    才崩溃」的场景，应把收尾动作移到钩子心跳/看门狗线程（ZV-E10 zvp_recovery.c:193-）。
 */
#ifndef M3_GATE_H
#define M3_GATE_H

#include "m3_sys.h"

#define M3_GATE_OFF_PATH_1      "/tmp/jiritsu/M3_OFF"
#define M3_GATE_OFF_PATH_1_TXT  "/tmp/jiritsu/M3_OFF.TXT"
#define M3_GATE_OFF_PATH_2      "/setting/M3_OFF"
#define M3_GATE_OFF_PATH_2_TXT  "/setting/M3_OFF.TXT"
#define M3_GATE_GUARD_PATH      "/tmp/jiritsu/m3bootguard.txt"
#define M3_GATE_MAX_FAILS       2

typedef int m3_gate_watch_t;

static int m3_gate_g_checked = 0;   /* 本 .so 已完成一次评估 */
static int m3_gate_g_latched = 0;   /* boot_guard 熔断锁存（'x'） */
static int m3_gate_g_disabled = 0;  /* 最终判定：熔断 || M3_OFF */

static inline int m3_gate_exists(const char *path)
{
    int fd = m3_open(path, M3_O_RDONLY);
    if (fd < 0) return 0;
    m3_close(fd);
    return 1;
}

/* mkdir("/tmp/jiritsu") 尽力而为（mkdir=39，已在 m3_sdmnt.c 实证）；失败不致命 */
static inline void m3_gate_mkdir(void)
{
    m3_syscall2(39, (long)"/tmp/jiritsu", 0777);
}

static inline void m3_gate_write_state(char st, int pid, unsigned int cnt)
{
    char buf[32];
    int i = 0, j, n;
    unsigned int v;
    char tmp[10];
    int fd;

    buf[i++] = st;
    buf[i++] = ' ';
    /* pid 十进制 */
    n = 0;
    if (pid <= 0) { tmp[n++] = '0'; }
    else {
        int p = pid;
        while (p > 0 && n < 10) { tmp[n++] = (char)('0' + (p % 10)); p /= 10; }
    }
    while (n > 0) buf[i++] = tmp[--n];
    buf[i++] = ' ';
    /* count 十进制 */
    n = 0;
    v = cnt;
    if (v == 0) { tmp[n++] = '0'; }
    else {
        while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    }
    for (j = n - 1; j >= 0; j--) buf[i++] = tmp[j];
    buf[i++] = '\n';

    m3_gate_mkdir();
    fd = m3_open(M3_GATE_GUARD_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) {
        m3_write(fd, buf, (unsigned long)i);
        m3_close(fd);
    }
}

/* 解析 "s pid count"；读不到按 'o' 0 0（全新/已清 → 全速工作，绝不误触发） */
static inline void m3_gate_read_state(char *st, int *pid, unsigned int *cnt)
{
    char buf[32];
    long n;
    int fd, k;
    int p = 0, c = 0;

    *st = 'o'; *pid = 0; *cnt = 0;
    fd = m3_open(M3_GATE_GUARD_PATH, M3_O_RDONLY);
    if (fd < 0) return;
    n = m3_read(fd, buf, 31);
    m3_close(fd);
    if (n <= 0) return;
    *st = buf[0];
    k = 1;
    while (k < n && (buf[k] < '0' || buf[k] > '9')) k++;
    while (k < n && buf[k] >= '0' && buf[k] <= '9') { p = p * 10 + (buf[k] - '0'); k++; }
    while (k < n && (buf[k] < '0' || buf[k] > '9')) k++;
    while (k < n && buf[k] >= '0' && buf[k] <= '9') { c = c * 10 + (buf[k] - '0'); k++; }
    *pid = p;
    *cnt = (unsigned int)c;
}

/* 一次性评估：boot_guard 会话判定 + M3_OFF 探针 */
static inline void m3_gate_eval(void)
{
    char st;
    int opid;
    unsigned int oc;
    int pid;

    if (m3_gate_g_checked) return;
    m3_gate_g_checked = 1;

    /* ---- boot_guard 健康计数（防注入死循环自熔断） ---- */
    pid = m3_getpid();
    m3_gate_read_state(&st, &opid, &oc);
    if (st == 'x') {
        m3_gate_g_latched = 1;              /* 已熔断，删除 guard 文件恢复 */
    } else if (opid != pid) {
        unsigned int fail = (st == 'p') ? (oc + 1u) : 0u;  /* 上一会话无健康标记 */
        if (fail >= (unsigned int)M3_GATE_MAX_FAILS) {
            m3_gate_g_latched = 1;
            m3_gate_write_state('x', pid, fail);
        } else {
            m3_gate_write_state('p', pid, fail);
        }
    } else {
        m3_gate_write_state('p', pid, oc);  /* 同会话再进：重新挂起待收尾 */
    }

    /* ---- SD 卡/M3_OFF 紧急停车（默认无文件 = 全速） ---- */
    if (m3_gate_exists(M3_GATE_OFF_PATH_1) || m3_gate_exists(M3_GATE_OFF_PATH_1_TXT) ||
        m3_gate_exists(M3_GATE_OFF_PATH_2) || m3_gate_exists(M3_GATE_OFF_PATH_2_TXT))
        m3_gate_g_disabled = 1;

    if (m3_gate_g_latched)
        m3_gate_g_disabled = 1;
}

/* true = 插件整体休眠（不装任何钩、日志一行 GATE OFF） */
static inline int m3_gate_disabled(void)
{
    m3_gate_eval();
    return m3_gate_g_disabled;
}

/* ctor 正常收尾 = 健康标记 'o'（熔断锁存不覆盖）；M3_GATE_ENTER 的 cleanup 自动调用 */
static inline void m3_gate_watch_end(m3_gate_watch_t *w)
{
    (void)w;
    if (!m3_gate_g_checked) return;
    if (m3_gate_g_latched) return;
    m3_gate_write_state('o', m3_getpid(), 0u);
}

static inline m3_gate_watch_t m3_gate_watch_begin(void)
{
    m3_gate_eval();
    return 0;
}

/* ctor 顶部第一行：健康观察（正常 return 记 'ok'，崩溃不记） */
#define M3_GATE_ENTER() \
    m3_gate_watch_t m3_gate_w \
        __attribute__((cleanup(m3_gate_watch_end), unused)) = m3_gate_watch_begin()

#endif /* M3_GATE_H */
