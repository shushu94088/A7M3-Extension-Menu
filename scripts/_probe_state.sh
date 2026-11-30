#!/bin/sh
# _probe_state.sh - 注入前只读状态检查：im.elf 是否已加载插件、已有日志、门禁文件
echo "== version =="
cat /version.txt 2>/dev/null
echo "== im.elf =="
IM=""
for d in /proc/[0-9]*; do
  n=$(cat $d/comm 2>/dev/null)
  if [ "$n" = "im.elf" ]; then IM=$d; fi
done
echo "im=$IM"
if [ -n "$IM" ]; then
  echo -n "plugin_v maps count: "
  grep -c 'plugin_v' $IM/maps 2>/dev/null
fi
echo "== /tmp/jiritsu listing =="
ls -l /tmp/jiritsu/ 2>/dev/null | head -n 24
echo "== existing plugin logs =="
ls -l /tmp/jiritsu/tab7*.txt /tmp/jiritsu/astra_menu.txt 2>/dev/null
echo "== gate =="
ls -l /tmp/jiritsu/M3_OFF /setting/M3_OFF 2>/dev/null || echo "no M3_OFF (good)"
cat /tmp/jiritsu/m3bootguard.txt 2>/dev/null
