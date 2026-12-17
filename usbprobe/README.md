# usbprobe

A probe firmware built on the kernel (`../drum_machine/kernel`). It does two jobs:
- It listens to the SD bus while the USB card-reader chip starts the card.
- It measures the chip so the emulator (`../emu`) can be tuned against it.

## Build and install

```
make image        # out/usbprobe.101 (kboot: no key = this firmware, F1+F4 = stock)
make host         # PC decoder + its synthetic test
```

## On the unit

1. At boot it runs the calibration (~3 s) and writes `/USBPROBE/EMUCAL.TXT`.
2. Connect the USB cable to the PC and press **PLAY**. It captures for 6 s with interrupts off, then takes the card back and writes:
   - `/USBPROBE/PROBEn.LOG`: pins, line activity, and the SD commands decoded on the unit.
   - `/USBPROBE/CAPn.BIN`: the raw capture (`sddec.h`).
   - `/USBPROBE/KLOGn.TXT`: the kernel log.

How the capture works:
- The SD pins become high-impedance inputs, and the stock USB ON sequence runs (GPIO1 bit 6 = 1, then 120 ms later bit 7 = 0).
- The loop samples CLK (GPIO15) and, on each rising edge, CMD (GPIO34), D0 (GPIO54), D1 (GPIO9) and D3 (GPIO56).
- It follows clocks up to ~1 MHz, which covers the ≤400 kHz start-up: command order, arguments and CID make the chip's fingerprint. Past that the clock aliases, and the listing stops after 24 bad CRCs.

What the log can show:
- **No clock edge at all:** a switch isolates the CPU from the card while the USB chip owns it.

On the PC: `host/sddump CAP1.BIN` lists every frame with the same decoder (`sddec.c`).

## Calibration (EMUCAL.TXT)

`bench.c` and `tools/genbench.py` hold ~50 micro-benchmarks, each in tenths of a cycle per operation:
- ALU, mul and div, branches, bsr and jsr
- EMAC, including mac with a load and the movclr latency
- SRAM and SDRAM loads and stores (strides, write buffer, movem)
- MBAR and MBAR2 accesses
- I-cache hits and misses, and code in SRAM

Each test is timed with TIMER0 with interrupts off, as the best of 3 runs minus the empty loop.

System figures, in µs:
- LCD frame time over polled QSPI, and `lcd_flush` with nothing changed
- `sd_read` of 1, 8 and 64 blocks, before and after the CPU tests
- TIMER0 against `cpu_us`, the audio clock against `cpu_us`, and the boot time

The same image runs in the emulator. `../emu/tools/chipcal.sh CHIP_EMUCAL.TXT` runs it there and compares the two files (`tools/calcmp.py`), marking every figure off by more than 5 %.

## The first results (`ref/`, the unit, 2026-12-14)

- **USB:** the SD bus is shared, with no switch. The bridge's start-up is listed in `ref/PROBE1.LOG`:
  - it begins 2.5 s after the hand-over, at ~143 kHz;
  - it runs CMD0, CMD8 and ACMD41 ×5 (arg 0x40FC0000), then CMD2, CMD3, CMD9, CMD7, CMD13, ACMD51, and CMD6 to high speed.
- **Calibration:** `ref/EMUCAL.TXT` tuned the emulator, taking its mean error from 44 % to 3.7 % (`../emu/README.md` "Calibration against the chip").
- **Capture 2 (`ref/CAP2.BIN`):** the same sequence at the same times. One ACMD41 frame fell between samples; the decoder now reports it as `A?` instead of naming the next CMD2 "ACMD2".
- **`ref/EMUCAL_k157.TXT`:** the chip with kernel 1.57.
  - A full LCD frame costs the CPU 193 µs; it took 1960 µs polled. The wire still takes 1947 µs, now in the background.
  - `lcd_flush` with nothing changed costs 107 µs: the buffers were across SDRAM lines, fixed since with `KBSS16`.
  - The DSP link by interrupt boots and loads modules (`KLOG2.TXT`).
- **`ref/EMUCAL_k157_a16.TXT`:** the buffers aligned. `lcd_flush` costs 54 µs with nothing changed and 118 µs for a full frame. `movem_sdram_mis` is 91.9 cycles against 36.3. Capture 3 (`ref/CAP3.BIN`) repeats the same init.
- **Memory and DMA tests (1.57):**
  - `libc_bad` and `mem*_1k_us`: the libc copies;
  - `movem_sdram_*` and `cp_sdram_*`: bursts by line;
  - `dma_*_us` and `cpu_rd/wr_us`: DMA against the CPU, longs against lines;
  - `cpu_sdram_dma_us`: the bus the CPU loses to a DMA;
  - `dmacopy_*`: the kernel's `dma_copy`, end to end.

  Interrupt-off timings use TIMER0, because `cpu_us()` misses a tick then. The figures go into `../OPTIMIZATIONS.md`.
- **Since kernel 1.57:** `lcd_frame_async_us`, `lcd_flush_full_us` and `lcd_frame_irqs` measure the interrupt-driven LCD (`../PORTING.md` rule 25). `lcd_raw_flush` is no longer timed.
