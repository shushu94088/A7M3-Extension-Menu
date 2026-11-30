#!/bin/bash
# build_micro_blit.sh <out> <fb_pa> <x0> <y0> <w> <h> <hold_sec>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-micro_blit}
PA=${2:-0x22a80000}
X0=${3:-600}
Y0=${4:-440}
W=${5:-16}
H=${6:-16}
HOLD=${7:-10}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc \
    -DFB_PA=$PA -DX0=$X0 -DY0=$Y0 -DBW=$W -DBH=$H -DHOLD_SEC=$HOLD \
    -o build/$OUT.so src/m3_micro_blit.c
ls -l build/$OUT.so
