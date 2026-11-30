#!/usr/bin/env python3
"""fwkit - TASCAM DP-008EX firmware toolkit.  Full docs: FWKIT.md

  fw.py info    FILE.101                      header + section table
  fw.py unpack  FILE.101 DIR                  image + every section as .bin
  fw.py pack    DIR OUT.101                   rebuild from (edited) DIR/sections
  fw.py build   PATCHDIR... -o OUT.101        compile + link + apply patches
  fw.py dis     ADDR [END|+LEN] [-f FILE.101] disassemble (symbols annotated)
  fw.py refs    ADDR [+LEN]                   who references ADDR (or a range)
  fw.py caves   [--min N] [--write]           find dead functions usable as caves
  fw.py diff    A.101 B.101                   changed RAM ranges, disassembled
  fw.py verify  FILE.101                      safety checks (loader, updater, flash)
"""
import argparse, json, os, re, subprocess, sys, tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import ROOT                                    # noqa: E402
from fwlib.container import read_update, write_update, build_update, describe   # noqa: E402
from fwlib import safety                                 # noqa: E402
from fwlib.image import Image, FLASH_BASE                # noqa: E402
from fwlib.target import Target                          # noqa: E402
from fwlib import build as B                             # noqa: E402
from fwlib.analysis import RefIndex, find_dead           # noqa: E402


def num(s):
    return int(s, 0) if s.startswith("0x") else int(s, 16)


def load_any(path, target):
    if path is None:
        return target.load()
    info, image = read_update(path)
    if info["problems"]:
        print("warning:", describe(info), file=sys.stderr)
    return Image(image)


# ---------------------------------------------------------------- safe output
def safe_write(t, path, image, magic, version, build, date, allow=(), code_ranges=None, operands=None):
    """Build the .101 in memory, run every safety check, write only if clean."""
    raw = build_update(image, magic, version, build, date)
    err, warn = safety.verify(t, raw, allow, code_ranges, operands)
    print("safety check:")
    safety.report(err, warn, sys.stdout)
    if err:
        raise SystemExit(f"REFUSED: {len(err)} safety error(s); {path} was NOT written")
    print(f"  OK ({len(warn)} warning(s))")
    tmp = path + ".tmp"
    open(tmp, "wb").write(raw)
    os.replace(tmp, path)
    return len(raw)


# ---------------------------------------------------------------- info/unpack/pack
def cmd_info(a):
    info, image = read_update(a.file)
    print(describe(info))
    img = Image(image)
    print(f"{'#':>2} {'kind':6} {'dst':>10} {'flash src':>10} {'csize':>8} {'size':>8}")
    for i, (dst, src, size) in enumerate(img.entries):
        s = next((s for s in img.sections if s.index == i), None)
        kind = s.kind if s else "empty"
        dlen = len(s.data) if s else 0
        print(f"{i:2} {kind:6} {dst:#10x} {src - FLASH_BASE:#10x} {size:#8x} {dlen:8}")


def cmd_unpack(a):
    info, image = read_update(a.file)
    img = Image(image)
    os.makedirs(os.path.join(a.dir, "sections"), exist_ok=True)
    open(os.path.join(a.dir, "image.bin"), "wb").write(image)
    open(os.path.join(a.dir, "ram_image.bin"), "wb").write(img.ram_image())
    meta = dict(magic=info["magic"].rstrip(b"\0").decode(), version=info["version"],
                build=info["build"], date=info["date"], sections=[])
    for s in img.sections:
        fn = f"sec_{s.dst:08x}.bin"
        open(os.path.join(a.dir, "sections", fn), "wb").write(s.data)
        meta["sections"].append(dict(index=s.index, kind=s.kind, dst=hex(s.dst), file=fn))
    json.dump(meta, open(os.path.join(a.dir, "manifest.json"), "w"), indent=1)
    print(describe(info))
    print(f"unpacked {len(img.sections)} sections -> {a.dir}/sections")


def cmd_pack(a):
    meta = json.load(open(os.path.join(a.dir, "manifest.json")))
    img = Image(open(os.path.join(a.dir, "image.bin"), "rb").read())
    for m in meta["sections"]:
        s = next(s for s in img.sections if s.index == m["index"])
        s.data = open(os.path.join(a.dir, "sections", m["file"]), "rb").read()
        if s.kind == "memcpy" and s.changed:
            raise SystemExit("memcpy (stage-2) sections cannot change size/content via pack")
        if s.changed:
            print(f"  changed: section #{s.index} dst {s.dst:#x}")
    out = img.rebuild()
    n = safe_write(Target(a.target), a.out, out, meta["magic"].encode().ljust(8, b"\0"),
                   meta["version"], meta["build"], meta["date"])
    print(f"wrote {a.out} ({n} B)")


