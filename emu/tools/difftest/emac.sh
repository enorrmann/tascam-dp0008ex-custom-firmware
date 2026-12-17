#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/difftest/emac.sh [seeds] [cases] [len]: the core's EMAC against kernel/tools/emacsim (the chip-checked
# model) under qemu-m68k: emacgen.py's cases, as instructions on out/cfrun and as model calls on qemu (README.md).
set -e
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/../.." && pwd)
k=$emu/../drum_machine/kernel
seeds=${1:-3} cases=${2:-500} len=${3:-12}
w=${TMPDIR:-/tmp}/emu-emac.$$
mkdir -p "$w"
trap 'rm -rf "$w"' EXIT
make -s -C "$emu" out/cfrun
m68k-linux-gnu-gcc -mcpu=5249 -malign-int -ffreestanding -fno-builtin -Os -w -c -o "$w/sim.o" "$k/tools/emacsim/emac_sim.c"
fail=0
s=1
while [ "$s" -le "$seeds" ]; do
    python3 "$here/emacgen.py" "$s" "$cases" "$len" "$w/t.S" "$w/t.txt"
    m68k-linux-gnu-as -mcpu=5249 -I "$k/dsplib" -o "$w/hw.o" "$w/t.S"
    m68k-linux-gnu-ld -Ttext=0x10000 -o "$w/hw.elf" "$w/hw.o"
    m68k-linux-gnu-as -mcpu=5249 -I "$k/dsplib" --defsym EMAC_SIM=1 -o "$w/sim_t.o" "$w/t.S"
    m68k-linux-gnu-ld -Ttext=0x10000 -o "$w/sim.elf" "$w/sim_t.o" "$w/sim.o" "$(m68k-linux-gnu-gcc -mcpu=5249 -malign-int -print-libgcc-file-name)"
    qemu-m68k -cpu cfv4e "$w/sim.elf" > "$w/q.bin"
    "$emu/out/cfrun" "$w/hw.elf" > "$w/e.bin" || true
    printf 'seed %d: ' "$s"
    python3 "$here/cmp.py" -r 80 "$w/e.bin" "$w/q.bin" "$w/t.txt" 5 || fail=1
    s=$((s + 1))
done
[ $fail = 0 ] && echo "emac difftest: ok" || { echo "emac difftest: FAILED"; exit 1; }
