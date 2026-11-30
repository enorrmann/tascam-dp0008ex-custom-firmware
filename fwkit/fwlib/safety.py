"""Safety verification of a candidate .101 against the stock firmware.

Hard errors (the file must not be flashed):
  container   magic, header length == file size, file <= max_file, version not
              lower than stock (updater refuses downgrades), sum32 header ==
              trailer == computed, zero header pad
  flash       preserved regions (vectors, loader, stage-2, tables) identical;
              descriptor table: same entries and destinations, memcpy entries
              identical, LZSS data contiguous inside the image, each section
              decodes exactly; image <= max_image, aligned, 0xFF padding
  ram         every byte inside a [[protect]] range identical to stock;
              no changed 32-bit word points into a [[no_pointer]] range
Warnings:
  ram         changed words that look like pointers to RAM above BSS/stack,
              outside loaded sections, stock buffers and free_verified
  flash       image not aligned like stock
"""
import os, struct, tomllib
from . import lzss
from .container import HEADER, UNSCRAMBLE, sum32
from .image import Image, FLASH_BASE, TABLE_OFF, TABLE_ENTRIES, STAGE2_RELOC


class Rules:
    def __init__(self, target):
        cfg = tomllib.load(open(os.path.join(target.dir, "safety.toml"), "rb"))
        f = cfg["flash"]
        self.preserve = [tuple(x) for x in f["preserve"]]
        self.table = tuple(f["table"])
        self.max_image, self.max_file = f["max_image"], f["max_file"]
        self.align = f["image_align"]
        self.protect = [(p["range"][0], p["range"][1], p["why"]) for p in cfg.get("protect", [])]
        self.no_pointer = [(p["range"][0], p["range"][1], p["why"]) for p in cfg.get("no_pointer", [])]
        # free_verified lives in the [ram] table of safety.toml (also accepted top-level)
        self.free = [tuple(x[:2]) for x in
                     cfg.get("ram", {}).get("free_verified", cfg.get("free_verified", []))]
        self.forbidden_calls = {c["addr"]: c["why"] for c in cfg.get("forbidden_call", [])}
        sl = cfg.get("slots")
        self.slots = None if sl is None else (sl["table"], sl["count"], sl["word_base"],
                                              tuple(sl["byte_window"][:2]))
        ram = cfg.get("ram", {})
        self.ram_top_used = ram.get("top_used", 0x4109c0)
        self.stock_buffers = [tuple(x[:2]) for x in ram.get("stock_buffers", [])]

    def protected_hit(self, a, b):
        return [(pa, pb, w) for pa, pb, w in self.protect if a < pb and pa < b]


def _changed_ranges(old, new, base):
    n = min(len(old), len(new))
    i = 0
    out = []
    while i < n:
        if old[i] == new[i]:
            i += 1
            continue
        j = i
        while j < n and old[j] != new[j]:
            j += 1
        out.append((base + i, base + j))
        i = j
    if len(new) != len(old):
        out.append((base + n, base + max(len(old), len(new))))
    return out


