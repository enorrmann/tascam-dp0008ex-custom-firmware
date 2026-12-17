#!/bin/sh
# SLOOP's render in qemu (cfv4e), counted per function (count.py).  Needs make (build/gen), gcc-m68k-linux-gnu,
# qemu-user.  tools/bench/run.sh ENGINE PRESET VOICES DRUMS KIT [WARM BLOCKS [RETRIG]]   (sl_bench.c)
# The EMAC runs on the kernel's model (qemu's own is wrong: kernel tools/emacsim), each instruction counted as one
#   FOCUS=<function>: its hottest addresses too; KEEP=1: the binary kept (for objdump)
set -e
H=$(cd "$(dirname "$0")" && pwd)
S=$H/../..
R=$S/..
K=$R/drum_machine/kernel
O=${TMPDIR:-/tmp}/slbench.$$
mkdir -p "$O"
INC="-I$K/include/libc -I$K/include -I$K/config -I$K/port -I$K/dsplib -Wa,-I$K/dsplib -I$S/port -I$S/core -I$S/build/gen"
GCCINC=$(m68k-linux-gnu-gcc -print-file-name=include)
m68k-linux-gnu-gcc -mcpu=5249 -malign-int ${OPT:--O2} -std=gnu11 -nostdlib -nostdinc -isystem "$GCCINC" -static -ffreestanding -fno-builtin -w \
    -Wa,--defsym,EMAC_SIM=1 $INC -o "$O/b" "$R/jt4000/tools/bench/rt.c" "$H/sl_bench.c" "$S/port/lib64.c" \
    "$S/port/slk_emac.S" "$K/tools/emacsim/emac_sim.c" -lgcc
WARM=${6:-200}
BLOCKS=${7:-100}
mkfifo "$O/log"
python3 "$H/count.py" "$O/b" "$O/log" "$BLOCKS" $FOCUS > "$O/count.txt" &
qemu-m68k -cpu cfv4e -one-insn-per-tb -d exec,nochain -D "$O/log" "$O/b" "$1" "$2" "$3" "$4" "$5" "$WARM" "$BLOCKS" "${8:-0}" > /dev/null
wait
cat "$O/count.txt"
rm -f "$O/log" "$O/count.txt"
if [ -n "$KEEP" ]; then echo "binary: $O/b"; else rm -rf "$O"; fi
