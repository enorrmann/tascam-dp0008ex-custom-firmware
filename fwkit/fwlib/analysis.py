"""Static reference index over the app + data sections, and dead-code finder.

A "reference" is any of:
  abs   a big-endian 32-bit word (at any even offset, in any SDRAM section)
        equal to the address  -> pointers, jsr/jmp/lea abs.l, tables
  pc16  jsr/jmp/bsr/bra/bcc/pea/lea (d16,PC)
  b8    bra/bsr/bcc with 8-bit displacement
  b32   bra/bsr/bcc with 32-bit displacement
The abs scan is deliberately over-inclusive (numeric constants also match),
so it can only make the dead-code finder more conservative.
"""
import bisect, struct

# opcodes whose 16-bit extension word is a PC-relative displacement
_PC16_EXACT = {0x4EBA, 0x4EFA, 0x487A}          # jsr/jmp/pea (d16,PC)


def _is_lea_pc(op):
    return (op & 0xF1FF) == 0x41FA               # lea (d16,PC),An


class RefIndex:
    def __init__(self, img, code_base, code):
        self.targets = []        # sorted list of (target, source, kind)
        t = []
        n = len(code)
        for i in range(0, n - 1, 2):
            op = (code[i] << 8) | code[i + 1]
            pc = code_base + i + 2
            if (op & 0xF000) == 0x6000:            # Bcc/BRA/BSR
                d8 = op & 0xFF
                if d8 == 0 and i + 3 < n:
                    t.append((pc + struct.unpack_from(">h", code, i + 2)[0], code_base + i, "pc16"))
                elif d8 == 0xFF and i + 5 < n:
                    t.append((pc + struct.unpack_from(">i", code, i + 2)[0], code_base + i, "b32"))
                elif d8 not in (0, 0xFF):
                    t.append((pc + (d8 - 256 if d8 & 0x80 else d8), code_base + i, "b8"))
            elif (op in _PC16_EXACT or _is_lea_pc(op)) and i + 3 < n:
                t.append((pc + struct.unpack_from(">h", code, i + 2)[0], code_base + i, "pc16"))
        for s in img.sections:
            if s.dst >= 0x10000000:
                continue
            d = s.data
            for i in range(0, len(d) - 3, 2):
                v = struct.unpack_from(">I", d, i)[0]
                if code_base <= v < code_base + n:
                    t.append((v, s.dst + i, "abs"))
        t.sort()
        self.targets = t
        self.keys = [x[0] for x in t]

    def refs_to(self, lo, hi=None):
        hi = lo + 1 if hi is None else hi
        a = bisect.bisect_left(self.keys, lo)
        b = bisect.bisect_left(self.keys, hi)
        return self.targets[a:b]


def function_starts(code, base):
    """Every `link.w a6,#n` (4E56) at an even offset, like the Ghidra seeding."""
    return [base + i for i in range(0, len(code) - 1, 2)
            if code[i] == 0x4E and code[i + 1] == 0x56]


def find_dead(img, code_base, min_size=64):
    """Functions with no reference from outside themselves.

    Returns (start, usable_end, full_end) where usable_end stops before the
    first `abs` hit that lands inside the function (likely a numeric constant,
    but kept clear to be safe).
    """
    sec = img.section(code_base)
    code = sec.data
    idx = RefIndex(img, code_base, code)
    starts = function_starts(code, code_base) + [code_base + len(code)]
    dead = []
    for a, b in zip(starts, starts[1:]):
        if b - a < min_size:
            continue
        refs = [r for r in idx.refs_to(a, b) if not (a <= r[1] < b)]
        if any(r[2] != "abs" for r in refs):
            continue
        if any(r[0] == a for r in refs):
            continue                      # a pointer to the entry: alive
        # 32-bit words inside the code that equal a mid-function address are
        # operand/opcode bytes or numbers, never usable code pointers; words in
        # data sections might point at embedded data, so stop before those.
        data_hits = [r[0] for r in refs if not (code_base <= r[1] < code_base + len(code))]
        usable = min(data_hits + [b]) & ~1
        if usable - a >= min_size:
            dead.append((a, usable, b))
    return dead
