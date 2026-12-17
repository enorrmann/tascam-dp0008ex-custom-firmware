#!/usr/bin/env python3
"""The engines' code copied to SRAM (core/engines.c eng_code, PORTING.md rule 24): the sizes and the check.

  ovl.py sl0.elf obj.o    prints the link options --defsym=ovl_sz_<fn>=<size> for every function the core asks the
                          size of (a weak symbol ovl_sz_<fn>, undefined in obj.o: the link drops it), after checking that
                          each one runs anywhere: no absolute reference into its own body (it has relative branches
                          and PC-relative switch tables; calls out to absolute addresses stay valid in a copy)
  ovl.py --check sl.elf   the final link: every ovl_sz_<fn> still equals <fn>'s size

Exit status 1 with a message when a function is missing, not position independent, or changed size.
"""
import re
import subprocess
import sys

CROSS = 'm68k-linux-gnu-'


def syms(elf):
    out = subprocess.run([CROSS + 'nm', '-S', elf], capture_output=True, text=True, check=True).stdout
    fn, ovl, weak = {}, {}, []
    for line in out.splitlines():
        p = line.split()
        if len(p) == 2 and p[0] in ('w', 'v') and p[1].startswith('ovl_sz_'):
            weak.append(p[1][7:])
        elif len(p) == 3 and p[2].startswith('ovl_sz_'):
            ovl[p[2][7:]] = int(p[0], 16)
        elif len(p) == 4 and p[2] in 'tT':
            fn[p[3]] = (int(p[0], 16), int(p[1], 16))
    return fn, ovl, weak


def self_refs(elf, name, start, size):
    """the instructions of name that hold an absolute address inside it"""
    out = subprocess.run([CROSS + 'objdump', '-d', '--no-show-raw-insn', '--start-address=%#x' % start,
                          '--stop-address=%#x' % (start + size), elf], capture_output=True, text=True, check=True).stdout
    bad = []
    for line in out.splitlines():
        m = re.match(r'^\s*([0-9a-f]+):\t(\S+)\s*(.*)$', line)
        if not m:
            continue
        ins, ops = m.group(2), m.group(3)
        if re.match(r'(b[a-z]+|db[a-z]+)(\.[bswl])?$', ins) or '%pc@' in ops:
            continue                                  # relative: a branch, a PC-relative operand
        for h in re.findall(r'(?:0x|#)?\b([0-9a-f]{5,8})\b', ops):
            if start <= int(h, 16) < start + size:
                bad.append(line.strip())
    return bad


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--check':
        fn, ovl, weak = syms(sys.argv[2])
        err = [n for n, v in ovl.items() if n not in fn or fn[n][1] != v]
        if err:
            sys.exit('ovl.py: sizes changed or missing after the final link: %s' % ', '.join(err))
        print('ovl.py: %d functions copied to SRAM by size, all match' % len(ovl), file=sys.stderr)
        return
    elf = sys.argv[1]
    fn, ovl, _ = syms(elf)
    weak = syms(sys.argv[2])[2]
    err = []
    for n in sorted(set(weak) | set(ovl)):
        if n not in fn:
            err.append('%s: no such function (inlined, renamed .isra / .constprop?)' % n)
            continue
        bad = self_refs(elf, n, *fn[n])
        if bad:
            err.append('%s: absolute references into itself:\n    %s' % (n, '\n    '.join(bad)))
            continue
        print('--defsym=ovl_sz_%s=%#x' % (n, fn[n][1]))
    if err:
        sys.exit('ovl.py: ' + '\n'.join(err))


if __name__ == '__main__':
    main()
