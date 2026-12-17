#!/bin/sh
# fx_cf.S and fx_emac.S (the effects chain's and ef_post's loops, integer
# and EMAC) against their C models (core/fxk.h), in qemu (cfv4e).  The
# EMAC one runs on the EMAC model (drum_machine/kernel/tools/emacsim):
# qemu's own EMAC is wrong.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../..
K=$R/drum_machine/kernel
O=${TMPDIR:-/tmp}/effc.$$
mkdir -p "$O"
CC="m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -Os -I$R/echofield/core -Wa,-I$R/echofield/core -Wa,-I$K/dsplib"
$CC -o "$O/f" "$R/jt4000/tools/bench/rt.c" "$H/fx_check.c" "$R/echofield/core/fx_cf.S" -lgcc
$CC -DCHECK_EMAC -Wa,--defsym,EMAC_SIM=1 -o "$O/fe" "$R/jt4000/tools/bench/rt.c" "$H/fx_check.c" \
    "$R/echofield/core/fx_emac.S" "$R/echofield/core/fx_cf.S" "$K/tools/emacsim/emac_sim.c" -lgcc
qemu-m68k -cpu cfv4e "$O/f"
qemu-m68k -cpu cfv4e "$O/fe"
rm -rf "$O"
