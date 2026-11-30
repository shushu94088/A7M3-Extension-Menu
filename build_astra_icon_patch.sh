#!/bin/sh
# build_astra_icon_patch.sh - M2 视觉集成实验：ASTRA 图标写入第 7 槽图标位图
set -eu
CC=${CC:-arm-linux-gnueabihf-gcc}
READELF=${READELF:-arm-linux-gnueabihf-readelf}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
SO="$OUT/m3_astra_icon_patch.so"
mkdir -p "$OUT"
CFLAGS="-marm -march=armv7-a -mfloat-abi=soft -O2 -std=gnu99 \
 -ffreestanding -fno-builtin -fno-common -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables \
 -fno-tree-loop-distribute-patterns -fPIC -fvisibility=hidden \
 -Wall -Wextra -Wno-unused-parameter"
$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_astra_icon_patch.so \
    -o "$SO" "$HERE/src/m3_astra_icon_patch.c"
echo "built: $SO ($(wc -c < "$SO") B)"
$READELF -d "$SO" | grep -E 'NEEDED|TEXTREL' && exit 1 || true
$READELF -h "$SO" | grep -E 'Type|Machine|Flags'
