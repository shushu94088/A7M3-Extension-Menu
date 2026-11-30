#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/crash_install_only.so src/m3_crash_install_only.c
ls -l build/crash_install_only.so
echo "== UND (must be empty) =="
arm-linux-gnueabihf-readelf -s build/crash_install_only.so | awk '$7=="UND" && $8!="" {print}'
