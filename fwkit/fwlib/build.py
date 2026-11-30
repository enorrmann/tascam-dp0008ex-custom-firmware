"""Patch builder: sources (.s/.S/.c) -> objects -> linked ELF -> bytes in the image.

Placement rules (by section name):
  .at.ADDR[.anything]   placed exactly at ADDR (overwrite / hook). ADDR is
                        0x-hex. Bytes there are checked against [[expect]]
                        entries of patch.toml when present.
  .ext.last*            app extension, after every other extension section
                        (end marker: proves the whole extension was loaded).
  .ext.payload*         app extension, opaque blob: excluded from the pointer
                        scan (code that only runs once the stock firmware is
                        gone, e.g. from_scratch/ kernel). Keep it non-"x".
  .ext*                 app extension (RAM right after the app, target.toml
                        app_ext): the app section is grown to hold it.
  .cave*                code caves, also in a patch with ext = true.
  everything else       (.text*, .rodata*, .data*, .bss*) allocated into
                        free code caves (targets/<t>/caves.txt), first-fit;
                        into the app extension when patch.toml has ext = true.

Undefined symbols are resolved from targets/<t>/symbols.txt and from
Ghidra-style names (FUN_0002e3c8, DAT_002ebc84, s_xxx_0002f01c ...).
"""
import os, shutil, subprocess, tomllib
from . import KIT
from .elf import Elf, SHT_NOBITS
from .target import ghidra_address

AS = "m68k-linux-gnu-as"
LD = "m68k-linux-gnu-ld"
CC = "m68k-linux-gnu-gcc"
OBJDUMP = "m68k-linux-gnu-objdump"
CPU = "5249"
INCLUDE = os.path.join(KIT, "include")
CFLAGS = [f"-mcpu={CPU}", "-Os", "-ffreestanding", "-fno-builtin", "-nostdlib",
          "-fno-pic", "-fno-pie", "-ffunction-sections", "-fdata-sections",
          "-fno-common", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
          "-fno-stack-protector", "-fomit-frame-pointer", "-Wall", "-I", INCLUDE]
DISCARD = ["*(.comment)", "*(.note*)", "*(.eh_frame*)", "*(.gnu*)", "*(.debug*)"]


class BuildError(Exception):
    pass


def run(cmd, cwd=None):
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if p.returncode:
        raise BuildError(f"$ {' '.join(cmd)}\n{p.stdout}{p.stderr}")
    return p.stdout


class Patch:
    def __init__(self, path):
        self.dir = os.path.abspath(path)
        self.name = os.path.basename(self.dir.rstrip("/"))
        cfg_path = os.path.join(self.dir, "patch.toml")
        self.cfg = tomllib.load(open(cfg_path, "rb")) if os.path.exists(cfg_path) else {}
        srcs = self.cfg.get("sources")
        if srcs is None:
            srcs = sorted(f for f in os.listdir(self.dir) if f.endswith((".s", ".S", ".c")))
        self.sources = [os.path.join(self.dir, s) for s in srcs]
        self.expect = [(int(str(e["addr"]), 0), bytes.fromhex(e["bytes"].replace(" ", "")))
                       for e in self.cfg.get("expect", [])]
        self.cflags = self.cfg.get("cflags", [])
        self.prefer = [int(str(x), 0) for x in self.cfg.get("prefer_caves", [])]
        self.allow_sr = self.cfg.get("allow_sr")      # reason string, or None
        self.ext = bool(self.cfg.get("ext", False))   # movable code -> app extension
        self.allow = [(int(str(a["value"]), 0), f'{self.name}: {a["why"]}')
                      for a in self.cfg.get("allow_pointer", [])]


def compile_patch(p, bdir):
    objs = []
    for src in p.sources:
        base = f"{p.name}__{os.path.splitext(os.path.basename(src))[0]}.o"
        obj = os.path.join(bdir, base)
        if src.endswith(".s"):
            run([AS, f"-mcpu={CPU}", "-I", INCLUDE, "-I", p.dir, "-o", obj, src])
        else:
            if not shutil.which(CC):
                raise BuildError(f"{CC} not found: sudo apt install gcc-m68k-linux-gnu")
            run([CC, *CFLAGS, *p.cflags, "-I", p.dir, "-c", "-o", obj, src])
        objs.append(obj)
    return objs


def _at_addr(name):
    if name.startswith(".at."):
        return int(name.split(".")[2], 16 if not name.split(".")[2].startswith("0x") else 0)
    return None


