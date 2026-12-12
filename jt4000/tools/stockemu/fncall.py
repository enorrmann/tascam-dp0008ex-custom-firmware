"""Call single firmware functions in the emulator (after boot) to identify / test them."""
import sys, struct
sys.path.insert(0, __file__.rsplit("/", 1)[0])
import stock, ref
from unicorn.arm_const import *

def f2u(x): return struct.unpack("<I", struct.pack("<f", x))[0]
def u2f(u): return struct.unpack("<f", struct.pack("<I", u & 0xFFFFFFFF))[0]
def d2u(x): return struct.unpack("<2I", struct.pack("<d", x))
def u2d(lo, hi): return struct.unpack("<d", struct.pack("<2I", lo, hi))[0]

class Caller:
    def __init__(self, img, bank):
        self.b = ref.boot(img, bank)
        self.snap = self.b.snapshot()

    def call(self, fn, r=(), s=(), restore=False):
        b, uc = self.b, self.b.uc
        if restore: b.restore(self.snap)
        ctx = uc.context_save()
        for i, v in enumerate(r): uc.reg_write(UC_ARM_REG_R0 + i, v & 0xFFFFFFFF)
        for i, v in enumerate(s): uc.reg_write(UC_ARM_REG_S0 + i, f2u(v))
        uc.reg_write(UC_ARM_REG_SP, (uc.reg_read(UC_ARM_REG_SP) - 0x200) & ~7)
        uc.reg_write(UC_ARM_REG_LR, 0x08000001)
        uc.emu_start(fn | 1, 0x08000000, count=10_000_000)
        out = ([uc.reg_read(UC_ARM_REG_R0 + i) for i in range(4)],
               [u2f(uc.reg_read(UC_ARM_REG_S0 + i)) for i in range(4)])
        uc.context_restore(ctx)
        return out
