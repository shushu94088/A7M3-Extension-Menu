#!/bin/bash
# build_disp_v6.sh <outname> <pa> [rows] [hold_ms]
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-m3_disp_v6}
PA=${2:-0x23e00000}
ROWS=${3:-60}
HOLD=${4:-12000}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc \
    -DFB_PA=$PA -DBAND_ROWS=$ROWS -DHOLD_MS=$HOLD \
    -o build/$OUT.so src/m3_disp_v6.c
ls -l build/$OUT.so
arm-linux-gnueabihf-readelf -d build/$OUT.so | grep NEEDED || echo "no NEEDED (good)"
