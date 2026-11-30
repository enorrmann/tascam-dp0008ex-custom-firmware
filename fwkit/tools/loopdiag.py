#!/usr/bin/env python3
"""Decode LOOPDIAG.BIN written by patches/diag_loop (copy it from the card root).

Usage: fwkit/tools/loopdiag.py LOOPDIAG.BIN
"""
import struct, sys

HDR = ["magic", "loop_in", "loop_out", "loop_long", "cache_slot", "main_slot", "tracks",
       "chunk", "mode548c", "disk_def_slot", "precache_result", "n_precache", "n_reread",
       "srv_status", "srv_pos", "ticks", "written_to", "n_events"]
FLAGS = {1: "DSP<-cache", 2: "long", 4: "armed", 8: "play"}
CODES = {"A": "armed", "P": "precache done", "R": "IN re-read done", "W": "wrap (pos went back)",
         "F": "flags changed", "S": "sample"}


def main(path):
    d = open(path, "rb").read()
    h = dict(zip(HDR, struct.unpack_from(">18I", d, 0)))
    if h["magic"] not in (0x4C444731, 0x4C444732, 0x4C444733):
        sys.exit("not a LOOPDIAG file")
    if h["magic"] in (0x4C444732, 0x4C444733):
        print("written to:", {1: "C:\\ created", 2: "C:\\ existing file overwritten"}.get(h["written_to"], "?"))
    o = 72
    srv = [struct.unpack_from(">4I", d, o + 16 * i) for i in range(13)]; o += 13 * 16
    dsk = [struct.unpack_from(">5I", d, o + 20 * i) for i in range(13)]; o += 13 * 20
    print("== header")
    for k in HDR[1:]:
        print(f"  {k:16} {h[k]:#x}" + (f"  ({h[k] / 44100:.3f} s)" if k in ("loop_in", "loop_out") else ""))
    print("== buffer slots (word addresses rel. 0x440000; byte = 0x440000 + 2*(w-0x440000))")
    for i in range(13):
        u, s, e, z = srv[i]
        du, ds, de, dz, df = dsk[i]
        same = "ok" if (u, s, e, z) == (du, ds, de, dz) else "MISMATCH server/disk"
        if z or dz:
            print(f"  slot {i:2}: server unit {u} {s:#x}-{e:#x} size {z:#x} | disk unit {du} "
                  f"{ds:#x}-{de:#x} size {dz:#x} frames {df} ({df / 44100:.2f} s)  {same}")
    print("== events  (cIN/mIN: |samples| at loop IN in cache/main ring; cPOS/mPOS: at current pos)")
    print("  tick  ev  flags                    pre rr  pos      cIN   mIN   cPOS  mPOS")
    for i in range(h["n_events"]):
        t, code, fl, cnt, ph, pl, cin, mn, cp, mp = struct.unpack_from(">HBBBBHHHHH", d, o + 16 * i)
        f = ",".join(v for b, v in FLAGS.items() if fl & b)
        pos = (ph << 16) | pl
        print(f"  {t:5} {chr(code)}   {f:24} {cnt >> 4:3} {cnt & 15:2}  {pos:06x}  "
              f"{cin:5} {mn:5} {cp:5} {mp:5}   {CODES.get(chr(code), '')}")


if __name__ == "__main__":
    main(sys.argv[1])


def snaps(path):
    d = open(path, "rb").read()
    h = struct.unpack_from(">18I", d, 0)
    if h[0] != 0x4C444733:
        return
    o = 72 + 13 * 16 + 13 * 20 + 16 * h[17]
    (n,) = struct.unpack_from(">I", d, o); o += 4
    names = ["list(bd54)", "cur(bd58)", "end(bd5c)", "start(bd60)", "b34*b35(bd64)", "stride(bd68)",
             "rec6c", "rec70", "rec74", "rec78", "rec7c", "bd80", "len(bd88)", "next(bd8c)", "cmd(bd90)", "bd84"]
    print("== DSP transfer descriptor snapshots (+ cache vs main samples at IN)")
    for i in range(n):
        ev, e80, b34, b35, b36, eq, ne = struct.unpack_from(">HBBBBBB", d, o)
        dd = struct.unpack_from(">16I", d, o + 8)
        cw, mw = struct.unpack_from(">II", d, o + 8 + 64)
        o += 8 + 64 + 8
        print(f"  @event {ev:3}  ebc80={e80}  b34={b34} b35={b35} b36={b36}  IN cache==main: {eq} equal / {ne} different"
              f"  first word cache {cw:08x} main {mw:08x}")
        print("     " + "  ".join(f"{nm}={v:#x}" for nm, v in zip(names, dd)))


if __name__ == "__main__" and len(sys.argv) > 1:
    snaps(sys.argv[1])
