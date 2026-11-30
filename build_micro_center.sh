#!/bin/bash
# build_micro_center.sh <out> <pa> <hold_sec>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-micro_center}
PA=${2:-0x22a80000}
HOLD=${3:-30}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc \
    -DFB_PA=$PA -DHOLD_SEC=$HOLD \
    -o build/$OUT.so src/m3_micro_center.c
ls -l build/$OUT.so
