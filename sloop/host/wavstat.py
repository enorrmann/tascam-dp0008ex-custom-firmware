#!/usr/bin/env python3
"""wavstat.py a.wav [b.wav ...]: rms / peak (dBFS), spectral centroid, rms per second (any rate): the port against SLOOP."""
import sys, wave, struct, math
import numpy as np
for p in sys.argv[1:]:
    w = wave.open(p); n = w.getnframes(); sr = w.getframerate(); x = np.frombuffer(w.readframes(n), dtype='<i2').astype(float).reshape(-1, 2) / 32768
    m = x.mean(1); s = (x[:,0]-x[:,1])/2
    rms = lambda v: 20*math.log10(math.sqrt((v**2).mean())+1e-9)
    sp = np.abs(np.fft.rfft(m * np.hanning(len(m)))); f = np.fft.rfftfreq(len(m), 1/sr)
    cent = (sp*f).sum()/sp.sum()
    per = [round(rms(x[i:i+sr]),1) for i in range(0, n, sr)]
    print(f"{p}: rms {rms(x):.1f} peak {20*math.log10(abs(x).max()+1e-9):.1f} side {rms(s):.1f} centroid {cent:.0f} Hz dc {m.mean()*1e3:.2f}e-3\n   per s: {per}")
