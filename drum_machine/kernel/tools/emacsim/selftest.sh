#!/bin/sh
# emac_sim.c against the chip's known results (selftest.c), under qemu.
set -e
H=$(cd "$(dirname "$0")" && pwd)
K=$H/../..
R=$K/../..
O=${TMPDIR:-/tmp}/emst.$$
mkdir -p "$O"
python3 "$H/emacify.py" "$K/dsplib/fltemac_cf.S" "$O/flt_sim.S"
m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -Os -I"$K/dsplib" \
    -Wa,--defsym,EMAC_SIM=1 -o "$O/t" "$R/jt4000/tools/bench/rt.c" "$H/selftest.c" "$H/emac_sim.c" \
    "$K/dsplib/fltemac.c" "$O/flt_sim.S" -lgcc
qemu-m68k -cpu cfv4e "$O/t"
rm -rf "$O"
