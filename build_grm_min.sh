#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
for n in grm_min grm_dump; do
  $CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/$n.so src/$n.c
  echo "$n.so: $(stat -c %s build/$n.so) bytes, undef: $(arm-linux-gnueabihf-nm -D --undefined-only build/$n.so | tr -d ' U\n')"
done
