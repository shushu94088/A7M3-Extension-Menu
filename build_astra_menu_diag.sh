#!/bin/sh
# build_astra_menu_diag.sh - 构建 M2 诊断版插件（-DASTRA_DIAG）
#
# 诊断版 = 正式版 + 额外日志：
#   * TXTREQ : 引擎向哪些合成 ID 请求文本（去重，最多 64 条）+ 通道（spr 0=Label/1=TextSprite）
#   * PAGE/ITEM dump : 挂树后每页节点 10 字 + 页属性记录（key/kind/val）+ 每行 nopt/sel/页内序号
# 日志仍写 /tmp/jiritsu/astra_menu.txt。
#
# 用途：真机验收排查（页标题/页码/行数/文本 ID 是否被请求）。
#   1) 相机断电重启（清 RAM 旧插件）
#   2) PLUGIN_PATH=build/m3_astra_menu_diag.so 注入
#   3) 在相机上浏览菜单后，用 scripts/cam_shell.py 拉 /tmp/jiritsu/astra_menu.txt
set -eu
CC=${CC:-arm-linux-gnueabihf-gcc}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
SO="$OUT/m3_astra_menu_diag.so"
mkdir -p "$OUT"

CFLAGS="-marm -march=armv7-a -mfloat-abi=soft -O2 -std=gnu99 \
 -ffreestanding -fno-builtin -fno-common -fno-stack-protector \
 -fno-unwind-tables -fno-asynchronous-unwind-tables \
 -fno-tree-loop-distribute-patterns -fPIC -fvisibility=hidden \
 -Wall -Wextra -Wno-unused-parameter -DASTRA_DIAG"

$CC $CFLAGS -nostdlib -shared -Wl,-z,nocombreloc -Wl,-soname,m3_astra_menu_diag.so \
    -o "$SO" "$HERE/src/m3_astra_menu.c"
echo "built diag: $SO ($(wc -c < "$SO") B)"
