#!/usr/bin/env python3
"""golden.py save|cmp <dir> [seconds]: every factory preset (play, keys and
punch) rendered by test_ef; `save` keeps the WAVs in <dir>, `cmp` renders
them again and compares sample by sample with the saved ones (an engine
change that should not change the sound: max difference, error RMS
against the signal RMS).  The ports' C models only (the PC build).
TEST_EF=<binary>: render with another build of test_ef (e.g. the engine
before the change, built from a copy, for `save`).  `cmp` exits 1 when
any sample differs."""
import json, os, subprocess, sys, wave
import numpy as np
os.environ['ASAN_OPTIONS'] = 'detect_leaks=0'
if len(sys.argv) < 3 or sys.argv[1] not in ('save', 'cmp'):
    sys.exit(__doc__)
mode, d = sys.argv[1], sys.argv[2]
exe = os.environ.get('TEST_EF', './test_ef')
if mode == 'cmp' and not os.path.exists(f"{d}/00_play.wav"):
    sys.exit(f"no reference in {d}: run `golden.py save {d}` first (with the engine before the change)")
secs = sys.argv[3] if len(sys.argv) > 3 else '4'
fac = {s['name']: s for s in json.load(open('../factory/factory.json'))['sounds']}
names = [l.split('"')[1] for l in open('../core/params.c') if l.strip().startswith('{"') and '", "' in l and 'PV(' in l or l.strip().startswith('{"INIT"')]
os.makedirs(d, exist_ok=True)
def rd(p):
    w = wave.open(p)
    return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(float)
worst = 0
for i, n in enumerate(names):
    smp = fac.get(n) or fac['FELT PIANO']
    for sc in ('play', 'keys', 'punch'):
        ref = f"{d}/{i:02d}_{sc}.wav"
        out = ref if mode == 'save' else 'out/g.wav'
        subprocess.run([exe, '../factory/' + smp['file'], str(smp['rate']), str(smp['frames']), str(i), out, secs, sc],
                       check=True, stdout=subprocess.DEVNULL)
        if mode == 'cmp':
            a, b = rd(ref), rd(out)
            e = a - b
            rs, re = np.sqrt((a ** 2).mean()) + 1e-9, np.sqrt((e ** 2).mean())
            db = 20 * np.log10(re / rs + 1e-12)
            worst = max(worst, abs(e).max())
            print(f"{i:2} {n[:13]:13} {sc:5}  max diff {abs(e).max():6.0f}  error {db:7.1f} dB")
if mode == 'cmp':
    print('worst sample difference:', worst)
    sys.exit(1 if worst else 0)
