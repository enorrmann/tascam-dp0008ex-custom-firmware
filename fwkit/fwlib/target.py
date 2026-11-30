"""Target description: base firmware, symbols, code caves."""
import hashlib, os, re, tomllib
from . import KIT, ROOT
from .container import read_update
from .image import Image

TARGETS = os.path.join(KIT, "targets")
DEFAULT = "dp008ex_b22"


class Target:
    def __init__(self, name=DEFAULT):
        self.name = name
        self.dir = os.path.join(TARGETS, name)
        cfg = tomllib.load(open(os.path.join(self.dir, "target.toml"), "rb"))
        self.cfg = cfg
        self.base = os.path.normpath(os.path.join(self.dir, cfg["base"]))
        self.app_base = cfg["app_base"]
        ext = cfg.get("app_ext")          # [start, end): RAM the app section may grow into
        self.app_ext = tuple(ext[:2]) if ext else None
        self.magic = cfg["magic"].encode().ljust(8, b"\0")[:8]
        self.version, self.build, self.date = cfg["version"], cfg["build"], cfg["date"]
        self._img = None

    def load(self):
        """Parse the stock .101 (cached); verifies its sha256."""
        if self._img is None:
            raw = open(self.base, "rb").read()
            h = hashlib.sha256(raw).hexdigest()
            if h != self.cfg["sha256"]:
                raise SystemExit(f"{self.base}: sha256 {h} != target.toml (wrong base file?)")
            info, image = read_update(self.base)
            self._img = (info, image)
        return Image(self._img[1])

    # ---- symbols -----------------------------------------------------------
    def symbols(self):
        """name -> address from symbols.txt (`name = 0xADDR  # comment`)."""
        syms = {}
        path = os.path.join(self.dir, "symbols.txt")
        for line in open(path):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            m = re.fullmatch(r"([A-Za-z_]\w*)\s*=\s*(0x[0-9a-fA-F]+|\d+)", line)
            if not m:
                raise SystemExit(f"symbols.txt: bad line: {line}")
            syms[m.group(1)] = int(m.group(2), 0)
        return syms

    # ---- caves -------------------------------------------------------------
    def caves(self):
        """List of (start, end, note) free regions from caves.txt."""
        out = []
        path = os.path.join(self.dir, "caves.txt")
        if not os.path.exists(path):
            return out
        for line in open(path):
            body, _, note = line.partition("#")
            body = body.strip()
            if not body:
                continue
            a, b = body.split()[:2]
            out.append((int(a, 16), int(b, 16), note.strip()))
        # never hand out space inside safety.toml [[protect]] ranges
        prot = [p["range"] for p in tomllib.load(
            open(os.path.join(self.dir, "safety.toml"), "rb")).get("protect", [])]
        out = [c for c in out if not any(c[0] < b and a < c[1] for a, b in prot)]
        # merge back-to-back caves (two adjacent dead functions = one region)
        out.sort()
        merged = []
        for a, b, n in out:
            if merged and merged[-1][1] == a:
                merged[-1] = (merged[-1][0], b, merged[-1][2] + " + " + n)
            else:
                merged.append((a, b, n))
        return merged


# Ghidra-style names resolve to their address automatically when linking, so
# code pasted from decompiled/*.c can reference FUN_0002e3c8, DAT_002ebc84,
# s_REPEAT_STANDBY_____0002f01c, PTR_xxx_0010093c ... without declaring them.
GHIDRA_NAME = re.compile(r"^_?(?:FUN|DAT|PTR|LAB|s|u|code|switchD)_(?:\w*_)?([0-9a-fA-F]{8})$")


def ghidra_address(name):
    m = GHIDRA_NAME.match(name)
    return int(m.group(1), 16) if m else None
