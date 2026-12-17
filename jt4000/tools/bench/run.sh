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
# EMACSIM=1: the C code's EMAC forms (kernel cfint.h) on the kernel's EMAC model (tools/emacsim: the chip's
# arithmetic, not qemu's), the C filter, no count: prints the output's hash; CF_NO_EMAC=1 the same with their C
# models. Equal hashes: the EMAC forms are exact (give the 5th arg 0 to both: the asm loops' C models)
SIM=
[ -n "$CF_NO_EMAC" ] && BENCH_CF="$BENCH_CF -DCF_NO_EMAC -DEMAC_CHECK"
[ -n "$EMACSIM" ] && BENCH_CF="$BENCH_CF -DEMAC_CHECK -Wa,--defsym,EMAC_SIM=1" && SIM="$R/drum_machine/kernel/tools/emacsim/emac_sim.c"
CF="-mcpu=5249 -malign-int $BENCH_CF -nostdlib -static -ffreestanding -fno-builtin -DXBENCH -w -I$R/jt4000/eng -I$D"
# the engine at -O2 as in the build (Makefile), its EMAC loops if it has some
m68k-linux-gnu-gcc $CF -O2 -c "$R/jt4000/eng/$eng.c" -o "$O/eng.o"
ASM=; [ -f "$R/jt4000/eng/${eng}_cf.S" ] && ASM="$R/jt4000/eng/${eng}_cf.S"
# an engine without a bench of its own: an xhost one (ACID, ACID2 ...), xeng_bench.c with xhost, xdsp, xport
BENCH="$H/${eng}_bench.c"
if [ ! -f "$BENCH" ]; then
    BENCH="$H/xeng_bench.c -DXENG=xeng_$eng"
    for f in xhost xdsp xport; do m68k-linux-gnu-gcc $CF -O2 -c "$R/jt4000/eng/$f.c" -o "$O/$f.o"; ASM="$ASM $O/$f.o"; done
fi
m68k-linux-gnu-gcc $CF -Os -o "$O/b" "$H/rt.c" $BENCH "$O/eng.o" $ASM \
    "$R/jt4000/host/sdkshim/xeng_guard.c" "$D/fltemac.c" "$D/flttab.c" "$D/dsptab.c" "$D/dsputil.c" "$D/fltemac_cf.S" $SIM -lgcc
if [ -n "$EMACSIM$CF_NO_EMAC" ]; then qemu-m68k -cpu cfv4e "$O/b" "$@"; rm -rf "$O"; exit; fi
qemu-m68k -cpu cfv4e -one-insn-per-tb -d exec,nochain -D "$O/log" "$O/b" "$@" > /dev/null
python3 "$H/count.py" "$O/b" "$O/log" "$2" $FOCUS
rm -f "$O/log"
if [ -n "$KEEP" ]; then echo "binary: $O/b"; else rm -rf "$O"; fi
