#!/bin/sh
# SPDX-License-Identifier: MIT
# The drum machine: the import's conversion (app/core/wavconv.c) on the emulated chip (dsplib's rs_dot on the EMAC,
# emu/out/cfrun) against the PC's build (its C model): the same file out (conv_check.c), then the chip's cycles for half a
# second at 48 kHz.  $1: another wavconv.c to compare the PC's with, and to time.  Exit 0 = the same.
set -e
H=$(cd "$(dirname "$0")" && pwd)
M=$H/../..
R=$M/..
C=$M/app/core
D=$M/kernel/dsplib
O=${TMPDIR:-/tmp}/dmconv.$$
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
cat > "$O/ld" <<'EOL'
ENTRY(_start)
SECTIONS {                      /* (the window, the row and rs_dot where kernel.ld puts them) */
    .sram1 0xA0010000 (NOLOAD) : { *(.sram1.bss*) }
    .sram1x 0xA0015000 : { *(.sram1.text*) }
    .text 0x10000 : { *(.text*) *(.rodata*) *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
}
EOL
INC="-I$C -I$D -I$R/tracker"
SRC="$H/conv_check.c $C/wav.c $D/rstab.c $D/rsdot.c"
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -Os $INC -Wa,-I$D"
pc() { cc -O2 -w -fno-builtin $INC -o "$O/$1" "$O/pc.c" "$2" $SRC; }
cf() {
    mkdir -p "$O/$1"
    n=0
    for f in "$2" $SRC "$R/jt4000/tools/bench/rt.c"; do n=$((n + 1)); $CC $3 -c -o "$O/$1/$n.o" "$f"; done
    m68k-linux-gnu-ld --no-warn-rwx-segments -T "$O/ld" -o "$O/$1.elf" "$O/$1"/*.o "$($CC -print-libgcc-file-name)"
}
pc pc "$C/wavconv.c"
cf cf "$C/wavconv.c"
cf tm "$C/wavconv.c" -DTIME
"$O/pc" > "$O/pc.txt" & "$R/emu/out/cfrun" "$O/cf.elf" > "$O/cf.txt" & "$R/emu/out/cfrun" -c "$O/tm.elf" > "$O/tm.txt" 2>&1 & wait
cat "$O/cf.txt"
if ! cmp -s "$O/pc.txt" "$O/cf.txt"; then echo "FAIL: the C models give"; cat "$O/pc.txt"; exit 1; fi
cat "$O/tm.txt"
if [ -n "$1" ]; then
    pc old "$1"
    cf to "$1" -DTIME
    "$O/old" > "$O/old.txt"
    if ! cmp -s "$O/pc.txt" "$O/old.txt"; then echo "FAIL: $1 gives"; cat "$O/old.txt"; exit 1; fi
    echo "conv_check: $1 gives the same, in"
    "$R/emu/out/cfrun" -c "$O/to.elf" 2>&1
fi
echo "conv_check: the chip's words are the C models'"
