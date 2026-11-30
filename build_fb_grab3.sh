#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/m3_fb_grab3.so src/m3_fb_grab3.c
ls -l build/m3_fb_grab3.so
arm-linux-gnueabihf-readelf -d build/m3_fb_grab3.so | grep NEEDED || echo "no NEEDED (good)"