def allocate(movables, caves, used):
    """movables: [(obj, secname, size, align)] -> {(obj, sec): addr}."""
    free = []
    for a, b, _ in caves:
        segs = [(a, b)]
        for ua, ub in used:
            nxt = []
            for sa, sb in segs:
                if ub <= sa or ua >= sb:
                    nxt.append((sa, sb))
                else:
                    if sa < ua: nxt.append((sa, ua))
                    if ub < sb: nxt.append((ub, sb))
            segs = nxt
        free += [list(s) for s in segs]
    place = {}
    for obj, sec, size, align in sorted(movables, key=lambda m: -m[2]):
        align = max(align, 2)
        for f in free:
            addr = -(-f[0] // align) * align
            if addr + size <= f[1]:
                place[(obj, sec)] = addr
                f[0] = addr + size
                break
        else:
            raise BuildError(f"no cave left for {os.path.basename(obj)}:{sec} ({size} B); "
                             "add caves (fw.py caves) or shrink the code")
    return place


def build(target, patches, bdir):
    """Link all patches; returns (writes, report) where writes = [(addr, bytes)]."""
    os.makedirs(bdir, exist_ok=True)
    objs, expects, owner = [], [], {}
    for i, p in enumerate(patches):
        for o in compile_patch(p, bdir):
            objs.append(o)
            owner[o] = i
        expects += p.expect
    fixed, movables, empty = [], [], []
    for o in objs:
        e = Elf(o)
        empty += [f"{os.path.basename(o)}({x.name})" for x in e.sections
                  if x.flags & 2 and x.size == 0]
        for s in e.alloc_sections():
            a = _at_addr(s.name)
            if a is not None:
                fixed.append((o, s.name, a, s.size))
            else:
                movables.append((o, s.name, s.size, s.align or 1))
    # App extension: sections named .ext*, or every movable section of a
    # patch with ext = true (except .cave*), packed in order right after the
    # app; .ext.last* go after all of them.
    def to_ext(m):
        name = m[1]
        if name.startswith(".cave"):
            return False
        return name.startswith(".ext") or patches[owner[m[0]]].ext
    ext_secs = [m for m in movables if to_ext(m)]
    movables = [m for m in movables if not to_ext(m)]
    place = {}
    if ext_secs:
        if not target.app_ext:
            raise BuildError("this target has no app_ext range (target.toml)")
        ea, eb = target.app_ext
        cur = ea
        for m in sorted(ext_secs, key=lambda m: m[1].startswith(".ext.last")):
            align = max(m[3], 2)
            cur = -(-cur // align) * align
            place[(m[0], m[1])] = cur
            cur += m[2]
        if cur > eb:
            raise BuildError(f"app extension full: needs up to {cur:#x}, limit {eb:#x}")
        for (a, b) in [(a, a + n) for _, _, a, n in fixed]:
            if a < cur and ea < b:
                raise BuildError(f".at section {a:#x} overlaps the app extension")
    sizes = {(m[0], m[1]): m[2] for m in movables + ext_secs}

    # Patches are placed one after the other, in command-line order, each with
    # its own prefer_caves first: a patch lands exactly where it lands when
    # built alone, whatever is built after it (gapless v6 stays byte-identical
    # to the tested release when other patches are added).
    used = [(a, a + n) for _, _, a, n in fixed]
    for i, p in enumerate(patches):
        caves = target.caves()
        prefer = list(p.prefer) + [a for q in patches if q is not p for a in q.prefer]
        caves.sort(key=lambda c: (next((k for k, a in enumerate(prefer) if c[0] <= a < c[1]),
                                       len(prefer)), c[0]))
        mine = [m for m in movables if owner[m[0]] == i]
        got = allocate(mine, caves, used + [(a, a + sizes[k]) for k, a in place.items()])
        place.update(got)

    # symbols: symbols.txt + ghidra names for whatever is still undefined
    syms = dict(target.symbols())
    defined = set()
    for o in objs:
        for n, v, sz, shndx in Elf(o).symbols():
            if shndx != 0:
                defined.add(n)
    for o in objs:
        for n in Elf(o).undefined():
            if n not in syms and n not in defined:
                a = ghidra_address(n)
                if a is None:
                    raise BuildError(f"undefined symbol {n} ({os.path.basename(o)}): "
                                     "add it to symbols.txt")
                syms[n] = a

    lines = ["SECTIONS", "{"]
    k = 0
    for o, sec, a, _ in fixed:
        lines.append(f"  .o{k} {a:#x} : {{ KEEP({os.path.basename(o)}({sec})) }}"); k += 1
    for (o, sec), a in place.items():
        # .ext.payload*: a foreign binary blob (e.g. the from_scratch kernel)
        # that only runs after the stock firmware is gone; named .payloadN so
        # code_operands() keeps it out of the pointer scan.
        out = ".payload" if sec.startswith(".ext.payload") else ".o"
        lines.append(f"  {out}{k} {a:#x} : {{ KEEP({os.path.basename(o)}({sec})) }}"); k += 1
    lines.append("  /DISCARD/ : { " + " ".join(DISCARD + empty) + " }")
    lines.append("}")
    lines += [f"{n} = {v:#x};" for n, v in sorted(syms.items()) if n not in defined]
    ld_script = os.path.join(bdir, "link.ld")
    open(ld_script, "w").write("\n".join(lines) + "\n")
    elf_path = os.path.join(bdir, "patch.elf")
    run([LD, "-T", "link.ld", "--orphan-handling=error", "-nostdlib", "--no-relax",
         "-Map", "link.map", "-o", "patch.elf", *[os.path.basename(o) for o in objs]], cwd=bdir)

    elf = Elf(elf_path)
    code_ranges, operands, sr_insns = code_operands(elf, elf_path)
    # each %sr/movec instruction must belong to a patch that declares allow_sr
    spans = [(a, a + n, owner[o]) for o, _, a, n in fixed]
    spans += [(a, a + sizes[(o, sec)], owner[o]) for (o, sec), a in place.items()]
    def sr_owner(line):
        addr = int(line.split(":")[0], 16)
        return next((i for a, b, i in spans if a <= addr < b), None)
    sr_bad = [l for l in sr_insns
              if (lambda i: i is None or not patches[i].allow_sr)(sr_owner(l))]
    if sr_bad:
        raise BuildError("patch code touches the status register (interrupt mask):\n  "
                         + "\n  ".join(sr_bad[:8]) +
                         "\nMasking interrupts starves the audio DSP link (gapless diag "
                         "2026-11-24 -> 'FX Rx Failed'). Declare allow_sr = \"why\" in "
                         "patch.toml only if it is really needed and kept to a few instructions.")
    writes = []
    for s in elf.alloc_sections():
        data = bytes(s.size) if s.type == SHT_NOBITS else s.data
        writes.append((s.addr, data))
    writes.sort()
    for (a1, d1), (a2, d2) in zip(writes, writes[1:]):
        if a1 + len(d1) > a2:
            raise BuildError(f"overlapping output at {a2:#x} (previous ends {a1 + len(d1):#x})")
    symtab = sorted((v, n) for n, v, sz, shndx in elf.symbols()
                    if shndx not in (0, 0xFFF1) and not n.startswith(".") and "." not in n)
    return writes, expects, fixed, place, symtab, elf_path, code_ranges, operands


def code_operands(elf, path):
    """Executable output sections and every 32-bit absolute/immediate operand
    in them (objdump), for the exact pointer check in safety.verify."""
    import re
    ranges = [(s.addr, s.addr + s.size) for s in elf.alloc_sections() if s.flags & 4]
    # string literal sections (SHF_STRINGS / .rodata.str*): text, never pointers;
    # treated like code for the pointer scan (they carry no operands)
    ranges += [(s.addr, s.addr + s.size) for s in elf.alloc_sections()
               if (s.flags & 0x20 or s.name.startswith(".rodata.str")) and not s.flags & 4]
    # payload blobs (.ext.payload* -> .payloadN): opaque, not scanned word by word
    ranges += [(s.addr, s.addr + s.size) for s in elf.alloc_sections()
               if s.name.startswith(".payload") and not s.flags & 4]
    ops, sr = [], []
    if any(s.flags & 4 for s in elf.alloc_sections()):
        out = run([OBJDUMP, "-d", f"-mm68k:{CPU}", path])
        for ln in out.splitlines():
            m = re.match(r"\s*([0-9a-f]+):\s+((?:[0-9a-f]{4} ?)+)\s+(\S+)\s*(.*)", ln)
            if not m:
                continue
            words = m.group(2).split()
            if "%sr" in m.group(4) or m.group(3) in ("stop", "rte", "movec", "strldsr"):
                sr.append(f"{m.group(1)}: {m.group(3)} {m.group(4)}")
            if len(words) < 3:
                continue          # no 32-bit extension word
            addr = int(m.group(1), 16)
            # every 32-bit value carried in the extension words (abs.l, #imm.l):
            # taken from the raw encoding, not from objdump's text formatting
            ext = [int(w, 16) for w in words[1:]]
            for j in range(len(ext) - 1):
                val = (ext[j] << 16) | ext[j + 1]
                if val >= 0x10000:
                    ops.append((addr, val))
    return ranges, ops, sr


def in_caves(target, a, n):
    return any(ca <= a and a + n <= cb for ca, cb, _ in target.caves())
