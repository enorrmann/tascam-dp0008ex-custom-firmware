#!/bin/sh
# SPDX-License-Identifier: MIT
# emu/tools/difftest/bisect.sh SEED CASE [cases] [len]: replay one differing case of run.sh as its prefixes and show
# the first instruction where the emulator and qemu part, with both states before and after it.
set -e
here=$(cd "$(dirname "$0")" && pwd)
emu=$(cd "$here/../.." && pwd)
w=${TMPDIR:-/tmp}/emu-bisect.$$
mkdir -p "$w"
trap 'rm -rf "$w"' EXIT
python3 "$here/gen.py" "$1" "${3:-1000}" "${4:-16}" "$w/t.S" "$w/t.txt" "$2"
m68k-linux-gnu-as -mcpu=5249 -o "$w/t.o" "$w/t.S"
m68k-linux-gnu-ld -Ttext=0x10000 -o "$w/t.elf" "$w/t.o"
qemu-m68k -cpu m5208 "$w/t.elf" > "$w/q.bin"
"$emu/out/cfrun" "$w/t.elf" > "$w/e.bin" || true
python3 - "$w/e.bin" "$w/q.bin" "$w/t.txt" <<'PY'
import struct, sys
e, q = open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read()
cases = open(sys.argv[3]).read().split("case ")[1:]
R = 576
nm = ["d%d" % i for i in range(8)] + ["a%d" % i for i in range(7)] + ["ccr"]
for c in range(len(e) // R):
    if e[c * R:(c + 1) * R] != q[c * R:(c + 1) * R]:
        body = cases[c].split("\n")[1:]
        body = [b.strip() for b in body if b.strip()]
        print("first difference after: %s" % [b for b in body if b != "1:"][-1])
        print("  (the case's last lines: %s)" % " ; ".join(body[-5:]))
        if c:
            r = struct.unpack(">16I", e[(c - 1) * R:(c - 1) * R + 64])
            print("  before:     " + " ".join("%s=%08x" % (nm[i], r[i]) for i in range(16)))
        for f, n in ((e, "emu "), (q, "qemu")):
            r = struct.unpack(">16I", f[c * R:c * R + 64])
            print("  after %s: " % n + " ".join("%s=%08x" % (nm[i], r[i]) for i in range(16)))
        break
else:
    print("no difference")
PY
