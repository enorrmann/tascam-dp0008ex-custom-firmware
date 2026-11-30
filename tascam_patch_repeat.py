#!/usr/bin/env python3
"""SUPERSEDED: use `fwkit/fw.py build patches/gapless_repeat` (see FWKIT.md).
Kept as the exact recipe of the v1 build that was tested on hardware.

Patch DP-008EX (v1.01 build 22) for seamless (gapless) repeat and rebuild the .101.

Part 1 - Repeat Int minimum 1.0 s -> 0.0 s (three immediate constants 10 -> 0):
  0x87b6  cmpi.l #10,D0  in FUN_0000879c (interval setter lower clamp)
  0x882e  moveq  #10,D2  in FUN_00008828 (jog handler floor value)
  0x8844  moveq  #10,D0  in FUN_00008828 (jog handler floor compare)

Part 2 - use the MTR server's native gapless loop when Repeat Int == 0.
  The stock UI repeat (tick FUN_00006fbc) does STOP -> LOCATE IN -> PLAY every
  time the position reaches OUT, so there is always an audible gap (disk seek +
  pre-buffer), even with interval 0.  The firmware already contains a native
  loop in the disk server that pre-caches IN and wraps the read pointer with no
  stop (transport API table 0x100960 = FUN_0002e3c8(in,out,flag) "set repeat",
  0x100964 = FUN_0002e384 "clear repeat"; server mode bits 0x100 while armed),
  but nothing in the EX app ever calls it.  This patch wires it in:

  Hook A @0x6fcc (start of the repeat block in the tick):
      lea (0x1828,A2),A4 ; bsr.w gl_tick ; beq.w 0x7100 (unchanged)
    gl_tick: if the native loop is armed (server mode 0x100): skip the stock
    end-of-loop check, and disarm (0x100964) when the transport is stopped,
    Repeat is switched off or Repeat Int becomes non-zero.  Otherwise behave
    exactly like the original `tst.l (0x1840,A2)` (repeat on?).
  Hook B @0x707a (where the stock code called STOP at the loop end):
      bsr.w gl_arm ; nop
    gl_arm: if Repeat Int == 0, no special transport mode and no transport
    command pending -> arm the native loop 0x100960(IN, OUT, 1) and continue at
    0x7100 (no stop/locate/play).  On failure (loop < 0x5623 samples, server
    busy) or interval != 0 -> tail-call the original STOP (stock behaviour).

  The first pass through OUT still has one short gap (play is suspended while
  the loop is armed and the IN point is pre-cached); every following pass is
  gapless.  Code cave: FUN_000056d4, verified dead (no call, branch, pointer or
  PC-relative reference anywhere in the image).

The app section is re-compressed with the verified Okumura LZSS encoder
(lzss_encode.c), following sections are shifted, the section descriptor table
and sum32 are updated, and the file is re-scrambled.

Usage: python3 tascam_patch_repeat.py   (writes patched/DP008E22.101)
"""
import os, struct, subprocess, sys

ROOT = os.path.dirname(os.path.abspath(__file__))
APP_OFF, APP_CSIZE = 0x07F13, 0x4ADFD          # main app in the flash image
NEXT_OFF = APP_OFF + APP_CSIZE                  # 0x52D10, first shifted section
DATA_END = 0x597A8                              # end of last section data
TABLE_START, TABLE_END = 0x3858, 0x393C         # 19 LZSS descriptors
FLASH_BASE = 0xFFE00000
APP_BASE = 0x2000

