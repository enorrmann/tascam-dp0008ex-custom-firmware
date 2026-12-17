#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# usbprobe: compares two calibration files (bench.c's /USBPROBE/EMUCAL.TXT), the chip's and the emulator's:
#   calcmp.py CHIP.TXT EMU.TXT [--all]
# Prints each figure both have, the error of the second against the first, and marks the ones off by more than
# 5 % and (for cycles) more than half a cycle: what to tune in emu/ (README.md "Calibration"). --all: every line.
import sys


def load(path):
    d, order = {}, []
    for ln in open(path, encoding='latin-1'):
        ln = ln.strip()
        if not ln or ln.startswith('#'):
            continue
        head, _, what = ln.partition('#')
        f = head.split()
        if len(f) < 3:
            continue
        try:
            v = float(f[1])
        except ValueError:
            continue
        d[f[0]] = (v, f[2], what.strip())
        order.append(f[0])
    return d, order


def main(a):
    if len(a) < 2:
        print(__doc__ or 'usage: calcmp.py CHIP.TXT EMU.TXT [--all]')
        return 2
    chip, order = load(a[0])
    emu, _ = load(a[1])
    show_all = '--all' in a
    off = n = 0
    tot = 0.0
    print(f"{'name':16s} {'chip':>10s} {'emu':>10s} {'error':>8s}  unit")
    for k in order:
        if k not in emu:
            continue
        c, unit, what = chip[k]
        e = emu[k][0]
        err = (e - c) * 100.0 / c if c else (0.0 if e == 0 else float('inf'))
        bad = abs(err) > 5.0 and (unit != 'cyc' or abs(e - c) > 0.5)
        n += 1
        tot += min(abs(err), 1000.0)
        off += bad
        if bad or show_all:
            print(f"{k:16s} {c:10g} {e:10g} {err:+7.1f}%  {unit:6s} {'<-- ' if bad else '    '}{what}")
    missing = [k for k in order if k not in emu]
    print(f"{n} figures, {off} off (> 5 %), mean absolute error {tot / max(n, 1):.1f} %")
    if missing:
        print("only in the first file: " + ' '.join(missing))
    return 0


sys.exit(main(sys.argv[1:]))
