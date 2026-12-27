#!/bin/sh
# SPDX-License-Identifier: MIT
# LOOPER: core/sample.c on the emulated chip (dsplib's rs_frames on the EMAC, emu/out/cfrun) against the PC's build (its C
# model): the same words out (sample_check.c).  $1: another sample.c to compare the PC's with.  README.md.  Exit 0 = the same.
set -e
H=$(cd "$(dirname "$0")" && pwd)
L=$H/../..
R=$L/..
D=$R/drum_machine/kernel/dsplib
O=${TMPDIR:-/tmp}/lpsample.$$
mkdir -p "$O"
trap 'rm -r "$O"' EXIT
make -s -C "$R/emu" out/cfrun
cat > "$O/pc.c" <<'EOC'
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
void bench_puts(const char *s) { fputs(s, stdout); }
void bench_putu(uint32_t v) { printf("%u", v); }
void bench_exit(int c) { fflush(stdout); exit(c); }
EOC
SRC="$H/sample_check.c $L/core/sample.c $D/rstab.c $D/rsdot.c"
cc -O2 -w -I"$L/core" -I"$D" -o "$O/pc" "$O/pc.c" $SRC
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -Os -fno-tree-loop-distribute-patterns -I$L/core -I$D -Wa,-I$D"
n=0
for f in $SRC "$R/jt4000/tools/bench/rt.c"; do n=$((n + 1)); $CC -c -o "$O/$n.o" "$f"; done
m68k-linux-gnu-ld --no-warn-rwx-segments -Ttext=0x10000 -o "$O/cf.elf" "$O"/*.o "$($CC -print-libgcc-file-name)"
"$O/pc" > "$O/pc.txt" & "$R/emu/out/cfrun" "$O/cf.elf" > "$O/cf.txt"
wait
cat "$O/cf.txt"
if ! cmp -s "$O/pc.txt" "$O/cf.txt"; then echo "FAIL: the C models give"; cat "$O/pc.txt"; exit 1; fi
if [ -n "$1" ]; then
    cc -O2 -w -I"$L/core" -I"$D" -o "$O/old" "$O/pc.c" "$H/sample_check.c" "$1" "$D/rstab.c" "$D/rsdot.c"
    "$O/old" > "$O/old.txt"
    if ! cmp -s "$O/pc.txt" "$O/old.txt"; then echo "FAIL: $1 gives"; cat "$O/old.txt"; exit 1; fi
    echo "sample_check: $1 gives the same"
fi
echo "sample_check: the chip's words are the C models'"
