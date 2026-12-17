#!/bin/sh
# grain_cf.S and grain_emac.S (the grains' inner loop, integer and EMAC)
# against their C model, in qemu (cfv4e).  The EMAC one runs on the EMAC
# model (drum_machine/kernel/tools/emacsim): qemu's own EMAC is wrong.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../..
K=$R/drum_machine/kernel
O=${TMPDIR:-/tmp}/efgc.$$
mkdir -p "$O"
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -Os"
$CC -o "$O/g" "$R/jt4000/tools/bench/rt.c" "$H/grain_check.c" "$R/echofield/core/grain_cf.S" -lgcc
$CC -DCHECK_EMAC -Wa,--defsym,EMAC_SIM=1 -Wa,-I"$K/dsplib" -o "$O/ge" "$R/jt4000/tools/bench/rt.c" "$H/grain_check.c" \
    "$R/echofield/core/grain_emac.S" "$K/tools/emacsim/emac_sim.c" -lgcc
qemu-m68k -cpu cfv4e "$O/g"
qemu-m68k -cpu cfv4e "$O/ge"
rm -rf "$O"
