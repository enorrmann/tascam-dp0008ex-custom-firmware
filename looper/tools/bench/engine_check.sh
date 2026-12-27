#!/bin/sh
# SPDX-License-Identifier: MIT
# LOOPER: the engine on the emulated chip (EMAC, emu/out/cfrun) against the PC's build (the C models), the same scene
# (engine_check.c), every output, send and recorded word.  README.md.  Exit 0 = the same.
set -e
H=$(cd "$(dirname "$0")" && pwd)
L=$H/../..
R=$L/..
D=$R/drum_machine/kernel/dsplib
O=${TMPDIR:-/tmp}/lpcheck.$$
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
P=$R/padloop/core
SRC="$H/engine_check.c $L/core/engine.c $L/core/store.c $L/core/insfx.c $L/core/tune.c $P/mfx.c $D/dsptab.c $D/flttab.c $D/fltemac.c $D/dsputil.c $D/rstab.c $D/rsdot.c"
cc -O2 -w -DMFX_INST=8 -I"$L/core" -I"$P" -I"$D" -o "$O/pc" "$O/pc.c" $SRC
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -Os -fno-tree-loop-distribute-patterns -DMFX_INST=8 -I$L/core -I$P -I$D -Wa,-I$D"
n=0
for f in $SRC "$D/mixspan_cf.S" "$D/fltemac_cf.S" "$R/jt4000/tools/bench/rt.c"; do n=$((n + 1)); $CC -c -o "$O/$n.o" "$f"; done
m68k-linux-gnu-ld --no-warn-rwx-segments -Ttext=0x10000 -o "$O/cf.elf" "$O"/*.o "$($CC -print-libgcc-file-name)"
"$O/pc" > "$O/pc.txt" & "$R/emu/out/cfrun" "$O/cf.elf" > "$O/cf.txt"
wait
cat "$O/cf.txt"
if ! cmp -s "$O/pc.txt" "$O/cf.txt"; then echo "FAIL: the C models give"; cat "$O/pc.txt"; exit 1; fi
echo "engine_check: the chip's words are the C models'"
