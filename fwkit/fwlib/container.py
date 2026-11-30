"""Layer 1: .101 container (32-byte header + byte-substituted flash image).

The substitution table lives in tascam_unpack.py (project root); this module
re-uses it so there is a single copy.
"""
import os, struct, sys
from . import ROOT

sys.path.insert(0, ROOT)
import tascam_unpack as _tu  # noqa: E402

HEADER = _tu.HEADER
UNSCRAMBLE, SCRAMBLE = _tu.UNSCRAMBLE, _tu.SCRAMBLE
IMAGE_ALIGN = 0x800          # both original images are a multiple of 0x800


def sum32(d):
    return sum(d) & 0xFFFFFFFF


def read_update(path):
    """Return (header dict, plaintext flash image)."""
    info, image = _tu.parse(open(path, "rb").read())
    problems = _tu.check(info)
    info["problems"] = problems
    return info, bytes(image)


def build_update(image, magic, version, build, date):
    return _tu.build_update(image, magic, version, build, date)


def write_update(path, image, magic, version, build, date):
    out = build_update(image, magic, version, build, date)
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


def describe(info):
    v = info["version"]
    return (f"magic={info['magic'].rstrip(bytes(1)).decode(errors='replace')} "
            f"v{v // 100}.{v % 100:02d} build {info['build']} {info['date']}  "
            f"file {info['file_length']} B  image {info['image_length']} B  "
            f"sum32 {info['computed_sum32']:08x}  "
            f"checks: {'OK' if not info['problems'] else '; '.join(info['problems'])}")
