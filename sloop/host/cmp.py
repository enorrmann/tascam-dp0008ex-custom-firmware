#!/usr/bin/env python3
"""cmp.py [cases]: the port (sltest, 22.05 kHz, the DSP module) against SLOOP (out/hostsim, 44.1 kHz) on every engine:
rms, side (stereo), the spectral centroid below 9 kHz (what both rates carry), rms per 0.5 s. Flags > 1.5 dB rms,
> 3 dB side or > 0.3 octave apart. Cases: 'engine:preset:mono[:ENV=v+...]', default every engine at presets 0 and 4,
then chords, drums and the sends; 'all': every preset of every engine (PRESET=1, a chord)."""
import math, os, subprocess, sys, wave
import numpy as np

NENG = 12
def stats(p):
    w = wave.open(p); n = w.getnframes(); sr = w.getframerate()
    x = np.frombuffer(w.readframes(n), dtype='<i2').astype(float).reshape(-1, 2) / 32768
    m = x.mean(1); s = (x[:, 0] - x[:, 1]) / 2
    db = lambda v: 20 * math.log10(math.sqrt((v ** 2).mean()) + 1e-9)
    sp = np.abs(np.fft.rfft(m * np.hanning(len(m)))); f = np.fft.rfftfreq(len(m), 1 / sr)
    k = f < 9000; cent = (sp[k] * f[k]).sum() / (sp[k].sum() + 1e-12)
    h = sr // 2
    return db(x), db(s), cent, [round(db(x[i:i + h]), 1) for i in range(0, n - h + 1, h)]

def all_presets():
    out = []
    for e in range(NENG):
        n = int(subprocess.run(["./sltest", str(e)], env=dict(os.environ, NPRESETS="1"), capture_output=True, text=True).stdout)
        out += [f"{e}:{p}:0:PRESET=1+CHORD=4" for p in range(n)]
    return out
cases = all_presets() if sys.argv[1:] == ["all"] else sys.argv[1:] or ([f"{e}:{p}:1" for e in range(NENG) for p in (0, 4)] +
                         [f"{e}:0:0:CHORD=4" for e in range(NENG)] + ["0:0:1:DRUMS=1", "4:2:0:DRUMS=1+CHORD=4",
                          "0:0:1:SENDS=0,0,100", "0:0:1:SENDS=0,100,0", "0:0:1:SENDS=100,0,0", "1:3:0:PRESET=1"])
os.makedirs("out", exist_ok=True)
bad = 0
for c in cases:
    f = c.split(":"); env = dict(os.environ, SECS="4")
    if len(f) > 3:
        for kv in f[3].split("+"):
            k, v = kv.split("="); env[k] = v
    subprocess.run(["./sltest", f[0], f[1], f[2], "out/p.wav"], env=env, check=True)
    subprocess.run(["out/hostsim", f[0], f[1], f[2], "out/r.wav"], env=env, check=True)
    a, b = stats("out/p.wav"), stats("out/r.wav")
    oct_ = abs(math.log2((a[2] + 1) / (b[2] + 1)))
    flag = abs(a[0] - b[0]) > 1.5 or abs(a[1] - b[1]) > 3 or oct_ > 0.3
    bad += flag
    print(f"{'!!' if flag else '  '} {c:22s} rms {a[0]:6.1f} / {b[0]:6.1f}  side {a[1]:6.1f} / {b[1]:6.1f}  "
          f"cent {a[2]:5.0f} / {b[2]:5.0f}  per 0.5 s {a[3]} / {b[3]}")
print(f"{bad} of {len(cases)} apart")
sys.exit(1 if bad else 0)
