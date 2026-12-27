#!/usr/bin/env python3
"""The calls and jumps between functions in a port's SRAM code, by encoding (k2.1, OPTIMIZATIONS.md §2f).

  sramcalls.py ELF

A call or a jump inside one section is PC-relative (jsr (d16,pc) / bsr.w / bra.w, 4 B); between sections the
assembler cannot know the distance and writes it absolute (jsr / jmp xxx.L, 6 B).  The script counts both, and the
absolute ones whose target lies within +-32 KB: what one section, LTO or a relaxer could shorten (2 B each).  The
last line counts the absolute calls in the SDRAM code (.text), the I-cache's footprint.
"""
import collections
import re
import subprocess
import sys

CROSS = 'm68k-linux-gnu-'


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    elf = sys.argv[1]
    d = subprocess.run([CROSS + 'objdump', '-d', '--section=.sram', '--section=.sram1x', elf],
                       capture_output=True, text=True).stdout
    fn, kinds, near, far, ex = None, collections.Counter(), 0, 0, collections.Counter()
    for line in d.splitlines():
        m = re.match(r'([0-9a-f]+) <([^>]+)>:', line)
        if m:
            fn = m.group(2)
            continue
        m = re.match(r'\s*([0-9a-f]+):\s+((?:[0-9a-f]{4} )+)\s+(\S+)\s+(.*)', line)
        if not m or not fn:
            continue
        op, arg = m.group(3), m.group(4)
        t = re.search(r'([0-9a-f]+) <([^>+]+)(\+0x[0-9a-f]+)?>', arg)
        if not t or t.group(2) == fn:
            continue
        kind = 'call' if op.startswith(('jsr', 'bsr')) else 'jump' if op.startswith(('jmp', 'bra')) else None
        if not kind:
            continue
        size = len(m.group(2).split()) * 2
        kinds[(kind, op, size)] += 1
        if op in ('jsr', 'jmp') and size == 6:
            if abs(int(t.group(1), 16) - (int(m.group(1), 16) + 2)) < 32768:
                near += 1
                ex[t.group(2)] += 1
            else:
                far += 1
    for (kind, op, size), n in sorted(kinds.items()):
        print('%-5s %-6s %d B x%d' % (kind, op, size, n))
    print('absolute within +-32 KB: %d (%d B to gain), far (the SDRAM or the other bank): %d  %s' % (
        near, 2 * near, far, ', '.join('%s %d' % kv for kv in ex.most_common(6))))
    t = subprocess.run([CROSS + 'objdump', '-d', '--section=.text', elf], capture_output=True, text=True).stdout
    print('SDRAM code: %d absolute calls (jsr xxx.L)' % len(re.findall(r'^\s+[0-9a-f]+:\s+4eb9 ', t, re.M)))


if __name__ == '__main__':
    main()
