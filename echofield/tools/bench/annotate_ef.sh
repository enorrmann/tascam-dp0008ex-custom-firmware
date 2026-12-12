#!/bin/sh
# Per-instruction profile of one function of the ECHOFIELD render (qemu):
#   tools/bench/annotate_ef.sh <function> [grains cap] [preset]
# prints the instructions executed >= 0.5 times a frame, with the counts.
set -e
H=$(cd "$(dirname "$0")" && pwd)
F=$1; T=${TMPDIR:-/tmp}
FOCUS=$F KEEP=1 "$H/run.sh" ${2:-16} 50 ${3:-0} > "$T/efprof.txt" 2>&1
B=$(grep binary: "$T/efprof.txt" | awk '{print $2}')
m68k-linux-gnu-objdump -d "$B" | awk "/<$F>:/,/^\$/" > "$T/efprof.s"
python3 - "$T/efprof.txt" "$T/efprof.s" <<'PY'
import re, sys
prof = {}
for l in open(sys.argv[1]):
    m = re.match(r'\s+([0-9a-f]{8})\s+([0-9.]+)', l)
    if m: prof[int(m.group(1), 16)] = float(m.group(2))
tot = 0
for l in open(sys.argv[2]):
    m = re.match(r'([0-9a-f]{8}):\s+(?:[0-9a-f]{4} )+\s*(.*)', l)
    if m:
        a = int(m.group(1), 16); c = prof.get(a, 0); tot += c
        if c >= 0.5: print(f"{a:x} {c:6.2f} {m.group(2)}")
print('total / frame', round(tot, 1))
PY
rm -rf "$(dirname "$B")"