# ---------------------------------------------------------------- build
def cmd_build(a):
    t = Target(a.target)
    img = t.load()
    patches = [B.Patch(p) for p in a.patches]
    bdir = a.build_dir or os.path.join(os.path.dirname(os.path.abspath(a.out)), "build")
    try:
        writes, expects, fixed, place, symtab, elf, code_ranges, operands = B.build(t, patches, bdir)
    except B.BuildError as e:
        raise SystemExit(f"BUILD FAILED\n{e}")
    # expectations against the stock image
    for addr, want in expects:
        s = img.section_at(addr)
        got = s.orig[addr - s.dst: addr - s.dst + len(want)]
        if got != want:
            raise SystemExit(f"expect failed at {addr:#x}: image has {got.hex()}, "
                             f"patch expects {want.hex()} (wrong firmware version?)")
    covered = lambda a_, n: any(e <= a_ and a_ + n <= e + len(w) for e, w in expects)
    for o, sec, addr, n in fixed:
        if not B.in_caves(t, addr, n) and not covered(addr, n):
            print(f"warning: {os.path.basename(o)}:{sec} @ {addr:#x} ({n} B) overwrites code "
                  "with no [[expect]] guard", file=sys.stderr)
    data = {}
    app = img.section(t.app_base)
    for addr, blob in writes:
        if t.app_ext and t.app_ext[0] <= addr and addr + len(blob) <= t.app_ext[1]:
            # app extension: grow the app section (zero fill up to addr)
            buf = data.setdefault(app.dst, bytearray(app.data))
            end = addr + len(blob) - app.dst
            if len(buf) < end:
                buf.extend(bytes(end - len(buf)))
            buf[addr - app.dst: end] = blob
            continue
        s = img.section_at(addr)
        if s is None or addr + len(blob) > s.dst + len(s.data):
            raise SystemExit(f"output {addr:#x}+{len(blob)} is outside every loaded section")
        if s.kind != "lzss":
            raise SystemExit(f"output {addr:#x} hits the stage-2 copy; not supported")
        buf = data.setdefault(s.dst, bytearray(s.data))
        buf[addr - s.dst: addr - s.dst + len(blob)] = blob
    if len(data.get(app.dst, app.data)) > len(app.orig):
        print(f"app section grown {len(app.orig):#x} -> {len(data[app.dst]):#x} B "
              f"(extension {app.dst + len(app.orig):#x}-{app.dst + len(data[app.dst]):#x})")
    for dst, buf in data.items():
        img.section(dst).data = bytes(buf)
    out = img.rebuild()
    n = safe_write(t, a.out, out, t.magic, t.version, t.build, t.date,
                   [x for p in patches for x in p.allow], code_ranges, operands)
    # artifacts
    app = img.section(t.app_base)
    open(os.path.join(bdir, f"sec_{t.app_base:08x}.bin"), "wb").write(app.data)
    with open(os.path.join(bdir, "report.txt"), "w") as f:
        f.write(f"patches: {', '.join(p.name for p in patches)}\n\nwrites:\n")
        for addr, blob in writes:
            f.write(f"  {addr:#08x} {len(blob):5} B\n")
        f.write("\nsymbols:\n")
        for v, nme in symtab:
            f.write(f"  {v:#08x} {nme}\n")
    print(f"patches : {', '.join(p.name for p in patches)}")
    for addr, blob in writes:
        print(f"  write {addr:#08x} {len(blob):5} B")
    print(f"wrote {a.out} ({n} B); artifacts in {bdir}")
    # round-trip self check
    info, back = read_update(a.out)
    assert not info["problems"], info["problems"]
    chk = Image(back)
    for s in img.sections:
        assert chk.section(s.dst).data == s.data, f"round-trip mismatch {s.dst:#x}"
    print("round-trip check: OK")


# ---------------------------------------------------------------- dis/refs/caves/diff
def _symmap(t):
    m = {}
    for n, v in t.symbols().items():
        m.setdefault(v, n)
    return m


def disassemble(img, start, end, symmap):
    s = img.section_at(start)
    if s is None:
        raise SystemExit(f"{start:#x} is not in a loaded section")
    end = min(end, s.dst + len(s.data))
    with tempfile.NamedTemporaryFile(suffix=".bin") as f:
        f.write(s.data); f.flush()
        out = subprocess.run([B.OBJDUMP, "-D", "-b", "binary", "-m", f"m68k:{B.CPU}",
                              f"--adjust-vma={s.dst:#x}", f"--start-address={start:#x}",
                              f"--stop-address={end:#x}", f.name],
                             capture_output=True, text=True, check=True).stdout
    lines = []
    for ln in out.splitlines():
        if not re.match(r"\s+[0-9a-f]+:", ln):
            continue
        addr = int(ln.split(":")[0], 16)
        tag = f"{symmap[addr]}:\n" if addr in symmap else ""
        notes = [symmap[int(h, 16)] for h in re.findall(r"0x([0-9a-f]+)", ln.split("\t")[-1])
                 if int(h, 16) in symmap]
        lines.append(tag + ln + (f"    ; {', '.join(notes)}" if notes else ""))
    return "\n".join(lines)


