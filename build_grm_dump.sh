#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-grm_dump}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/$OUT.so src/grm_dump.c
echo "--- undefined ---"
arm-linux-gnueabihf-nm -D --undefined-only build/$OUT.so
echo "--- size ---"
ls -l build/$OUT.so
