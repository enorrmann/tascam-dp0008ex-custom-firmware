"""Reference captures from the stock firmware: python3 ref.py image bank.bin outdir"""
import sys, os, json, struct, time
sys.path.insert(0, __file__.rsplit("/", 1)[0])
import stock
from unicorn.arm_const import *

UI_STATE = 0x2000092C

def boot(img, bank):
    ee = bytearray(32768); ee[0:2048] = bank
    b = stock.Stock(img, ee)
    b.run(3300)
    assert b.dac, "no audio after boot"
    return b

def take(b, snap, preset, script, ms, cutoff=4095, reso=0):
    """Restore the booted state, select a preset, play a script [(ms, action)]."""
    b.restore(snap)
    b.pots[3], b.pots[4] = cutoff, reso
    b.adc_refresh()
    b.uc.mem_write(UI_STATE + 10, bytes([preset]))
    b.call(stock.A["load"])
    b.run(b.ms + 20)                       # let knobs / preset settle
    t0 = b.ms
    b.dac, b.pwm_tl = [], []
    b.events = sorted((t0 + t, a) for t, a in script)
    b.run(t0 + ms)
    return b.dac, b.pwm_tl

if __name__ == "__main__":
    img = open(sys.argv[1], "rb").read(); bank = open(sys.argv[2], "rb").read()
    out = sys.argv[3]; os.makedirs(out, exist_ok=True)
    t = time.time()
    b = boot(img, bank); snap = b.snapshot()
    print("boot %.1f s" % (time.time() - t))
    names = [bank[i * 64 + 55:i * 64 + 64].decode().strip() for i in range(32)]
    only = [int(x) for x in sys.argv[4].split(",")] if len(sys.argv) > 4 else range(32)
    for i in only:
        t = time.time()
        dac, pwm = take(b, snap, i, [(50, "on=48,100"), (1050, "off=48")], 2000)
        with open(f"{out}/p{i:02d}.dac", "wb") as f:
            f.write(struct.pack(f"<{len(dac)}H", *dac))
        with open(f"{out}/p{i:02d}.pwm.json", "w") as f:
            json.dump(pwm, f)
        print(f"{i:2d} {names[i]:9s} {len(dac)} samples, dac {min(dac)}..{max(dac)}, {len(pwm)} pwm writes, {time.time()-t:.0f} s", flush=True)
