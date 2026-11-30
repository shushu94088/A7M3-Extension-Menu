#!/bin/sh
# build_astra_menu.sh - M1「ASTRA 5 代菜单文本移植」演示插件构建
#
# 产物 : build/m3_astra_menu.so   ET_DYN / ARM / soft-float / 无 NEEDED / 无 TEXTREL
# 前置 : python3 tools/gen_astra_menu_table.py 已生成 src/astra_menu_gen.h
#
# 检查项（与既有插件同标准）：
#   - ELF 头 DYN + ARM + EABI5 + soft-float
#   - 无 DT_NEEDED、无 TEXTREL、有 INIT_ARRAY（ctor 存活）
#   - 未定义符号仅允许 __aeabi_*（libgcc 软浮点辅助）
set -eu
CC=${CC:-arm-linux-gnueabihf-gcc}
READELF=${READELF:-arm-linux-gnueabihf-readelf}
SIZE=${SIZE:-arm-linux-gnueabihf-size}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
SO="$OUT/m3_astra_menu.so"
mkdir -p "$OUT"

if [ ! -f "$HERE/src/astra_menu_gen.h" ]; then
    echo "ERROR: src/astra_menu_gen.h missing - run tools/gen_astra_menu_table.py" >&2
    exit 1
fi

CFLAGS="-marm -march=armv7-a -mfloat-abi=soft -O2 -std=gnu99 \
 -ffreestanding -fno-builtin -fno-common -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables \
 -fno-tree-loop-distribute-patterns -fPIC -fvisibility=hidden \
 -Wall -Wextra -Wno-unused-parameter"

echo "== compile =="
$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_astra_menu.so \
    -o "$SO" "$HERE/src/m3_astra_menu.c"

echo
echo "== ELF header (expect DYN / ARM / soft-float) =="
$READELF -h "$SO" | grep -E 'Type|Machine|Flags'

bad=0
echo
echo "== dynamic section =="
$READELF -d "$SO" | sed -n '1,20p'
if $READELF -d "$SO" | grep -q NEEDED; then echo "ERROR: DT_NEEDED present" >&2; bad=1; fi
if $READELF -d "$SO" | grep -q TEXTREL; then echo "ERROR: TEXTREL present" >&2; bad=1; fi
if ! $READELF -d "$SO" | grep -q 'INIT_ARRAY'; then echo "ERROR: no INIT_ARRAY" >&2; bad=1; fi

echo
echo "== undefined symbols (allow __aeabi_*) =="
und=$($READELF -s "$SO" | awk '$7 == "UND" && $8 != "" { print $8 }' | sort -u)
echo "${und:-(none)}"
badund=$(echo "$und" | grep -v -E '^(__aeabi_[A-Za-z0-9_]+)?$' || true)
if [ -n "$badund" ]; then echo "ERROR: unexpected undefined symbols:" >&2; echo "$badund" >&2; bad=1; fi

echo
echo "== size =="
$SIZE "$SO" 2>/dev/null || ls -l "$SO"

if [ "$bad" -ne 0 ]; then echo "BUILD CHECK FAILED" >&2; exit 1; fi
echo "OK: $SO"
