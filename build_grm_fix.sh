#!/bin/bash
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/grm_fix.so src/m3_grm_fix.c
ls -l build/grm_fix.so
arm-linux-gnueabihf-objdump -d --no-show-raw-insn -M force-thumb build/grm_fix.so 2>/dev/null | grep -A3 -B3 'blx' | head -20
