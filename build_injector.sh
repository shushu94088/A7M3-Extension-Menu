#!/bin/sh
# ---------------------------------------------------------------------------
# build_injector.sh - build the A7M3 4.04 freestanding ptrace RAM injector
#
#   output : build/m3inject.elf   (static ARM ELF, no libc, no UND symbols)
#   checks : readelf -h  -> ET_EXEC / EM_ARM / soft-float EABI5
#            readelf -l  -> no PT_INTERP (truly static)
#            readelf -s  -> zero UND symbols
#            readelf -h  -> entry point == _start
#   needs  : arm-linux-gnueabihf-gcc (gcc 13 / binutils 2.42 tested)
#
#   usage  : ./build_injector.sh            (from anywhere)
# ---------------------------------------------------------------------------
set -eu

CC=${CC:-arm-linux-gnueabihf-gcc}
READELF=${READELF:-arm-linux-gnueabihf-readelf}
OBJDUMP=${OBJDUMP:-arm-linux-gnueabihf-objdump}

HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
SRC="$HERE/src/m3inject.c"
ELF="$OUT/m3inject.elf"

mkdir -p "$OUT"

CFLAGS="-marm -march=armv7-a -mfloat-abi=soft -O2 -std=gnu99 \
 -ffreestanding -fno-builtin -fno-common -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables \
 -fno-tree-loop-distribute-patterns \
 -Wall -Wextra -Wno-unused-parameter"

echo "== compile =="
set -x
$CC $CFLAGS -nostdlib -static -Wl,--build-id=none -Wl,-e,_start \
    -o "$ELF" "$SRC"
set +x

echo
echo "== ELF header (expect EXEC / ARM / EABI5 / soft-float) =="
$READELF -h "$ELF"

echo
echo "== program headers (expect no INTERP) =="
if $READELF -l "$ELF" | grep -q INTERP; then
    echo "ERROR: PT_INTERP present - not a static binary" >&2
    exit 1
fi
$READELF -l "$ELF"

echo
echo "== undefined symbols (expect none) =="
if $READELF -s "$ELF" | awk '$7 == "UND" && $8 != "" { print; found = 1 } END { exit found ? 0 : 1 }'; then
    echo "ERROR: UND symbols present (libc leakage)" >&2
    exit 1
fi
echo "none"

echo
echo "== entry point =="
_entry=$($READELF -h "$ELF" | awk '/Entry point address/ { print $4 }')
_start=$($READELF -s "$ELF" | awk '$8 == "_start" { print $2 }')
echo "entry=$_entry  _start(sym)=$_start"
if [ "$((_entry))" != "$((0x${_start#0x}))" ]; then
    echo "ERROR: entry point is not _start" >&2
    exit 1
fi
$READELF -s "$ELF" | awk 'NR < 4 || $8 == "_start" || $8 == "main"'

echo
echo "== size =="
ls -l "$ELF"
size=$(wc -c < "$ELF")
if [ "$size" -gt 65536 ]; then
    echo "ERROR: injector larger than 64 KiB ($size)" >&2
    exit 1
fi

echo
echo "== disassembly of stub builder / entry (sanity) =="
$OBJDUMP -d "$ELF" | sed -n '1,12p'

echo
echo "OK: $ELF"
