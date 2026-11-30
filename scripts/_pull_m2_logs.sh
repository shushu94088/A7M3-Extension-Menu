#!/bin/sh
# _pull_m2_logs.sh - 拉取 M2 验收相关日志（只读）
echo "== astra_menu.txt =="
cat /tmp/jiritsu/astra_menu.txt 2>/dev/null
echo ""
echo "== tab7icon.txt =="
cat /tmp/jiritsu/tab7icon.txt 2>/dev/null
echo ""
echo "== bootguard =="
cat /tmp/jiritsu/m3bootguard.txt 2>/dev/null
echo ""
echo "== done =="
