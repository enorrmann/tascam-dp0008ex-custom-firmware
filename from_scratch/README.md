# DP-008EX custom firmware (FreeRTOS + FatFs)

A new operating system for the TASCAM DP-008EX: FreeRTOS **V11.3.3** with a
custom MCF5249 port, FatFs **R0.16** (FAT32, long names) and drivers written
from scratch for the LCD, keys, jog wheel, pots, LEDs, POWER key, the SD card
(native SD on the MCF5249 flash media interface) and the USB card-reader
handover. It boots next to the untouched stock firmware.

The design, the hardware details and the development history are in
[ARCHITECTURE.md](ARCHITECTURE.md).

## Boot

| Keys held at power-on | Boots |
|---|---|
| none | **this kernel** |
| any key (e.g. **F1 + F4**) | stock TASCAM firmware |
| REPEAT + UN/REDO | stock UPDATE MODE |
| INPUT + REPEAT | stock INIT MODE (resets the stock settings) |
| REC2 + REC4 + REC6 | stock factory TEST MODE |

The stock firmware, including its updater, is complete: if the kernel ever
fails, hold F1 + F4 for TASCAM or REPEAT + UN/REDO for UPDATE MODE.

## Build

```
sudo apt install binutils-m68k-linux-gnu gcc-m68k-linux-gnu python3
cd from_scratch
make            # build/kernel.bin
make image      # out/DP008E22_kernel.101 = stock firmware + kboot + kernel
```

## Install

- From the kernel: **Modo USB** → copy the `.101` to `UTILITY` → eject →
  **SALIR** → **Modo update (TASCAM)** → choose the file.
- Or the stock way: copy the `.101` to `UTILITY` over USB, power on with
  REPEAT + UN/REDO, choose it, confirm.

## Using the kernel

Jog or `<<|` / `|>>` move, F1–F4 are the labels on the bottom row, HOME
returns to the menu, POWER held 1.5 s powers off. The menu (in Spanish):

| Item | What it does |
|---|---|
| Estado | uptime, heap, card, FAT, free space (F3) |
| Archivos SD | browse the FAT partition, view text files |
| Modo USB | give the card to the PC over USB, and take it back |
| Panel / teclas | key/jog/input test; a held key lights its LED |
| Potes | VOL / PAN / REVERB of each track and MASTER (F4: raw ids) |
| LEDs | switch each LED on / blink |
| Log | kernel log; F4 appends it to `\KERNEL.LOG` |
| Modo update (TASCAM) | restart into the stock UPDATE MODE |
| Reiniciar (TASCAM) | restart into the stock firmware |
| Apagar | power off |

The kernel only uses the FAT32 partition of the card. The stock raw song
area is never read or written, and SD writes are refused outside the FAT
volume.

## Status

Working on the unit (v0.21): direct boot, LCD, keys, jog, 25 pots, all panel LEDs,
POWER key and power latch, SD read/write with the own driver, FAT32 with long
names, USB mode, stock update/restart from the menu.
Not done: audio (codec, I²S, effects DSP).

## Layout

```
src/          kernel sources (see ARCHITECTURE.md §5)
port/         FreeRTOS port for the MCF5249
config/       FreeRTOSConfig.h, ffconf.h
include/      registers (mcf5249.h), wiring (board.h), kernel API, minimal libc
kboot/        fwkit patch: boot hook, launcher, kernel payload
tools/        kcheck.py, mkpayload.py
third_party/  FreeRTOS-Kernel V11.3.3 (MIT), FatFs R0.16 (ChaN license)
```
