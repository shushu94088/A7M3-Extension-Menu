#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/cs2.so src/m3_crash_safe2.c src/m3_crash_safe2_test.c
ls -l build/cs2.so
echo "=== ctor ==="
arm-linux-gnueabihf-nm build/cs2.so 2>/dev/null | grep ' t ctor' || echo "(no ctor)"
echo "=== UND ==="
arm-linux-gnueabihf-readelf -s build/cs2.so 2>/dev/null | awk '$7=="UND" && $8!="" {print "UND: " $8}'
echo "(empty = good)"