# (ram address, expected original bytes, new bytes)
PATCHES = [
    # --- part 1: Repeat Int minimum 0 ---
    (0x87BB, "0a", "00"),
    (0x882F, "0a", "00"),
    (0x8845, "0a", "00"),
    # --- part 2: native gapless loop ---
    # Hook A: tst.l (0x1840,A2) / lea (0x1828,A2),A4 / beq.w 0x7100
    #      -> lea (0x1828,A2),A4 / bsr.w 0x56d4 / beq.w 0x7100
    (0x6FCC, "4aaa1840 49ea1828 6700012a",
             "49ea1828 6100e702 6700012a"),
    # Hook B: movea.l (0x18,A3),A0 / jsr (A0)  ->  bsr.w 0x5720 / nop
    (0x707A, "206b0018 4e90",
             "6100e6a4 4e71"),
    # gl_tick @0x56d4
    (0x56D4, None, """
        2039 002ebc84   move.l  (0x2ebc84).l,D0     ; server status
        0280 00007f00   andi.l  #0x7f00,D0
        0c80 00000100   cmpi.l  #0x100,D0           ; native loop armed?
        6632            bne.b   notarmed (0x571a)
        4ab9 002eb8ac   tst.l   (0x2eb8ac).l        ; transport cmd pending?
        6626            bne.b   skip (0x5716)
        2039 002eb898   move.l  (0x2eb898).l,D0     ; last transport cmd
        6716            beq.b   disarm (0x570e)     ; 0 = stopped
        5380            subq.l  #1,D0
        661a            bne.b   skip                ; not 'play': leave alone
        4aaa 1840       tst.l   (0x1840,A2)         ; repeat on?
        670c            beq.b   disarm
        2079 002fb110   movea.l (0x2fb110).l,A0
        4a68 0010       tst.w   (0x10,A0)           ; Repeat Int == 0?
        6708            beq.b   skip
        2079 00100964   disarm: movea.l (0x100964).l,A0
        4e90            jsr     (A0)                ; clear native loop
        7000            skip:   moveq #0,D0         ; Z=1 -> skip stock block
        4e75            rts
        4aaa 1840       notarmed: tst.l (0x1840,A2) ; original test
        4e75            rts
    """),
    # gl_arm @0x5720
    (0x5720, None, """
        2079 002fb110   movea.l (0x2fb110).l,A0
        4a68 0010       tst.w   (0x10,A0)           ; Repeat Int
        6634            bne.b   orig (0x5760)
        2014            move.l  (A4),D0             ; UI transport status
        0280 00007f00   andi.l  #0x7f00,D0
        662a            bne.b   orig                ; punch/other mode
        4ab9 002eb8ac   tst.l   (0x2eb8ac).l
        661a            bne.b   bail (0x5758)       ; command pending: wait
        4878 0001       pea     (0x1).w             ; flag: keep looping
        2f28 149c       move.l  (0x149c,A0),-(SP)   ; OUT/IN (callee sorts)
        2f28 1498       move.l  (0x1498,A0),-(SP)
        206b 0038       movea.l (0x38,A3),A0        ; 0x100960 set repeat
        4e90            jsr     (A0)
        4fef 000c       lea     (0xc,SP),SP
        4a80            tst.l   D0
        6608            bne.b   orig
        2ebc 00007100   bail:   move.l #0x7100,(SP) ; return past stop/locate/play
        4e75            rts
        206b 0018       orig:   movea.l (0x18,A3),A0
        4ed0            jmp     (A0)                ; stock STOP
    """),
]
CAVE = (0x56D4, 0x5816)   # stay below 0x5816 (numeric table values point there)


def hexbytes(s):
    """Parse hex bytes; for asm listings take only the leading hex columns."""
    out = bytearray()
    for line in s.strip().splitlines():
        for tok in line.split():
            if all(c in "0123456789abcdefABCDEF" for c in tok) and len(tok) % 2 == 0:
                out += bytes.fromhex(tok)
            else:
                break
    return bytes(out)


def apply_patches(app):
    for addr, old, new in PATCHES:
        new_b = hexbytes(new)
        off = addr - APP_BASE
        if old is None:
            assert CAVE[0] <= addr and addr + len(new_b) <= CAVE[1], f"cave overflow at {addr:#x}"
        else:
            old_b = hexbytes(old)
            assert len(old_b) == len(new_b), f"length mismatch at {addr:#x}"
            assert app[off:off + len(old_b)] == old_b, \
                f"unexpected bytes at {addr:#x}: {app[off:off + len(old_b)].hex()}"
        app[off:off + len(new_b)] = new_b
        print(f"  {addr:#07x}: {len(new_b)} B")
    # the two cave routines must exactly abut as laid out above
    assert len(hexbytes(PATCHES[5][2])) == 0x5720 - 0x56D4
    assert len(hexbytes(PATCHES[6][2])) == 0x5766 - 0x5720


def main():
    img = open(os.path.join(ROOT, "plaintext/DP008E22_image.bin"), "rb").read()
    app = bytearray(open(os.path.join(ROOT, "plaintext/EX_sections/sec_00002000.bin"), "rb").read())
    apply_patches(app)
    patched_app = os.path.join(ROOT, "patched/sec_00002000_patched.bin")
    os.makedirs(os.path.join(ROOT, "patched"), exist_ok=True)
    open(patched_app, "wb").write(app)

    enc = os.path.join(ROOT, "lzss_encode")
    if not os.path.exists(enc):
        subprocess.run(["gcc", "-O2", "-o", enc, os.path.join(ROOT, "lzss_encode.c")], check=True)
    cs_path = os.path.join(ROOT, "patched/app_compressed.bin")
    subprocess.run([enc, patched_app, cs_path], check=True)
    cs = open(cs_path, "rb").read()
    delta = len(cs) - APP_CSIZE
    print(f"recompressed app: {len(cs)} B (delta {delta:+d})")

    out = bytearray(img[:APP_OFF] + cs + img[NEXT_OFF:DATA_END] +
                    b"\xff" * (0x597FC - DATA_END) + bytes(4))
    for i in range(TABLE_START, TABLE_END, 12):
        dst, src, size = struct.unpack_from(">III", out, i)
        if dst == 0x2000:
            size = len(cs)
        if FLASH_BASE + NEXT_OFF <= src < FLASH_BASE + DATA_END:
            src += delta
        struct.pack_into(">III", out, i, dst, src, size)

    new_img = os.path.join(ROOT, "patched/DP008E22_image_patched.bin")
    open(new_img, "wb").write(out)
    upd = os.path.join(ROOT, "patched/DP008E22.101")
    subprocess.run([sys.executable, os.path.join(ROOT, "tascam_unpack.py"), "pack",
                    new_img, upd, "--magic", "DP008EX", "--version", "101",
                    "--build", "22", "--date", "2017-01-06"], check=True)
    print(f"wrote {upd} ({os.path.getsize(upd)} B)")


if __name__ == "__main__":
    main()
