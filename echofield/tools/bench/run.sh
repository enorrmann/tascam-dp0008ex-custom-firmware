#!/bin/sh
# Instruction count of ECHOFIELD's render (ef_render + ef_post) in qemu
# (ColdFire cfv4e), per function: instructions, not cycles (no SDRAM wait
# states, no EMAC timing).  Uses jt4000/tools/bench's runtime and counter.
#   tools/bench/run.sh <grains cap> <blocks> [preset [mode]]
#   PROF=<file>: writes every function's disassembly there, each instruction
#   with its count per frame (the hottest functions first).
# Needs gcc-m68k-linux-gnu, qemu-user.
set -e
H=$(cd "$(dirname "$0")" && pwd)
R=$H/../../..
J=$R/jt4000/tools/bench
D=$R/drum_machine/kernel/dsplib
O=${TMPDIR:-/tmp}/efbench.$$
mkdir -p "$O"
CF="-mcpu=5249 -nostdlib -static -ffreestanding -fno-builtin -w -I$R/echofield/core -I$D"
m68k-linux-gnu-gcc $CF -Os -c "$R/echofield/core/engine.c" -o "$O/eng.o"
m68k-linux-gnu-gcc $CF -Os -c "$R/echofield/core/params.c" -o "$O/par.o"
m68k-linux-gnu-gcc $CF -Os -o "$O/b" "$J/rt.c" "$H/ef_bench.c" "$O/eng.o" "$O/par.o" \
    "$R/echofield/core/grain_cf.S" "$R/echofield/core/fx_cf.S" "$R/echofield/core/fxk_check.c" \
    "$R/echofield/core/grain_emac.S" "$R/echofield/core/fx_emac.S" -Wa,-I"$R/echofield/core" -Wa,-I"$D" \
    "$D/fltemac.c" "$D/flttab.c" "$D/dsptab.c" "$D/dsputil.c" "$D/fltemac_cf.S" -lgcc
# the log streams through a pipe (several GB: never on disk)
mkfifo "$O/log"
if [ -n "$PROF" ]; then   # PROF=<file>: every function's disassembly, counted per instruction
    python3 "$H/prof.py" "$O/b" "$O/log" "$2" "$PROF" > "$O/count.txt" &
else
    python3 "$J/count.py" "$O/b" "$O/log" "$2" $FOCUS > "$O/count.txt" &
fi
qemu-m68k -cpu cfv4e -one-insn-per-tb -d exec,nochain -D "$O/log" "$O/b" "$@"
wait
cat "$O/count.txt"
rm -f "$O/log" "$O/count.txt"
if [ -n "$KEEP" ]; then echo "binary: $O/b"; else rm -rf "$O"; fi
