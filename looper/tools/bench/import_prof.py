#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""LOOPER: what a WAV's import costs, on the emulated unit: the time from the key to the loop in its place, and the CPU by function in it.

    import_prof.py IMG ELF [case ...]        (a LOG=1 build: the times are its log's.  No case: all, at the same time, ~1 min)

  tape      5.55 s, 44.1 kHz, 16 bits (the unit's of 2026-12-26: 244718 frames), 2 bars at 120: repitch (what an import does)
  stretch   then `fit stretch`: the version for the song's tempo, from the turn of the knob (0.3 s of it: versions() waits)
  tape48    the first one's length at 48 kHz, 16 bits
  deep48    and 24 bits"""
import os, re, sys, shutil, tempfile
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import emu_rec as E
import struct

os.environ['EMU_KTIME'] = '1'
T = E.T0 + 1.8                                             # F4 on the WAV
CASES = {'tape': (244718, 44100, 16, 0), 'stretch': (244718, 44100, 16, 1), 'tape48': (266360, 48000, 16, 0), 'deep48': (266360, 48000, 24, 0)}


def go(name, img, elf, keep, prof):
    n, rate, bits, again = CASES[name]
    x = E.noise(n, 9000, 31)
    for i in range(0, n, 11025):                           # (hits: a stretch has its attacks to find)
        for j in range(i, min(i + 2000, n)): x[2 * j] = x[2 * j + 1] = max(-32768, min(32767, x[2 * j] * 3))
    w = E.wav24(rate, x) if bits == 24 else b'RIFF' + struct.pack('<I', 36 + 4 * n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, rate, rate * 4, 4, 16) + b'data' + struct.pack('<I', 4 * n) + x.tobytes()
    r = E.Run(name + ('_p' if prof else ''), {'img': img, 'elf': elf, 'keep': keep, 'prof': 40 if prof else 0})
    k = ['%.2f press HISTORY' % (T - 1.8), '%.2f press F1' % (T - 1.5), '%.2f jog 1' % (T - 1.1), '%.2f press F4' % (T - .8), '%.2f press F4' % T]
    if again: k += ['%.2f pot 12 43' % (T + 6)]
    t0, t1 = prof if prof else (0, T + (13 if again else 7))
    r.start(round(t1, 2), k, {'LOOPER/SONG01/SONG.BIN': E.song_bin(1200, 4, 0, {}), 'LOOPER/LOOPER.BIN': E.settings(1, 0, 0), 'SAMPLES/BEAT.WAV': w}, E.noise(1000, 100, 1), size=170, prof=round(t0, 2) if prof else None)
    r.proc.wait()
    log = open(r.p('klog.txt'), errors='replace').read()
    out = open(r.p('stdout.txt')).read()
    shutil.rmtree(r.d)
    t = [(float(m.group(2)), m.group(1)) for m in re.finditer(r'^\[ *[\d.]+\] ((?:import|render|version) .*) @([\d.]+)', log, re.M)]   # (the emulator's time)
    return t, out


def case(name, img, elf, keep):
    t, _ = go(name, img, elf, keep, None)
    a = T + 6 if CASES[name][3] else T
    e = [x for x, s in t if ': ok' in s and x > a][:1]
    if not e: return '%s: NOT DONE %s' % (name, t)
    _, out = go(name, img, elf, keep, (a, e[0]))
    mid = [x for x, s in t if ' Hz' in s and x > a]
    return '%s: %.2f s from the key to the loop%s\n%s' % (name, e[0] - a, ' (the copy in the song %.2f, the loop %.2f)' % (mid[0] - a, e[0] - mid[0]) if mid else '', '\n'.join(['  ' + x for y, x in t] + out.splitlines()[:32]))


if __name__ == '__main__':
    img, elf, names = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3:] or list(CASES)
    d = tempfile.mkdtemp()
    with ThreadPoolExecutor(8) as ex:
        for s in ex.map(lambda n: case(n, img, elf, d), names): print(s, flush=True)
    shutil.rmtree(d)
