#!/usr/bin/env python3
"""annotate.py <binary> <run.sh output with FOCUS>: the hot instructions of
the focused function with their count per frame."""
import re, subprocess, sys
b, f = sys.argv[1], sys.argv[2]
hot = {}
for l in open(f):
    m = re.match(r"\s+([0-9a-f]{8})\s+([\d.]+)", l)
    if m:
        hot[int(m.group(1), 16)] = float(m.group(2))
lo, hi = min(hot), max(hot)
d = subprocess.run(["m68k-linux-gnu-objdump", "-d", b, f"--start-address={lo}", f"--stop-address={hi + 8}"],
                   capture_output=True, text=True).stdout
for l in d.splitlines():
    m = re.match(r"([0-9a-f]+):\t[0-9a-f ]+\t(.*)", l)
    if m and int(m.group(1), 16) in hot:
        print(f"{hot[int(m.group(1), 16)]:5.2f} {m.group(1)} {m.group(2)}")
