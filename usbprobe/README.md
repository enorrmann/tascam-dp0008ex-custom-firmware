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

1. At boot it runs the calibration (~3 s) and writes `/USBPROBE/EMUCAL.TXT`. Then it measures the kernel's own
   costs (~7 s, the audio cut meanwhile) and writes `/RTBENCH.TXT` in the card's root ("Kernel costs" below).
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

## Kernel costs (RTBENCH.TXT)

`rtbench.c` measures what the kernel itself costs on the chip, and the same image gives the emulator's figures
(`../emu/tools/chipcal.sh RTBENCH.TXT` compares the two, as for EMUCAL.TXT). Every figure is in CPU cycles (140 a
microsecond) unless its unit says otherwise.

**The probe.** A loop in SRAM0 reads TIMER0 (16 cycles a count) and adds up every jump of 3 counts or more: time
something else took, less the loop's own pass. The loop touches no stack: its own cost is the same wherever its
task's stack is.
- It runs as a task at the top priority (the panel task suspended), with the interrupt mask raised for a window of
  250 ms. Only the levels above the mask come in: 7 DMA0, 6 the send / DMA1 / the input, 5 UART, 4 QSPI, 3 the
  tick, 2 DMAC.
- Two windows one level apart give that level's cost. Divided by its interrupts (the kernel's counters), it gives
  a cost per interrupt.
