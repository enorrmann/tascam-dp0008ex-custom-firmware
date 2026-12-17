#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""emu/tools/difftest/emacgen.py: random EMAC cases written with the kernel's dsplib/emac.inc macros. Assembled
plainly they are the MCF5249's EMAC instructions (the emulator decodes and runs them); with --defsym EMAC_SIM=1
each calls kernel/tools/emacsim/emac_sim.c, the chip-checked model, under qemu-m68k. emac.sh compares the two.

Each case: MACSR integer (0x00) or fractional (0x20), the accumulators loaded, random MAC / MSAC / MAC.W /
MAC-with-load / MOVE to and from ACC / MOVCLR, then d0-d7 a0-a6, the four accumulators (as MOVE ACC,Rx reads them)
and the 512-byte buffer written out. The CCR is not compared (EMAC operations leave it alone; the model's
macros save it through move from CCR, which qemu gets wrong at times).

    emacgen.py SEED CASES LEN out.S cases.txt
"""
import random
import sys

seed, ncases, nlen = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])
out, lst = sys.argv[4], sys.argv[5]
R = random.Random(seed)
DR = ["%%d%d" % i for i in range(7)]
PTR = ["%a0", "%a1", "%a2"]
ADAT = ["%a3", "%a4", "%a5"]


def reg():                                        # (not the pointers: buf is elsewhere in the model's build)
    return R.choice(DR + ADAT)


def sf():
    return R.choice(["", "", "", "sl", "sr"])


def ins():
    t = R.randrange(10)
    n = R.randrange(4)
    if t in (0, 1, 2):
        s = sf()
        return ["EM_MAC %s, %s, %d%s" % (reg(), reg(), n, ", " + s if s else "")]
    if t == 3:
        s = sf()
        return ["EM_MSAC %s, %s, %d%s" % (reg(), reg(), n, ", " + s if s else "")]
    if t == 4:
        s = sf()
        return ["EM_MACW %s, %s, %s, %s, %d%s" % (reg(), R.choice("lu"), reg(), R.choice("lu"), n, ", " + s if s else "")]
    if t == 5:                                    # MAC with load: rw not the address register
        mode = R.choice(["ind", "inc", "dec", "d16"])
        an = R.choice(PTR)
        rw = R.choice(DR + ADAT)
        disp = R.choice([0, 4, 8, -8, 12, 2])
        return ["EM_MACLD %s, %s, %s, %s, %s, %d, %d" % (reg(), reg(), mode, an, rw, n, disp)]
    if t == 6:
        return ["EM_TOACC %s, %d" % (reg(), n)]
    if t == 7:
        return ["EM_TOACCI %d, %d" % (R.choice([0, 1, -1, 0x7fffffff, -0x80000000, R.getrandbits(31)]), n)]
    if t == 8:
        return ["EM_MOVCLR %d, %s" % (n, R.choice(DR + ADAT))]
    return ["EM_FROMACC %d, %s" % (n, R.choice(DR + ADAT))]


def rnd32():
    return R.choice([0, 1, 0xffffffff, 0x80000000, 0x7fffffff, R.getrandbits(32), R.getrandbits(16),
                     R.getrandbits(16) | 0xffff0000, 1 << R.randrange(31)])


with open(out, "w") as f, open(lst, "w") as L:
    f.write('\t.include "emac.inc"\n\t.text\n\t.globl _start\n_start:\n')
    for c in range(ncases):
        body = []
        for _ in range(nlen):
            body += ins()
        mode = R.choice([0, 0x20])
        L.write("case %d (macsr %#x)\n" % (c, mode) + "".join("    %s\n" % b for b in body))
        f.write("/* case %d */\n" % c)
        f.write("\tlea init,%a0\n\tlea buf,%a1\n\tmove.l #128,%d0\n2:\tmove.l (%a0)+,(%a1)+\n\tsubq.l #1,%d0\n\tbne 2b\n")
        f.write("\tEM_MACSRI %d\n" % mode)
        for k in range(4):
            f.write("\tEM_TOACCI %d, %d\n" % (R.choice([0, R.getrandbits(31), -R.getrandbits(20)]), k))
        f.write("\tlea init+%d,%%a0\n\tmovem.l (%%a0),%%d0-%%d7/%%a3-%%a5\n" % (R.randrange(64) * 4))
        f.write("\tlea buf+%d,%%a0\n\tlea buf+%d,%%a1\n\tlea buf+%d,%%a2\n" % (
            R.randrange(25, 50) * 4, R.randrange(55, 80) * 4, R.randrange(85, 110) * 4))
        for b in body:
            f.write("\t%s\n" % b)
        f.write("\tjsr dump\n")
    f.write("\tmoveq #1,%d0\n\tmoveq #0,%d1\n\ttrap #0\n")
    f.write("""
dump:   lea -80(%sp),%sp
        movem.l %d0-%d7/%a0-%a6,(%sp)
        move.l #buf,%d0             /* the pointers as offsets into buf */
        sub.l %d0,32(%sp)
        sub.l %d0,36(%sp)
        sub.l %d0,40(%sp)
        clr.l 56(%sp)
        clr.l 60(%sp)
        EM_FROMACC 0, %d0
        move.l %d0,64(%sp)
        EM_FROMACC 1, %d0
        move.l %d0,68(%sp)
        EM_FROMACC 2, %d0
        move.l %d0,72(%sp)
        EM_FROMACC 3, %d0
        move.l %d0,76(%sp)
        moveq #4,%d0
        moveq #1,%d1
        move.l %sp,%d2
        moveq #80,%d3
        trap #0
        moveq #4,%d0
        moveq #1,%d1
        move.l #buf,%d2
        move.l #512,%d3
        trap #0
        lea 80(%sp),%sp
        rts
""")
    f.write("\t.data\n\t.align 4\ninit:\n")
    for i in range(128 + 80):
        f.write("\t.long 0x%08x\n" % rnd32())
    f.write("\t.bss\n\t.align 4\nbuf: .space 512\n")
