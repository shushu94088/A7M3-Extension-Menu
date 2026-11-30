#!/bin/bash
# build_align_test.sh - 构建多个变体测试对齐假设
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/align_test.so src/m3_align_test.c
ls -l build/align_test.so build/loadcheck.so build/nosig_test.so
echo "== init_array entries =="
for f in loadcheck nosig_test align_test; do
  printf "%-14s " "$f"
  arm-linux-gnueabihf-objdump -s -j .init_array build/$f.so 2>/dev/null | tail -1 | awk '{print $2}'
done
echo "== ctor addresses =="
for f in loadcheck nosig_test align_test; do
  printf "%-14s " "$f"
  arm-linux-gnueabihf-nm build/$f.so 2>/dev/null | grep ' t ctor' | awk '{print $1}'
done
