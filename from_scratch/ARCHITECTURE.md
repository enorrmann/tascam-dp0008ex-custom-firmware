# DP-008EX custom firmware — architecture

This document describes the custom operating system for the TASCAM DP-008EX
built in `from_scratch/`: how it boots next to the stock firmware, how the
kernel is organised, and how every hardware block is driven. Every hardware
fact below was recovered from the stock firmware `DP008E22.101` (v1.01 b22)
or from the MCF5253 reference manual, and was then verified on the unit. The
stock function each fact comes from is named so it can be re-checked with
`fwkit/fw.py dis ADDR`.

Contents

1. Overview
2. Hardware summary
3. Boot flow and dual boot (kboot)
4. Memory map
5. Kernel structure
6. FreeRTOS port for the MCF5249
7. Drivers
8. File system
9. User interface
10. Leaving the kernel: reboot, update mode, power off
11. Build and image generation
12. Safety measures
13. Development history and lessons
14. Open items

---

## 1. Overview

```
 power on
    │
 flash loader (0xFFE00040) ── untouched stock code: PLL, SDRAM, GPIO, LZSS
    │
 stock app_entry (0xA720) ── stock early init (power latch, LCD, GPIO …)
    │
 FUN_0003314c(mode 0) ──► kboot hook (8 bytes) ── no key held? ──► kernel
    │                                     any key held ──┐
    ▼                                                    ▼
 stock firmware (TASCAM UI, UPDATE MODE, INIT, test)   kernel at 0x600000
                                                        FreeRTOS + FatFs
                                                        own drivers
```

- The stock firmware stays **complete and unmodified** except for one 8-byte
  hook. Its updater (UPDATE MODE) is the recovery path, so it must keep
  working whatever the kernel does.
- The kernel is a separate binary (`build/kernel.bin`, ~45 KB) linked at
  `0x00600000`. It is stored inside the stock image as an opaque payload and
  copied to RAM by kboot.
- Once started, the kernel uses **no stock code at all**: its own FreeRTOS
  port, FatFs, LCD, QSPI, panel, SD host and USB handover drivers.

Components:

| Component | Version / origin |
|---|---|
| RTOS | FreeRTOS-Kernel **V11.3.3** (MIT), custom MCF5249 port (`port/`) |
| File system | FatFs **R0.16** (ChaN, BSD-1 style), LFN, code page 850, reentrant |
| C library | minimal own `libc.c` / `printf.c` (no newlib, no libgcc) |
| Toolchain | Debian `gcc-m68k-linux-gnu` 14, `-mcpu=5249 -Os -ffreestanding` |
| Image tooling | `fwkit/` (this repository) |

## 2. Hardware summary

| Block | How it is wired (stock source) |
|---|---|
| CPU | Freescale MCF5249, ColdFire V2 + MAC. MBAR = `0x40000000`, MBAR2 = `0x80000000` (flash reset handler) |
| Clock | PLLCR `0x12dbcc71` (loader). Bus clock ≈ 70 MHz (TIMER1 setup gives ≈1 ms with prescaler 250, reference 0x116) |
| SDRAM | 8 MB at `0x00000000` |
| Internal SRAM | RAMBAR0 `0xA0000000` (32 KB), RAMBAR1 `0xA0010000` (64 KB); the stock firmware keeps ISRs and its SD driver there |
| Flash | MX29LV800, 1 MB at `0xFFE00000` (mirrored at `0xFFF00000`, measured) |
| LCD | ST7565-type 128×64 on QSPI CS1; A0 = GPIO30, /RESET = GPIO31; column offset +4 (ADC reverse) — `FUN_000347fc`, `FUN_0003421c` |
| LEDs | 16-bit shift register on QSPI CS0, active low; output enable = GPIO1 bit 25 (low = on) — `FUN_000336c4`, `FUN_0000d64c` |
| Keys | 8×4 matrix: rows GPIO1 bits 18/12/14 (3-bit select), columns GPIO1 bits 4/5/16/20 active low — `FUN_0003314c`, `FUN_000337d8` |
| Key names | factory test table at `0x352cc` |
| Jog wheel | quadrature on GPI 31 (A) and GPI 23 (B) — `FUN_000332d8` |
| Pots | MCF5249 ADC (ADCONFIG/ADVALUE) behind an analog mux addressed by the same 3 row lines + GPIO1 bit 19, 5 states × 8 rows — `FUN_00033494` |
| POWER key | GPIO1 bit 13, 1 = pressed — `FUN_00033b20` |
| Power latch | GPIO1 bit 17, 0 = stay on, 1 = power off — `FUN_0000d77c` |
| Foot switch | GPIO1 bit 21 — `FUN_000339cc` |
| USB detect | GPIO bit 12 — `FUN_0000d704` |
| SD card | **native SD** through the MCF5249 *flash media interface* (`0x80000460`–`0x8000047c`), 4-bit bus. The stock driver lives in SRAM at `0xA001D530` |
| USB | **no USB controller in the CPU**: an external USB card-reader bridge shares the SD card. GPIO1 bits 6/7 switch the card between CPU and bridge — `FUN_0000d754` / `FUN_0000d724` |
| Audio codec | SPI on QSPI CS2 (`FUN_0000d7c0`), not used by the kernel |
| ATA/IDE | the stock firmware contains ATA code, but **there is no ATA device on the DP-008EX** (IDECONFIG and CS2 stay unconfigured) |

