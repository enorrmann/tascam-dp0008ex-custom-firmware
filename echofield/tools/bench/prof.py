#!/usr/bin/env python3
"""prof.py <elf> <qemu exec log> <blocks> <out.s>: every instruction executed
between the two bench_mark() calls, counted per frame (64 frames a block),
written as the annotated disassembly of every function that ran (hottest
function first).  The log is qemu-m68k -one-insn-per-tb -d exec,nochain."""
import bisect, collections, re, subprocess, sys

elf, log, blocks, out = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
syms = []
for line in subprocess.run(["m68k-linux-gnu-nm", "-n", elf], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW":
        syms.append((int(p[0], 16), p[2]))
addrs = [a for a, _ in syms]
mark = next(a for a, n in syms if n == "bench_mark")
pc_re = re.compile(r"\[[0-9a-f]+/([0-9a-f]+)/")
inside, hits, pcs = False, 0, collections.Counter()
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
            pcs[pc] += 1
per = blocks * 64
fn = collections.Counter()
for pc, n in pcs.items():
    fn[syms[bisect.bisect_right(addrs, pc) - 1][1]] += n
dis = subprocess.run(["m68k-linux-gnu-objdump", "-d", "--no-show-raw-insn", elf], capture_output=True, text=True).stdout
body, cur = collections.defaultdict(list), None
for l in dis.splitlines():
    m = re.match(r"[0-9a-f]+ <(.*)>:", l)
    if m:
        cur = m.group(1)
        continue
    m = re.match(r"\s*([0-9a-f]+):\s+(.*)", l)
    if m and cur:
        body[cur].append((int(m.group(1), 16), m.group(2)))
with open(out, "w") as o:
    tot = sum(fn.values())
    o.write(f"total {tot / per:.1f} instructions / frame\n")
    for name, n in fn.most_common():
        o.write(f"  {n / per:8.1f}  {name}\n")
    for name, n in fn.most_common():
        o.write(f"\n==== {name}  {n / per:.1f} / frame\n")
        for a, ins in body.get(name, []):
            c = pcs.get(a, 0) / per
            o.write(f"{a:8x} {c:7.2f}  {ins}\n" if c else f"{a:8x}          {ins}\n")
