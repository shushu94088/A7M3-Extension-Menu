#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/loadcheck.so src/m3_loadcheck.c
ls -l build/loadcheck.so
arm-linux-gnueabihf-readelf -d build/loadcheck.so | grep -E 'INIT|FINI' || true
arm-linux-gnueabihf-readelf -s build/loadcheck.so | grep -E 'ctor|init' | head -5
