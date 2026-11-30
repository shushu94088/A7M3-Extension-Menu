#!/bin/bash
# build_grm_fix3.sh <out>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-grm_fix3}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/$OUT.so src/grm_fix3.c \
    -Wl,--defsym=__stack_chk_fail=0 2>/dev/null || \
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/$OUT.so src/grm_fix3.c
echo "--- undefined symbols ---"
arm-linux-gnueabihf-nm -D --undefined-only build/$OUT.so
echo "--- size ---"
ls -l build/$OUT.so
