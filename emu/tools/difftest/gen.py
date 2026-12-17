#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""emu/tools/difftest/gen.py: random ColdFire ISA_A (+ the hardware divide) test cases, as gcc -mcpu=5249 emits
them, for the emulator's core against qemu-m68k (README.md).

Each case sets every register and a 512-byte buffer from fixed random values, runs N random instructions, and
writes d0-d7 a0-a6, the CCR and the buffer to stdout (Linux write). The listing (cases.txt) says what each case ran.

    gen.py SEED CASES LEN out.S cases.txt [CASE]

With CASE, the output holds that case's prefixes instead (1, 2, ... of its lines), to find the first instruction
where the emulator and qemu part (run.sh -b).
"""
import random
import sys

seed, ncases, nlen = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])
out, lst = sys.argv[4], sys.argv[5]
bisect = int(sys.argv[6]) if len(sys.argv) > 6 else -1
R = random.Random(seed)

D = ["%%d%d" % i for i in range(7)]          # d7: the index register (kept small)
PTR = ["%a0", "%a1", "%a2"]                   # pointers into buf
ADAT = ["%a3", "%a4", "%a5"]                  # address registers holding data
CC = ["t", "f", "hi", "ls", "cc", "cs", "ne", "eq", "vc", "vs", "pl", "mi", "ge", "lt", "gt", "le"]


def imm(sz):
    v = R.choice([0, 1, -1, 0x7f, 0x80, 0x7fff, 0x8000, 0x7fffffff, -0x80000000, R.randint(-0x80000000, 0x7fffffff),
                  R.randint(-300, 300)])
    if sz == "b":
        return "#%d" % (v & 0xff)
    if sz == "w":
        return "#%d" % (v & 0xffff)
    return "#%d" % v


def ea_mem(sz, kinds=("ind", "inc", "dec", "d16", "idx", "abs")):
    k = R.choice(kinds)
    p = R.choice(PTR)
    if k == "ind":
        return [], "(%s)" % p
    if k == "inc":
        return [], "(%s)+" % p
    if k == "dec":
        return [], "-(%s)" % p
    if k == "d16":
        return [], "%d(%s)" % (R.randint(-40, 40), p)
    if k == "idx":
        sc = R.choice([1, 2, 4])
        return ["andi.l #0x1c,%d7"], "%d(%s,%%d7.l*%d)" % (R.randint(-20, 20), p, sc)
    return [], "buf+%d" % R.randint(0, 500)


def ea_src(sz, an=True, immok=True):
    r = R.random()
    if r < 0.3:
        return [], R.choice(D)
    if r < 0.38 and an and sz != "b":
        return [], R.choice(PTR + ADAT)
    if r < 0.48 and immok:
        return [], imm(sz)
    return ea_mem(sz)


def ins():
    """one instruction (with what it needs before it), as assembler lines"""
    t = R.randrange(32)
    sz = R.choice(["b", "w", "l"])
    dn, dm = R.choice(D), R.choice(D)
    if t == 0:                                    # add/sub/and/or <ea>,Dn (and/or: no An source)
        op = R.choice(["add", "sub", "and", "or"])
        pre, s = ea_src("l", an=op in ("add", "sub"))
        return pre + ["%s.l %s,%s" % (op, s, dn)]
    if t == 1:                                    # add/sub/and/or/eor Dn,<mem>
        pre, d = ea_mem("l")
        return pre + ["%s.l %s,%s" % (R.choice(["add", "sub", "and", "or", "eor"]), dn, d)]
    if t == 2:
        return ["%s.l %s,%s" % (R.choice(["addi", "subi", "andi", "ori", "eori", "cmpi"]), imm("l"), dn)]
    if t == 3:                                    # addq/subq
        r = R.random()
        if r < 0.4:
            d = dn
        elif r < 0.6:
            d = R.choice(ADAT)
        else:
            pre, d = ea_mem("l")
            return pre + ["%s.l #%d,%s" % (R.choice(["addq", "subq"]), R.randint(1, 8), d)]
        return ["%s.l #%d,%s" % (R.choice(["addq", "subq"]), R.randint(1, 8), d)]
    if t == 4:
        return ["%s.l %s,%s" % (R.choice(["addx", "subx"]), dm, dn)]
    if t == 5:
        return ["%s.l %s" % (R.choice(["neg", "negx", "not"]), dn)]
    if t == 6:
        return ["%s %s" % (R.choice(["ext.w", "ext.l", "extb.l", "swap"]), dn)]
    if t == 7:                                    # clr
        if R.random() < 0.4:
            return ["clr.%s %s" % (sz, dn)]
        pre, d = ea_mem(sz)
        return pre + ["clr.%s %s" % (sz, d)]
    if t == 8:                                    # tst
        pre, s = ea_src(sz, an=False, immok=False)
        return pre + ["tst.%s %s" % (sz, s)]
    if t == 9:                                    # cmp / cmpa
        pre, s = ea_src("l")
        if R.random() < 0.3:
            return pre + ["cmpa.l %s,%s" % (s, R.choice(ADAT + PTR))]
        return pre + ["cmp.l %s,%s" % (s, dn)]
    if t in (10, 11, 12):                         # move
        pre, s = ea_src(sz, an=(sz != "b"))
        simple = s.startswith("%") or s.startswith("(") or s.startswith("-(")
        r = R.random()
        if r < 0.3:
            d = dn
        elif r < 0.4 and sz != "b":
            return pre + ["movea.%s %s,%s" % (sz, s, R.choice(ADAT))]
        elif simple:
            p2, d = ea_mem(sz)
            pre = pre + p2
        else:
            p2, d = ea_mem(sz, ("ind", "inc", "dec"))
            pre = pre + p2
        return pre + ["move.%s %s,%s" % (sz, s, d)]
    if t == 13:
        return ["moveq #%d,%s" % (R.randint(-128, 127), dn)]
    if t == 14:                                   # lea
        pre, s = ea_mem("l", ("ind", "d16", "idx", "abs"))
        return pre + ["lea %s,%s" % (s, R.choice(ADAT))]
    if t == 15:                                   # mul.w
        pre, s = ea_src("w", an=False)
        return pre + ["%s.w %s,%s" % (R.choice(["mulu", "muls"]), s, dn)]
    if t == 16:                                   # mul.l
        pre, s = ea_src("l", an=False, immok=False) if R.random() < 0.5 else ([], dm)
        if "idx" in s or "buf" in s or "d7." in s:
            pre, s = [], dm
        return pre + ["%s.l %s,%s" % (R.choice(["mulu", "muls"]), s, dn)]
    if t == 17:                                   # div.w (divisor never 0)
        # qemu sets N when a divs overflows (old 68k behaviour; the CFPRM: cleared): a divide that may overflow is
        # followed by a tst, so that only its registers are compared; one that cannot (the dividend masked) keeps
        # its flags
        op = R.choice(["divu", "divs"])
        safe = R.random() < 0.6
        pre = ["andi.l #0x7fff,%s" % dn] if safe else []
        post = [] if safe else ["tst.l %d7"]
        if R.random() < 0.5 and dm != dn:
            return pre + ["ori.l #1,%s" % dm, "andi.l #-3,%s" % dm, "%s.w %s,%s" % (op, dm, dn)] + post
        return pre + ["%s.w #%d,%s" % (op, R.choice([1, 3, 7, 100, 0x7fff, -5 & 0xffff]), dn)] + post
    if t == 18:                                   # div.l / rem.l
        dw = R.choice(D)
        while dw == dm:
            dw = R.choice(D)
        op = R.choice(["divu.l", "divs.l", "remu.l", "rems.l"])
        if op.startswith("rem"):
            dx = R.choice([x for x in D if x not in (dw, dm)])
            return ["ori.l #1,%s" % dm, "andi.l #-3,%s" % dm, "%s %s,%s:%s" % (op, dm, dw, dx)]
        return ["ori.l #1,%s" % dm, "andi.l #-3,%s" % dm, "%s %s,%s" % (op, dm, dw)]
    if t in (19, 20):                             # shifts
        op = R.choice(["asl", "asr", "lsl", "lsr"])
        if R.random() < 0.5:
            return ["%s.l #%d,%s" % (op, R.randint(1, 8), dn)]
        if R.random() < 0.5:
            return ["andi.l #0x3f,%s" % dm, "%s.l %s,%s" % (op, dm, dn)] if dm != dn else ["%s.l %s,%s" % (op, dm, dn)]
        return ["%s.l %s,%s" % (op, dm, dn)]
    if t in (21, 22):                             # bit operations
        op = R.choice(["btst", "bset", "bclr", "bchg"])
        if R.random() < 0.5:
            b = "#%d" % R.randint(0, 31) if R.random() < 0.5 else dm
            return ["%s %s,%s" % (op, b, dn)]
        pre, d = ea_mem("b", ("ind", "inc", "dec", "d16")) if R.random() < 0.5 else ea_mem("b")
        b = "#%d" % R.randint(0, 7) if R.random() < 0.5 else dm
        if b.startswith("#") and ("d7." in d or "buf" in d):
            pre, d = ea_mem("b", ("ind", "d16"))
        return pre + ["%s %s,%s" % (op, b, d)]
    if t == 23:                                   # scc
        return ["s%s %s" % (R.choice(CC), dn)]
    if t in (24, 25):                             # bcc
        c = R.choice(CC[2:] + ["ra"])
        return ["b%s.s 1f" % c, "addq.l #1,%s" % dn, "1:"]
    if t == 26:                                   # movem
        regs = sorted(R.sample(range(7), R.randint(1, 5)))
        rl = "/".join("%%d%d" % i for i in regs)
        base = "%d(%s)" % (R.choice([0, 4, 8, -16]), R.choice(PTR)) if R.random() < 0.5 else "(%s)" % R.choice(PTR)
        if R.random() < 0.5:
            return ["movem.l %s,%s" % (rl, base)]
        return ["movem.l %s,%s" % (base, rl)]
    if t == 27:                                   # to the CCR (qemu's move from CCR can lose C and V: not tested)
        if R.random() < 0.5:
            return ["move.w #%d,%%ccr" % R.randint(0, 31)]
        return ["move.w %s,%%ccr" % dn]
    if t == 28:
        return ["link.w %%a6,#%d" % -R.choice([0, 4, 8, 12]), "move.l %s,-4(%%a6)" % dn, "unlk %a6"]
    if t == 29:                                   # an arithmetic
        pre, s = ea_src("l")
        return pre + ["%s.l %s,%s" % (R.choice(["adda", "suba"]), s, R.choice(ADAT))]
    if t == 30:                                   # bytes through A7: -(A7) / (A7)+ by one (gcc: move.b + subq #3)
        if R.random() < 0.5:
            return ["move.b %s,-(%%sp)" % dn, "move.b (%%sp)+,%s" % dm]
        return ["move.b %s,-(%%sp)" % dn, "subq.l #3,%sp", "move.l (%%sp)+,%s" % dm]
    pre, s = ea_src("w", an=True)                 # movea.w (ColdFire: no adda.w / suba.w)
    return pre + ["movea.w %s,%s" % (s, R.choice(ADAT))]


def rnd32():
    return R.choice([0, 1, 0xffffffff, 0x80000000, 0x7fffffff, R.getrandbits(32), R.getrandbits(8), R.getrandbits(16)])


cases = []
for c in range(ncases):
    body = []
    for _ in range(nlen):
        body += ins()
    setup = (R.randrange(64) * 4, R.randrange(100, 200), R.randrange(220, 320), R.randrange(340, 440), R.randint(0, 31))
    cases.append((setup, body))
if bisect >= 0:                                   # the case's prefixes, up to each instruction (labels kept whole)
    setup, body = cases[bisect]
    cut = [i + 1 for i, b in enumerate(body) if not (b.startswith("b") and b.endswith(" 1f")) and not b.startswith("link")
           and not (i and body[i - 1].startswith("link"))]
    cases = [(setup, body[:k] + (["1:"] if any(x.endswith(" 1f") for x in body[:k]) and body[k - 1] != "1:" else [])) for k in cut]
with open(out, "w") as f, open(lst, "w") as L:
    f.write("\t.text\n\t.globl _start\n_start:\n")
    for c, (setup, body) in enumerate(cases):
        L.write("case %d\n" % c + "".join("    %s\n" % b for b in body))
        f.write("/* case %d */\n" % c)
        f.write("\tlea init,%a0\n\tlea buf,%a1\n\tmove.l #128,%d0\n2:\tmove.l (%a0)+,(%a1)+\n\tsubq.l #1,%d0\n\tbne.s 2b\n")
        f.write("\tlea init+%d,%%a0\n" % setup[0])
        f.write("\tmovem.l (%a0),%d0-%d7/%a3-%a5\n")
        f.write("\tlea buf+%d,%%a0\n\tlea buf+%d,%%a1\n\tlea buf+%d,%%a2\n" % setup[1:4])
        f.write("\tandi.l #0x1c,%d7\n")
        f.write("\tmove.w #%d,%%ccr\n" % setup[4])
        for b in body:
            f.write(("\t%s\n" % b) if not b.endswith(":") else "%s\n" % b)
        f.write("\tjsr dump\n")
    f.write("\tmoveq #1,%d0\n\tmoveq #0,%d1\n\ttrap #0\n")
    f.write("""
dump:   lea -64(%sp),%sp
        movem.l %d0-%d7/%a0-%a6,(%sp)
        moveq #0,%d0                /* the CCR rebuilt from branches (qemu's move from CCR can lose C and V) */
        bcc.s 1f
        moveq #1,%d0
1:      bvc.s 1f
        addq.l #2,%d0
1:      bne.s 1f
        addq.l #4,%d0
1:      bpl.s 1f
        addq.l #8,%d0
1:      moveq #0,%d1
        moveq #0,%d2
        addx.l %d2,%d1              /* X */
        lsl.l #4,%d1
        or.l %d1,%d0
        move.l %d0,60(%sp)
        moveq #4,%d0
        moveq #1,%d1
        move.l %sp,%d2
        moveq #64,%d3
        trap #0
        moveq #4,%d0
        moveq #1,%d1
        move.l #buf,%d2
        move.l #512,%d3
        trap #0
        lea 64(%sp),%sp
        rts
""")
    f.write("\t.data\n\t.align 4\ninit:\n")
    for i in range(128 + 80):
        f.write("\t.long 0x%08x\n" % rnd32())
    f.write("\t.bss\n\t.align 4\nbuf: .space 512\n")