def parse_range(a, b, default_len=0x40):
    start = num(a)
    if b is None:
        return start, start + default_len
    return (start, start + num(b[1:])) if b.startswith("+") else (start, num(b))


def cmd_verify(a):
    t = Target(a.target)
    raw = open(a.file, "rb").read()
    allow = [(int(v, 0), "allowed on the command line") for v in (a.allow or [])]
    err, warn = safety.verify(t, raw, allow)
    safety.report(err, warn, sys.stdout)
    print(f"{a.file}: {'UNSAFE' if err else 'OK'} ({len(err)} error(s), {len(warn)} warning(s))")
    sys.exit(1 if err else 0)


def cmd_dis(a):
    t = Target(a.target)
    img = load_any(a.file, t)
    start, end = parse_range(a.addr, a.end)
    print(disassemble(img, start, end, _symmap(t)))


def cmd_refs(a):
    t = Target(a.target)
    img = t.load()
    start, end = parse_range(a.addr, a.end, 1)
    app = img.section(t.app_base)
    idx = RefIndex(img, t.app_base, app.data)
    hits = idx.refs_to(start, end)
    for tgt, src, kind in hits:
        print(f"  {kind:4} {src:#08x} -> {tgt:#08x}")
    print(f"{len(hits)} reference(s); note: 'abs' also matches plain numbers")


def cmd_caves(a):
    t = Target(a.target)
    img = t.load()
    dead = find_dead(img, t.app_base, a.min)
    # drop functions touching peripherals / SR / VBR / rte: possible ISRs that
    # get installed through computed addresses the static scan cannot see
    hw = re.compile(r"0x(8|1)0[0-9a-f]{6}\b|0x[89a]0{2}[0-9a-f]{5}\b|%sr|%vbr|movec|rte|stop #")
    sm = _symmap(t)
    dead = [d for d in dead if not hw.search(disassemble(img, d[0], d[1], sm))]
    total = sum(u - s for s, u, _ in dead)
    lines = ["# start  end   (free code caves = unreferenced functions; generated by",
             "#                 `fw.py caves --write`; delete lines you do not trust)",
             "# functions that touch MBAR/MBAR2/DSP registers, %sr/%vbr or rte are excluded"]
    lines += [f"{s:06x} {u:06x}  # dead func {s:#x}, {u - s} B usable of {e - s}" for s, u, e in dead]
    print("\n".join(lines))
    print(f"# {len(dead)} caves, {total} bytes", file=sys.stderr)
    if a.write:
        open(os.path.join(t.dir, "caves.txt"), "w").write("\n".join(lines) + "\n")
        print(f"wrote {t.dir}/caves.txt", file=sys.stderr)


def cmd_diff(a):
    t = Target(a.target)
    ia, ib = load_any(a.a, t), load_any(a.b, t)
    sm = _symmap(t)
    for sa in ia.sections:
        sb = ib.section(sa.dst)
        da, db = sa.data, sb.data
        if da == db:
            continue
        if len(da) != len(db):
            print(f"section {sa.dst:#x}: size {len(da)} -> {len(db)}")
        n = min(len(da), len(db))
        i = 0
        while i < n:
            if da[i] == db[i]:
                i += 1; continue
            j = i
            while j < n and (da[j] != db[j] or (j + 8 < n and da[j:j + 8] != db[j:j + 8])):
                j += 1
            lo, hi = (sa.dst + i) & ~1, (sa.dst + j + 1) & ~1
            print(f"=== {lo:#x}..{hi:#x} ({hi - lo} B)")
            if sa.kind == "lzss" and sa.dst == t.app_base:
                print("--- A\n" + disassemble(ia, lo, hi, sm))
                print("--- B\n" + disassemble(ib, lo, hi, sm))
            else:
                print(f"  A {da[lo - sa.dst:hi - sa.dst].hex()}\n  B {db[lo - sa.dst:hi - sa.dst].hex()}")
            i = j


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-t", "--target", default="dp008ex_b22")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("info"); p.add_argument("file")
    p = sub.add_parser("unpack"); p.add_argument("file"); p.add_argument("dir")
    p = sub.add_parser("pack"); p.add_argument("dir"); p.add_argument("out")
    p = sub.add_parser("build"); p.add_argument("patches", nargs="+")
    p.add_argument("-o", "--out", required=True); p.add_argument("--build-dir")
    p = sub.add_parser("dis"); p.add_argument("addr"); p.add_argument("end", nargs="?")
    p.add_argument("-f", "--file")
    p = sub.add_parser("refs"); p.add_argument("addr"); p.add_argument("end", nargs="?")
    p = sub.add_parser("caves"); p.add_argument("--min", type=int, default=64)
    p.add_argument("--write", action="store_true")
    p = sub.add_parser("diff"); p.add_argument("a"); p.add_argument("b")
    p = sub.add_parser("verify"); p.add_argument("file")
    p.add_argument("--allow", action="append", help="pointer value a patch uses on purpose")
    a = ap.parse_args()
    globals()["cmd_" + a.cmd](a)


if __name__ == "__main__":
    main()
