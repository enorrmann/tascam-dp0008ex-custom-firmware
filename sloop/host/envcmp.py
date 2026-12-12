#!/usr/bin/env python3
"""envcmp.py a.wav b.wav [step_ms]: the two renders' rms envelope side by side (dB per step), any rates."""
import math, sys, wave
import numpy as np
def env(p, ms):
    w = wave.open(p); n = w.getnframes(); sr = w.getframerate()
    x = np.frombuffer(w.readframes(n), dtype='<i2').astype(float).reshape(-1, 2).mean(1) / 32768
    h = int(sr * ms / 1000)
    return [20 * math.log10(math.sqrt((x[i:i + h] ** 2).mean()) + 1e-9) for i in range(0, n - h + 1, h)]
ms = float(sys.argv[3]) if len(sys.argv) > 3 else 50
a, b = env(sys.argv[1], ms), env(sys.argv[2], ms)
for i, (u, v) in enumerate(zip(a, b)):
    print(f"{i * ms / 1000:6.2f} s  {u:7.1f}  {v:7.1f}  {u - v:+6.1f}")
