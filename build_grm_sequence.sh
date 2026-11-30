#!/bin/bash
# build_grm_sequence.sh <stage 1|2|3>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
STAGE=${1:-1}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -DSTAGE=$STAGE -o build/grm_seq_s$STAGE.so src/m3_grm_sequence.c
ls -l build/grm_seq_s$STAGE.so
arm-linux-gnueabihf-readelf -d build/grm_seq_s$STAGE.so | grep NEEDED || echo "no NEEDED (good)"