- An interrupt saves what it saves on the stack it comes on. So the probe runs twice: its stack in the SDRAM
  (the heap, where most tasks' are) and in SRAM1.
- (Kernel 2.0) The scheduler's tick does not preempt a task whose mask is raised, so the windows that time a switch
  or a wake-up run their probe at mask 0, at the lowest priority (`prb_lo`).
- While the mask is 3 or more the tick stops and the audio task starves: underruns, silence (`rt_underruns`).

**The figures.**
- **`rt_l6_old_*` / `rt_l6_new_*`:** a level-6 interrupt (the send, 11,025 a second; DMA1) with kernel 1.59's
  entry (its registers on the interrupted stack) or 1.60's (`ISR6_ENTRY`: onto SRAM1). The 1.59 entry is
  `send_isr_old` here, the same handler behind it; the vector is switched for the window. `_sd` / `_sr`: the
  interrupted stack in the SDRAM / SRAM1. `rt_l6_gain`: what 1.60 saves at the send's rate, % of the CPU.
- **`rt_in_*`:** the codec input's interrupt (~14,700 a second), the same four ways. The emulator has no PDIR1:
  0 there, so the chip's figure is the first.
- **`rt_tick_sd` / `rt_tick_sr`:** the tick (2.0: `rt_tick` with the jog, no timeout due), the interrupted stack in
  the SDRAM / SRAM1.
- **`rt_sw_*`:** a task switch, half a ping-pong round between two tasks by notification (give, take, the switch).
  - their stacks and TCBs in the SDRAM (`sd`, the heap) or SRAM1 (`sr`);
  - the I-cache warm, or emptied before each (`_cold`).
  - `rt_yld_self` / `_c`: a yield back to the same task (`TRAP #14`, the save, the dispatch, the load).
- **`rt_wake_*`:** a task woken by `vTaskDelay(1)` each tick (the wake-up in the tick, two switches, the call).
- **`rt_sched_pct` / `_sd`:** the scheduler's CPU at the kernel's periodic load, 1,000 ticks and 1,000 wake-ups a
  second, the tasks in SRAM / in the SDRAM.
- **`rt_crit*`:** `taskENTER_CRITICAL` + `taskEXIT_CRITICAL` (inline). `rt_lock_pair`: `vTaskSuspendAll` +
  `xTaskResumeAll`. `rt_api_pair`: `xTaskNotifyGive` to itself + `ulTaskNotifyTake(0)`, no switch.
- **`rt_rest_new` / `rt_rest_old`:** the CPU the kernel takes at rest, with either level-6 entry. The probe runs
  at the lowest priority, so everything else runs: audio, panel, tick, interrupts.
- **`rt_isr6_depth`:** the level-6 stack's deepest use, in bytes of its 160.
- **`rt_kstack_depth`** (2.0): the kernel's stack's deepest use (`rt_kstack`: the tick, the idle loop, the interrupts
  on them), in bytes of its 256. (1.61: `rt_isr_depth`, the tick's stack, of 512.)

**The unit and the emulator (kernel 1.60, 2026-12-18; `ref/RTBENCH_k160.TXT`, `ref/EMUCAL_k160.TXT`).** Cycles
unless marked.

| Figure | Unit | Emulator |
|---|---|---|
| Send interrupt, interrupted stack in the SDRAM: 1.59 entry → 1.60 | 600 → 336 | 604 → 329 |
| The same, interrupted stack in SRAM1 | 239 → 255 | 246 → 248 |
| `rt_l6_gain`, the send alone | 2.0 % of the CPU | 2.1 % |
| Input interrupt (14,715 a second), interrupted stack in the SDRAM: 1.59 → 1.60 | 761 → 377 | (no PDIR1) |
| The same, interrupted stack in SRAM1 | 306 → 307 | |
| Tick, on an SDRAM stack / on SRAM1 | 1,982 / 949 | 1,824 / 868 |
| Task switch, warm: SDRAM / SRAM1 stacks and TCBs | 1,633 / 609 | 1,641 / 615 |
| Task switch, I-cache emptied: SDRAM / SRAM1 | 3,017 / 1,875 | 2,172 / 1,245 |
| Critical section: the port's / cold / FROM_ISR pair / inline | 495 / 849 / 286 / 14 | 492 / 631 / 292 / 22 |
| Kernel at rest, 1.59 entry → 1.60 | 15.9 → 13.8 % | 14.7 → 12.6 % |
| `rt_isr6_depth` (the input on) | 56 B | 36 B (no input) |
| DMA0's interrupt and the DMA's bus share | 1,294 | 453 |

**Kernel 1.61 in the emulator** (`OPTIMIZATIONS.md`, "FreeRTOS made for this chip"), cycles:

| Figure | 1.60 | 1.61 |
|---|---|---|
| Tick, SDRAM stack | 1,824 | 314 |
| Tick, SRAM1 stack | 868 | 241 |
| Switch, warm, SDRAM | 1,641 | 1,082 |
| Switch, warm, SRAM1 | 615 | 266 |
| Switch, cold, SDRAM | 2,172 | 1,090 |
| Switch, cold, SRAM1 | 1,245 | 274 |
| Critical section | 492 | 14 |
| Kernel at rest | 12.6 % | 7.7 % |
| `rt_isr_depth` | — | 124 B |

**Kernel 2.0, our own scheduler** (`OPTIMIZATIONS.md`, "Our own scheduler"; from the unit, 2026-12-18,
`ref/RTBENCH_k20c.TXT` the C version and `ref/RTBENCH_k20.TXT` the assembly one; `ref/RTBENCH_k20_emu.TXT`), cycles:

| Figure | 2.0 in C, unit | 2.0 asm, unit | 2.0 asm, emulator |
|---|---|---|---|
| Tick, SDRAM / SRAM1 stack | 218 / 147 | 178 / 109 | 176 / 94 |
| Switch, SDRAM: warm / cold | 1,819 / 1,990 | 737 / 946 | 698 / 702 |
| Switch, SRAM1: warm / cold | 405 / 651 | 379 / 625 | 362 / 366 |
| Yield to itself: warm / cold | 660 / 1,179 | 259 / 778 | 246 / 254 |
| Woken each tick: SDRAM / SRAM1 | 2,512 / 1,294 | 934 / 707 | 844 / 637 |
| Scheduler's CPU: SRAM / SDRAM tasks | 1.07 / 1.94 % | 0.63 / 0.79 % | 0.58 / 0.72 % |
| Notify pair / lock pair | 445 / 305 | 237 / 131 | 244 / 129 |
| Critical section | 10 | 10 | 14 |
| Kernel at rest | 8.7 % | 8.5 % | 7.0 % |
| `rt_kstack_depth` | 100 B of 384 | 72 B of 256 | 72 B |

- **The C version showed where a switch went:** `sw_sd` − `sw_sr` ≈ 1,400 cycles, the 15 registers out and in on a
  stack in the SDRAM. The assembly version keeps the context in the TCB, and that gap fell to ~360.
- **The emulator matches the unit warm**, within 1-16 %.
- **Cold, ~520 cycles of a yield are the bench's own loop** refilled from the SDRAM: the same in both versions. The
  scheduler runs from SRAM.
- `rt_crit_cold` (3 cycles) is under the probe's resolution of 16 cycles: noise.

What these figures show:
- **The emulator matches the unit warm.** The warm figures agree within 3 %.
- **Cold, the emulator is short.** The I-cache misses cost the unit ~30 % more: a cold switch is 3,017 cycles on
  the unit against 2,172. The SDRAM's code fetch is the part the emulator underrates.
- **The emulator misses part of DMA0's cost.** The unit takes 1,294 cycles from the probe per DMA0 block, the
  emulator 453. Both DMA channels move their blocks then, and the probe reads TIMER0 over the same bus: the
  emulator lacks the DMA's share of it.
- **The input works on 1.60's stack.** 14,715 interrupts a second, no overruns, 56 of the 160 bytes used.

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
