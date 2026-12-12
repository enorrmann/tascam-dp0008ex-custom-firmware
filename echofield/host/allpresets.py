#!/usr/bin/env python3
"""allpresets.py [scenario] [seconds]: every factory preset, port vs FM-1 reference (level, brightness, width).
REF_LP=10000: the reference band-limited as the port at 22.05 kHz (its half-band: flat to 8.6 kHz, -1.4 dB at 10 kHz)."""
import json, subprocess, sys, os, wave
import numpy as np
os.environ['ASAN_OPTIONS'] = 'detect_leaks=0'
sc = sys.argv[1] if len(sys.argv) > 1 else 'play'
secs = sys.argv[2] if len(sys.argv) > 2 else '8'
fac = {s['name']: s for s in json.load(open('../factory/factory.json'))['sounds']}
names = [l.split('"')[3] for l in open('../core/params.c') if l.strip().startswith('{"') and '", "' in l and 'PV(' in l or l.strip().startswith('{"INIT"')]
LP = float(os.environ.get('REF_LP', 0))   # REF_LP=<hz>: the reference band-limited too (the port at 22.05 kHz: 10000)
def st(p, lp=0):
    w = wave.open(p); x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(float).reshape(-1, 2) / 32768
    if lp:
        X = np.fft.rfft(x, axis=0); X[np.fft.rfftfreq(len(x), 1 / 44100) > lp] = 0; x = np.fft.irfft(X, len(x), axis=0)
    m = x.mean(1); s = (x[:, 0] - x[:, 1]) / 2
    sp = np.abs(np.fft.rfft(m)); f = np.fft.rfftfreq(len(m), 1 / 44100)
    db = lambda v: 20 * np.log10(np.sqrt((v ** 2).mean()) + 1e-9)
    return db(x), 20 * np.log10(abs(x).max() + 1e-9), db(s), (sp * f).sum() / sp.sum(), abs(m.mean())
fails = 0
print(f"{'preset':16} {'rms p/r':>13} {'peak p/r':>13} {'side p/r':>13} {'centroid p/r':>13}")
for i, n in enumerate(names):
    smp = fac.get(n) or fac['FELT PIANO']
    a = ['../factory/' + smp['file'], str(smp['rate']), str(smp['frames'])]
    subprocess.run(['./test_ef'] + a + [str(i), 'out/p.wav', secs, sc, 'out/p.txt'], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['./ref_render'] + a + ['out/p.txt', 'out/r.wav', secs, sc], check=True)
    p, r = st('out/p.wav'), st('out/r.wav', LP)
    bad = abs(p[0] - r[0]) > 2.0 or abs(np.log2(p[3] / r[3])) > 0.35 or p[4] > 0.01 or p[1] > -0.5
    fails += bad
    print(f"{i:2} {n[:13]:13} {p[0]:6.1f}/{r[0]:6.1f} {p[1]:6.1f}/{r[1]:6.1f} {p[2]:6.1f}/{r[2]:6.1f} {p[3]:6.0f}/{r[3]:6.0f} {'<<' if bad else ''}")
print('suspicious:', fails)
