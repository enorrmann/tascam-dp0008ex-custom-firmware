#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/calibrate.sh [elf] [-T name=val ...]: the emulator's cycles a voice-block for each SLOOP engine against
# the chip's CPU.LOG figures (PORTING.md "Measured on the chip", 2026-12-12 / 12-14), and the boot probe (cyc/10).
# One voice (C4), 200 warm blocks, 200 measured, the kernel's audio interrupts in, the I-cache cleared between blocks
# as the UI task does on the unit (-P 512). Prints the error and the mean absolute error.
set -e
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/.." && pwd)
elf=$emu/ref/sl.elf
case "$1" in *.elf) elf=$1; shift ;; esac
make -s -C "$emu" out/slbench
cd "$emu"
echo "boot probe (chip: add11 mac12 mrd52 m2rd62 mul42 div370 srd22 drd256):"
./out/slbench -e "$elf" "$@" -l | head -1 | sed 's/.*cyc/  emu:  cyc/'
printf '%-12s %-10s %8s %8s %7s\n' engine sound chip emu error
tot=0 n=0
for row in "TRIO:MIN STAB:11800" "ANALOG:SYN BRASS:10000" "DIGITAL:FM PLUCK:8400" "PHASE:CZ BRASS:7250" \
           "LOFI:1BIT BEEP:4300" "SAMPLE:HORN STAB:10500" "FM6:BRASS SECT:16000" "PHYS:WOOD BLOCK:40000"; do
    eng=${row%%:*}; rest=${row#*:}; snd=${rest%%:*}; chip=${rest#*:}
    c=$(./out/slbench -e "$elf" -q -w 200 -b 200 -n 1 -P 512 "$@" "$snd" | sed -n 's/^eng [A-Z0-9]* [0-9]* c\([0-9]*\).*/\1/p' | head -1)
    err=$(awk -v a="$c" -v b="$chip" 'BEGIN { printf "%+.1f", (a - b) * 100 / b }')
    printf '%-12s %-10s %8s %8s %6s%%\n' "$eng" "$snd" "$chip" "$c" "$err"
    tot=$(awk -v t="$tot" -v e="$err" 'BEGIN { print t + (e < 0 ? -e : e) }')
    n=$((n + 1))
done
awk -v t="$tot" -v n="$n" 'BEGIN { printf "mean absolute error %.1f %%\n", t / n }'
