#!/usr/bin/env python3
"""sramsize.py <elf>: the SRAM areas' use (the 5249 has no data cache: what
the engine reads every sample must be there) against kernel.ld's limits,
and the largest symbols of each."""
import subprocess, sys

AREAS = [(".sram", 0xA0000000, 0xA0008000, "SRAM0 code+data (copied at boot)"),
         (".sram1", 0xA0010000, 0xA0017000, "SRAM1 (NOLOAD)"),
         (".sram1m", 0xA0017000, 0xA0017FF0, "SRAM1 middle (NOLOAD)"),
         (".sram1hi", 0xA0018000, 0xA001D000, "SRAM1 high (NOLOAD)"),
         (".sram1x", 0xA001D000, 0xA0020000, "SRAM1 top code+data (copied at boot)")]
elf = sys.argv[1]
nm = subprocess.run(["m68k-linux-gnu-nm", "-S", "--size-sort", elf], capture_output=True, text=True).stdout
syms = []
for l in nm.splitlines():
    f = l.split()
    if len(f) == 4:
        syms.append((int(f[0], 16), int(f[1], 16), f[3]))
hdr = subprocess.run(["m68k-linux-gnu-objdump", "-h", elf], capture_output=True, text=True).stdout
size = {}
for l in hdr.splitlines():
    f = l.split()
    if len(f) >= 4 and f[0].isdigit():
        size[f[1]] = int(f[2], 16)
for name, lo, hi, what in AREAS:
    used = size.get(name, 0)
    print(f"{name:9s} {used:6d} / {hi - lo:6d} bytes, {hi - lo - used:6d} free  {what}")
    top = sorted([s for s in syms if lo <= s[0] < hi], key=lambda s: -s[1])[:6]
    print("          " + ", ".join(f"{n} {sz}" for _, sz, n in top))
