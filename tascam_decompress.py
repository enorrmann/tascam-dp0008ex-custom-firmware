#!/usr/bin/env python3
"""Decompress the LZSS sections of a TASCAM DP-008/EX plaintext flash image.

Run tascam_unpack.py first to remove the byte-substitution layer. The flash
image holds a small plaintext ColdFire loader/stage2 plus a table of section
descriptors (dst, src, size); each non-empty section is Okumura LZSS
(N=4096, F=18, THRESHOLD=2, ring init 0xFEE, flags LSB-first, 1=literal/0=match,
pos = b0 | ((b1&0xF0)<<4), len = (b1&0xF)+3, ring pre-fill 0).

The descriptor table is located automatically (longest run of triples whose
src is a flash address inside the image). Each section is written to
OUTDIR/sec_<dst>.bin and a combined RAM image to OUTDIR/ram_image.bin.

Usage: tascam_decompress.py plaintext/DP008E22_image.bin OUTDIR
"""
import sys, os, struct

FLASH_BASE = 0xFFE00000


def lzss(data, start, size):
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


def find_table(img):
    n = len(img)
    best = (0, 0, 0)  # (count, start, end)
    i = 0
    while i + 12 <= n:
        dst, src, size = struct.unpack_from(">III", img, i)
        if FLASH_BASE <= src < FLASH_BASE + n and 0 <= size <= n and (src - FLASH_BASE) + size <= n:
            j = i
            cnt = 0
            while j + 12 <= n:
                d, s, z = struct.unpack_from(">III", img, j)
                if FLASH_BASE <= s < FLASH_BASE + n and 0 <= z <= n and (s - FLASH_BASE) + z <= n:
                    cnt += 1; j += 12
                else:
                    break
            if cnt > best[0]:
                best = (cnt, i, j)
            i = j
        else:
            i += 4
    return best


def main(argv):
    img = open(argv[0], "rb").read()
    outdir = argv[1]
    os.makedirs(outdir, exist_ok=True)
    cnt, start, end = find_table(img)
    print(f"section table: image 0x{start:06x}-0x{end:06x}, {cnt} entries")
    # First entry copies the stage2 verbatim (memcpy); its dst/src delta is the
    # relocation offset. Entries with dst == src - reloc are raw copies, the
    # rest are LZSS-compressed sections.
    d0, s0, _ = struct.unpack_from(">III", img, start)
    reloc = s0 - d0
    ram = bytearray()
    sections = []
    for i in range(start, end, 12):
        dst, src, size = struct.unpack_from(">III", img, i)
        if size == 0:
            continue
        off = src - FLASH_BASE
        if dst == src - reloc:
            data = img[off:off + size]
            kind = "memcpy"
            exact = True
        else:
            data, consumed = lzss(img, off, size)
            kind = "lzss"
            exact = consumed == off + size
        sections.append((dst, off, size, len(data), exact))
        path = os.path.join(outdir, f"sec_{dst:08x}.bin")
        open(path, "wb").write(data)
        print(f"  [{kind:6}] dst=0x{dst:08x} src=img 0x{off:06x} csize=0x{size:x} -> {len(data)} B exact={exact}")
        if dst < 0x10000000:  # main SDRAM address space
            need = dst + len(data)
            if need > len(ram):
                ram.extend(b"\0" * (need - len(ram)))
            ram[dst:dst + len(data)] = data
    open(os.path.join(outdir, "ram_image.bin"), "wb").write(ram)
    print(f"combined SDRAM image: {len(ram)} B -> {outdir}/ram_image.bin")
    bad = [s for s in sections if not s[4]]
    print("all sections byte-exact" if not bad else f"WARNING: {len(bad)} sections not exact")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))