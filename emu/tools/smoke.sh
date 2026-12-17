#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/smoke.sh [IMAGE.101] [SDROOT]: the full system's smoke test. SLOOP's image (default ../sloop/out/sloop.101)
# boots on out/dp8 with an SD card made from its sdroot: the kernel log must reach "app start" and the firmware's own
# boot check, three keys must sound (the audio out not silent after them), the LCD must show something, and no fault.
set -e
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/.." && pwd)
img=${1:-$emu/../sloop/out/sloop.101}
root=${2:-$emu/../sloop/out/sdroot}
w=${TMPDIR:-/tmp}/emu-smoke.$$
mkdir -p "$w"
trap 'rm -rf "$w"' EXIT
make -s -C "$emu" out/dp8
python3 "$emu/tools/mkfat.py" "$w/sd.img" "$root" > /dev/null
cat > "$w/keys.txt" <<EOK
6.0 key REC1 down
6.0 key REC3 down
6.0 key REC5 down
7.0 key REC1 up
7.0 key REC3 up
7.0 key REC5 up
EOK
"$emu/out/dp8" -s 7.5 -d "$w/sd.img" -i "$w/keys.txt" -W "$w/out.wav" -L "$w/lcd.png" -k "$w/klog.txt" "$img" 2> "$w/err.txt" || true
fail=0
check() { if eval "$2"; then echo "  ok    $1"; else echo "  FAIL  $1"; fail=1; fi; }
check "kernel log: app start"            "grep -q 'app start' '$w/klog.txt'"
check "the firmware's boot check (slk)"  "grep -q 'slk: emac, cfint ok' '$w/klog.txt'"
check "SD mounted (FAT32)"               "grep -q 'FS: FAT32' '$w/klog.txt'"
check "no fault"                         "! grep -q 'exception\|halted' '$w/err.txt'"
check "LCD written"                      "test -s '$w/lcd.png'"
peak=$(python3 - "$w/out.wav" <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read()[44:]
n = len(d) // 2
s = struct.unpack('<%dh' % n, d[:2 * n])
a = s[2 * 44100 * 6:2 * 44100 * 7]
print(max(abs(x) for x in a) if a else 0, max(abs(x) for x in s[:2 * 44100 * 5]))
EOP
)
check "sound after the keys (peak ${peak% *})"  "[ ${peak% *} -gt 1000 ]"
check "silence before them (peak ${peak#* })"    "[ ${peak#* } -lt 64 ]"
grep "emulated" "$w/err.txt" | sed 's/^/  /'
[ $fail = 0 ] && echo "smoke: ok" || { echo "smoke: FAILED (log: kept in $w.fail)"; cp -r "$w" "$w.fail"; exit 1; }
