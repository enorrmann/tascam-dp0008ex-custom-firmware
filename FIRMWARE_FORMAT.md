# TASCAM DP-008 / DP-008EX — firmware format fully recovered

**Status: BROKEN.** Both update files (`DP008_48.101`, `DP008E22.101`) have been
unpacked to plaintext flash images, decompressed to the running RAM images, and
decompiled to C. **No hardware dump is required.** This supersedes the conclusions
of `tascam_dp008ex_firmware.md` and `VALIDACION_firmware.md` (see §9).

Date: 2026-11-23.

| File | Device | Size | Build | Date |
|---|---|---|---|---|
| `DP008_48.101` | DP-008 | 329 760 B (0x50820) | 48 | 2011-03-24 |
| `DP008E22.101` | DP-008EX | 366 624 B (0x59820) | 22 | 2017-01-06 |

The "encryption" is two trivial layers:

1. **A fixed 256-byte monoalphabetic substitution** (no key, no per-byte state) —
   the same TEAC table used by the DR-05 and Portacapture X8.
2. **Okumura LZSS compression** of the firmware sections.

---

## 1. Container header (32 bytes, big-endian)

The earlier docs mis-parsed this. Correct layout (`struct >8sHHHBBII8s`):

| Offset | Type | Field | DP-008 | DP-008EX |
|---|---|---|---|---|
| 0x00 | char[8] | magic | `DP-008\0\0` | `DP008EX\0` |
| 0x08 | u16 | version (×100) | 101 → v1.01 | 101 → v1.01 |
| 0x0A | u16 | build | 48 | 22 |
| 0x0C | u16 | year | 2011 | 2017 |
| 0x0E | u8 | month | 3 | 1 |
| 0x0F | u8 | day | 24 | 6 |
| 0x10 | u32 | **sum32** | `0x023F2CF2` | `0x027E7341` |
| 0x14 | u32 | total file length | 329760 | 366624 |
| 0x18 | byte[8] | zero padding | 0 | 0 |

- The date is **year(u16)+month(u8)+day(u8)**, not one 4-byte field.
- Field 0x10 is **`sum32 = sum(image[:-4]) & 0xFFFFFFFF`** — a plain arithmetic
  byte sum of the unscrambled image excluding its last 4 bytes. It is *not* an
  unknown checksum; it matches exactly (this is how the substitution table was
  confirmed). The old "0.5 % deviation confirms a checksum" claim was wrong.
- The image's **last 4 bytes repeat sum32** (big-endian). The file trailer
  `78 54 58 3C` ("xTX<") in the EX file is simply the *scrambled* sum32
  `0x027E7341` — not a magic signature.

After the header, the rest of the file is the flash image with **every byte
substituted** (layer 1).

## 2. Layer 1 — byte substitution

`image = file[32:].translate(UNSCRAMBLE)`, a fixed 256-entry bijection. The full
table is in `tascam_unpack.py` (`UNSCRAMBLE`); `SCRAMBLE` is its inverse.

Provenance: the DR-05 homebrew project (`fwupdate/lut_decode.bin`), also used by
`pengowray/oversample-tascam-firmware` (`tools/x8fw.py`, Portacapture X8) and the
qubero hex editor (`crates/core/src/codec/tascam.rs`). The DP-008/EX reuse it
verbatim — verified because `sum32` matches exactly for both files and re-packing
reproduces the original `.101` **byte-for-byte**.

This is why the earlier analysis saw "high entropy but a biased histogram, 100 %
unique 16-byte blocks, no m68k signatures": a byte substitution preserves block
uniqueness and biases the histogram exactly like that. It is **not** LZ compression
at this layer, and it is **not** a cipher with a key.

## 3. Flash image layout (after unscrambling)

Flash base is **`0xFFE00000`** (CS0). The scrambled bytes had suggested
`0xFF600000`; that was an artefact of the substitution. Image offset = file
offset − 0x20.

| Image offset | Flash addr | Content |
|---|---|---|
| 0x0000–0x003F | 0xFFE00000 | ColdFire exception vector table (16 × u32) |
| 0x0040–0x00D4 | 0xFFE00040 | reset + exception handlers |
| 0x01000–0x02154 | 0xFFE01000 | loader code (PLL, SDRAM, GPIO, UART init) |
| 0x03010–0x0393C | 0xFFE03010 | stage-2 startup (`FUN_ffe03010`) + section tables |
| 0x0381C–0x03840 | | memset/BSS descriptor table |
| 0x03840–0x03858 | | memcpy descriptor table (2 entries) |
| 0x03858–0x0393C | | **LZSS descriptor table (19 entries)** |
| 0x0393C–end | | LZSS-compressed sections + padding + sum32 trailer |

