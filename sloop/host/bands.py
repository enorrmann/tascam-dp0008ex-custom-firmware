#!/usr/bin/env python3
"""bands.py a.wav b.wav: the two renders' level in octave bands (dB, any rates), and a - b."""
import sys, wave
import numpy as np
def spec(p):
    w = wave.open(p); sr = w.getframerate()
    x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(float).reshape(-1, 2).mean(1) / 32768
    S = np.abs(np.fft.rfft(x)) ** 2 / len(x) / sr
    f = np.fft.rfftfreq(len(x), 1 / sr)
    return f, S
fa, a = spec(sys.argv[1]); fb, b = spec(sys.argv[2])
lo = 62.5
while lo < 11000:
    hi = min(lo * 2, 11025)
    ea = a[(fa >= lo) & (fa < hi)].sum() * (fa[1] - fa[0]); eb = b[(fb >= lo) & (fb < hi)].sum() * (fb[1] - fb[0])
    print(f"{lo:7.0f}-{hi:5.0f} Hz  {10*np.log10(ea+1e-15):7.1f}  {10*np.log10(eb+1e-15):7.1f}  {10*np.log10((ea+1e-15)/(eb+1e-15)):+5.1f}")
    lo = hi