## 3. Boot flow and dual boot (kboot)

### 3.1 Stock boot (unchanged)

1. Reset → `0xFFE00040` (flash): RAMBARs, MBARs, SP = `0xA0018000`,
   PLL (`0xFFE01454`), chip selects, SDRAM, GPIO, cache (`CACR 0x81000500`),
   LCD init.
2. Stage 2 (`0xFFE03010`, copied to `0x1010`): clears BSS, copies and
   LZSS-decompresses every section (app to `0x2000`, data to `0x100000`, SRAM
   code to `0xA000xxxx`, …), jumps to `app_entry` `0xA720`.
3. `app_entry` runs the early init, then calls `FUN_0003314c(0)` (factory
   test combo), `FUN_0000a670` → `FUN_0003314c(1)` (INIT combo) and
   `FUN_0003314c(2)` (UPDATE combo), then starts the stock RTOS.

The updater (UPDATE MODE) is **inside the app**, not in the flash loader.
That is why the stock app must never be replaced.

### 3.2 The kboot hook

`kboot/` is a fwkit patch. It changes 8 bytes at the entry of
`FUN_0003314c` (`linkw` + `moveml` → `jmp kboot_entry; nop`). Everything else
goes to the *app extension* (RAM after the app, `0x95810`–`0x100000`), which the
flash loader decompresses together with the app.

`kboot_entry` (`kboot/kboot.S`):

| Call | Action |
|---|---|
| mode 0 (first call, before the stock RTOS) | `kboot_check()` decides: kernel or stock |
| mode 2 (UPDATE combo query) | if the kernel left the `"UPDT"` request, answer "held" once → stock UPDATE MODE |
| anything else | run the displaced instructions and continue in the stock function |

`kboot_check()` (`kboot/keyscan.c`) scans the key matrix twice with the same
algorithm as the stock (`FUN_0003314c`):

| State | Result |
|---|---|
| no key held | start the kernel |
| any key held (e.g. F1+F4) | stock firmware; its own combos still work |
| kernel request `"UPDT"` at `0x7FFFF0` | stock firmware, UPDATE MODE (consumed by the mode 2 query) |
| kernel request `"STCK"` at `0x7FFFF0` | stock firmware (request cleared) |

Stock key combos (table `0x100b60`, exact sets):

| Keys | Stock mode |
|---|---|
| REPEAT + UN/REDO | UPDATE MODE |
| INPUT + REPEAT | INIT MODE (resets the stock settings) |
| REC2 + REC4 + REC6 | factory TEST MODE |

`kboot_launch`:

1. Adds up the payload words **where the loader put them** and compares with
   the sum generated at build time (`tools/mkpayload.py`). On mismatch it
   returns and the stock firmware boots normally; nothing has been touched.
