#!/usr/bin/env python3
"""The launcher on the emulated unit (emu/out/dp8), from the reset vector (-B: the stock flash loader, its early init,
kboot, as on the unit), with every port's out/*.dpa on the card.  `make emu`; README.md.

  tools/emu.py [--keep DIR] [--progs DIR] [scene ...]
                    scenes: open back auto bad stock log empty nocard (all, in parallel, ~1 min)

They need LOG=1 programs (looper, jt4000 and usbprobe at least; --progs: where, not every port's out/): a program's kernel
log comes out of the UART, and the launcher writes its own, /LAUNCHER.LOG on the card, for those only.  `log` takes the
flag out of one: nothing on the card then, unless LAUNCHER.CFG says log=1.  The LCD's pictures in DIR."""
import argparse, glob, os, re, shutil, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

H = os.path.dirname(os.path.abspath(__file__))
T = os.path.join(H, "..", "..")
DP8 = os.path.join(T, "emu", "out", "dp8")
IMG = os.path.join(H, "..", "out", "launcher.101")
SAMPLES = os.path.join(T, "sloop", "out", "sdroot", "SLOOP", "SAMPLES.BIN")
ap = argparse.ArgumentParser()
ap.add_argument("--keep")
ap.add_argument("--progs")
ap.add_argument("scene", nargs="*")
a = ap.parse_args()
progs = sorted(glob.glob(os.path.join(a.progs, "*.dpa") if a.progs else os.path.join(T, "*", "out", "*.dpa")),
               key=lambda p: os.path.basename(p).lower())
names = [os.path.basename(p) for p in progs]
START = 2.0                                         # the list is up (the stock's start is in it)


def card(d, files, sub="APPS"):
    r = os.path.join(d, "root")
    os.makedirs(r)
    if files is not None:
        os.makedirs(os.path.join(r, sub))
        for n, data in files.items():
            open(os.path.join(r, sub, n), "wb").write(data)
    if os.path.exists(SAMPLES):
        os.makedirs(os.path.join(r, "SLOOP"))
        shutil.copy(SAMPLES, os.path.join(r, "SLOOP"))
    img = os.path.join(d, "sd.img")
    subprocess.run([sys.executable, os.path.join(T, "emu", "tools", "mkfat.py"), img, r, "--size", "64"], check=True,
                   stdout=subprocess.DEVNULL)
    shutil.rmtree(r)
    return img


def run(d, tag, img, secs, keys):
    k = os.path.join(d, tag)
    open(k + ".txt", "w").write("".join("%.2f %s\n" % (t, c.replace("lcd ", "lcd " + k + "_")) for t, c in sorted(keys)))
    cmd = [DP8, "-B", "-D", "-s", str(secs), "-i", k + ".txt", "-k", k + ".log"] + (["-d", img, "-w"] if img else []) + [IMG]
    p = subprocess.run(cmd, capture_output=True, text=True)
    log = open(k + ".log", errors="replace").read()
    for f in ("AUDIO.LOG", "LAUNCHER.LOG") if img else ():
        open(k + "_" + f, "w").write(text(img, f) or "")
    return p.returncode, log, p.stderr


def text(img, name):
    """a small file of the card's root, found by its first cluster in the root's entries (FAT32, one FAT read)"""
    b = open(img, "rb").read()
    v = 512 * struct.unpack_from("<I", b, 0x1BE + 8)[0]
    spc, res, nf, fsz, root = b[v + 13], *struct.unpack_from("<H", b, v + 14), b[v + 16], *struct.unpack_from("<I", b, v + 36), \
        *struct.unpack_from("<I", b, v + 44)
    fat, data = v + 512 * res, v + 512 * (res + nf * fsz)

    def chain(c):
        o = b""
        while 2 <= c < 0x0FFFFFF8:
            o += b[data + (c - 2) * spc * 512:data + (c - 1) * spc * 512]
            c = struct.unpack_from("<I", b, fat + 4 * c)[0] & 0x0FFFFFFF
        return o
    d = root
    for part in name.strip("/").split("/"):
        base, _, ext = part.upper().partition(".")
        key = (base.ljust(8) + ext.ljust(3)).encode()
        ents = chain(d)
        for i in range(0, len(ents), 32):
            e = ents[i:i + 32]
            if e[:11] == key and e[11] != 15:
                d, size = struct.unpack_from("<H", e, 20)[0] << 16 | struct.unpack_from("<H", e, 26)[0], struct.unpack_from("<I", e, 28)[0]
                break
        else:
            return None
    return chain(d)[:size].decode("latin1") if size else ""


fails = []


def ok(scene, what, good, more=""):
    print("  %-4s  %-7s %s%s" % ("ok" if good else "FAIL", scene, what, "" if good else "   " + more))
    if not good:
        fails.append(scene + ": " + what)


def pick(i, t):                                     # the cursor from the top to program i, and OPEN
    return ([(t, "jog %d" % i)] if i else []) + [(t + 0.5, "press F4")]


