#!/usr/bin/env python3
"""floor.py <preset name> [seconds] [key=value ...]: the port and the FM-1 reference on a factory preset, their power
by octave band (dB under the whole), the port minus the reference: where the port has a floor the FM-1 has not.
Environment: EF_BYPASS (both, as test_ef / ref_render), PORT_ONLY=1 (no reference), TEST_EF=<binary> (another port build).
The reference band-limited to 10 kHz, as the port at 22.05 kHz."""
import json, os, subprocess, sys, wave
import numpy as np
os.environ['ASAN_OPTIONS'] = 'detect_leaks=0'
name = sys.argv[1]
secs = sys.argv[2] if len(sys.argv) > 2 and '=' not in sys.argv[2] else '8'
over = [a for a in sys.argv[2:] if '=' in a]
fac = {s['name']: s for s in json.load(open('../factory/factory.json'))['sounds']}
names = [l.split('"')[3] for l in open('../core/params.c') if l.strip().startswith('{"') and '", "' in l and 'PV(' in l or l.strip().startswith('{"INIT"')]
i = names.index(name)
smp = fac.get(name) or fac['FELT PIANO']
a = ['../factory/' + smp['file'], str(smp['rate']), str(smp['frames'])]
os.makedirs('out', exist_ok=True)
subprocess.run([os.environ.get('TEST_EF', './test_ef')] + a + [str(i), 'out/fp.wav', secs, 'play', 'out/fp.txt'] + over,
               check=True, stdout=subprocess.DEVNULL)
EDGES = [20, 40, 80, 160, 320, 640, 1280, 2560, 5120, 10000]


def bands(p, lp=0):
    w = wave.open(p)
    x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(float).reshape(-1, 2) / 32768
    x = x[44100:]                                   # (after the first second)
    m = x.mean(1)
    X = np.abs(np.fft.rfft(m * np.hanning(len(m)))) ** 2
    f = np.fft.rfftfreq(len(m), 1 / 44100)
    if lp:
        X[f > lp] = 0
    tot = X.sum()
    return [10 * np.log10(X[(f >= lo) & (f < hi)].sum() / tot + 1e-30) for lo, hi in zip(EDGES, EDGES[1:])], \
        10 * np.log10((m ** 2).mean() + 1e-30)


p, pr = bands('out/fp.wav')
print(f"{'band Hz':>12} " + ' '.join(f"{lo:>6}" for lo in EDGES[:-1]))
print(f"{'port dB':>12} " + ' '.join(f"{v:6.1f}" for v in p) + f"   rms {pr:.1f}")
if not os.environ.get('PORT_ONLY'):
    subprocess.run(['./ref_render'] + a + ['out/fp.txt', 'out/fr.wav', secs, 'play'], check=True, stdout=subprocess.DEVNULL)
    r, rr = bands('out/fr.wav', 10000)
    print(f"{'FM-1 dB':>12} " + ' '.join(f"{v:6.1f}" for v in r) + f"   rms {rr:.1f}")
    print(f"{'port - FM-1':>12} " + ' '.join(f"{u - v:+6.1f}" for u, v in zip(p, r)))
