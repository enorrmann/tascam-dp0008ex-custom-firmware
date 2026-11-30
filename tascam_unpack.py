#!/usr/bin/env python3
"""Unpack TASCAM DP-008 / DP-008EX (.101) firmware update files.

The "encryption" is a fixed 256-entry byte substitution (no key, no state),
shared across TEAC products (DR-05, Portacapture X8, DP-008/EX). Table credit:
DR-05 homebrew project (github.com/dr05-homebrew/dr05-homebrew) and
pengowray/oversample-tascam-firmware (tools/x8fw.py).

Update file = 32-byte header + substituted flash image.
Header (big-endian): magic[8] version:u16 build:u16 year:u16 month:u8 day:u8
                      sum32:u32 total_len:u32 zero[8]
sum32 = sum of image bytes except the last 4 (which repeat sum32), mod 2^32.

Usage:
  tascam_unpack.py info   FILE.101
  tascam_unpack.py unpack FILE.101 IMAGE.bin
  tascam_unpack.py pack   IMAGE.bin FILE.101 --magic DP008EX --version 101 --build 22 --date 2017-01-06
"""
import argparse, struct, sys

HEADER = struct.Struct(">8sHHHBBII8s")
UNSCRAMBLE = bytes([
    0x00,0xcc,0xc1,0xc2,0xc3,0xcd,0xce,0xcf,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xcb,
    0x20,0x2a,0x2b,0x2c,0x2d,0x24,0x2e,0x2f,0x21,0x22,0x23,0x25,0x26,0x27,0x28,0x29,
    0xd0,0xd8,0xd9,0xda,0xdb,0xdd,0xde,0xdf,0xd1,0xdc,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,
    0x40,0x45,0x46,0x47,0x48,0x49,0x4a,0x4b,0x4c,0x4d,0x4e,0x4f,0x41,0x42,0x43,0x44,
    0xf0,0xfb,0xfc,0xfd,0xf2,0xf3,0xfe,0x14,0xf1,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa,
    0x70,0x7b,0x7c,0x7d,0x7e,0x71,0x72,0x7f,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,
    0xe0,0xeb,0xec,0xed,0xee,0xe2,0xe3,0xef,0xe1,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,
    0xc0,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,
    0x60,0x66,0x67,0x68,0x69,0x6d,0x6e,0x6f,0x6a,0x6b,0x6c,0x61,0x62,0x63,0x64,0x65,
    0x80,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x81,0x89,0x8a,0x8b,0x8c,0x8d,0x8e,0x8f,
    0x30,0x36,0x37,0x38,0x39,0x3a,0x3e,0x3f,0x31,0x32,0x33,0x3b,0x3c,0x3d,0x34,0x35,
    0x50,0x56,0x57,0x58,0x59,0x5a,0x5b,0x5f,0x51,0x5c,0x5d,0x5e,0x52,0x53,0x54,0x55,
    0xa0,0xac,0xad,0xae,0xa2,0xa3,0xa4,0xaf,0xa1,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,
    0x90,0x94,0x95,0x96,0x97,0x98,0x99,0x9f,0x9a,0x9b,0x9c,0x9d,0x9e,0x91,0x92,0x93,
    0xb0,0xbc,0xbd,0xbe,0xb1,0xb2,0xb3,0xbf,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xbb,
    0x10,0x15,0x16,0x17,0x1c,0x1d,0x1e,0x1f,0x11,0x12,0x13,0x18,0x19,0x1a,0x1b,0xff,
])
SCRAMBLE = bytes(UNSCRAMBLE.index(i) for i in range(256))


def sum32(d):
    return sum(d) & 0xFFFFFFFF


def parse(update):
    magic, ver, build, year, mon, day, hsum, total, pad = HEADER.unpack_from(update)
    image = update[32:].translate(UNSCRAMBLE)
    info = dict(magic=magic, version=ver, build=build,
                date=f"{year:04d}-{mon:02d}-{day:02d}",
                header_sum32=hsum, trailer_sum32=struct.unpack(">I", image[-4:])[0],
                computed_sum32=sum32(image[:-4]), header_length=total,
                file_length=len(update), image_length=len(image),
                padding_zero=pad == bytes(8))
    return info, image


def check(info):
    p = []
    if info["header_sum32"] != info["computed_sum32"]:
        p.append("header sum32 mismatch")
    if info["trailer_sum32"] != info["computed_sum32"]:
        p.append("trailer sum32 mismatch")
    if info["header_length"] != info["file_length"]:
        p.append("length field mismatch")
    if not info["padding_zero"]:
        p.append("header pad not zero")
    return p


def build_update(image, magic, version, build, date):
    y, m, d = (int(x) for x in date.split("-"))
    image = bytearray(image)
    s = sum32(image[:-4])
    image[-4:] = struct.pack(">I", s)
    hdr = HEADER.pack(magic, version, build, y, m, d, s, 32 + len(image), bytes(8))
    return hdr + bytes(image).translate(SCRAMBLE)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("info"); a.add_argument("update")
    a = sub.add_parser("unpack"); a.add_argument("update"); a.add_argument("image")
    a = sub.add_parser("pack"); a.add_argument("image"); a.add_argument("update")
    a.add_argument("--magic", required=True); a.add_argument("--version", type=int, required=True)
    a.add_argument("--build", type=int, required=True); a.add_argument("--date", required=True)
    args = ap.parse_args(argv)
    if args.cmd == "pack":
        img = open(args.image, "rb").read()
        magic = args.magic.encode().ljust(8, b"\0")[:8]
        out = build_update(img, magic, args.version, args.build, args.date)
        open(args.update, "wb").write(out)
        print(f"wrote {args.update}")
        return 0
    info, image = parse(open(args.update, "rb").read())
    print(f"magic={info['magic']!r} V{info['version']//100}.{info['version']%100:02d} "
          f"build {info['build']} {info['date']}")
    print(f"file {info['file_length']} B, image {info['image_length']} B")
    print(f"sum32 header={info['header_sum32']:08x} computed={info['computed_sum32']:08x} "
          f"trailer={info['trailer_sum32']:08x}")
    problems = check(info)
    print("checks:", "all pass" if not problems else "; ".join(problems))
    if args.cmd == "unpack":
        open(args.image, "wb").write(image)
        print(f"wrote {args.image}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))