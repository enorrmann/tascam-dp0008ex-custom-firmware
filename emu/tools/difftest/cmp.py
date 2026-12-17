#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""emu/tools/difftest/cmp.py: compare the emulator's dump with qemu's, case by case (gen.py's format: 15 registers,
the CCR as the branches see it, 512 bytes of buffer). Prints every case that differs, what differs, and the case's instructions.

    cmp.py emu.bin qemu.bin cases.txt [max]
"""
import struct
import sys

a = sys.argv[1:]
hdr = 64
if a[0] == "-r":                                  # (emac.sh: 80 bytes of registers, the accumulators after the CCR)
    hdr = int(a[1])
    a = a[2:]
e, q = open(a[0], "rb").read(), open(a[1], "rb").read()
cases = open(a[2]).read().split("case ")[1:]
mx = int(a[3]) if len(a) > 3 else 10
REC = hdr + 512
names = ["d%d" % i for i in range(8)] + ["a%d" % i for i in range(7)] + ["ccr", "acc0", "acc1", "acc2", "acc3"]
NR = hdr // 4
n = min(len(e), len(q)) // REC
bad = 0
for c in range(n):
    a, b = e[c * REC:(c + 1) * REC], q[c * REC:(c + 1) * REC]
    if a == b:
        continue
    bad += 1
    if bad > mx:
        continue
    ra, rb = struct.unpack(">%dI" % NR, a[:hdr]), struct.unpack(">%dI" % NR, b[:hdr])
    diff = ["%s emu %08x qemu %08x" % (names[i], ra[i], rb[i]) for i in range(NR) if ra[i] != rb[i]]
    mem = [i for i in range(512) if a[hdr + i] != b[hdr + i]]
    print("case %d: %s%s" % (c, "; ".join(diff), ("; buf bytes %s" % mem[:16]) if mem else ""))
    print("    " + cases[c].rstrip().replace("\n", "\n    ") if c < len(cases) else "")
if len(e) != len(q):
    print("lengths differ: emu %d qemu %d (the emulator stopped?)" % (len(e), len(q)))
print("%d cases, %d differ" % (n, bad))
sys.exit(1 if bad or len(e) != len(q) else 0)
