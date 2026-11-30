#!/bin/sh
# _clear_probe_log.sh - 清空探针日志（/tmp RAM，无 flash）
rm -f /tmp/jiritsu/astra_icon_probe.txt
echo "probe log cleared"
ls -l /tmp/jiritsu/astra_icon_probe.txt 2>/dev/null || echo "(absent, ok)"
