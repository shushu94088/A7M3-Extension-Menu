#!/bin/bash
# build_framesel.sh <out> <mode 0|1> <pa> <hold_ms>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-framesel}
MODE=${2:-1}
PA=${3:-0x23e00000}
HOLD=${4:-15000}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc \
    -DSEL_MODE=$MODE -DFB_PA=$PA -DHOLD_MS=$HOLD \
    -o build/$OUT.so src/m3_framesel.c
ls -l build/$OUT.so
arm-linux-gnueabihf-readelf -d build/$OUT.so | grep NEEDED || echo "no NEEDED (good)"
