#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""check_astra_elf.py — M2 演示插件构建门禁（判据同 build_release_v3.sh / preflight.py）。

校验 build/m3_astra_menu.so：
  * ARM32 ET_DYN（ELF32 / EM_ARM / EABI5 / soft-float）
  * 无 DT_NEEDED、无 TEXTREL
  * 有 DT_INIT_ARRAY（ctor 存活）
  * 未定义符号仅 __aeabi_*（或没有）
  * 大小 < 1 MiB（防误包整个镜像）

用法：python scripts\\check_astra_elf.py [--so 路径]
退出码 0 = 通过。
"""
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_SO = HERE.parent / 'build' / 'm3_astra_menu.so'
LIMIT = 1 << 20


def elf_gate(path: Path):
    data = path.read_bytes()
    problems = []
    if len(data) < 52 or data[:4] != b'\x7fELF':
        return ['不是 ELF 文件']
    if data[4] != 1:
        problems.append('不是 ELF32（class=%d）' % data[4])
    e_type, e_machine = struct.unpack_from('<HH', data, 16)
    if e_type != 3:
        problems.append('不是 ET_DYN（e_type=%d）' % e_type)
    if e_machine != 40:
        problems.append('不是 EM_ARM（e_machine=%d）' % e_machine)
    flags = struct.unpack_from('<I', data, 36)[0]
    # ARM e_flags：EF_ARM_EABI_VER5=0x05000000；软浮点 EF_ARM_ABI_FLOAT_SOFT=0x200，硬浮点 HARD=0x400
    if flags & 0x400:
        problems.append('出现 hard-float 标志（flags=0x%x）' % flags)
    if not (flags & 0x200):
        problems.append('缺 soft-float ABI 标志（flags=0x%x）' % flags)
    if (flags >> 24) != 0x05:
        problems.append('不是 EABI5（flags=0x%x）' % flags)

    # 节头 → 找 .dynamic / .dynsym / .dynstr / .init_array
    shoff = struct.unpack_from('<I', data, 32)[0]
    shentsize, shnum = struct.unpack_from('<HH', data, 46)
    sections = []
    for i in range(shnum):
        off = shoff + i * shentsize
        if off + 40 > len(data):
            break
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_align, sh_entsize = \
            struct.unpack_from('<10I', data, off)
        sections.append((sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_entsize))

    # 解析节名：先找 .shstrtab（SHT_STRTAB = 3）
    shstr_off = shstr_size = 0
    for (name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_entsize) in sections:
        if sh_type == 3 and sh_size > 0 and sh_offset + sh_size <= len(data):
            shstr_off, shstr_size = sh_offset, sh_size
            break

    def sec_name(name_off):
        if not shstr_off or name_off >= shstr_size:
            return ''
        end = data.index(b'\0', shstr_off + name_off)
        return data[shstr_off + name_off:end].decode('latin1')

    have_init_array = False
    for (name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_entsize) in sections:
        if sh_type == 14 or sec_name(name) == '.init_array':   # SHT_INIT_ARRAY == 14
            have_init_array = True
        if sh_type == 6:                     # SHT_DYNAMIC
            for k in range(sh_offset, sh_offset + sh_size, 8):
                tag, val = struct.unpack_from('<iI', data, k)
                if tag == 0:
                    break
                if tag == 1:                 # DT_NEEDED
                    problems.append('出现 DT_NEEDED（镜像不 freestanding）')
                if tag == 22:                # DT_TEXTREL
                    problems.append('出现 DT_TEXTREL')
    if not have_init_array:
        problems.append('没有 .init_array（构造函数会丢失）')

    # 未定义符号白名单：__aeabi_*
    for (name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_entsize) in sections:
        if sh_type != 11:                    # SHT_DYNSYM
            continue
        str_off = sections[sh_link][4] if sh_link < len(sections) else 0
        for off in range(sh_offset, sh_offset + sh_size, 16):
            st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from('<IIIBBH', data, off)
            if st_shndx == 0 and st_name:
                end = data.index(b'\0', str_off + st_name)
                sym = data[str_off + st_name:end].decode('latin1')
                if sym and not sym.startswith('__aeabi_'):
                    problems.append('意外未定义符号: ' + sym)
    if path.stat().st_size >= LIMIT:
        problems.append('文件过大: %d B（上限 %d）' % (path.stat().st_size, LIMIT))
    return problems


def main():
    args = sys.argv[1:]
    so = Path(args[args.index('--so') + 1]) if '--so' in args else DEFAULT_SO
    print('== M2 ASTRA 插件 ELF 门禁 ==')
    if not so.is_file():
        print('FAIL: 找不到 %s（先跑 build_astra_menu.sh）' % so)
        return 1
    problems = elf_gate(so)
    print('so: %s (%d B)' % (so, so.stat().st_size))
    if problems:
        for p in problems:
            print('  FAIL: ' + p)
        print('ELF GATE: FAIL')
        return 1
    print('  ARM32 ET_DYN / soft-float / 无 NEEDED·TEXTREL / INIT_ARRAY 在 / UND 合规')
    print('ELF GATE: PASS')
    return 0


if __name__ == '__main__':
    sys.exit(main())
