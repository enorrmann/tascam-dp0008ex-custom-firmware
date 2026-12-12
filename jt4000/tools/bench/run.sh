#!/bin/sh
# Instruction count of a jt4000 engine's render in qemu (ColdFire cfv4e),
# per function.  Counts instructions, not cycles: no SDRAM wait states, no
# EMAC timing (see the memory note: SRAM placement matters more on the unit).
#   tools/bench/run.sh trance <voices> <blocks> [preset]
#   FOCUS=render_voice.constprop.0 KEEP=1 ...: per address in that function,
#   and the binary kept (its path printed) for objdump
# Needs gcc-m68k-linux-gnu, qemu-user.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../..
D=$R/drum_machine/kernel/dsplib
O=${TMPDIR:-/tmp}/jtbench.$$
mkdir -p "$O"
eng=$1; shift
CF="-mcpu=5249 -nostdlib -static -ffreestanding -fno-builtin -DXBENCH -w -I$R/jt4000/eng -I$D"
# the engine at -O2 as in the build (Makefile), its EMAC loops if it has some
m68k-linux-gnu-gcc $CF -O2 -c "$R/jt4000/eng/$eng.c" -o "$O/eng.o"
ASM=; [ -f "$R/jt4000/eng/${eng}_cf.S" ] && ASM="$R/jt4000/eng/${eng}_cf.S"
m68k-linux-gnu-gcc $CF -Os -o "$O/b" "$H/rt.c" "$H/${eng}_bench.c" "$O/eng.o" $ASM \
    "$R/jt4000/host/sdkshim/xeng_guard.c" "$D/fltemac.c" "$D/flttab.c" "$D/dsptab.c" "$D/dsputil.c" "$D/fltemac_cf.S" -lgcc
qemu-m68k -cpu cfv4e -one-insn-per-tb -d exec,nochain -D "$O/log" "$O/b" "$@" > /dev/null
python3 "$H/count.py" "$O/b" "$O/log" "$2" $FOCUS
rm -f "$O/log"
if [ -n "$KEEP" ]; then echo "binary: $O/b"; else rm -rf "$O"; fi