def verify(target, raw, allow=(), code_ranges=None, operands=None):
    """raw = bytes of a .101 file; allow = [(value, why)] pointer values a patch
    declared on purpose ([[allow_pointer]] in patch.toml).
    code_ranges/operands (from `fw.py build`): address ranges that are patch
    machine code, and the (address, value) of every absolute / immediate
    32-bit operand in them, so code is checked through its real operands
    instead of a raw scan of instruction bytes.  Returns (errors, warnings)."""
    R = Rules(target)
    err, warn = [], []
    stock_raw = open(target.base, "rb").read()
    s_hdr = HEADER.unpack_from(stock_raw)
    stock_img = stock_raw[32:].translate(UNSCRAMBLE)

    # ---- container (what FUN_0009189c / FUN_000915a0 / FUN_00061328 check)
    if len(raw) > R.max_file:
        err.append(f"file is {len(raw):#x} B > {R.max_file:#x}: the updater refuses it")
    magic, ver, build, y, m, d, hsum, total, pad = HEADER.unpack_from(raw)
    if magic != s_hdr[0]:
        err.append(f"magic {magic!r} != stock {s_hdr[0]!r}")
    if total != len(raw):
        err.append(f"header length {total} != file size {len(raw)}")
    if (ver, build) < (s_hdr[1], s_hdr[2]):
        err.append(f"version {ver}/{build} lower than stock {s_hdr[1]}/{s_hdr[2]}: updater refuses downgrades")
    if pad != bytes(8):
        err.append("header padding not zero")
    img = raw[32:].translate(UNSCRAMBLE)
    calc = sum32(img[:-4])
    trailer = struct.unpack(">I", img[-4:])[0]
    if not (hsum == trailer == calc):
        err.append(f"sum32 mismatch: header {hsum:08x} trailer {trailer:08x} computed {calc:08x}")

    # ---- flash image layout
    if len(img) > R.max_image:
        err.append(f"image {len(img):#x} B > {R.max_image:#x}: would erase flash sectors "
                   "the stock firmware never used")
    if len(img) % R.align:
        warn.append(f"image length {len(img):#x} not a multiple of {R.align:#x} (stock is; the updater does not require it)")
    for a, b, why in R.preserve:
        if img[a:b] != stock_img[a:b]:
            first = next(i for i in range(a, b) if i >= len(img) or img[i] != stock_img[i])
            err.append(f"flash {FLASH_BASE + a:#x}-{FLASH_BASE + b:#x} ({why}) modified "
                       f"(first difference at {FLASH_BASE + first:#x})")
    try:
        new, old = Image(img), Image(stock_img)
    except Exception as e:                       # noqa: BLE001
        err.append(f"section table / LZSS data invalid: {e}")
        return err, warn
    for i in range(TABLE_ENTRIES):
        nd, ns, nz = new.entries[i]
        od, os_, oz = old.entries[i]
        if nd != od:
            err.append(f"descriptor {i}: destination {nd:#x} != stock {od:#x}")
        if od == os_ - STAGE2_RELOC and (nd, ns, nz) != (od, os_, oz):
            err.append(f"descriptor {i}: stage-2 memcpy entry modified")
        if (nz == 0) != (oz == 0):
            err.append(f"descriptor {i}: section enabled/disabled vs stock")
    lz = sorted((s for s in new.sections if s.kind == "lzss"), key=lambda s: s.src)
    pos = R.table[1]
    for s in lz:
        off = s.src - FLASH_BASE
        if off != pos:
            err.append(f"section {s.dst:#x}: data at {off:#x}, expected contiguous at {pos:#x}")
        pos = off + s.csize
    data_end = pos
    if data_end > len(img) - 4:
        err.append("section data overlaps the sum32 trailer")
    elif img[data_end:-4] != b"\xff" * (len(img) - 4 - data_end):
        err.append("padding after the section data is not 0xFF")

    # ---- audio buffer slot table (word addresses, see safety.toml [slots])
    slot_rng = (0, 0)
    if R.slots:
        tbl, cnt, wb, (wa, wz) = R.slots
        slot_rng = (tbl, tbl + 16 * cnt)
        ns, os_ = new.section_at(tbl), old.section_at(tbl)
        for i in range(cnt):
            o = tbl + 16 * i - ns.dst
            ent = struct.unpack_from(">IIII", ns.data, o)
            if ent == struct.unpack_from(">IIII", os_.data, o):
                continue
            unit, start, end, size = ent
            if unit == 0 and start == end == size == 0:
                continue
            b0, b1 = wb + 2 * (start - wb), wb + 2 * (end + 1 - wb)
            if not unit or end < start or size != end - start + 1:
                err.append(f"slot {i}: inconsistent entry unit={unit} start={start:#x} "
                           f"end={end:#x} size={size:#x}")
            elif start < wb or not (wa <= b0 and b1 <= wz):
                err.append(f"slot {i}: words {start:#x}-{end:#x} = bytes {b0:#x}-{b1:#x} "
                           f"outside the stock audio buffer window {wa:#x}-{wz:#x}")
            else:
                warn.append(f"slot {i} changed: bytes {b0:#x}-{b1:#x}, unit {unit}")

    # ---- RAM: protected code/data + pointers into forbidden RAM
    loaded = [(s.dst, s.dst + len(s.data)) for s in new.sections]
    app_base = target.app_base

    def check_value(where, v, precise, kind="word"):
        """precise: v is a real pointer candidate (data word / instruction operand).
        Otherwise it comes from a raw scan over code bytes: findings are warnings."""
        allowed = [w for av, w in allow if av == v]
        if allowed:
            warn.append(f"{kind} {where:#x} = {v:#x} allowed by patch: {allowed[0]}")
            return
        for na, nb, why in R.no_pointer:
            if na <= v < nb:
                msg = f"{kind} {where:#x} = {v:#x} points into forbidden RAM {na:#x}-{nb:#x} ({why})"
                (err if precise else warn).append(msg if precise else
                                                  msg + " [raw scan of code bytes: may be a false positive; "
                                                  "`fw.py build` checks operands exactly]")
        if R.ram_top_used <= v < 0x800000 and not any(la <= v < lb for la, lb in loaded) \
                and not any(ka <= v < kb for ka, kb in R.stock_buffers) \
                and not any(fa <= v < fb for fa, fb in R.free) \
                and not any(na <= v < nb for na, nb, _ in R.no_pointer) and precise:
            warn.append(f"{kind} {where:#x} = {v:#x} may point to unverified RAM "
                        "(new buffer? verify it is free on the device)")
    for s in new.sections:
        o = old.section(s.dst)
        if len(s.data) != len(o.data):
            ext = target.app_ext
            end = s.dst + len(s.data)
            if s.dst == app_base and ext and len(s.data) > len(o.data) and end <= ext[1]:
                grown = (s.dst + len(o.data), end)
                if any(fa <= grown[0] and grown[1] <= fb for fa, fb in R.free):
                    warn.append(f"app section grown into {grown[0]:#x}-{grown[1]:#x} (verified free)")
                else:
                    warn.append(f"app section grown into {grown[0]:#x}-{grown[1]:#x}: RAM NOT yet "
                                "verified free on the device (patches/ext_probe)")
            else:
                err.append(f"section {s.dst:#x}: size changed {len(o.data)} -> {len(s.data)}"
                           + (f" (only the app section may grow, up to {ext[1]:#x})" if ext else ""))
        for a, b in _changed_ranges(o.data, s.data, s.dst):
            for pa, pb, why in R.protected_hit(a, b):
                err.append(f"RAM {max(a, pa):#x}-{min(b, pb):#x} modified inside protected "
                           f"{pa:#x}-{pb:#x} ({why})")
            precise = code_ranges is not None or s.dst != app_base
            w0 = (a - s.dst) & ~1
            w1 = min(b - s.dst, len(s.data) - 4)
            for k in range(max(0, w0 - 2), w1 + 1, 2):
                v = struct.unpack_from(">I", s.data, k)[0]
                ov = struct.unpack_from(">I", o.data, k)[0] if k + 4 <= len(o.data) else None
                if v == ov or slot_rng[0] <= s.dst + k < slot_rng[1]:
                    continue
                w = s.dst + k
                if code_ranges and any(ca < w + 4 and w < cb for ca, cb in code_ranges):
                    continue      # patch code (or a word straddling its edge): checked
                                  # through its real operands below
                check_value(w, v, precise)
    for where, v in operands or ():
        if v in R.forbidden_calls:
            err.append(f"patch code at {where:#x} references forbidden function {v:#x} "
                       f"({R.forbidden_calls[v]})")
        check_value(where, v, True, "operand")
    return err, warn
    return err, warn


def report(err, warn, out):
    for w in warn:
        print(f"  warning: {w}", file=out)
    for e in err:
        print(f"  ERROR: {e}", file=out)
