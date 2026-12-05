echo "== stage dir setup =="
mkdir -p /tmp/jiritsu/luts 2>/dev/null
S=/tmp_bt
if ! touch $S/.wt 2>/dev/null; then
  echo "tmp_bt not writable (bt-daemon ro mount?) -> mounting tmpfs"
  mount -t tmpfs -o size=2048k none /tmp_bt 2>/dev/null
  touch $S/.wt 2>/dev/null || S=/tmp/jiritsu
fi
rm -f $S/.wt
echo "stage=$S"
echo "== install dual_hud_payload.bin =="
cp /tmp/jiritsu/dual_hud_payload.bin $S/dual_hud_payload.bin
sync
if [ -f $S/dual_hud_payload.bin ]; then
  echo "payload installed:"
  ls -l $S/dual_hud_payload.bin 2>/dev/null
else
  echo "PAYLOAD INSTALL FAILED (dualhud payload unavailable; dualhud 为实验功能，可忽略)"
fi
echo "== stage listing =="
ls -l $S 2>/dev/null | sed -n '1,12p'
echo "== im.elf loaded plugin count =="
grep -c 'plugin_v' /proc/163/maps