2. Masks interrupts (`SR = 0x2700`), stops DMA 0–3 (`DCR = 0`, `DSR = DONE`).
3. Copies the payload to `0x00600000`.
4. Writes `CACR = 0x81000500` (same value as the loader: enable + invalidate).
5. Loads SP from word 0 and jumps to word 1 of the image, like a reset.

### 3.3 Kernel image layout

```
0x600000  vector table (256 entries, VBR must be 1 MB aligned)
0x600400  header: "DPK1", image size, entry, reserved
0x600410  _start: SR = 0x2700, SP, VBR = 0x600000, clear .bss, main()
          .text / .rodata / .data
          .bss (FreeRTOS heap 1 MB, buffers), 8 KB start-up stack
```

Vectors: 27 = level-3 autovector (TIMER1 tick), 46 = TRAP #14 (yield), every
other entry → `exc_default` → panic screen.

## 4. Memory map

| Address | Use while the kernel runs |
|---|---|
| `0x00000000`–`0x0009E000` | stock code/data left in RAM (unused by the kernel) |
| `0x00440000` | power-keep mark `0x12345678` written before a soft reset (read by the flash loader, `FUN_ffe012c0`) |
| `0x00600000`–`0x00714000` | kernel image + .bss + heap + stack |
| `0x007FFFF0`–`0x007FFFF7` | kernel → kboot request (`"UPDT"` / `"STCK"` + complement) |
| `0x40000000` | MBAR (SIM, timers, UART, QSPI, DMA) |
| `0x80000000` | MBAR2 (GPIO, ADC, flash media, PLL) |
| `0xA0000000` | internal SRAM (stock ISRs/SD driver; unused by the kernel) |
| `0xFFE00000` | flash (read only, except through the stock updater) |

`0x600000` was chosen because 0x200000–0x230000 held the stock SD driver state
(needed while the kernel still borrowed it, v0.6–0.13) and because fwkit
forbids pointers into the updater load buffer `0x440000`–`0x540020`.

## 5. Kernel structure

```
from_scratch/
  src/start.S      vectors, header, _start, exc_default
  src/main.c       hw_early_init, log the inherited registers, LCD, panel, UI, scheduler
  src/cpu.c        IRQ mask helpers, atomic GPIO helpers, delays, soft reset,
                   power off, flash probe
  src/log.c        RAM log (200 lines × 40 chars, time-stamped) + UART0 copy
  src/panic.c      panic(), exception screen, FreeRTOS hooks
  src/qspi.c       shared QSPI master (LCD + LEDs), mutex
  src/lcd.c        ST7565 driver, page-mode frame buffer
  src/gfx.c        5×7 font (21×8 text), pixels, rectangles, soft keys
  src/panel.c      key matrix, jog, pots (ADC), LEDs, POWER/foot switch
  src/sdhost.c     SD host driver for the flash media interface
  src/sd.c         card access layer, write window
  src/usb.c        card handover to the USB bridge
  src/fs.c         FatFs disk I/O and OS glue, mount, log file
  src/ui.c         boot screen, menu and all screens
  src/libc.c       mem*/str*, src/printf.c vsnprintf
  port/            FreeRTOS port (port.c, portasm.S, portmacro.h)
  config/          FreeRTOSConfig.h, ffconf.h
  include/         mcf5249.h (registers), board.h (wiring), kernel.h (API), libc/
  kboot/           fwkit patch: hook + launcher + payload
  tools/           kcheck.py (image sanity), mkpayload.py (payload sum)
  third_party/     FreeRTOS-Kernel V11.3.3, FatFs R0.16 (unmodified)
```

Tasks:

| Task | Priority | Stack | Work |
|---|---|---|---|
| `panel` | 7 (highest) | 512 words | 1 ms period: jog, key/pot row scan, LEDs, POWER/foot |
| `ui` | 2 | 2048 words | boot sequence, menu, screens, file system, SD |
| idle | 0 | — | — |

