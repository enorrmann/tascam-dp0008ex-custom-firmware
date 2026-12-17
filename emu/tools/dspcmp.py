#!/usr/bin/env python3
"""dspcmp.py A.raw B.raw: two returns of dspbench (-o), the lag between them and the samples that differ after it."""
import array, sys
def rd(f):
    a = array.array('h'); a.frombytes(open(f, 'rb').read()); a.byteswap(); return a
a, b = rd(sys.argv[1]), rd(sys.argv[2])
n = min(len(a), len(b)) // 2
s = next((i for i in range(n) if a[2 * i] or a[2 * i + 1]), 0)     # from the first sound
w = range(s + 500, min(s + 2500, n - 400))
best = min((sum(abs(a[2 * i] - b[2 * (i + l)]) for i in w), l) for l in range(-200, 300))
lag = best[1]
r = range(max(0, -lag), n - max(0, lag))
d = [abs(a[2 * i + c] - b[2 * (i + lag) + c]) for i in r for c in (0, 1)]
bad = sum(x != 0 for x in d)
print(f"lag {lag} frames, {bad} of {len(d)} samples differ, at most {max(d)}; peak {max(abs(x) for x in a)}")
sys.exit(bad != 0)
