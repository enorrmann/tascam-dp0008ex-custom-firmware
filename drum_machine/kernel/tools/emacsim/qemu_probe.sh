#!/bin/sh
# Shows where qemu-m68k's own EMAC departs from the CFPRM (why emac_sim.c
# exists): run under qemu, each line = expected (manual / chip) vs qemu.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../../..
O=${TMPDIR:-/tmp}/emqp.$$
mkdir -p "$O"
m68k-linux-gnu-gcc -mcpu=5249 -malign-int -nostdlib -static -ffreestanding -fno-builtin -w -Os -o "$O/p" \
    "$R/jt4000/tools/bench/rt.c" "$H/qemu_probe.c" "$H/qemu_probe_cf.S" -lgcc
qemu-m68k -cpu cfv4e "$O/p" || echo "(qemu stopped: the MAC with load faults in qemu)"
rm -rf "$O"