def starts(log, img):
    """the programs' kernels that started (UART), those that got to their UI task with the card and the audio up (each
    appends its start to /AUDIO.LOG just before; the UART is the DSP's by then), panics"""
    al = text(img, "AUDIO.LOG") or ""
    return (len(re.findall(r"DP-008EX kernel", log)), len(re.findall(r"^---- .*?^\[ .*?audio: dsp ok -> dma.*?FS: FAT32", al, re.S | re.M)),
            len(re.findall(r"PANIC|panic|check .*bad", log + al)))


def allfiles():
    return {n: open(p, "rb").read() for n, p in zip(names, progs)}


def s_open(d, i):
    img = card(d, allfiles())
    rc, log, err = run(d, "open", img, 9, pick(i, START) + [(8.9, "lcd p.png")])
    lk = text(img, "LAUNCHER.LOG") or ""
    ok("open", "%s starts, its UI task runs" % names[i], rc == 0 and starts(log, img) == (1, 1, 0), str((rc, starts(log, img), err[-300:])))
    m = re.search(re.escape(names[i]) + r"\s+\[.*?\]\s+\d+ B in \d+ ms: ok", lk)
    ok("open", "%s" % (re.sub(r"\s+\[.*?\]\s+", " ", m.group(0)) if m else names[i] + " in LAUNCHER.LOG"), bool(m), lk[-300:])
    cfg = text(img, "APPS/LAUNCHER.CFG") or ""
    ok("open", "%s remembered" % names[i], "last=" + names[i] in cfg, cfg)


def s_back(d, i=None):
    """looper -> MENU, Programs (SD), YES (held) -> the list -> the next program"""
    img = card(d, allfiles())
    i = names.index("looper.dpa")
    k = pick(i, START) + [(7.5, "press MENU"), (8.0, "jog 2"), (8.3, "press F4"), (8.6, "lcd ask.png"), (8.7, "press F4 3000"),
                          (13.0, "lcd list.png"), (13.1, "jog 1"), (13.6, "press F4"), (20.4, "lcd p.png")]
    rc, log, err = run(d, "back", img, 20.5, k)
    lk = text(img, "LAUNCHER.LOG") or ""
    ok("back", "two programs, one after the other", rc == 0 and starts(log, img) == (2, 2, 0), str((rc, starts(log, img), err[-300:])))
    ok("back", "the launcher knew it was a return", "boot_by 00000000" in lk and "boot_by 4241434b" in lk, lk[-600:])
    ok("back", "the second is the next in the list (the cursor on the last one)", names[i + 1] in lk.split("4241434b")[-1], lk[-300:])


def s_auto(d, i=None):
    img = card(d, allfiles())
    i = names.index("jt4000.dpa")
    run(d, "auto1", img, 8, pick(i, START)[:-1] + [(START + 0.4, "press F3"), (START + 0.8, "press F4")])
    cfg = text(img, "APPS/LAUNCHER.CFG") or ""
    ok("auto", "set and kept", "auto=1" in cfg and "last=" + names[i] in cfg, cfg)
    img2 = img + "2"
    shutil.copy(img, img2)
    with ThreadPoolExecutor(2) as ex:
        a = ex.submit(run, d, "auto2", img, 9, [(START, "lcd ask.png"), (8.9, "lcd p.png")])
        b = ex.submit(run, d, "auto3", img2, 9, [(START, "press STOP"), (8.9, "lcd p.png")])
        ok("auto", "opens the last one by itself", starts(a.result()[1], img)[0] == 1, str(starts(a.result()[1], img)))
        ok("auto", "a key stays in the list", starts(b.result()[1], img2)[0] == 0, str(starts(b.result()[1], img2)))


def s_bad(d, i=None):
    g = open(progs[names.index("usbprobe.dpa")], "rb").read()
    hit = bytearray(g)
    hit[100000] ^= 1
    img = card(d, {"a_flip.dpa": bytes(hit), "b_cut.dpa": g[:-4096], "c_junk.dpa": b"hello" * 1000, "d_empty.dpa": b"",
                   "e_good.dpa": g, "._e_good.dpa": b"x" * 4096, "notes.txt": b"hi", "f_v2.dpa": b"DPA2" + g[4:]})
    k = [(START, "press F4"), (3.2, "lcd flip.png"), (3.3, "press F4")]
    for n in range(1, 4):
        t = 3.0 + n
        k += [(t, "jog 1"), (t + .3, "press F4"), (t + .7, "lcd bad%d.png" % n), (t + .8, "press F4")]
    k += [(7.0, "jog 1"), (7.5, "press F4"), (15.9, "lcd p.png")]
    rc, log, err = run(d, "bad", img, 16, k)
    lk = text(img, "LAUNCHER.LOG") or ""
    ok("bad", "one flipped bit is refused", "a_flip.dpa" in lk and "damaged (CRC)" in lk, lk[-500:])
    ok("bad", "six listed, the good one starts after four refused", "launcher: 6 programs" in lk and starts(log, img)[0] == 1, lk[-500:])


