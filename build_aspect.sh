#!/bin/sh
set -eu
CC=${CC:-arm-linux-gnueabihf-gcc}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
mkdir -p "$OUT"
CFLAGS="-marm -march=armv7-a -mfloat-abi=soft -O2 -std=gnu99 \
 -ffreestanding -fno-builtin -fno-common -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables \
 -fno-tree-loop-distribute-patterns -fPIC -fvisibility=hidden \
 -Wall -Wextra -Wno-unused-parameter"
$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_aspect.so \
    -o "$OUT/m3_aspect.so" "$HERE/src/m3_aspect.c"
echo "built: $OUT/m3_aspect.so"
arm-linux-gnueabihf-readelf -d "$OUT/m3_aspect.so" | grep -E 'NEEDED|TEXTREL' && exit 1 || true
readelf --dyn-syms "$OUT/m3_aspect.so" | awk '$7=="UND" && $8!="" && $8!~/^__aeabi_/ { print }'
arm-linux-gnueabihf-size "$OUT/m3_aspect.so" 2>/dev/null || true
