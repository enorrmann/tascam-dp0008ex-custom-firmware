#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""How often AUTO finds the loop, on a folder of real ones: score.py AUTO_BINARY FOLDER [LIMIT] [-v] [-n].  README.md.
A file is taken when its name has a tempo (60 .. 200) and it is 1, 2, 4 .. bars of it to 0.05 %, or that and 1 s more (the MPC's
content).  Then the same files made worse: silence before, the loop going on after its end, the end cut.  -n: AUTO does not see the tempo in the names."""
import os, re, struct, subprocess, sys

def info(p):
    try:
        with open(p, 'rb') as f:
            b = f.read(4096)
            if b[:4] != b'RIFF': return None
            i = b.index(b'fmt '); ch, rate, _, al, bits = struct.unpack('<HIIHH', b[i + 10:i + 24])
            j = b.index(b'data', i); n = struct.unpack('<I', b[j + 4:j + 8])[0]
            return (min(n, os.path.getsize(p) - j - 8) // al) / rate
    except (ValueError, OSError, struct.error, ZeroDivisionError): return None

def main():
    v = [x for x in sys.argv[1:] if x not in ('-v', '-n')]
    names = ['-n'] if '-n' in sys.argv else []
    verbose = '-v' in sys.argv
    exe, folder, limit = v[0], v[1], int(v[2]) if len(v) > 2 else 200
    files = []
    for d, _, fs in sorted(os.walk(folder)):
        for f in sorted(fs):
            if not f.lower().endswith('.wav'): continue
            t = [int(x) for x in re.findall(r'(?<!\d)(\d{2,3})(?!\d)', f) if 60 <= int(x) <= 200]
            if not t: continue
            s = info(os.path.join(d, f))
            if not s or s > 60: continue
            for bpm in t:
                for n in (1, 2, 4, 8, 16):
                    for tail in (0, 1):
                        if abs(n * 240 / bpm / (s - tail) - 1) < 5e-4 if s > tail + .5 else 0: files.append((os.path.join(d, f), bpm, n, tail))
    seen, u = set(), []
    for x in files:
        if x[0] not in seen: seen.add(x[0]); u.append(x)
    step = max(1, len(u) // limit)
    u = u[::step][:limit]
    print(len(u), 'loops')
    cases = (('as they are', 0, 0, 0), ('90 ms of silence first', 90, 0, 0), ('310 ms more at the end', 0, 310, 0), ('137 ms first, 700 ms more', 137, 700, 0), ('150 ms cut', 0, 0, 150))
    runs = [subprocess.Popen([exe] + names + ['-l', str(l), '-t', str(t), '-c', str(c)] + [x[0] for x in u], stdout=subprocess.PIPE, text=True) for _, l, t, c in cases]
    for (what, l, t, c), q in zip(cases, runs):
        e = q.communicate()[0].splitlines()
        good = length = none = 0
        for (p, bpm, n, tail), r in zip(u, e):
            m = re.search(r': (found|no beat) ([\d.]+) BPM (\d+) bars, (-?[\d.]+) \.\. ([\d.]+) s', r[len(p) - 0:] if r.startswith(p) else r)
            a, b = float(m[4]), float(m[5])
            ln = n * 240 / bpm
            lk = any(abs((b - a) / (ln * k) - 1) < 1e-3 for k in (.5, 1, 2))      # (half of it, or twice: a loop too)
            same = abs((b - a) / ln - 1) < 1e-3
            st = abs(a - l / 1000) < .012
            good += same and st
            length += lk
            none += m[1] != 'found'
            if verbose and not (same and st): print('   ', os.path.basename(p)[:44], bpm, n, tail, '|', r[len(p) + 2:])
        print('%-28s the loop exact %3d %%   its length right (or half) %3d %%   no beat %3d %%' % (what, 100 * good // len(u), 100 * length // len(u), 100 * none // len(u)))
if __name__ == '__main__': main()