### Vector table (identical for both devices except SSP)

| # | Vector | Value | Meaning |
|---|---|---|---|
| 0 | SSP | `0x0040E3A0` (DP-008) / `0x004109C0` (EX) | initial stack in SDRAM |
| 1 | Reset | `0xFFE00040` | reset handler |
| 2 | Bus error | `0xFFE000A4` | |
| 3 | Address error | `0xFFE000AA` | |
| 4 | Illegal | `0xFFE000B0` | |
| 5 | Div0 | `0xFFE000B6` | |
| 6/7/9/12/13 | default | `0xFFE0009E` | infinite-loop handler |
| 8 | Privilege | `0xFFE000BC` | |
| 10 | Line-A | `0xFFE000C2` | |
| 11 | Line-F | `0xFFE000C8` | |
| 14 | Format err | `0xFFE000CE` | |
| 15 | Uninit int | `0xFFE000D4` | |

All targets are **even** and inside the flash — a valid ColdFire table. The old
doc's "odd addresses / reset points into the table" objections were about the
*scrambled* bytes and do not apply to the real image.

## 4. Layer 2 — LZSS compression

The decompressor is `FUN_ffe03558` in the plaintext stage-2 (relocated to RAM
`0x1558`). It is classic Okumura LZSS:

- Ring buffer **N = 4096**, write position init **`0xFEE`** (4078), pre-fill **0**.
- Flag byte, **LSB first**; sentinel bit `0x100` detects when 8 flags are consumed.
  **bit = 1 → literal** (1 byte); **bit = 0 → match** (2 bytes).
- Match: `pos = b0 | ((b1 & 0xF0) << 4)` (12-bit), `len = (b1 & 0x0F) + 3` (3..18).
  Source = current output − distance, distance = `r − pos` (or `+ 4096` if
  `r ≤ pos`); out-of-range source reads yield 0. Overlapping copies allowed.
- `r = (r + len) & 0xFFF` after a match, `(r + 1) & 0xFFF` after a literal.

Reference implementation: `tascam_decompress.py:lzss()`.

### Section descriptor table

Each entry is `(dst:u32, src:u32, size:u32)` — destination RAM address, source
flash address, compressed byte count. `size == 0` entries are skipped. The first
two entries (dst `0x1010`/`0x1818`) are **raw memcpy** (stage-2 self-copy), not
LZSS; they satisfy `dst == src − 0xFFE02000` (the relocation offset).

**DP-008EX** (table at image 0x3858):

| dst (RAM) | src (image) | csize | decompressed |
|---|---|---|---|
| 0x00100000 | 0x0393C | 0x45D7 | 21 072 B |
| **0x00002000** | **0x07F13** | **0x4ADFD** | **604 174 B (main app)** |
| 0xA0000400 | 0x52D10 | 0x881 | 5 140 B |
| 0xA0002400 | 0x53591 | 0x1150 | 8 788 B |
| 0xA001D530 | 0x546E1 | 0x1293 | 7 080 B |
| 0x00700000 | 0x55974 | 0x35 | 124 B |
| 0x00700400 | 0x559A9 | 0x2246 | 14 448 B |
| 0x00708400 | 0x57BEF | 0x485 | 1 668 B |
| 0x00708A84 | 0x58074 | 0x37 | 60 B |
| 0x00708AC0 | 0x580AB | 0x1631 | 8 256 B |
| 0x0070AB00 | 0x596DC | 0x8C | 152 B |
| 0x00710000 | 0x59768 | 0x40 | 64 B |

**DP-008** (same dst layout): main app src image **0x07817**, csize **0x44682** →
**549 986 B**; section 0x100000 src 0x0393C csize 0x3EDB → 17 900 B; the DSP/audio
sections differ in offset/size (see `tascam_decompress.py` output).

Every section decompresses **byte-exact** (the decoder consumes precisely `size`
bytes), which is the correctness proof.

## 5. Memory map (corrected)

```
0x00000000  SDRAM 8 MB (M12L64164A, 64 Mbit)   ← app at 0x2000, data 0x100000/0x700000
0x10000000  MBAR1 internal peripherals (SIM/PLL/SDRAMC/timers)
0x80000000  MBAR2 audio/DSP peripherals
0xA0000000  audio DSP RAM (sections loaded here)
0xFFE00000  NOR flash 1 MB (MX29LV800, CS0)    ← vector table + loader + compressed image
```

The old doc's "SDRAM 4 MB" was inconsistent with both the hardware (8 MB) and the
SSP (`0x004109C0` > 4 MB). It is 8 MB.

## 6. Boot flow

