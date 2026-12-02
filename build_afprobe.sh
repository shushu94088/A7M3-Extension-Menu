#!/bin/sh
# build_afprobe.sh - 对焦驱动只读探针（m3_afprobe）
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
$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_afprobe.so \
    -o "$OUT/m3_afprobe.so" "$HERE/src/m3_afprobe.c"
echo "built: $OUT/m3_afprobe.so"

# ---- ELF 冒烟：ARM DYN / 零 NEEDED/TEXTREL / UND 仅 __aeabi_* ----
RE="$CC"; RE=${RE%gcc}readelf
$RE -h "$OUT/m3_afprobe.so" | grep -E 'Type|Machine'
$RE -h "$OUT/m3_afprobe.so" | grep -q 'Type:.*DYN'    || { echo "FAIL: not DYN"; exit 1; }
$RE -h "$OUT/m3_afprobe.so" | grep -q 'Machine:.*ARM' || { echo "FAIL: not ARM"; exit 1; }
if $RE -d "$OUT/m3_afprobe.so" | grep -E 'NEEDED|TEXTREL'; then
    echo "FAIL: NEEDED/TEXTREL present"; exit 1
fi
UNDEXTRA=$($RE -sW "$OUT/m3_afprobe.so" | awk '$7=="UND" && $8!="" {print $8}' | sort -u | grep -v '^__aeabi_' || true)
if [ -n "$UNDEXTRA" ]; then
    echo "FAIL: unexpected UND symbols:"; echo "$UNDEXTRA"; exit 1
fi
echo "ELF smoke ok: ARM DYN, no NEEDED/TEXTREL, UND only __aeabi_*"
arm-linux-gnueabihf-size "$OUT/m3_afprobe.so" 2>/dev/null || true
