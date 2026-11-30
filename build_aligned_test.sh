#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/aligned_test.so src/m3_aligned_test.c
ls -l build/aligned_test.so
echo "== ctor addr (want 0x188 or 8-aligned) =="
arm-linux-gnueabihf-nm build/aligned_test.so | grep ' t ctor'
echo "== init_array =="
arm-linux-gnueabihf-objdump -s -j .init_array build/aligned_test.so 2>/dev/null | tail -1
