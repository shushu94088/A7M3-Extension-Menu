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
$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_remotekey.so \
    -o "$OUT/m3_remotekey.so" "$HERE/src/m3_remotekey.c"
echo "built: $OUT/m3_remotekey.so"
arm-linux-gnueabihf-readelf -d "$OUT/m3_remotekey.so" | grep -E 'NEEDED|TEXTREL' && exit 1 || true
arm-linux-gnueabihf-size "$OUT/m3_remotekey.so" 2>/dev/null || true
