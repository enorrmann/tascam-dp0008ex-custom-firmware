#!/usr/bin/env python3
"""LOOPER, LOG=1: reads /SNDnn.WAV (ui/spy.c), the first 30 s of a power-on inside the core: a line a second for each
channel with sound: peak, level without the clicks (median of 1 ms peaks), clicks, the first ones' frames.
A click: a sample whose step from its neighbours' line is 12 times what the 20 ms around it have, and over 40.
    python3 tools/bench/spy_read.py SND01.WAV"""
import sys, struct, array

NAMES = ['in A', 'in B', 'out L', 'ret L']


def read(path):
    b = open(path, 'rb').read()
    i, n = b.index(b'data', 500) + 8, 0
    n = min(struct.unpack('<I', b[i - 4:i])[0], len(b) - i) // 8 * 8
    s = array.array('h', b[i:i + n])
    return [s[c::4] for c in range(4)]


def clicks(x, w=882):
    r, last = [], -999
    d = [abs(2 * x[i] - x[i - 1] - x[i + 1]) for i in range(1, len(x) - 1)]
    for a in range(0, len(d), w):
        seg = d[a:a + w]
        lim = max(40, 12 * sorted(seg)[len(seg) // 2])
        for i, v in enumerate(seg):
            if v > lim:
                if a + i - last > 220: r.append(a + i + 1)     # (5 ms: one click)
                last = a + i
    return r


def main():
    ch = read(sys.argv[1])
    print('%.1f s' % (len(ch[0]) / 44100))
    for c, x in enumerate(ch):
        ck = clicks(x)
        print('%s: peak %d, %d clicks' % (NAMES[c], max(map(abs, x), default=0), len(ck)))
        for s in range(0, len(x), 44100):
            seg = x[s:s + 44100]
            if not any(seg): continue
            m = sorted(max(map(abs, seg[i:i + 44]), default=0) for i in range(0, len(seg), 44))
            k = [i for i in ck if s <= i < s + 44100]
            print('  %3d s  peak %5d  level %5d  clicks %3d  %s' % (s // 44100, max(map(abs, seg)), m[len(m) // 2], len(k), k[:6]))


if __name__ == '__main__': main()
