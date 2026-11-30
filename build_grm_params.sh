#!/bin/bash
# build_grm_params.sh <out> <a1> <s0> <s1> <s2> <s4> <s5>
set -e
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
CC=arm-linux-gnueabihf-gcc
FLAGS="-O2 -mthumb -mcpu=cortex-a7 -mfloat-abi=hard -mfpu=vfpv3-d16 -fPIC -fno-stack-protector -fno-builtin -ffreestanding"
OUT=${1:-grmp}
A1=${2:-1}
S0=${3:-0}
S1=${4:-16}
S2=${5:-16}
S4=${6:-0}
S5=${7:-0}
$CC $FLAGS -nostdlib -shared -Wl,-z,nocombreloc \
    -DP_A1=$A1 -DP_S0=$S0 -DP_S1=$S1 -DP_S2=$S2 -DP_S4=$S4 -DP_S5=$S5 \
    -o build/$OUT.so src/m3_grm_params.c
ls -l build/$OUT.so
echo "params: a1=$A1 s0=$S0 s1=$S1 s2=$S2 s4=$S4 s5=$S5"