`hw_early_init()` silences everything the stock may have left running: IMR =
all masked, MBAR2 interrupt priorities 0, DMA stopped, TIMER0/1 stopped,
power latch held, SYPCR = bus monitor on (an access nobody answers ends in
an exception screen instead of a frozen CPU).

## 6. FreeRTOS port for the MCF5249

Based on `portable/GCC/ColdFire_V2`, which relies on the MCF52xx INTC
*force interrupt* register. The MCF5249 has the older SIM interrupt
controller without it, so:

- **Task yield** = `trap #14`: immediate context switch.
- **Critical nesting** is saved per task as part of the context, because
  FreeRTOS yields inside critical sections (queue.c).
- **ISR yield**: `portEND_SWITCHING_ISR` sets `ulPortYieldPending`; the
  `PORT_ISR` macro switches only when the outermost ISR returns
  (`ulPortInterruptNesting`).
- **Context** (lowest address first): critical nesting, d0–d7/a0–a6
  (60 bytes), exception frame (format/SR, PC).
- **Tick**: TIMER1 exactly as the stock RTOS (`FUN_00052ce8`): TMR1 =
  `0xF93B` (prescaler 250, bus clock, restart on reference, interrupt),
  TRR1 = `0x116`, ICR2 = `0x8C` (autovector, level 3), IMR bit 10. ≈1 ms.
- `configMAX_SYSCALL_INTERRUPT_PRIORITY` = 4.

## 7. Drivers

### 7.1 QSPI (`qspi.c`)

One master shared by the LCD (CS1) and the LED register (CS0), protected by
a mutex (the panel task only *tries* the lock, so the LCD never blocks the
scan). Setups copied from the stock (`FUN_0000d3a4`, `FUN_0000d3f0`,
`FUN_0000d438`):

| Device | QMR | QDLYR | Command RAM |
|---|---|---|---|
| LCD commands | `0xA304` (8 bit, CPOL=CPHA=1, baud 4) | `0x0101` | `0x7D00` (CS1) |
| LCD data | `0x8304` (16 bit) | `0x0101` | `0x7D00` |
| LEDs | `0x8004` (16 bit, mode 0) | `0x1500` | `0x5E00` (CS0) |

### 7.2 LCD (`lcd.c`, `gfx.c`)

ST7565 init sequence from `FUN_000347fc`: reset pulse on GPIO31, then
`A2 A1 C0 24 81 28 2F F8 00 AF 40`. The frame buffer is in the controller's
native layout (8 pages × 128 columns, bit 0 = top). A page is sent as page
address, column address (+4), then 64 16-bit words (two columns each).
Text: 5×7 font in 6×8 cells, 21 columns × 8 rows; the bottom row holds the
four soft-key labels.

### 7.3 Panel (`panel.c`)

One step per 1 ms tick, in the stock order (`FUN_00033e20`):

- **Jog**: sampled every tick; a change of A must be stable for 2 samples;
  direction = A == B → −1 else +1 (stock `FUN_000332d8`). Events coalesced.
- **Rows**: each of the 8 rows (keys + analog mux) is held **3 ticks** and
  read at the end (with 1 ms the ADC still carried part of the previous
  channel). Keys debounced over 2 scans; events press / release / repeat
  (500 ms, then every 100 ms).
- **Key codes** (stock): F1–F4 0x00–0x03, MENU 0x04, TUNER, METRO, HISTORY,
  RECMODE, PHANTOM, ASSIGN, INPUT, REVERB, EQ, HOME 0x0E, STOP, PLAY, REC,
  `<<|` 0x12, `|>>` 0x13, REPEAT 0x14, I/O, UN/REDO 0x16, REC1–REC8
  0x17–0x1E, POWER 0x1F, FOOT 0x21.
