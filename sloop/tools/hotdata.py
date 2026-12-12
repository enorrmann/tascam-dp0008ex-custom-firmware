#!/usr/bin/env python3
"""hotdata.py <sl.elf> <sloop.o> [--max N] [--list]: the data of SLOOP's core that the audio path reaches in SDRAM.

The 5249 has no data cache: every SDRAM access waits (~25 cycles on the 16-bit bus), and the render's fixed cost
per block was mostly that (the CPU log, ui/cpulog.c: 22 % at rest).  From the roots (sl_render, sl_post) this
follows the calls (direct, and the function pointers in the tables the code reads: ENGINES, ...) and collects the
objects of port/sloop.o that the code reaches by absolute address outside the SRAM.

Prints, by default, the objcopy options that move them (build/hot.txt, used by the Makefile on sloop.o):
    --rename-section .bss.x=.sram.data.hot.x      (SRAM0, copied at boot: zeros and initial values alike)
--list: a table instead (object, size, section, the functions that read it).  Objects over --max bytes (512) and
the ones in SKIP stay where they are.
"""
import collections, re, struct, subprocess, sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
elf, obj = args[0], args[1]
MAX = int(next((a.split("=")[1] for a in sys.argv if a.startswith("--max=")), 512))
LIST = "--list" in sys.argv
ROOTS = ["sl_render", "sl_post"]
SRAM = (0xA0000000, 0xA0020000)
# not worth SRAM: read once per note / per edit, or large and rare (the UI's)
SKIP = {"sl_prof_us", "slp_t"}
# functions that run on an event (a note, a key, a project, a menu), not every block: what only they read stays
SLOW = re.compile(r"note_on|note_off|_desc$|load|sanitize|^input_|chord_|^kb_|lock_|undo|proj|^arm_|^ft_|erase|"
                  r"^rec_|^roll_|scale_up|punch_fx_of_key|drum_set|drum_on|drum_input|seq_start|seq_stop|srec|"
                  r"arrang|live_has|^kh_|_defaults|fm6_done|fm6_sync|trk_all_off|strum_cancel|seq_release|"
                  r"seq_reset|unison_spread|glide_set|voice_start|mono_play|trk_grid|^arp_|fmt_ratio|drum_synth_on|chord_revoice")
# not followed: the slow paths the audio calls on events (a project load, a menu): their data is not per block
NOFOLLOW = {"klog", "vAssertCalled", "memset", "memcpy", "notice"}


def run(*a):
    return subprocess.run(a, capture_output=True, text=True, check=True).stdout


syms = []                               # (addr, size, kind, name): kind F function, D data (constants too)
for l in run("m68k-linux-gnu-readelf", "-sW", elf).splitlines():
    f = l.split()
    if len(f) >= 8 and f[3] in ("FUNC", "OBJECT") and f[6] != "UND":
        syms.append((int(f[1], 16), int(f[2], 0), "F" if f[3] == "FUNC" else "D", f[7]))
syms.sort()
funcs = {a: n for a, s, t, n in syms if t == "F"}
fstart = {n: a for a, n in funcs.items()}


def sym_at(a):
    for s, n, t, nm in syms:
        if s <= a < s + max(n, 1):
            return s, n, t, nm
    return None


# the ELF's bytes, to read the pointer tables
data = open(elf, "rb").read()
shoff, = struct.unpack(">I", data[0x20:0x24])
shentsize, shnum = struct.unpack(">HH", data[0x2E:0x32])
secs = []
for i in range(shnum):
    h = data[shoff + i * shentsize: shoff + (i + 1) * shentsize]
    _, typ, _, addr, off, size = struct.unpack(">IIIIII", h[:24])
    if typ == 1:                         # PROGBITS
        secs.append((addr, off, size))


def read_words(a, n):
    """the 32-bit words at every half word of a..a+n (m68k: a pointer in a struct is only 2-aligned)"""
    for addr, off, size in secs:
        if addr <= a and a + n <= addr + size:
            b = data[off + a - addr: off + a - addr + n]
            return [struct.unpack(">I", b[k:k + 4])[0] for k in range(0, len(b) - 3, 2)]
    return ()


dis = run("m68k-linux-gnu-objdump", "-d", "--no-show-raw-insn", elf)
body = collections.defaultdict(list)
fn = None
for l in dis.splitlines():
    m = re.match(r"([0-9a-f]+) <(.*)>:", l)
    if m:
        fn = m.group(2)
        continue
    m = re.match(r"\s*[0-9a-f]+:\s+(\S+)\s+(.*)", l)
    if fn and m:
        body[fn].append((m.group(1), m.group(2)))

# the objects of sloop.o and their sections
osec = {}
for l in run("m68k-linux-gnu-readelf", "-SW", obj).splitlines():
    m = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)", l)
    if m:
        osec[int(m.group(1))] = m.group(2)
objsec = {}
for l in run("m68k-linux-gnu-readelf", "-sW", obj).splitlines():
    f = l.split()
    if len(f) >= 8 and f[3] == "OBJECT" and f[6].isdigit():
        objsec[f[7]] = osec.get(int(f[6]), "")

tables_seen = set()


def follow_table(s, todo):
    """a table of function pointers (ENGINES -> each engine_t -> its methods): follow them, through the tables
    of constants it points to"""
    if s[3] in tables_seen or s[1] >= 4096:
        return
    tables_seen.add(s[3])
    for w in read_words(s[0], s[1]):
        if w in funcs:
            todo.append(funcs[w])
        else:
            t = sym_at(w) if w else None
            if t and t[0] == w and t[2] == "D":
                follow_table(t, todo)


seen, todo = set(), list(ROOTS)
reads = collections.defaultdict(set)    # object -> functions
while todo:
    f = todo.pop()
    if f in seen or f in NOFOLLOW:
        continue
    seen.add(f)
    for op, args_ in body.get(f, []):
        for a in re.findall(r"(?<![#\w])([0-9a-f]{6,8}) <", args_):
            a = int(a, 16)
            if a in funcs:
                todo.append(funcs[a])
                continue
            s = sym_at(a)
            if not s or s[2] == "F":
                continue
            if op.startswith(("j", "b")):
                continue
            follow_table(s, todo)
            if not SRAM[0] <= s[0] < SRAM[1]:
                reads[s[3]].add(f)

rows = []
for nm, fs in reads.items():
    s = next(x for x in syms if x[3] == nm)
    sec = objsec.get(nm)
    if not sec or nm in SKIP or all(SLOW.search(f) for f in fs):
        continue
    rows.append((nm, s[1], sec, sorted(fs)))
rows.sort(key=lambda r: -len(r[3]))
if LIST:
    tot = 0
    for nm, n, sec, fs in rows:
        mark = "" if n <= MAX else "  (over --max: stays)"
        tot += n if n <= MAX else 0
        print(f"{nm:24} {n:6} {sec:32} {', '.join(fs)[:90]}{mark}")
    print(f"{tot} bytes to move")
else:
    for nm, n, sec, fs in rows:
        if n <= MAX and sec.startswith((".bss.", ".data.", ".rodata.")):
            print(f"--rename-section {sec}=.sram.data.hot.{sec.split('.', 2)[2]}")
