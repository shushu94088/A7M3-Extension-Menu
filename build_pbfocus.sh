#!/bin/sh
# build_pbfocus.sh - build the playback focus-point (AF reticle) plugin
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
$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_pbfocus.so \
    -o "$OUT/m3_pbfocus.so" "$HERE/src/m3_pbfocus.c"
echo "built: $OUT/m3_pbfocus.so"
arm-linux-gnueabihf-readelf -d "$OUT/m3_pbfocus.so" | grep -E 'NEEDED|TEXTREL' && exit 1 || true
arm-linux-gnueabihf-readelf -h "$OUT/m3_pbfocus.so" | grep -E 'Type|Machine'
arm-linux-gnueabihf-size "$OUT/m3_pbfocus.so" 2>/dev/null || true
