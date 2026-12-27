#!/usr/bin/env python3
"""mkapp.py build/x.bin out/NAME.dpa: a kernel + application image as a program for the launcher (launcher/README.md).

A 512-byte header (one sector: the image is read straight into its place), then the image, padded to 16 bytes.
Big endian: "DPA1", the address it runs at, its size, its CRC-32 (poly 0x04C11DB7, MSB first, from ~0, no final
inversion: the launcher takes it a big-endian long at a time), the kernel's version (8), the build's date (16)."""
import os, re, struct, sys, time

HDR, BASE, TOP = 512, 0x00600000, 0x00800000
src, dst = sys.argv[1], sys.argv[2]
b = open(src, "rb").read()
sp, pc = struct.unpack(">II", b[:8])
if b[0x400:0x404] != b"DPK1" or not BASE <= pc < BASE + len(b) or not BASE + len(b) < sp <= TOP:
    sys.exit(f"{src}: not a kernel image")
b += bytes(-len(b) % 16)

tab = []
for i in range(256):
    c = i << 24
    for _ in range(8):
        c = (c << 1 ^ 0x04C11DB7 if c & 0x80000000 else c << 1) & 0xFFFFFFFF
    tab.append(c)
crc = 0xFFFFFFFF
for x in b:
    crc = (crc << 8 & 0xFFFFFFFF) ^ tab[crc >> 24 ^ x]

kh = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "include", "kernel.h")
ver = re.search(r'KERNEL_VERSION\s+"([^"]+)"', open(kh).read()).group(1)
date = time.strftime("%d/%m/%y %H:%M", time.localtime(os.path.getmtime(src)))
h = struct.pack(">4sIII8s16s", b"DPA1", BASE, len(b), crc, ver.encode(), date.encode())
os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
open(dst, "wb").write(h + bytes(HDR - len(h)) + b)
print(f"{dst}: {len(b)} B, kernel {ver}, {date}, crc {crc:08x}")