def s_stock(d, i=None):
    """from a program: Update mode and Restart (TASCAM) still leave for the stock firmware, not for the launcher (looked at 1 s
    after its start: emulated without its DSP it falls and resets itself 2 s in, and kboot then starts the kernel)"""
    i = names.index("looper.dpa")
    img = card(d, allfiles())
    img2 = img + "2"
    shutil.copy(img, img2)

    def go(tag, im, n):
        return run(d, tag, im, 12, pick(i, START) + [(7.5, "press MENU"), (8.0, "jog %d" % n), (8.4, "lcd menu.png"), (8.5, "press F4"),
                                                     (9.0, "press F4"), (11.9, "lcd p.png")])
    with ThreadPoolExecutor(2) as ex:
        for what, f, im in [(t, ex.submit(go, t, m, n), m) for t, m, n in (("update", img, 4), ("restart", img2, 5))]:
            rc, log, err = f.result()
            lk, pc = text(im, "LAUNCHER.LOG") or "", int(re.search(r"dp8: pc (\w+)", err).group(1), 16)
            ok("stock", what + ": the stock firmware runs", rc == 0 and starts(log, im)[0] == 1 and lk.count("app start") == 1
               and not 0x600000 <= pc < 0x800000, str((starts(log, im), hex(pc), err[-200:])))


def flag(g, v):
    """the program with its image's flags (start.S, 0x40c) at v, its CRC made again"""
    b = bytearray(g[512:])
    struct.pack_into(">I", b, 0x40C, v)
    c = 0xFFFFFFFF
    for x in b:
        c ^= x << 24
        for _ in range(8):
            c = (c << 1 ^ 0x04C11DB7 if c & 0x80000000 else c << 1) & 0xFFFFFFFF
    return g[:12] + struct.pack(">I", c) + g[16:512] + bytes(b)


def s_log(d, i=None):
    """the program says if the launcher's log goes to the card; log=1 in LAUNCHER.CFG: always, a refused program's too"""
    g = open(progs[names.index("usbprobe.dpa")], "rb").read()
    rel = flag(g, 0)
    ok("log", "the CRC here is mkapp.py's", flag(g, 1) == g)

    def go(tag, files):
        os.makedirs(os.path.join(d, tag))
        im = card(os.path.join(d, tag), files)
        rc, log, err = run(d, tag, im, 8, [(START, "press F4"), (3.4, "lcd p.png")])
        return starts(log, im)[0], text(im, "LAUNCHER.LOG"), text(im, "APPS/LAUNCHER.CFG") or ""
    with ThreadPoolExecutor(4) as ex:
        r = [ex.submit(go, t, f) for t, f in (("yes", {"p.dpa": g}), ("no", {"p.dpa": rel}), ("cfg", {"p.dpa": rel, "LAUNCHER.CFG": b"log=1\r\n"}),
                                              ("cut", {"p.dpa": rel[:-4096], "LAUNCHER.CFG": b"auto=0\r\nlog=1\r\nlast=p.dpa\r\n"}))]
        yes, no, cfg, cut = [x.result() for x in r]
    ok("log", "a LOG=1 program: written", yes[0] == 1 and "p.dpa" in (yes[1] or ""), str(yes))
    ok("log", "a release: no file", no[0] == 1 and no[1] is None, str(no))
    ok("log", "log=1: written for a release, and kept in LAUNCHER.CFG", cfg[0] == 1 and "p.dpa" in (cfg[1] or "") and "log=1" in cfg[2]
       and "last=p.dpa" in cfg[2], str(cfg))
    ok("log", "log=1: a program refused is in it", cut[0] == 0 and "launcher: 1 programs" in (cut[1] or ""), str(cut))


def s_empty(d, i=None):
    img = card(d, None)
    rc, log, err = run(d, "empty", img, 3, [(2.8, "lcd p.png")])
    b = open(img, "rb").read()
    ok("empty", "/APPS made", rc == 0 and b"APPS       " in b, err[-300:])


def s_nocard(d, i=None):
    rc, log, err = run(d, "nocard", None, 5, [(3.0, "lcd p.png"), (3.2, "press F4"), (4.9, "lcd p2.png")])
    ok("nocard", "alive after RETRY", rc == 0 and not re.search("panic", log, re.I), err[-300:])


SC = {"open": s_open, "back": s_back, "auto": s_auto, "bad": s_bad, "stock": s_stock, "log": s_log, "empty": s_empty, "nocard": s_nocard}
subprocess.run(["make", "-s", "-C", os.path.join(T, "emu"), "out/dp8"], check=True)
top = a.keep or tempfile.mkdtemp(prefix="la_")
jobs = []
for s in a.scene or SC:
    for i in (range(len(names)) if s == "open" else [0]):
        d = os.path.join(top, s + (names[i][:-4] if s == "open" else ""))
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        jobs.append((SC[s], d, i))
print("programs:", " ".join(names))
with ThreadPoolExecutor(min(len(jobs), max(2, (os.cpu_count() or 4) * 3 // 4))) as ex:
    for f in [ex.submit(fn, d, i) for fn, d, i in jobs]:
        f.result()
for f in glob.glob(os.path.join(top, "*", "sd.img*")):
    os.remove(f)
if not a.keep:
    shutil.rmtree(top)
print("emu: FAIL\n  " + "\n  ".join(fails) if fails else "emu: ok")
sys.exit(bool(fails))
