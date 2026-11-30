#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc \
    -o build/crash_safe_test.so src/m3_crash_safe.c src/m3_crash_safe_test.c
ls -l build/crash_safe_test.so
arm-linux-gnueabihf-readelf -d build/crash_safe_test.so | grep NEEDED || echo "no NEEDED (good)"
