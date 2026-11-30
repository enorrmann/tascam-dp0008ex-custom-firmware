#!/usr/bin/env python3
"""Sanity checks on build/kernel.bin: vector table, header, size, and the
LZSS-compressed size (what it will cost in the flash image)."""
import os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "fwkit"))

BASE = 0x00600000
elf, binf = sys.argv[1], sys.argv[2]
b = open(binf, "rb").read()
sp, pc = struct.unpack(">II", b[:8])
magic, size, start, _ = struct.unpack(">4sIII", b[0x400:0x410])
err = []
if magic != b"DPK1": err.append(f"bad header magic {magic!r}")
if size != len(b): err.append(f"header size {size} != file {len(b)}")
if pc != start or not BASE <= pc < BASE + len(b): err.append(f"entry {pc:#x} outside image")
if not BASE + len(b) < sp <= 0x800000 or sp & 3: err.append(f"bad initial SP {sp:#x}")
for i in range(2, 256):
    v = struct.unpack_from(">I", b, 4 * i)[0]
    if not BASE <= v < BASE + len(b) or v & 1:
        err.append(f"vector {i} = {v:#x}")
try:
    from fwlib import lzss
    c = len(lzss.encode(b))
    comp = f", LZSS {c} B ({c/1024:.1f} KB)"
except Exception as e:  # fwkit not importable: skip
    comp = f" (LZSS size unknown: {e})"
print(f"kernel.bin: {len(b)} B, entry {pc:#x}, SP {sp:#x}{comp}")
if err:
    print("\n".join("ERROR: " + e for e in err)); sys.exit(1)
