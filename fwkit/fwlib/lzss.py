"""Layer 2: Okumura LZSS as used by the DP-008/EX stage-2 loader.

decode() is pure Python; encode() uses the C encoder (lzss_encode.c in the
project root), compiled on first use with the host gcc.
"""
import os, subprocess, tempfile
from . import ROOT

ENC_SRC = os.path.join(ROOT, "lzss_encode.c")
ENC_BIN = os.path.join(ROOT, "lzss_encode")


def decode(data, start, size):
    """Decode `size` compressed bytes at data[start:]; returns (bytes, end_offset)."""
    end = start + size
    out = bytearray()
    r = 0xFEE
    flags = 0
    p = start
    while p < end:
        flags >>= 1
        if (flags & 0x100) == 0:
            flags = data[p] | 0xFF00
            p += 1
        if (flags & 1) == 0:
            b0 = data[p]; b1 = data[p + 1]; p += 2
            pos = b0 | ((b1 & 0xF0) << 4)
            length = (b1 & 0x0F) + 3
            dist = (r - pos) if r > pos else (r - pos + 4096)
            base = len(out) - dist
            for k in range(length):
                idx = base + k
                out.append(out[idx] if idx >= 0 else 0)
            r = (r + length) & 0xFFF
        else:
            out.append(data[p]); p += 1
            r = (r + 1) & 0xFFF
    return bytes(out), p


def _encoder():
    if not os.path.exists(ENC_BIN) or os.path.getmtime(ENC_BIN) < os.path.getmtime(ENC_SRC):
        subprocess.run(["gcc", "-O2", "-o", ENC_BIN, ENC_SRC], check=True)
    return ENC_BIN


def encode(raw):
    """Compress and verify by decoding again (round-trip must be exact)."""
    with tempfile.TemporaryDirectory() as td:
        i, o = os.path.join(td, "in"), os.path.join(td, "out")
        open(i, "wb").write(raw)
        subprocess.run([_encoder(), i, o], check=True, stdout=subprocess.DEVNULL)
        cs = open(o, "rb").read()
    back, end = decode(cs, 0, len(cs))
    if back != raw or end != len(cs):
        raise RuntimeError("LZSS round-trip mismatch")
    return cs
