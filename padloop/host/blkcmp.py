#!/usr/bin/env python3
"""blkcmp.py DIR REF: the "blk" scene's renders (test_pl blk: DIR/blk<pass>_<block>.wav) at every block size against
the one at REF frames: the most a sample differs and the difference's level under the signal.  make blkcheck."""
import glob, os, re, struct, sys, math

def rd(p):
    b = open(p, "rb").read()
    return struct.unpack("<%dh" % ((len(b) - 44) // 2), b[44:])

d, ref = sys.argv[1], int(sys.argv[2])
bad = 0
for f in sorted(glob.glob(os.path.join(d, "blk*_*.wav"))):
    m = re.match(r"blk(\d)_(\d+)\.wav", os.path.basename(f))
    if not m or int(m.group(2)) == ref:
        continue
    r = os.path.join(d, "blk%s_%d.wav" % (m.group(1), ref))
    if not os.path.exists(r):
        continue
    a, b = rd(f), rd(r)
    n = min(len(a), len(b))
    mx = max(abs(a[i] - b[i]) for i in range(n))
    at = next(i for i in range(n) if abs(a[i] - b[i]) == mx) // 2
    es = sum((a[i] - b[i]) ** 2 for i in range(n)) / n
    ss = sum(b[i] ** 2 for i in range(n)) / n
    db = 10 * math.log10(es / ss) if es else -999.0
    print("%s against %d frames: %d frames (%d), most %d at frame %d, difference %.1f dB under the signal"
          % (os.path.basename(f), ref, n // 2, len(b) // 2, mx, at, -db))
    if len(a) != len(b) or mx > 8:
        bad = 1
sys.exit(bad)
