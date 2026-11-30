#!/bin/bash
cd /mnt/c/Users/bilib/Documents/deepseek-harness/default-workspace/a7m3/ram_ext_m3
# 0x22a80000 右下角 32x32 保持 40 秒
bash build_micro_blit.sh micro_22a8_big 0x22a80000 580 430 32 32 40 2>&1 | tail -2
