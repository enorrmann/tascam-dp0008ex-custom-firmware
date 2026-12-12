#!/usr/bin/env python3
"""sdram_refs.py <elf> [function ...]: the data that the code in SRAM0 (or
the functions named) reaches by absolute address outside the SRAM: each
access waits on the SDRAM (no data cache on the 5249).  Register-indirect
accesses (pointers) are not seen: check those by hand."""
import collections, re, subprocess, sys

elf, only = sys.argv[1], set(sys.argv[2:])
SRAM = (0xA0000000, 0xA0020000)
syms = []
for l in subprocess.run(["m68k-linux-gnu-nm", "-n", "-S", elf], capture_output=True, text=True).stdout.splitlines():
    f = l.split()
    if len(f) == 4:
        syms.append((int(f[0], 16), int(f[1], 16), f[3]))
def name(a):
    for s, n, nm in syms:
        if s <= a < s + max(n, 1):
            return nm
    return hex(a)
dis = subprocess.run(["m68k-linux-gnu-objdump", "-d", "--no-show-raw-insn", elf], capture_output=True, text=True).stdout
fn, start, refs = None, 0, collections.defaultdict(collections.Counter)
for l in dis.splitlines():
    m = re.match(r"([0-9a-f]+) <(.*)>:", l)
    if m:
        start, fn = int(m.group(1), 16), m.group(2)
        continue
    if not fn or (only and fn not in only) or (not only and not SRAM[0] <= start < SRAM[1]):
        continue
    m = re.match(r"\s*[0-9a-f]+:\s+(\S+)\s+(.*)", l)
    if not m or m.group(1).startswith(("j", "b")):
        continue
    for a in re.findall(r"(?<![#\w])([0-9a-f]{6,8}) <", m.group(2)):
        a = int(a, 16)
        if not SRAM[0] <= a < SRAM[1]:
            refs[fn][name(a)] += 1
for f, c in refs.items():
    print(f"{f}: " + ", ".join(f"{n} x{k}" for n, k in c.most_common()))