- **Pots** (ADC): state 0–4 × row 0–7 → id (stock table `0x33694`). ADCONFIG
  channel bits 8/9 + GPIO1 bit 19 select the mux bank. Raw 12-bit values are
  inverted (`0xFFF − v`), smoothed, scaled from the measured range
  (~150–3930) to 0–127, with ±1 hysteresis. Mapping measured on the unit:

  | Control | id |
  |---|---|
  | track *t* VOL (t = 0…7) | 20 + t |
  | track *t* PAN | 12 + t |
  | track *t* REVERB | 4 + t |
  | MASTER | 2 |
  | INPUT A / B gain | analog only, not readable |

  API: `panel_pot(track, POT_VOL|POT_PAN|POT_REV)`, `panel_master()`.

- **LEDs**: shift register, active low, refreshed every 5 ms. Bit map from
  the stock tables (`0x33930` LED id → bit, `0x352ac` key → LED):

  | LED | bits |
  |---|---|
  | REC1–REC8 | 0–7 |
  | POWER | 8 |
  | PHANTOM | 9 |
  | INPUT | 10 |
  | ASSIGN | 11 |
  | UN/REDO | 12 + 13 (two bits) |
  | REC (transport) | 14 |

  Modes off / on / slow blink (500 ms) / fast blink (125 ms), like the
  stock `FUN_00033d64`. **The outputs must be enabled** by driving GPIO1 bit
  25 low after a first all-off word (end of the stock `app_entry`:
  `FUN_00033cc4` + `FUN_0000d64c(1)`); the direct boot runs before that
  point, so `panel_init()` does it. GPIO_OUT bit 8 is another output the
  stock blinks together with the LEDs (not identified yet).
  API: `led_set(LED_REC3, LED_BLINK)`, `key_led(code)`.

- **POWER key / foot switch**: 40 ms debounce. Holding POWER 1.5 s powers
  off (only after it was seen released once, since it is held to switch on).

### 7.4 SD host (`sdhost.c`)

Written from the MCF5253 Reference Manual, chapter 13.5 "Flash Media
Interface" (same block as the MCF5249, whose own manual is no longer
published), and checked instruction by instruction against the stock driver
in SRAM (`0xA001D530`).

Registers:

| Register | Use |
|---|---|
| `CONFIG 0x460` | [21:20] card type (11 = SD 4-bit), [19] receive on falling edge, [17:16] STOPCLOCK (00 run, 01 frozen low), [15:8]/[7:0] clock high/low |
| `CMD1 0x464` | data-line shifter: [22] wide, [21] send CRC, [19:16] code, [15:0] bit count |
| `CMD2 0x468` | CMD-line shifter: [23] drive data after command, [22] drive CMD after response, [19:16] code, [15:0] bit count |
| `DATA1/DATA2 0x46C/0x470` | data / command buffers; for N bits the first word carries N mod 32 bits (tx left-, rx right-justified) |
| `STATUS 0x474` | [0] data CRC ok, [2] busy (DAT0), [1]/[4] shift busy 1/2 |
| `INTSTAT 0x47C` | [11] TX2 empty, [10] RX2 full, [9] TX1 empty, [8] RX1 full, [5]/[4] busy2 rise/fall, [1]/[0] busy1 rise/fall (write 1 to clear) |

Protocol details:

- **Commands**: 48-bit frame built in software with CRC7; 46 bits are sent
  (the interface adds start and end bits): `CMD2 = 0x06002E` (`0x46…` for
  a read, `0xC6…` for a write), consume the SHIFT_BUSY2 rise of the command
  phase, send 14 + 32 bits, wait for the falling edge.
- **Responses**: wait for the next SHIFT_BUSY2 rise, `CMD2 = 46` (R1/R3/R6/R7)
  or `134` (R2), read 2 or 5 words.
- **Init**: clock divider 0x58, CMD0, CMD8 (0x1AA), ACMD41 with HCS until
  ready, CMD2, CMD3 (RCA), CMD9 (CSD → capacity), divider 2, CMD7 + wait for
  "tran" (CMD13), ACMD6 (4-bit), CMD16 (512). ≈20 ms.
- **Read block** (CMD17): `CMD1 = 0x440000` (wait for read, 4-bit) before the
  command; on the SHIFT_BUSY2 rise `CMD2 = 0x40002E`; on the SHIFT_BUSY1 rise
  `CMD1 = 0x400000 | 4160`; read 130 words (128 data + 64-bit CRC); CRC is
  checked by the hardware (STATUS bit 0).
