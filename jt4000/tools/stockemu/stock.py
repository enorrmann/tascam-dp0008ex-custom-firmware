"""Run the stock JT-4000 1.1.5 image under Unicorn as a sound reference.
Board model from the SDK's tools/emu.py; HAL calls (delay, tick, I2C EEPROM) hooked."""
import sys, struct, wave
sys.path.insert(0, __file__.rsplit("/", 1)[0])
import emu
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import *

A = dict(HAL_Delay=0x0800b284, HAL_GetTick=0x0800b484, I2C_Read=0x0800b838,
         I2C_Write=0x0800b99c, kb6=0x0800d910, note=0x0800eb3c, cc=0x08015600,
         load=0x080151c8)

WATCH = [0x0800eb3c, 0x08010a0c, 0x08013554, 0x080149f4, 0x0800fff4, 0x080151c8]

class Stock(emu.Board):
    def __init__(self, image, eeprom):
        orig = emu.Uc.hook_add
        def no_block(uc, kind, *a, **k):
            # Drop the SDK's per-block hook and its hooks over the whole peripheral space
            # (2.4 M Python calls per 0.5 s); narrow ones are added below.
            if kind == emu.UC_HOOK_BLOCK or k.get("end") == 0xE00FFFFF:
                return None
            return orig(uc, kind, *a, **k)
        emu.Uc.hook_add = no_block
        try:
            super().__init__(image, False, False, False)
        finally:
            emu.Uc.hook_add = orig
        self.ee = bytearray(eeprom)
        self.calls = {}
        for n, a in A.items():
            if n in ("note", "cc", "load"): continue
            self.uc.hook_add(UC_HOOK_CODE, self.hook, begin=a, end=a, user_data=n)
        self.pwm_log = []
        R, W = UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
        for a, n in ((emu.RCC, 12), (emu.GPIOA + 0x10, 4), (emu.GPIOB + 0x10, 4),
                     (emu.ADC1 + 8, 4), (emu.ADC1 + 0x40, 4), (0x40000024, 4), (emu.SYST_CSR, 4)):
            self.uc.hook_add(R, self.on_read, begin=a, end=a + n - 1)
        for a, n in ((emu.GPIOA + 0x18, 4), (emu.GPIOB + 0x18, 4), (0xE000E100, 4), (0xE000E180, 4),
                     (emu.ADC1 + 8, 4), (0x40020030, 4), (emu.AIRCR, 4)):
            self.uc.hook_add(W, self.on_write, begin=a, end=a + n - 1)
        for a in WATCH:
            self.uc.hook_add(UC_HOOK_CODE, self.watch, begin=a, end=a)
        self.uc.mem_map(0x50001000, 0xFF000)
        self.uc.mem_map(0, 0x20000)                 # boot alias of the flash
        self.uc.mem_write(0x8000, image)
        self.rng = 0x12345678
        self.uc.hook_add(UC_HOOK_MEM_READ, self.on_rng, begin=0x50060800, end=0x5006080F)
        for base in (0x40005400, 0x40005800, 0x40007800):
            self.uc.hook_add(UC_HOOK_MEM_READ, self.on_i2c, begin=base + 0x18, end=base + 0x18)
        self.pwm_tl = []
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self.on_pwm, begin=0x4001343C, end=0x4001343C)
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self.on_pwm, begin=0x40000834, end=0x40000834)
        self.uc.hook_add(UC_HOOK_MEM_READ, self.on_spi, begin=0x40013008, end=0x40013008)
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self.on_spi_dr, begin=0x4001300C, end=0x4001300C)
        self.uc.hook_add(UC_HOOK_MEM_READ, self.on_any, begin=0x40020C00, end=0x400217FF)

    def on_rng(self, uc, access, addr, size, value, user):
        if addr == 0x50060804:
            self.w32(addr, 1)
        elif addr == 0x50060808:
            x = self.rng
            x ^= (x << 13) & 0xFFFFFFFF; x ^= x >> 17; x ^= (x << 5) & 0xFFFFFFFF
            self.rng = x
            self.w32(addr, x)

    def on_i2c(self, uc, access, addr, size, value, user):
        self.w32(addr, 0x67)   # TXE TXIS RXNE STOPF TC, never busy or NACK

    def on_pwm(self, uc, access, addr, size, value, user):
        self.pwm_tl.append((len(self.dac), 0 if addr == 0x4001343C else 1, value))

    def snapshot(self):
        uc = self.uc
        regions = [(0x20000000, 0x8000), (0x40000000, 0x30000), (0x48000000, 0x2000),
                   (0x50000000, 0x1000), (0x50001000, 0xFF000), (0xE0000000, 0x100000)]
        mem = [(a, bytes(uc.mem_read(a, n))) for a, n in regions]
        keep = {k: (v.copy() if isinstance(v, (list, dict, bytearray)) else v)
                for k, v in self.__dict__.items() if k not in ("uc", "oled")}
        return uc.context_save(), mem, keep, self.oled.__dict__.copy()

    def restore(self, snap):
        ctx, mem, keep, oled = snap
        for a, data in mem:
            self.uc.mem_write(a, data)
        self.uc.context_restore(ctx)
        for k, v in keep.items():
            setattr(self, k, v.copy() if isinstance(v, (list, dict, bytearray)) else v)
        self.oled.__dict__.update(oled)

    def on_spi(self, uc, access, addr, size, value, user):
        self.w32(addr, 0x2)    # TXE, idle

    def on_spi_dr(self, uc, access, addr, size, value, user):
        dc = self.odr[emu.GPIOA] & 0x8000     # Micro: OLED D/C on PA15
        (self.oled.data if dc else self.oled.command)(value & 0xFF)

    def on_any(self, uc, access, addr, size, value, user):
        self.calls["CORDIC/FMAC %x" % addr] = 1

    def watch(self, uc, addr, size, user):
        k = "w%x" % addr
        self.calls[k] = self.calls.get(k, 0) + 1
        if addr == 0x0800eb3c:
            self.log.append("%5d ms note r0=%x r1=%d r2=%d" % (self.ms, uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1), uc.reg_read(UC_ARM_REG_R2)))

    def ret(self, v=0):
        uc = self.uc
        uc.reg_write(UC_ARM_REG_R0, v)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)

    def stack(self, i):
        return self.r32(self.uc.reg_read(UC_ARM_REG_SP) + 4 * i)

    def hook(self, uc, addr, size, n):
        self.calls[n] = self.calls.get(n, 0) + 1
        r = lambda k: uc.reg_read(k)
        if n == "HAL_Delay":
            self.us += 1000 * min(r(UC_ARM_REG_R0), 100000); self.ret()
        elif n == "HAL_GetTick":
            self.us += 2          # a poll costs time
            self.ret(self.us // 1000)
        elif n in ("I2C_Read", "I2C_Write"):
            dev, mem = r(UC_ARM_REG_R1), r(UC_ARM_REG_R2)
            buf, size_ = self.stack(0), self.stack(1) & 0xFFFF
            if dev & 0xFE == 0xA0:
                if n == "I2C_Read":
                    uc.mem_write(buf, bytes(self.ee[mem:mem + size_]))
                else:
                    self.ee[mem:mem + size_] = uc.mem_read(buf, size_)
            elif n == "I2C_Read":
                uc.mem_write(buf, bytes(size_))
            self.ret(0)
        elif n == "kb6":
            self.ret(0)

    us = 0
    next_audio = 0
    slice = 2000          # main-loop instructions per 100 us (the real chip runs 17000: idle polling)

    def irq(self, vec):
        uc = self.uc
        handler = self.r32(emu.FLASH + 4 * (16 + vec if vec >= 0 else -vec))
        ctx = uc.context_save()
        uc.reg_write(UC_ARM_REG_SP, (uc.reg_read(UC_ARM_REG_SP) - 0x40) & ~7)
        uc.reg_write(UC_ARM_REG_LR, 0x08000001)
        uc.emu_start(handler | 1, 0x08000000, count=2_000_000)
        uc.context_restore(ctx)

    def tim_period_us(self, base):
        psc, arr = self.r32(base + 0x28), self.r32(base + 0x2C)
        return (psc + 1) * (arr + 1) / 170.0

    def nvic_on(self, irqn):
        return self.r32(0xE000E100 + 4 * (irqn >> 5)) >> (irqn & 31) & 1 if False else (self.en.get(irqn, 0))

    def run(self, ms):
        pc = getattr(self, "pc", self.entry)
        uc = self.uc
        try:
            while self.us < ms * 1000 and not self.reset:
                self.ms = self.us // 1000
                while self.events and self.events[0][0] <= self.ms:
                    self.act(self.events.pop(0)[1])
                uc.emu_start(pc | 1, 0xFFFFFFFE, count=self.slice)
                pc = uc.reg_read(UC_ARM_REG_PC)
                self.us += 100
                if self.us >= self.next_audio and self.r32(0x40020008) & 1:
                    self.next_audio = max(self.next_audio + 2000, self.us - 2000)
                    self.audio_irq()
                if self.us >= getattr(self, "next_tick", 0):
                    self.next_tick = getattr(self, "next_tick", 0) + 1000
                    if self.r32(emu.SYST_CSR) & 3 == 3:
                        self.irq(-15)
                        self.calls["systick"] = self.calls.get("systick", 0) + 1
                for base, irqn, attr in ((0x40000400, 29, "t3"), (0x40001400, 55, "t7")):
                    if not (self.r32(base) & 1 and self.r32(base + 0x0C) & 1):
                        continue      # counter or update interrupt off
                    nxt = getattr(self, "next_" + attr, 0)
                    if self.us >= nxt:
                        per = max(self.tim_period_us(base), 20.0)
                        n = 0
                        while nxt <= self.us and n < 50:
                            self.irq(irqn); nxt += per; n += 1
                        if nxt <= self.us: nxt = self.us + per
                        setattr(self, "next_" + attr, nxt)
                        self.calls[attr] = self.calls.get(attr, 0) + n
            self.pc = pc
        except emu.UcError as e:
            self.log.append(f"{self.ms:5d} ms  CPU FAULT at pc={uc.reg_read(UC_ARM_REG_PC):#010x}: {e}")
        self.ms = self.us // 1000

    def call(self, fn, *args):
        """Call a firmware function between main-loop slices."""
        uc = self.uc
        ctx = uc.context_save()
        for reg, v in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            uc.reg_write(reg, v)
        uc.reg_write(UC_ARM_REG_SP, (uc.reg_read(UC_ARM_REG_SP) - 0x100) & ~7)
        uc.reg_write(UC_ARM_REG_LR, 0x08000001)
        uc.emu_start(fn | 1, 0x08000000, count=5_000_000)
        uc.context_restore(ctx)

    def act(self, action):
        if action.startswith("on="):
            n, v = (int(x, 0) for x in action[3:].split(","))
            self.call(A["note"], 0x90, n, v)
        elif action.startswith("off="):
            self.call(A["note"], 0x80, int(action[4:], 0), 0)
        elif action.startswith("cc="):
            c, v = (int(x, 0) for x in action[3:].split(","))
            self.call(A["cc"], 0xB0, c, v)
        else:
            super().act(action)

def run(image, eeprom, ms, events, wav=None):
    b = Stock(image, eeprom)
    b.events = sorted(events)
    b.run(ms)
    if b.log and "FAULT" in b.log[-1]:
        uc = b.uc
        print("regs", " ".join("r%d=%08x" % (i, uc.reg_read(UC_ARM_REG_R0 + i)) for i in range(13)), "lr=%08x" % uc.reg_read(UC_ARM_REG_LR))
    if wav:
        with wave.open(wav, "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(32000)
            w.writeframes(b"".join(struct.pack("<h", s - 0x8000) for s in b.dac))
    return b

if __name__ == "__main__":
    img = open(sys.argv[1], "rb").read()
    bank = open(sys.argv[2], "rb").read()
    ee = bytearray(32768); ee[0:2048] = bank
    b = run(img, ee, int(sys.argv[3]), [(3500, "on=60,100"), (4500, "off=60")], sys.argv[4])
    print("\n".join(b.log[:30])); print("calls", b.calls, "ms", b.ms, "dac", len(b.dac), "pwm", b.pwm, "nvic %x" % b.nvic)
    print("t3 %.1f us t7 %.1f us" % (b.tim_period_us(0x40000400), b.tim_period_us(0x40001400)), "pc %x" % b.uc.reg_read(UC_ARM_REG_PC), "dma ccr %x" % b.r32(0x40020008))
    if b.dac: print("range", min(b.dac), max(b.dac))
    print(b.oled.render(64))
