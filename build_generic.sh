#!/bin/bash
# build_and_upload.sh <src1> [src2] - 构建并上传插件到相机
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1%.c}
shift
SRCS="src/$OUT.c"
for s in "$@"; do SRCS="$SRCS src/$s.c"; done
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc -o build/$OUT.so $SRCS
ls -l build/$OUT.so
echo "== ctor =="
arm-linux-gnueabihf-nm build/$OUT.so 2>/dev/null | grep ' t ctor'
echo "== UND =="
arm-linux-gnueabihf-readelf -s build/$OUT.so | awk '$7=="UND" && $8!="" {print}'
