#!/bin/bash
# build_bmp_try.sh <out> <do_call 0|1>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-bmp_try}
DO=${2:-0}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -DDO_CALL=$DO -o build/$OUT.so src/m3_bmp_try.c
ls -l build/$OUT.so