1. Reset → `0xFFE00040`: set VBR/MBAR, init PLL, SDRAM, GPIO, UART.
2. `FUN_ffe020a4`: clear BSS, init peripherals.
3. `FUN_ffe03010` (stage-2, copied to RAM `0x1010`): apply relocations, then walk
   the descriptor tables — memset BSS, memcpy raw sections, **LZSS-decompress**
   each section to its RAM destination.
4. Jump to the app entry in RAM (`FUN_0000a720` for the EX), which runs the RTOS /
   audio OS, USB mass-storage, FAT32/TAVFS2 filesystem, CD burning, DSP effects.

The device update path (official): copy the `.101` to the `UTILITY` folder over USB
mass storage; the on-device bootloader unscrambles + decompresses it. There is no
PC updater in the distribution ZIPs.

## 7. Reproduce

```bash
# Layer 1: remove substitution (verifies sum32, length, padding)
python3 tascam_unpack.py info   DP008E22.101
python3 tascam_unpack.py unpack DP008E22.101 plaintext/DP008E22_image.bin

# Layer 2: decompress all sections (auto-locates the descriptor table)
python3 tascam_decompress.py plaintext/DP008E22_image.bin plaintext/EX_sections

# Decompile the recovered app (ColdFire, base 0x2000)
GHIDRA=/home/emilio/ghidras/ghidra_11.3.2_PUBLIC/support/analyzeHeadless
"$GHIDRA" ghidra_project_app tascam_app \
  -import plaintext/EX_sections/sec_00002000.bin -overwrite \
  -processor "68000:BE:32:Coldfire" -loader BinaryLoader -loader-baseAddr 0x2000 \
  -scriptPath ghidra_scripts -preScript AppSetup.java \
  -postScript ExportDecompiledC.java decompiled/DP008E22_app.c
```

Round-trip check: `tascam_unpack.py pack` rebuilds a `.101` that is byte-identical
to the original for both files.

## 8. Results / deliverables

- `plaintext/{DP008_48,DP008E22}_image.bin` — unscrambled flash images.
- `plaintext/{DP008,EX}_sections/sec_*.bin` — decompressed RAM sections;
  `sec_00002000.bin` is the main app; `ram_image.bin` is the combined SDRAM image.
- `plaintext/EX_app_strings.txt` — 1725 clean UI strings.
- `decompiled/DP008E22_app.c` — **3730 functions**, 0 failed (116 440 lines).
- `decompiled/DP008_48_app.c` — **3521 functions**, 0 failed (108 266 lines).
- `decompiled/DP008E22_image.bin.c` — loader/stage-2 (57 functions).
- Tools: `tascam_unpack.py`, `tascam_decompress.py`.
- Ghidra scripts: `TascamSetup.java`, `SeedEntryPoints.java` (base 0xFFE00000),
  `AppSetup.java` (seeds `link a6` prologues), `ExportDecompiledC.java`.

Recovered code is genuine firmware logic (e.g. EX entry `FUN_0000a720` is a
subsystem-init sequence; functions reference strings such as
"Start gapless timer. (%d)", "Detecting Disk", "Burning CD", "- UPDATE MODE -").

## 9. Corrections to the previous documents

| Previous claim | Correction |
|---|---|
| Body "encrypted or compressed", later "not encrypted, custom LZ" | Body is **substitution-scrambled**, then **LZSS-compressed**. Both layers recovered. |
| "No native code recoverable; need a hardware dump" | **False.** Full plaintext + C recovered statically, no hardware. |
| Flash base `0xFF600000` | **`0xFFE00000`** (0xFF60xxxx was the scrambled form). |
| Field 0x10 "unknown / confirmed checksum (0.5 % deviation)" | **`sum32 = sum(image[:-4]) mod 2³²`**, matches exactly. |
| Trailer `xTX<` is a signature | It is the **scrambled sum32**. |
| Date is one 4-byte field | **year(u16)+month(u8)+day(u8)**. |
| "Vector table has odd addresses / reset points into table" | Artefact of scrambled bytes; real vectors are even and valid. |
| "ISA confirmed 100 % from scrambled vectors" | ISA (ColdFire V2) is correct, but confirmed from the **unscrambled** image + decompilation, not the scrambled bytes. |
| SDRAM 4 MB | **8 MB**. |
| `3ABB 3A5A 3AB1` "function epilogue" | Scrambled data; not an epilogue (VALIDACION already noted this). |
| Chi² / 0x00-bias "rules out cipher" | Those are exactly the signature of a **byte substitution**; they do not rule it out. |

The hardware component list (SCF5249VM140, MX29LV800, M12L64164A) from the
schematics remains valid and is consistent with the recovered memory map.