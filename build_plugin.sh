#!/bin/sh
# ---------------------------------------------------------------------------
# build_plugin.sh - build the A7M3 4.04 RAM-injection smoke-test plugin
#
#   output : build/m3plugin.so   (ET_DYN / ARM / base AAPCS soft-float,
#                                 no DT_NEEDED, < 8 KiB)
#   checks : readelf -h  -> DYN / ARM / soft-float EABI5
#            readelf -d  -> no NEEDED, no TEXTREL, has INIT_ARRAY
#            readelf -s  -> undefined symbols are exactly the four libdl/libc
#                           imports the probe exercises (dlopen/dlsym/dladdr/
#                           dlerror); nothing else is allowed
#            size        -> must stay < 8192 bytes
#
#   env    : EXTRA_CFLAGS  extra compiler flags (e.g. -DM3_LIBOBJ_PATH=...)
#            CC / READELF overrides
# ---------------------------------------------------------------------------
set -eu

CC=${CC:-arm-linux-gnueabihf-gcc}
READELF=${READELF:-arm-linux-gnueabihf-readelf}
EXTRA_CFLAGS=${EXTRA_CFLAGS:-}

HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
SRC="$HERE/src/m3plugin_hello.c"
SO="$OUT/m3plugin.so"

mkdir -p "$OUT"

CFLAGS="-marm -march=armv7-a -mfloat-abi=soft -O2 -std=gnu99 \
 -ffreestanding -fno-builtin -fno-common -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables \
 -fno-tree-loop-distribute-patterns -fPIC -fvisibility=hidden \
 -Wall -Wextra -Wno-unused-parameter $EXTRA_CFLAGS"

echo "== compile plugin =="
set -x
$CC $CFLAGS -nostdlib -shared \
    -Wl,-z,nocombreloc -Wl,-soname,m3plugin.so \
    -o "$SO" "$SRC"
set +x

echo
echo "== ELF header (expect DYN / ARM / soft-float) =="
$READELF -h "$SO"

echo
echo "== dynamic section (expect no NEEDED / no TEXTREL, INIT_ARRAY present) =="
$READELF -d "$SO"
if $READELF -d "$SO" | grep -q NEEDED; then
    echo "ERROR: plugin has DT_NEEDED (must be freestanding)" >&2
    exit 1
fi
if $READELF -d "$SO" | grep -q TEXTREL; then
    echo "ERROR: plugin has TEXTREL" >&2
    exit 1
fi
if ! $READELF -d "$SO" | grep -q 'INIT_ARRAY'; then
    echo "ERROR: plugin has no DT_INIT_ARRAY (constructor lost)" >&2
    exit 1
fi

echo
echo "== undefined symbols (allowed: dlopen dlsym dladdr dlerror) =="
_und=$($READELF -s "$SO" | awk '$7 == "UND" && $8 != "" { print $8 }' | sort -u)
echo "$_und"
_bad=$(echo "$_und" | grep -v -E '^(dlopen|dlsym|dladdr|dlerror)$' || true)
if [ -n "$_bad" ]; then
    echo "ERROR: unexpected undefined symbols:" >&2
    echo "$_bad" >&2
    exit 1
fi

echo
echo "== size =="
ls -l "$SO"
_size=$(wc -c < "$SO")
if [ "$_size" -ge 8192 ]; then
    echo "ERROR: plugin is ${_size} bytes (limit 8192)" >&2
    exit 1
fi
echo "size ${_size} < 8192 OK"

echo
echo "== constructor / marker symbols =="
$READELF -s "$SO" | awk 'NR < 4 || $8 ~ /m3plugin|m3h_/ { print }'

echo
echo "OK: $SO"