- **Write block** (CMD24): R1 checked, then `CMD1 = 0x660000 | 4164` and
  **131 words**: one zero word (the 4-bit start nibble), 128 data words, 2
  CRC slots (filled by the hardware). Then wait busy1 fall/rise, `CMD1 = 3`
  to receive the 3-bit CRC status (must be `010`), `CMD1 = 0x80000` and wait
  while DAT0 is busy (STATUS bit 2).
- **Recovery**: after a failed write, CMD12 + wait for "tran", else full
  re-init (a write cut in the middle leaves the card in "receive data" and
  every later command fails).
- **Clock**: STOPCLOCK = 00 during a transfer, 01 (frozen low) when idle,
  like the stock `0xD2FC` / `0xD318`.

### 7.5 Card layer (`sd.c`)

Serialises access (mutex) and enforces the **write window**: writes are only
accepted inside the mounted FAT volume (set by `fs_mount`), never sector 0.
Card layout measured on the unit: MBR with **one** partition (type 0x0B,
FAT32, LBA 63, ~4 GB); the rest of the 32 GB card is the stock raw song area
outside the MBR, which the kernel never reads or writes.

### 7.6 USB handover (`usb.c`)

The CPU has no USB controller; a USB card-reader bridge shares the SD card.

| Step | Sequence (stock) |
|---|---|
| USB on | unmount, flash media clock frozen (`0xD318`), GPIO1 bit 6 = 1, wait ~0.1 s, GPIO1 bit 7 = 0 (`FUN_0000d754`) |
| USB off | GPIO1 bit 7 = 1, GPIO1 bit 6 = 0 (`FUN_0000d724`), then own SD init and mount |

While the bridge owns the card the kernel does not touch it (HOME is
ignored on that screen; power off gives the card back first).

## 8. File system (`fs.c`)

FatFs R0.16 with `FF_USE_LFN 3` (heap), code page 850, `FF_FS_REENTRANT 1`
(FreeRTOS mutexes), no mkfs, no relative paths (the UI keeps the current
path), `FF_FS_NORTC` (no RTC: files dated 2026-01-01). FatFs scans the four
MBR entries and mounts the first one with a real FAT boot sector, so the
stock raw area is ignored by construction. `CTRL_SYNC` is a no-op because
every write is synchronous.

## 9. User interface (`ui.c`)

Boot screen: FreeRTOS version, panel, SD (name + size, or failing step and
code), FAT (mount sector), flash usage. Then the menu:

| Item | Function |
|---|---|
| Estado | uptime, free heap, card, FAT, free space (F3) |
| Archivos SD | long-name browser, text viewer for the first 4 KB of a file |
| Modo USB | hand the card to the USB bridge and back |
| Panel / teclas | last key, jog, raw matrix and inputs; a held key lights its LED |
| Potes | VOL/PAN/REV per track + MASTER; F4 raw ids |
| LEDs | select a LED by name, change its mode |
| Log | RAM log (2 rows per line), F4 appends it to `\KERNEL.LOG` |
| Modo update (TASCAM) | soft reset into the stock UPDATE MODE |
| Reiniciar (TASCAM) | soft reset into the stock firmware |
| Apagar | power off |

Navigation: jog or `<<|`/`|>>` move, F1–F4 are the soft keys, HOME returns to
the menu, POWER held 1.5 s powers off. The UI text is in Spanish.

## 10. Leaving the kernel

- **Soft reset into the stock firmware** (`hw_reboot_stock`): mask
  interrupts, stop timers, IMR all masked, interrupt priorities 0, DMA
  stopped, write `0x12345678` at `0x440000` (the flash loader then keeps the
  power latch on, `FUN_ffe012c0`; the stock updater uses the same mark),
  write the kboot request (`"UPDT"` or `"STCK"`), SP = `0xA0018000`,
  `jmp 0xFFE00040`. The stock firmware sets its own VBR (`0xA0000000`,
  `FUN_00052f6c`) before enabling interrupts.
