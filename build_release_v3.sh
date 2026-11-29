#!/bin/sh
# build_release_v3.sh - 最终发布构建 + 全量 ELF 冒烟（6 插件）
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
FAIL=0
for s in build_tab7d.sh build_sfx13.sh build_dualhud.sh build_pbfocus.sh build_lut.sh; do
    echo "==== $s ===="
    sh "$HERE/$s" >/dev/null 2>&1 || { echo "BUILD FAIL: $s"; FAIL=1; }
done
# touch 用既有产物
[ -f "$OUT/m3_touch_cfg.so" ] || { echo "MISSING m3_touch_cfg.so"; FAIL=1; }
echo
echo "==== ELF smoke (6 plugins) ===="
for so in m3_tab7d.so m3_sfx13.so m3_touch_cfg.so m3_dualhud.so m3_pbfocus.so m3_lut.so; do
    f="$OUT/$so"
    [ -f "$f" ] || { echo "MISSING $so"; FAIL=1; continue; }
    T=$(readelf -h "$f" | grep -c 'Type:.*DYN')
    M=$(readelf -h "$f" | grep -c 'Machine:.*ARM')
    N=$(readelf -d "$f" | grep -cE 'NEEDED|TEXTREL')
    U=$(readelf --dyn-syms "$f" | awk '$7=="UND" && $8!="" && $8!~/^__aeabi_/ { print $8 }')
    I=$(readelf -d "$f" | grep -c 'INIT_ARRAY')
    SZ=$(stat -c %s "$f")
    printf '%-18s DYN=%s ARM=%s badREL=%s badUND=[%s] INIT=%s %sB\n' "$so" "$T" "$M" "$N" "$U" "$I" "$SZ"
    [ "$T" = 1 ] && [ "$M" = 1 ] && [ "$N" = 0 ] && [ -z "$U" ] && [ "$I" -ge 1 ] || { echo "  -> CHECK FAILED"; FAIL=1; }
done
echo
ls -l "$OUT/dual_hud_payload.bin" >/dev/null 2>&1 || { echo "payload missing"; FAIL=1; }
[ "$FAIL" = 0 ] && echo "RELEASE BUILD: ALL OK" || echo "RELEASE BUILD: FAILURES"
exit $FAIL
