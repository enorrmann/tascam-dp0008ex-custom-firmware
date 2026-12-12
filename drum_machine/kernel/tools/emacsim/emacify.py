#!/usr/bin/env python3
"""Rewrite the raw EMAC instructions of a ColdFire .S into dsplib/emac.inc's
macros, so an existing loop can be checked under qemu with the EMAC model
(emac_sim.c).  New code should use the macros directly.

    emacify.py in.S out.S
The output includes emac.inc (put dsplib/ on the assembler's -I path).
Forms it knows: mac.l / msac.l Ry,Rx,%accN (with load: Ry,Rx,<ea>,Rw,%accN),
mac.w Ryl/u,Rxl/u,%accN, move.l Ry / #imm,%accN, move.l %accN,Rx,
movclr.l %accN,Rx, move.l Ry / #imm,%macsr, move.l %macsr,Rx.  Anything
else that names an accumulator or MACSR stops it with an error.  Short
branches (b<cc>.s) lose their size: the model's macros are long."""
import re
import sys

R = r'%[ad][0-7]'
EA = r'(?:\((%a[0-7])\)\+|-\((%a[0-7])\)|(-?\w+)\((%a[0-7])\)|\((%a[0-7])\))'


def ea_args(m, base):
    inc, dec, disp, dan, ind = (m.group(base + k) for k in range(5))
    if inc: return 'inc, %s' % inc, '0'
    if dec: return 'dec, %s' % dec, '0'
    if dan: return 'd16, %s' % dan, disp
    return 'ind, %s' % ind, '0'


def conv(ins, ops):
    o = ops.replace(' ', '')
    m = re.fullmatch(r'(%s),(%s),(?:(<<|>>),)?%%acc([0-3])' % (R, R), o)
    if ins in ('mac.l', 'msac.l') and m:
        if m.group(3): raise ValueError('scale factor not modelled')
        return 'EM_%s %s, %s, %s' % ('MAC' if ins == 'mac.l' else 'MSAC', m.group(1), m.group(2), m.group(4))
    m = re.fullmatch(r'(%s),(%s),%s,(%s),%%acc([0-3])' % (R, R, EA, R), o)
    if ins == 'mac.l' and m:
        e, disp = ea_args(m, 3)
        return 'EM_MACLD %s, %s, %s, %s, %s, %s' % (m.group(1), m.group(2), e, m.group(8), m.group(9), disp)
    m = re.fullmatch(r'(%s)([lu]),(%s)([lu]),%%acc([0-3])' % (R, R), o)
    if ins == 'mac.w' and m:
        return 'EM_MACW %s, %s, %s, %s, %s' % m.groups()
    m = re.fullmatch(r'%%acc([0-3]),(%s)' % R, o)
    if ins == 'movclr.l' and m: return 'EM_MOVCLR %s, %s' % m.groups()
    if ins == 'move.l' and m: return 'EM_FROMACC %s, %s' % m.groups()
    m = re.fullmatch(r'(%s|#.+),%%acc([0-3])' % R, o)
    if ins == 'move.l' and m:
        src = m.group(1)
        return ('EM_TOACCI %s, %s' % (src[1:], m.group(2))) if src[0] == '#' else ('EM_TOACC %s, %s' % (src, m.group(2)))
    m = re.fullmatch(r'(%s|#.+),%%macsr' % R, o)
    if ins == 'move.l' and m:
        src = m.group(1)
        return ('EM_MACSRI %s' % src[1:]) if src[0] == '#' else ('EM_MACSR %s' % src)
    m = re.fullmatch(r'%%macsr,(%s)' % R, o)
    if ins == 'move.l' and m: return 'EM_RDMACSR %s' % m.group(1)
    return None


def main():
    src, dst = sys.argv[1], sys.argv[2]
    out = ['        .include "emac.inc"\n']
    for no, line in enumerate(open(src), 1):
        code = line.split('/*')[0]
        m = re.match(r'^(\s*(?:\w+:\s*)?)([a-z.]+)\s+(\S.*?)\s*$', code)
        if m and (re.search(r'%acc|%macsr', code) or m.group(2).startswith(('mac.', 'msac.', 'movclr'))):
            c = conv(m.group(2), m.group(3))
            if c is None:
                sys.exit('%s:%d: EMAC form not known: %s' % (src, no, code.strip()))
            line = '%s%s\n' % (m.group(1) if m.group(1).strip() else '        ', c)
        else:   # the macros are long in the model: let gas size the branches
            line = re.sub(r'^(\s*(?:\w+:\s*)?b(?:ra|sr|eq|ne|lt|le|gt|ge|hi|ls|cc|cs|pl|mi|vc|vs))\.[sb](\s)', r'\1\2', line)
        out.append(line)
    open(dst, 'w').write(''.join(out))


main()
