/* m3_cfg.h - A7M3 拓展菜单共享配置（m3cfg2.bin，版本化格式）
 *
 * 设计目标：第 7 类菜单插件（写）与 sfx / touch / dualhud / pbfocus 插件（读）共享
 * 10 项功能的全部状态。兼容旧版 3 字节 /tmp/jiritsu/m3cfg.bin（tab7d 同步回写，
 * 旧插件 m3_touch_cfg / m3_sfx12 仍可用）。
 *
 * /tmp/jiritsu/m3cfg2.bin 布局（14 字节，v2.1 扩展；旧 12 字节读取端兼容）：
 *   [0..3]  魔数 "M3C2"
 *   [4]     EV 波轮屏蔽        1=开 0=关
 *   [5]     快门音效模式       0=关闭 1=机械快门启用 2=电子快门启用 3=均启用
 *   [6]     快门音效音量       0=低 1=中 2=高
 *   [7]     菜单触摸控制       1=开 0=关
 *   [8]     水平仪+直方图同显  1=开 0=关
 *   [9]     相册显示焦点位置   1=开 0=关
 *   [10]    自定义 LUT 索引    0=关闭/原厂
 *   [11]    构图比例档         0=关闭 1..12=12 档比例预设（m3_aspect）
 *   [12]    遮罩浓度           0=仅框线 1=45%压暗 2=75%压暗 3=纯黑遮幅
 *   [13]    构图辅助线         0=无框线 1=构图框线 2=框+三分线
 * 兼容性：写恒为 14 字节；读接受 12/14 字节（旧文件缺省字节按 0=关闭）。
 * 旧 12 字节读取端只读前 12 字节、写会截断 [12..13]（混版时比例档设置可能
 * 丢失，全量同版注入无此问题）。
 *
 * 旧版 /tmp/jiritsu/m3cfg.bin（3 字节，向后兼容）：
 *   [0]=EV [1]=快门声开关(=mode!=0) [2]=菜单触摸
 */
#ifndef M3_CFG_H
#define M3_CFG_H

#include "m3_sys.h"

#define M3_CFG2_PATH   "/tmp/jiritsu/m3cfg2.bin"
#define M3_CFG1_PATH   "/tmp/jiritsu/m3cfg.bin"
#define M3_CFG2_LEN    14u
#define M3_CFG2_MINLEN 12u   /* 旧版 12 字节文件也接受（尾部按默认 0） */

#define M3_CFGIDX_EV      4
#define M3_CFGIDX_SFXMODE 5
#define M3_CFGIDX_VOL     6
#define M3_CFGIDX_TOUCH   7
#define M3_CFGIDX_DUAL    8
#define M3_CFGIDX_PBFOCUS 9
#define M3_CFGIDX_LUT     10   /* 自定义 LUT 索引（0=关闭/原厂） */
#define M3_CFGIDX_ASPECT  11   /* 构图比例档 0=关 1..12（m3_aspect） */
#define M3_CFGIDX_ASTYLE  12   /* 遮罩浓度 0=仅框线 1=45% 2=75% 3=纯黑 */
#define M3_CFGIDX_AGUIDE  13   /* 构图辅助线 0=无 1=框 2=框+三分线 */

struct m3_cfg {
    unsigned char b[M3_CFG2_LEN];
};

static void m3_cfg_defaults(struct m3_cfg *c)
{
    unsigned i;
    for (i = 0; i < M3_CFG2_LEN; i++) c->b[i] = 0;
    c->b[0] = 'M'; c->b[1] = '3'; c->b[2] = 'C'; c->b[3] = '2';
    c->b[M3_CFGIDX_SFXMODE] = 0;   /* 关闭 */
    c->b[M3_CFGIDX_VOL] = 1;       /* 中 */
    c->b[M3_CFGIDX_ASPECT] = 0;    /* 比例关（打开时默认样式/辅助线见下） */
    c->b[M3_CFGIDX_ASTYLE] = 1;    /* 45% 压暗 */
    c->b[M3_CFGIDX_AGUIDE] = 1;    /* 构图框线 */
}

/* 读取；魔数/长度不符时填默认值并尝试旧版 3 字节迁移。
 * 返回 1 = 拿到了有效配置（新格式或迁移），0 = 只有纯默认值。 */
__attribute__((unused))
static int m3_cfg_load(struct m3_cfg *c)
{
    int fd, ok = 0;
    long n;
    unsigned char old[3];
    m3_cfg_defaults(c);
    fd = m3_open(M3_CFG2_PATH, M3_O_RDONLY);
    if (fd >= 0) {
        n = m3_read(fd, c->b, M3_CFG2_LEN);
        m3_close(fd);
        if (n >= (long)M3_CFG2_MINLEN && c->b[0] == 'M' && c->b[1] == '3' &&
            c->b[2] == 'C' && c->b[3] == '2') {
            ok = 1;
            /* 旧 12 字节文件：尾部扩展字节保持默认 0（=各功能关闭） */
        } else {
            m3_cfg_defaults(c);
        }
    }
    if (!ok) {
        /* 旧版 3 字节迁移（迁移成功视为拿到有效配置） */
        fd = m3_open(M3_CFG1_PATH, M3_O_RDONLY);
        if (fd >= 0) {
            n = m3_read(fd, old, 3);
            m3_close(fd);
            if (n >= 1) { c->b[M3_CFGIDX_EV] = old[0] & 1u; ok = 1; }
            if (n >= 2) c->b[M3_CFGIDX_SFXMODE] = (old[1] & 1u) ? 3u : 0u; /* 旧开关→均启用 */
            if (n >= 3) c->b[M3_CFGIDX_TOUCH] = old[2] & 1u;
        }
    }
    /* 值域收敛 */
    if (c->b[M3_CFGIDX_SFXMODE] > 3u) c->b[M3_CFGIDX_SFXMODE] = 3u;
    if (c->b[M3_CFGIDX_VOL] > 2u) c->b[M3_CFGIDX_VOL] = 1u;
    if (c->b[M3_CFGIDX_LUT] > 9u) c->b[M3_CFGIDX_LUT] = 0u;
    if (c->b[M3_CFGIDX_ASPECT] > 12u) c->b[M3_CFGIDX_ASPECT] = 0u;
    if (c->b[M3_CFGIDX_ASTYLE] > 3u) c->b[M3_CFGIDX_ASTYLE] = 1u;
    if (c->b[M3_CFGIDX_AGUIDE] > 2u) c->b[M3_CFGIDX_AGUIDE] = 1u;
    return ok;
}

/* 写新格式 + 同步旧格式（兼容旧插件） */
__attribute__((unused))
static void m3_cfg_save(const struct m3_cfg *c)
{
    int fd;
    unsigned char old[3];
    fd = m3_open(M3_CFG2_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) {
        m3_write(fd, c->b, M3_CFG2_LEN);
        m3_close(fd);
    }
    old[0] = (unsigned char)(c->b[M3_CFGIDX_EV] & 1u);
    old[1] = (unsigned char)((c->b[M3_CFGIDX_SFXMODE] != 0u) ? 1u : 0u);
    old[2] = (unsigned char)(c->b[M3_CFGIDX_TOUCH] & 1u);
    fd = m3_open(M3_CFG1_PATH, M3_O_WRONLY | M3_O_CREAT | M3_O_TRUNC);
    if (fd >= 0) {
        m3_write(fd, old, 3);
        m3_close(fd);
    }
}

#endif /* M3_CFG_H */
