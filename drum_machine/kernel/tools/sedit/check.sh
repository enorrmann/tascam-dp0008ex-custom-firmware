#!/bin/sh
# SPDX-License-Identifier: MIT
# dsplib/sedit.c: its tests on the PC (ASan, UBSan) and on the emulated chip (the EMAC's rs_corr, emu/out/cfrun), the same hash
# from both.  README.md.  Exit 0: every check passed.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../../..
D=$H/../../dsplib
O=$(mktemp -d)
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
SRC="$H/test_sedit.c $D/sedit.c $D/rsdot.c $D/rstab.c"
cc -O2 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize=shift-base -fno-sanitize-recover=all -I"$D" -o "$O/pc" "$O/pc.c" $SRC
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -Os -fno-tree-loop-distribute-patterns -I$D -Wa,-I$D"
n=0
for f in $SRC "$R/jt4000/tools/bench/rt.c"; do n=$((n + 1)); $CC -c -o "$O/$n.o" "$f"; done
m68k-linux-gnu-ld --no-warn-rwx-segments -Ttext=0x10000 -o "$O/cf.elf" "$O"/*.o "$($CC -print-libgcc-file-name)"
"$R/emu/out/cfrun" "$O/cf.elf" > "$O/cf.txt" 2> "$O/cf.err" & P=$!
"$O/pc" > "$O/pc.txt" || true
wait $P || true
echo "PC:   $(cat "$O/pc.txt")"
echo "chip: $(cat "$O/cf.txt")"
cmp -s "$O/pc.txt" "$O/cf.txt" && grep -q "every check ok" "$O/pc.txt"
