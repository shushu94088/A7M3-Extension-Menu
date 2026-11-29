echo "== tmp_bt mount =="
grep ' /tmp_bt ' /proc/mounts
if [ ! -d /tmp_bt ]; then
  echo "tmp_bt missing -> mounting tmpfs"
  mount -t tmpfs -o size=1024k none /tmp_bt
fi
echo "== install dual_hud_payload.bin =="
cp /tmp/jiritsu/dual_hud_payload.bin /tmp_bt/dual_hud_payload.bin
sync
if [ -f /tmp_bt/dual_hud_payload.bin ]; then
  echo -n "payload installed, bytes="
  wc -c < /tmp_bt/dual_hud_payload.bin
else
  echo "PAYLOAD INSTALL FAILED"
fi
echo "== /tmp_bt listing =="
ls -l /tmp_bt
echo "== im.elf loaded plugin count =="
grep -c 'plugin_v' /proc/163/maps
