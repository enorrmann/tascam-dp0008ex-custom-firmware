#!/bin/sh
# port/slk.h's loops (FM6 operators, the FM6 voice out) against their C models in qemu (cfv4e): the integer forms
# (port/slk_c.c) natively, the EMAC forms (port/slk_emac.S) on the EMAC model (drum_machine/kernel/tools/emacsim).
# Needs build/gen/felucca_tables.h (make).
set -e
H=$(cd "$(dirname "$0")" && pwd)
S=$H/../..
R=$S/..
K=$R/drum_machine/kernel
O=${TMPDIR:-/tmp}/slkc.$$
mkdir -p "$O"
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -O2 -DSLK_NO_SELECT -I$K/dsplib -Wa,-I$K/dsplib -I$S/port -I$S/build/gen"
$CC -Wa,--defsym,EMAC_SIM=1 -Wa,-I"$K/dsplib" -o "$O/c" "$R/jt4000/tools/bench/rt.c" "$H/check.c" "$S/port/slk_check.c" \
    "$S/port/slk_c.c" "$S/port/slk_emac.S" "$K/tools/emacsim/emac_sim.c" "$S/port/lib64.c" -lgcc
qemu-m68k -cpu cfv4e "$O/c"
rm -rf "$O"
