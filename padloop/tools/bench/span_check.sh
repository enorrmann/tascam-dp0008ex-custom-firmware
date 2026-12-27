#!/bin/sh
# PADLOOP: the voice loops and the import's rs_dot (EMAC) against their C models, reverse included, on the emulated
# chip (emu/out/cfrun).
# README.md.  Exit 0 = every case the same word for word.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../..
DMC=$R/drum_machine/kernel/dsplib
O=${TMPDIR:-/tmp}/plspan.$$
mkdir -p "$O"
make -s -C "$R/emu" out/cfrun
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -Os -I$DMC -I$H/../../core -I$R/drum_machine/kernel/dsplib -Wa,-I$R/drum_machine/kernel/dsplib"
$CC -c -o "$O/rt.o" "$R/jt4000/tools/bench/rt.c"
$CC -c -o "$O/sc.o" "$H/span_check.c"
$CC -c -o "$O/pc.o" "$H/../../core/plcheck.c"
$CC -c -o "$O/rd.o" "$DMC/rsdot.c"
$CC -c -o "$O/mc.o" "$DMC/mixspan_check.c"
$CC -c -o "$O/ms.o" "$DMC/mixspan_cf.S"
m68k-linux-gnu-ld -Ttext=0x10000 -o "$O/sc.elf" "$O/rt.o" "$O/sc.o" "$O/pc.o" "$O/rd.o" "$O/mc.o" "$O/ms.o" \
    "$(m68k-linux-gnu-gcc -mcpu=5249 -malign-int -print-libgcc-file-name)"
st=0
"$R/emu/out/cfrun" "$O/sc.elf" || st=$?
rm -rf "$O"
exit $st
