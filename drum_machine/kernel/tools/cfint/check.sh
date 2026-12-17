#!/bin/sh
# dsplib/cfint.h's intrinsics against plain 64-bit C and their C models, in qemu (cfv4e); the EMAC ones on the
# manual's EMAC (tools/emacsim).  Needs gcc-m68k-linux-gnu, qemu-user.  Run it after touching cfint.h.
set -e
H=$(cd "$(dirname "$0")" && pwd)
K=$H/../..
R=$K/../..
O=${TMPDIR:-/tmp}/cfint.$$
mkdir -p "$O"
m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -O2 -w -I"$K/dsplib" \
    -Wa,-I"$K/dsplib" -Wa,--defsym,EMAC_SIM=1 -o "$O/c" "$R/jt4000/tools/bench/rt.c" "$H/check.c" \
    "$K/tools/emacsim/emac_sim.c" -lgcc
qemu-m68k -cpu cfv4e "$O/c"
rm -rf "$O"
