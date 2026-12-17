#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/native/cmp.sh [elf]: SLOOP's render on the emulated chip (out/slbench -W, the firmware's ELF) against the
# same sources built for the PC (out/slnative), sample for sample, for every engine and a few multi-part scenarios.
# The ELF and the sources must be the same version (the script says so when the ELF is older than a source).
set -e
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/../.." && pwd)
s=$emu/../sloop
elf=${1:-$emu/ref/sl.elf}
w=${TMPDIR:-/tmp}/emu-native.$$
mkdir -p "$w"
trap 'rm -rf "$w"' EXIT
make -s -C "$emu" out/slbench
gcc -O2 -w -I"$s/port" -I"$s/core" -I"$emu/../drum_machine/kernel/dsplib" -I"$s/build/gen" \
    -DSMP_BIN="\"$s/build/gen/SAMPLES.BIN\"" -o "$emu/out/slnative" "$here/slnative.c" -lm
newer=$(find "$s/core" "$s/port" "$s/eng" -newer "$elf" -type f 2>/dev/null | head -3)
[ -n "$newer" ] && echo "note: sources newer than $elf (a difference may be the version): $newer"
fail=0
run() {   # name, args...
    nm=$1; shift
    "$emu/out/slnative" -W "$w/n.wav" "$@"
    "$emu/out/slbench" -e "$elf" -s "$s/build/gen/SAMPLES.BIN" -q -W "$w/e.wav" "$@" > /dev/null
    if cmp -s "$w/n.wav" "$w/e.wav"; then echo "  same      $nm"
    else echo "  DIFFERENT $nm ($(cmp "$w/n.wav" "$w/e.wav" | head -1))"; fail=1; fi
}
echo "native vs emulated render (22 050 Hz, the dry mix after sl_post):"
for snd in "MIN STAB" "SYN BRASS" "FM PLUCK" "CZ BRASS" "1BIT BEEP" "HORN STAB" "BRASS SECT" "WOOD BLOCK" "SITAR" \
           "RHODES" "808 BOOM" "ACID 303" "VOX PAD" "CELLO BOW"; do
    run "$snd" -w 50 -b 150 -n 3 "$snd"
done
run "3 parts, retriggered" -w 50 -b 300 -n 2 -r 40 "SYN BRASS" "WOOD BLOCK" "BRASS SECT"
run "1 part, 8 keys" -w 20 -b 200 -n 8 "RHODES"
run "GRAIN, the samples by lines" -w 300 -b 500 -n 3 -r 120 "PNO FREEZE" "HORN CLOUD" "SHIMMER"   # (eng_grain.c gr_stage:
                                                    # cf_lines on the chip, memcpy on the PC)
[ $fail = 0 ] && echo "native: ok" || { echo "native: FAILED"; exit 1; }