- **Update without power cycling**: copy the `.101` to `UTILITY` with Modo
  USB, then Modo update → the stock UPDATE MODE lists it.
- **Power off**: blank the LCD (contrast 0, display off), set GPIO1 bit 17.
- The watchdog cannot be used for a reset: SYPCR is write-once and the
  kernel uses it for the bus monitor.

## 11. Build and image generation

```
make          # build/kernel.bin + .elf/.map; tools/kcheck.py checks vectors,
              # header, entry, SP and prints the LZSS-compressed size
make image    # tools/mkpayload.py writes kboot/payload.inc (size, sum, path),
              # then fwkit builds out/DP008E22_kernel.101 = stock + kboot
```

fwkit features added for this project:

- `.ext.payload*` sections: opaque blob in the app extension, excluded from
  the pointer scan (it is code that only runs once the stock firmware is
  gone).
- `allow_sr` is checked per patch: each SR/`movec` instruction must belong to
  a patch that declares it.
- `max_image` raised from `0x60000` to `0xFFFE0` after measuring that the
  flash above the stock image is blank and the chip is 1 MB. Note: the
  updater writes whole 64 KB sectors from its RAM buffer, so the tail of the
  last sector holds buffer garbage (harmless: the loader only reads what the
  section table points at).

## 12. Safety measures

- One 8-byte hook; loader, stage 2, section table and the whole updater are
  byte-identical to stock (fwkit refuses anything else).
- Payload checksum verified before anything is touched; mismatch → stock
  boot.
- Any key at power-on → stock firmware; stock combos untouched.
- SD writes limited to the mounted FAT volume; the raw song area and the MBR
  are never written.
- Every SD wait has a timeout; bus monitor enabled; unexpected exceptions show
  vector, PC, SR, registers and task on the LCD; POWER still powers off from
  the panic screen.

## 13. Development history and lessons

| Version | Result on the unit | Lesson |
|---|---|---|
| 0.1 | LCD, FreeRTOS, panel OK; hang at "ATA" | enabled CS2 from dead stock code (`FUN_0000d150`) |
| 0.2–0.4 | hang reading the first "ATA" register, also with a late launch | — |
| 0.5 | stock registers: IDECONFIG = 0, CS2 unconfigured | **there is no ATA**: the SD card is native SD on the flash media interface |
| 0.6 | card identified, reads fail | kernel started in the middle of a stock SD transfer (STOPCLOCK = 00) |
| 0.7 | FAT32 mounted (LBA 63) | wait for the card to be idle before taking over |
| 0.8 | long names OK | flash above 0x60000 measured blank, chip 1 MB |
| 0.9 | own SD reader = stock on 64 sectors | |
| 0.10 | own write rejected (CRC status) | bit count must be 4164 |
| 0.11–0.12 | own write stalls (-74), later reads fail | a cut write leaves the card in "receive data": added recovery |
| 0.13 | own write OK | 131 words: a zero start word before the data (`clr.l DATA1` in the stock) |
| 0.14 | direct boot OK | SD fully own, no stock code used |
| 0.15 | USB mode OK | USB = card handover to a bridge chip |
| 0.16–0.17 | pots mapped | mux needs settle time (3 ms per row) |
| 0.18 | stock UPDATE MODE from the menu | soft reset + power-keep mark + kboot mode-2 answer |
| 0.19–0.20 | LEDs OK | LED outputs enabled by GPIO1 bit 25 at the end of the stock boot |
| 0.21 | boot default inverted | no key = kernel, any key = stock |

General lessons: read the assembler, not only the decompiled C (Ghidra hid
the `clr.l` that made writes work); never take over hardware in the middle
of a stock transfer; prefer the stock's proven code (updater) for anything
that can brick the unit.

## 14. Open items

- Audio: codec (QSPI CS2), I²S, effects DSP — not started.
- GPIO_OUT bit 8 output: not identified.
- Exact tick frequency (≈1 ms assumed from the stock RTOS setup).
- Multi-block SD transfers (CMD18/CMD25) for speed.
- No RTC: file dates are fixed.
