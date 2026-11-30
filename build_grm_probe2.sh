#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/grm_probe2.so src/grm_probe2.c
echo "undef: $(arm-linux-gnueabihf-nm -D --undefined-only build/grm_probe2.so | awk '{print $2}' | tr '\n' ' ')"
ls -l build/grm_probe2.so
