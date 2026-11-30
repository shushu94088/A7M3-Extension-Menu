#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/sigaction_test.so src/m3_sigaction_test.c
ls -l build/sigaction_test.so
echo "== UND =="
arm-linux-gnueabihf-readelf -s build/sigaction_test.so | awk '$7=="UND" && $8!="" {print}'
