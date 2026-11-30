#!/bin/sh
# astra_accept.sh - M2 插件验收取证的相机侧脚本（只读；仅用 cat/grep/ls/echo，
# 因为 jiritsu shell 的 busybox 无 head/tail）
LOG=/tmp/jiritsu/astra_menu.txt
echo "== version =="
cat /version.txt 2>/dev/null
echo ""
echo "== im.elf / plugin maps =="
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
echo "== astra_menu.txt size =="
ls -l $LOG 2>/dev/null || echo "NO astra_menu.txt"
echo "== astra_menu.txt content =="
cat $LOG 2>/dev/null
echo ""
echo "== acceptance greps (count) =="
for pat in "m3_astra_menu M2: enter" "text hooks=3/3" "MGR installed" "mounted astra menu (M2)" "slot identity fail" "TXT miss" "root bad" "templates bad" "opt props bad" "MGR guard" "MGR vptr mismatch" "GATE OFF" "REMOUNT"; do
  printf '%-34s ' "$pat"
  if [ -f "$LOG" ]; then
    grep -c "$pat" $LOG 2>/dev/null || echo 0
  else
    echo "NO-LOG"
  fi
done
echo "== gate files =="
ls -l /tmp/jiritsu/M3_OFF /setting/M3_OFF 2>/dev/null || echo "no M3_OFF (good)"
cat /tmp/jiritsu/m3bootguard.txt 2>/dev/null
echo ""
echo "== done =="
