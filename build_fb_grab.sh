#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/m3_fb_grab.so src/m3_fb_grab.c
ls -l build/m3_fb_grab.so
arm-linux-gnueabihf-readelf -h build/m3_fb_grab.so | grep -E 'Class|Machine|Type'
arm-linux-gnueabihf-readelf -d build/m3_fb_grab.so | grep -E 'NEEDED|SONAME' || echo "no NEEDED (good)"
arm-linux-gnueabihf-readelf -s build/m3_fb_grab.so | grep -E 'UND|ctor' | head -10
