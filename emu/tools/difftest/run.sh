#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/difftest/run.sh [seeds] [cases] [len]: the core's integer instructions against qemu-m68k (README.md).
# Each seed: gen.py's random cases, assembled for -mcpu=5249, run in qemu-m68k -cpu m5208 and in out/cfrun, compared.
set -e
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/../.." && pwd)
seeds=${1:-5} cases=${2:-1000} len=${3:-16}
w=${TMPDIR:-/tmp}/emu-difftest.$$
mkdir -p "$w"
trap 'rm -rf "$w"' EXIT
command -v qemu-m68k >/dev/null || { echo "difftest: no qemu-m68k (apt install qemu-user)"; exit 2; }
make -s -C "$emu" out/cfrun
fail=0
s=1
while [ "$s" -le "$seeds" ]; do
    python3 "$here/gen.py" "$s" "$cases" "$len" "$w/t.S" "$w/t.txt"
    m68k-linux-gnu-as -mcpu=5249 -o "$w/t.o" "$w/t.S"
    m68k-linux-gnu-ld -Ttext=0x10000 -o "$w/t.elf" "$w/t.o"
    qemu-m68k -cpu m5208 "$w/t.elf" > "$w/q.bin"
    "$emu/out/cfrun" "$w/t.elf" > "$w/e.bin" || true
    printf 'seed %d: ' "$s"
    python3 "$here/cmp.py" "$w/e.bin" "$w/q.bin" "$w/t.txt" 5 || fail=1
    s=$((s + 1))
done
[ $fail = 0 ] && echo "difftest: ok" || { echo "difftest: FAILED"; exit 1; }
