#!/usr/bin/env python3
"""count.py <elf> <qemu exec log> <blocks> [function]: the instructions run between the first and the last
bench_mark() call, per function, per block of 32 samples (22.05 kHz).  With a function: its hottest addresses too.
sl_bench marks every block: the worst block is shown apart, with its functions (a dropout is one late block,
PORTING.md rule 8: a note-on, a sound change, a per-block cache miss).
The log is qemu-m68k -one-insn-per-tb -d exec,nochain (one line per instruction).
An EMAC instruction built for the model (emac.inc with EMAC_SIM: a 13-instruction wrapper around a call to
emac_sim_op) counts as the one instruction it stands for: the wrapper's jsr is counted, the rest of the wrapper and
the model are not."""
import bisect, collections, re, subprocess, sys

elf, log, blocks = sys.argv[1], sys.argv[2], int(sys.argv[3])
focus = sys.argv[4] if len(sys.argv) > 4 else None
syms = []
for line in subprocess.run(["m68k-linux-gnu-nm", "-n", elf], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW":
        syms.append((int(p[0], 16), p[2]))
addrs = [a for a, _ in syms]
# the EMAC model's wrappers (emac.inc EM_CALL): 7 instructions, jsr emac_sim_op, 5 instructions
ins = []
for line in subprocess.run(["m68k-linux-gnu-objdump", "-d", "--no-show-raw-insn", elf], capture_output=True,
                           text=True, env={"LC_ALL": "C"}).stdout.splitlines():
    m = re.match(r"\s*([0-9a-f]+):\s+(\S+)\s*(.*)", line)
    if m:
        ins.append((int(m.group(1), 16), m.group(2), m.group(3)))
wrap_jsr, wrap_skip = {}, set()
for k, (a, op, arg) in enumerate(ins):
    if op == "jsr" and "<emac_sim_op>" in arg and k >= 7 and k + 6 < len(ins):
        wrap_jsr[a] = ins[k + 1][0]                      # the call: back at the next instruction
        wrap_skip.update(ins[j][0] for j in range(k - 7, k + 6) if j != k)
mark = next(a for a, n in syms if n == "bench_mark")
pc_re = re.compile(r"\[[0-9a-f]+/([0-9a-f]+)/")
inside, hits, per, pcs = False, 0, collections.Counter(), collections.Counter()
blk, blk_fn, worst, worst_fn, worst_i = 0, collections.Counter(), -1, None, 0
skip_to = None
with open(log) as f:
    for line in f:
        m = pc_re.search(line)
        if not m:
            continue
        pc = int(m.group(1), 16) & 0xffffffff
        if pc == mark:
            if inside and blk > worst:
                worst, worst_fn, worst_i = blk, blk_fn, hits - 1
            blk, blk_fn = 0, collections.Counter()
            hits += 1
            inside = 1 <= hits <= blocks
            continue
        if skip_to is not None:                          # inside the EMAC model
            if pc != skip_to:
                continue
            skip_to = None
        if inside and pc in wrap_jsr:
            skip_to = wrap_jsr[pc]
        elif inside and pc in wrap_skip:
            continue
        if inside:
            name = syms[bisect.bisect_right(addrs, pc) - 1][1]
            per[name] += 1
            blk += 1
            blk_fn[name] += 1
            if name == focus or not focus:
                pcs[pc] += 1
total = sum(per.values())
lines = {pc >> 4 for pc in pcs} if not focus else None
print(f"{total / blocks:.0f} instr / block, {total / blocks / 32:.1f} / sample")
if lines is not None:   # the code the blocks run, in 16-byte I-cache lines: past 8 KB (512 lines) the MCF5249's cache
    fn_l = collections.Counter(syms[bisect.bisect_right(addrs, l << 4) - 1][1] for l in lines)   # refills every block
    print(f"code run: {len(lines) * 16} bytes ({len(lines)} lines of 16; I-cache 8192)")
    print("  by function: " + ", ".join(f"{k} {v * 16}" for k, v in fn_l.most_common(12)))
if worst_fn is not None and hits > 2:
    print(f"worst block: #{worst_i} of {blocks}, {worst} instr ({worst / (total / blocks):.2f} x the mean)")
    print("  " + ", ".join(f"{k} {v}" for k, v in worst_fn.most_common(8)))
for name, n in per.most_common(25):
    print(f"  {n / blocks:9.0f} /block  {100 * n / total:5.1f}%  {name}")
if focus:
    print(f"{focus}, per block by address:")
    for pc, n in sorted(pcs.items()):
        if n / blocks >= 8:
            print(f"  {pc:08x} {n / blocks:8.1f}")
