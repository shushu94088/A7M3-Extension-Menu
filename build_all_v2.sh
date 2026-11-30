#!/bin/sh
# build_all_v2.sh - build the full 10-feature plugin set + ELF smoke checks
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/build"
FAIL=0

for s in build_tab7d.sh build_sfx13.sh build_dualhud.sh build_pbfocus.sh; do
    echo "==== $s ===="
    if ! sh "$HERE/$s"; then
        echo "BUILD FAIL: $s"
        FAIL=1
    fi
done

echo
echo "==== ELF smoke checks (expect: ARM DYN, no NEEDED, no TEXTREL,"
echo "      UND only __aeabi_* div helpers (resolved by camera libc), INIT_ARRAY present) ===="
for so in m3_tab7d.so m3_sfx13.so m3_dualhud.so m3_pbfocus.so; do
    f="$OUT/$so"
    [ -f "$f" ] || { echo "MISSING $so"; FAIL=1; continue; }
    T=$(arm-linux-gnueabihf-readelf -h "$f" | grep -c 'Type:.*DYN')
    M=$(arm-linux-gnueabihf-readelf -h "$f" | grep -c 'Machine:.*ARM')
    N=$(arm-linux-gnueabihf-readelf -d "$f" | grep -cE 'NEEDED|TEXTREL')
    U=$(arm-linux-gnueabihf-readelf --dyn-syms "$f" | awk '$7=="UND" && $8!="" && $8!~/^__aeabi_/ { print $8 }')
    I=$(arm-linux-gnueabihf-readelf -d "$f" | grep -c 'INIT_ARRAY')
    printf '%-18s DYN=%s ARM=%s NEEDED/TEXTREL=%s badUND=[%s] INIT_ARRAY=%s\n' "$so" "$T" "$M" "$N" "$U" "$I"
    [ "$T" = 1 ] && [ "$M" = 1 ] && [ "$N" = 0 ] && [ -z "$U" ] && [ "$I" -ge 1 ] || { echo "  -> CHECK FAILED"; FAIL=1; }
done

echo
echo "==== payload ===="
ls -l "$OUT/dual_hud_payload.bin" 2>/dev/null || { echo "payload missing"; FAIL=1; }

[ "$FAIL" = 0 ] && echo "ALL OK" || echo "FAILURES PRESENT"
exit $FAIL
