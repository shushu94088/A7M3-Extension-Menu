/* m3_hook.h - 纯 RAM 钩子基础设施（GOT 原子替换 / 虚表拷贝 / 缓存维护）
 *
 * 设计与 Kevin a7r3-ram-extension-menu 相同原则：
 *  - 安装前必须校验"原值"（身份校验），不匹配即拒绝；
 *  - 写入前后 dsb/cacheflush；
 *  - 卸载时按逆序还原；禁止 dlclose。
 */
#ifndef M3_HOOK_H
#define M3_HOOK_H

#include "m3_sys.h"

static inline void m3_dsb(void)
{
    __asm__ volatile("dsb" ::: "memory");
}

static inline void m3_isb(void)
{
    __asm__ volatile("isb" ::: "memory");
}

static inline unsigned int m3_rd32(unsigned int addr)
{
    return *(volatile unsigned int *)addr;
}

static inline void m3_wr32(unsigned int addr, unsigned int v)
{
    *(volatile unsigned int *)addr = v;
}

/* 刷新指令/数据缓存（ARM Linux 私有 syscall 0xF0002） */
static inline void m3_flush_cache(unsigned int start, unsigned int end)
{
    m3_cacheflush(start, end);
}

/* 原子写 GOT 槽：先读原值，必须等于 expect 才写入 new。
 * 返回 0 成功，-1 原值不匹配（拒绝），-2 空指针。 */
static inline int m3_got_replace(unsigned int slot, unsigned int expect, unsigned int new_val)
{
    if (!slot || !new_val) return -2;
    m3_dsb();
    unsigned int cur = m3_rd32(slot);
    if (cur != expect) return -1;
    m3_wr32(slot, new_val);
    m3_dsb();
    m3_isb();
    return 0;
}

/* 读取并记录一个 GOT 槽的现值（探针用，返回 0 表示可读） */
static inline int m3_got_read(unsigned int slot, unsigned int *out)
{
    if (!slot) return -1;
    *out = m3_rd32(slot);
    return 0;
}

#endif
