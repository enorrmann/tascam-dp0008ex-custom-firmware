#!/usr/bin/env python3
"""Instructions executed between the two bench_mark() calls of a bench,
per function: count.py <elf> <qemu exec log> <blocks> [function].
With a function: also its hottest addresses (match them with objdump -d).
The log is qemu-m68k -one-insn-per-tb -d exec,nochain (one line per instruction)."""
import bisect, collections, re, subprocess, sys

elf, log, blocks = sys.argv[1], sys.argv[2], int(sys.argv[3])
syms = []
for line in subprocess.run(["m68k-linux-gnu-nm", "-n", elf], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW":
        syms.append((int(p[0], 16), p[2]))
addrs = [a for a, _ in syms]
mark = next(a for a, n in syms if n == "bench_mark")
pc_re = re.compile(r"\[[0-9a-f]+/([0-9a-f]+)/")
inside, hits, per = False, 0, collections.Counter()
focus = sys.argv[4] if len(sys.argv) > 4 else None
pcs = collections.Counter()
with open(log) as f:
    for line in f:
        m = pc_re.search(line)
        if not m:
            continue
        pc = int(m.group(1), 16) & 0xffffffff
        if pc == mark:
            hits += 1
            inside = hits == 1
            continue
        if inside:
            name = syms[bisect.bisect_right(addrs, pc) - 1][1]
            per[name] += 1
            if name == focus:
                pcs[pc] += 1
total = sum(per.values())
print(f"{total} instr, {total / blocks:.0f} / block, {total / blocks / 64:.1f} / frame")
for name, n in per.most_common(15):
    print(f"  {n / blocks / 64:8.1f} /frame  {100 * n / total:5.1f}%  {name}")
if focus:
    print(f"{focus}, per frame by address:")
    for pc, n in sorted(pcs.items()):
        if n / blocks / 64 >= 0.5:
            print(f"  {pc:08x} {n / blocks / 64:6.2f}")
