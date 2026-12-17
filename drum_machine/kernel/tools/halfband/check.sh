#!/bin/sh
# dsplib/halfband.h in qemu (cfv4e): the EMAC form on the manual's EMAC (tools/emacsim) against the C model, the
# model against the kernel's 1.55 code.  Needs gcc-m68k-linux-gnu, qemu-user.  Run it after touching halfband.h.
set -e
H=$(cd "$(dirname "$0")" && pwd)
K=$H/../..
R=$K/../..
O=${TMPDIR:-/tmp}/halfband.$$
mkdir -p "$O"
m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -O2 -w -I"$K/dsplib" \
    -Wa,-I"$K/dsplib" -Wa,--defsym,EMAC_SIM=1 -o "$O/c" "$R/jt4000/tools/bench/rt.c" "$H/check.c" \
    "$K/tools/emacsim/emac_sim.c" -lgcc
qemu-m68k -cpu cfv4e "$O/c"
rm -rf "$O"
