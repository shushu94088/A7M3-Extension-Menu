#!/bin/sh
# _pull_icon_probe.sh - 拉取视觉集成探针日志（只读）
echo "== astra_icon_probe.txt =="
cat /tmp/jiritsu/astra_icon_probe.txt 2>/dev/null
echo ""
echo "== astra_menu.txt (tail part) =="
cat /tmp/jiritsu/astra_menu.txt 2>/dev/null
echo ""
echo "== done =="
