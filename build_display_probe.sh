#!/bin/bash
# build_display_probe.sh - 构建 A7M3 4.04 真机显示探针插件（scenario.elf ABI）
set -e
CC=${CC:-arm-linux-gnueabihf-gcc}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
mkdir -p "$OUT"
$CC -O2 -mthumb -march=armv7-a -mfloat-abi=soft -fPIC -fno-stack-protector \
    -fno-builtin -ffreestanding -nostdlib -shared \
    -Wl,-z,nocombreloc -Wl,--hash-style=sysv \
    -o "$OUT/m3disp.so" "$HERE/src/display_probe.c"
echo "built: $OUT/m3disp.so"
ls -l "$OUT/m3disp.so"
arm-linux-gnueabihf-readelf -h "$OUT/m3disp.so" | grep -E 'Class|Machine|Type|Flags'
arm-linux-gnueabihf-readelf -s "$OUT/m3disp.so" | grep -E 'scenario_run|UND' | head -10
