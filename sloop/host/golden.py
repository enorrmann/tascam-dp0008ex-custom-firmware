#!/usr/bin/env python3
"""golden.py save|check [sltest]: every engine (3 presets each, mono and poly, chords), the drums of every kit, the
sends and the effects, rendered by host/sltest (the port's core at 22.05 kHz on the PC) and compared word for word.

  ./golden.py save     the references, into out/golden/ (before a change that must not change the sound)
  ./golden.py check    the same scenarios again: each one identical or not (after the change)

The PC runs the C models of the EMAC loops (port/slk.h): an optimisation that keeps the models' words passes here,
and the boot check (port/slk_check.c) proves the EMAC gives them on the chip.  PORTING.md rule 5."""
import os, subprocess, sys, hashlib

H = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(H, "out", "golden")
mode = sys.argv[1] if len(sys.argv) > 1 else "check"
exe = sys.argv[2] if len(sys.argv) > 2 else os.path.join(H, "sltest")

SC = []
for eng in range(12):
    for pre in (0, 3, 7):
        SC.append((f"e{eng}p{pre}", [str(eng), str(pre), "0"], {"SECS": "1"}))
    SC.append((f"e{eng}chord", [str(eng), "1", "0"], {"SECS": "1", "CHORD": "2", "SENDS": "40,40,60"}))
    SC.append((f"e{eng}mono", [str(eng), "2", "1"], {"SECS": "1"}))
for pre in range(8):                                # GRAIN: every preset as a chord (grains, reverse grains, the load cap)
    SC.append((f"grain{pre}", ["8", str(pre), "0"], {"SECS": "2", "CHORD": "2", "SENDS": "40,40,60"}))
SC.append(("grain_hi", ["8", "6", "0"], {"SECS": "2", "CHORD": "2", "PSET": "67:24"}))          # PTCH +24: the load cap
SC.append(("grain_rev", ["8", "4", "0"], {"SECS": "2", "CHORD": "2", "PSET": "69:127,65:20"}))  # RAND 127, short grains
SC.append(("grain_lo", ["8", "5", "0"], {"SECS": "2", "PSET": "67:-24,68:127"}))               # PTCH -24, SPRD 127
for e in (5, 10):                                   # VOICE and PHYS: every preset
    for pre in range(int(subprocess.run([exe, str(e), "0", "0", "/dev/null"], env=dict(os.environ, NPRESETS="1"),
                                        capture_output=True, text=True).stdout or 0)):
        SC.append((f"e{e}all{pre}", [str(e), str(pre), "0"], {"SECS": "1", "CHORD": "2"}))
for kit in range(0, 12, 3):
    SC.append((f"kit{kit}", ["0", "0", "0"], {"SECS": "2", "DRUMS": "1", "KIT": str(kit), "SENDS": "30,50,50"}))

os.makedirs(OUT, exist_ok=True)
bad = 0
for name, args, env in SC:
    e = dict(os.environ, **env)
    tmp = os.path.join(OUT, name + (".ref.wav" if mode == "save" else ".new.wav"))
    subprocess.run([exe] + args + [tmp], env=e, check=True, capture_output=True)
    if mode == "save":
        continue
    a = open(os.path.join(OUT, name + ".ref.wav"), "rb").read()
    b = open(tmp, "rb").read()
    if a != b:
        bad += 1
        n = min(len(a), len(b))
        first = next((i for i in range(44, n) if a[i] != b[i]), n)
        print(f"{name}: DIFFERS (first at byte {first} of {len(a)})")
    os.remove(tmp)
if mode == "save":
    print(f"{len(SC)} references saved in {OUT}")
else:
    print(f"{len(SC) - bad} of {len(SC)} identical")
    sys.exit(bad != 0)
