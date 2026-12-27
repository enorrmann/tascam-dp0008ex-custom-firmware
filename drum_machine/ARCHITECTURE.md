# DP-008EX drum machine — architecture

This document covers what the drum machine adds to, or changes in, the
custom kernel from `from_scratch/`. The base kernel (boot through kboot,
FreeRTOS port (replaced by `kernel/rtos/` in kernel 2.0, §5.6), LCD, panel, SD, USB, image build) is described in
`from_scratch/ARCHITECTURE.md` and is not repeated here.

Every hardware fact below comes from the stock firmware `DP008E22.101`
(v1.01 b22), the MCF5249 user manual (`docs/MCF5249UM.txt`), or a
measurement on the unit. The source is named each time.

Contents

1. Memory map
2. Internal SRAM
3. Audio output path
4. Performance: measurements and decisions
5. Getting more out of the hardware: DMA, EMAC and the effects DSP
6. Leaving the kernel: audio state reset
7. Pending work
8. Application model: projects, kit, patterns (app 0.8, kernel 1.02)
9. Mistakes made, and how not to repeat them
10. Sound engine: modes, wavetable, filter, P-6 features (app 1.1–1.4)

---

## 1. Memory map

| Address | Size | Use while the drum machine runs |
|---|---|---|
| `0x00010000`–`0x005EFFFF` | ~5.9 MB | sample pool (`mempool.c`): the stock code and buffers, dead once the kernel runs |
| `0x00440000` | 4 B | power-keep mark `0x12345678`, written just before a soft reset (inside the pool; only written while leaving) |
| `0x00600000`–`0x00620A57` | ~130 KB | kernel image: vectors, header, `.text`, `.data`, then the load copy of `.sram` |
| `0x00620A58`–`0x00751680` | ~1.2 MB | `.bss` (the task heap, capture buffers, …) and the boot stack |
| `0x007FFFF0`–`0x007FFFF7` | 8 B | kernel → kboot request (`"UPDT"` / `"STCK"`, 2.4 `"LNCH"` + complement) |
| `0x007FFFF8`–`0x007FFFFF` | 8 B | (2.4) who started this kernel (`kernel.h BOOT_BY`): `"LDR1"` the launcher, `"BACK"` kboot after `"LNCH"`; read and cleared by `main` (`../launcher/README.md`) |
| `0x40000000` | | MBAR (SIM, timers, UART, QSPI, DMA) |
| `0x80000000` | | MBAR2 (GPIO, audio interface, ADC, flash media, PLL) |
| `0xA0000000`–`0xA0007FFF` | 32 KB | **SRAM0**: audio hot path (`.sram` section), see §2 |
| `0xA0008000`–`0xA000FFFF` | | nothing mapped |
| `0xA0010000`–`0xA001FFFF` | 64 KB | **SRAM1**: free (only the DMA can reach this bank), see §2 |
| `0xFFE00000` | | flash (read only) |

The SDRAM addresses above are from build 0.58 (`m68k-linux-gnu-size -A
build/dm.elf`) and move with the code. `build/dm.map` has the exact values.

## 2. Internal SRAM

The MCF5249 has 96 KB of on-chip SRAM in two banks. The flash loader maps
them at reset (`0xFFE00040`, flash image offsets `0x40`–`0x50`) and nothing
later changes them:

| Bank | RAMBAR (movec) | Value | Range | DMA |
|---|---|---|---|---|
| SRAM0 | RAMBAR0 (`$C04`) | `0xA0000021` | `0xA0000000`–`0xA0007FFF`, 32 KB | no (hardware limit) |
| SRAM1 | RAMBAR1 (`$C05`) | `0xA0010221` | `0xA0010000`–`0xA001FFFF`, 64 KB | yes: SPV (bit 9) = 1 |

Sizes and DMA access: MCF5249 UM §6.1 ("SRAM0 (32 KBytes) cannot be accessed
by the on-chip DMAs … SRAM1 (64 Kbytes) can be"), and Tables 6-1 and 6-2 for the
register fields. In both values, `0x21` means valid, with only CPU-space and
interrupt-acknowledge cycles masked. Code and data can therefore be fetched
from either bank.

SRAM answers in a single cycle. The SDRAM sits on a 16-bit bus, and the
5249 has an 8 KB **instruction** cache but **no data cache**, so every data
load and store to SDRAM is slow (see §4). The stock firmware keeps its audio
interrupt (`0xA0000400`) and its SD driver (`0xA001D530`) in SRAM for this
reason.

### 2.1 Current use

**SRAM0** holds the `.sram` output section (build 0.59: 23,472 B of 32,768;
**~9.1 KB free**):

| Object | Size | File |
|---|---|---|
| engine state `E` (voices, command queue, `mix[2*256]`) | ~9 KB | `app/core/engine.c` |
| output ring `ring[1024][2]` (`FILL` = 512 frames kept queued) | 8 KB | `kernel/src/audio.c` |
| audio task stack (`xTaskCreateStatic`, 768 words) | 3 KB | `kernel/src/audio.c` |
| audio interrupt entry + its 1 KB stack | ~1.2 KB | `kernel/src/audio_isr.S` |
| `audio_isr`, `fill`, `engine_render` (with `render_block`, `render_voice`, `mulq15`, `approach`, `softclip` inlined) | ~2.5 KB | `audio.c`, `engine.c` |
| ISR variables (`isr_next`, peaks, counters, `r_head`/`r_tail`) | < 0.2 KB | `audio.c` |

The audio task stack is in SRAM because every call, register spill and
local variable of the render path goes to the stack. While it was in SDRAM
(0.58), that stack traffic was most of the remaining render time. Static
allocation needs `configSUPPORT_STATIC_ALLOCATION` = 1 and
`vApplicationGetIdleTaskMemory` (in `audio.c`; the idle task stays in SDRAM).
The TCB of the audio task stays in SDRAM.

**SRAM1** is not used at run time. Only two transient accesses touch it:
- the flash loader writes a trace word at `0xA0017FFC` during boot;
- `hw_reboot_stock` sets SP = `0xA0018000` just before jumping to the flash.

It is the only bank the DMA can reach, so it is reserved for DMA audio
buffers (§5).

**Update (app 1.4.0, NOLOG build):** SRAM0 is at 28,272 B of 32,768
(engine code 8.4 KB + engine state 11.5 KB); ~4.4 KB free. SRAM1 now
holds the DMA audio buffers and the import buffer in `.sram1` (0xA0010000,
25 KB), and since 1.4.0 the **grain pool** `G[24][8]` (5,760 B, `engine.c`)
in `.sram1hi` (0xA0018000..0xA0019680). `.sram1hi` lies above the reset
stack, which is used only while leaving to the stock firmware; it is not
cleared by the loader, `engine_init` clears the pool. 1.4.0 is the first
build that uses it at run time (untested on the unit).

**Update (kernel, 2026-12):** the rest of SRAM1 is in use too
(PORTING.md rule 19):
- `.sram1m` covers `0xA0017000`..`0xA0017FEF`: 4 KB, NOLOAD, `SRAM1M_BSS`.
  It sits under the reset stack, which is used only while leaving to the
  stock firmware.
- `.sram1x` covers `0xA001D000`..`0xA001FFFF`: 12 KB, loaded after
  `.sram` and copied by `_start`, `SRAM1_CODE` / `SRAM1_DATA`. That is
  where the stock SD driver lives, which this firmware does not use
  since v0.14.

The drum machine's engine code (`DM_FAST1_CODE`, 11 KB) runs from
`.sram1x`. That leaves SRAM0 for the engine state.

### 2.2 How code and data get there

- `kernel/kernel.ld`: output section `.sram` at VMA `0xA0000000`, LMA right
  after `.data`, so it is part of the kernel image (`_sram_load`,
  `_sram_start`, `_sram_end`). It collects `.sram.text*` and `.sram.data*`.
  `ASSERT(_sram_end <= 0xA0008000)` stops the build if SRAM0 overflows.
  `.bss` is placed explicitly at `_image_end`, so it does not overlap the
  load copy.
- `kernel/src/start.S`: `_start` copies `_sram_load` → `_sram_start..end`
  before clearing `.bss`. Zero-initialised objects in `.sram` are copied
  from the image as zero bytes, so they are not cleared separately.
- Macros:
  - kernel (`board.h`): `SRAM_CODE`, `SRAM_DATA`;
  - portable core (`app/core/dm.h`): `DM_FAST_CODE`, `DM_FAST_DATA`. They
    expand to nothing on the PC (`__mcoldfire__` not defined), so
    `make host` is unaffected.
- `SRAM_DATA` / `DM_FAST_DATA` include `aligned(4)`. The m68k ABI aligns
  `int32_t` to 2 bytes only, and in 0.58's first build `ring` landed at
  `0xA0000C5E`, so every long-word access would have taken two bus cycles.
- A `static` function marked for SRAM may be inlined into its caller. The
  code then lives wherever the caller lives. That is fine for the render
  path, because the callers are in SRAM too. `peak()` in `audio.c` is
  `always_inline` so it can never end up out of line in SDRAM.
- Calls from SRAM to SDRAM code (for example `cpu_us`, `seq_process`,
  `apply_cmds`) are plain absolute `jsr` and work as is. Keep per-sample work
  out of them.

## 3. Audio output path

Verified on the unit in rounds 13–18 (kernel 0.44–0.49):

```
 main CPU                                   effects DSP (2nd ColdFire)
 IIS1 TX  (PDOR2, master) ───────────────▶ codec DAC   (audible output)
 IIS1 RX  (PDIR1)        ◀─────────────── codec ADC
 IIS2 TX  (PDOR1)        ───────────────▶ DSP IIS3 RX
 IIS3 RX  (PDIR3)        ◀─────────────── DSP IIS2 TX
```

- Output mute: GPIO_OUT bit 7, 1 = muted. The flash loader leaves it at 1
  (`GPIO_OUT = 0x380`, `FUN_ffe01300`). The stock firmware clears it
  (`FUN_0000d6cc(0)` at `0x9cb6`), and so does `audio_init`.
- DSP reset: GPIO_OUT bit 5, 0 = held in reset (`FUN_0000d2dc`). The
  loader's `0x380` holds the DSP in reset.
- Our own DSP program (`dsp/dsp_own.S`, loaded as part 0) only routes audio
  in hardware and toggles a heartbeat. It does no processing.
- Interrupt: IIS1 TX-FIFO-empty (INTERRUPTEN bit 4), level 7, vector 68,
  about 11,025 per second (4 frames each). The FIFO leaves one sample period
  to refill (UM §17.4.6.4), so the entry code writes frames that were prepared
  on the previous interrupt first, then calls `audio_isr` to read the inputs
  and prepare the next four.
- Data format: 20-bit samples in bits 29..10 of the FIFO word (`<< 6` from
  the engine's 24-bit mix).
- `audio_task` (priority 6, every 1 ms tick) keeps `FILL` frames
  queued in `ring` in `CHUNK` = 64-frame pieces. It calls the engine render
  callback, or the test tone.

## 4. Performance: measurements and decisions

**Kernel 0.57** (log `AUDIO.LOG`, `bench` and `render 64fr` lines):

| Measurement | Value |
|---|---|
| 1 M-iteration register loop (`subq`/`bne`), audio interrupt off | 23.3 ms (core clock normal) |
| same loop, audio interrupt on | 43.8 ms → **the interrupt took ~47 % of the CPU**, about 5,000 cycles each |
| engine render, 64 frames, no voices | 1,058 µs out of 1,451 µs of real time (73 %) |
| engine render, 64 frames, one voice | ~2,100 µs → slower than real time |

The symptoms followed from these numbers:
- the output ring ran dry, with 40–52 zero frames every ~110 (seen in
  `CAPTURE.BIN`) and about 1,480 underruns per pad hit;
- the UI was laggy, because the priority-6 audio task took all the CPU that
  was left.

The cause is data access to SDRAM (§2): the core clock is fine and the code
is in the instruction cache.

**Kernel 0.58**: the interrupt entry and its stack, `audio_isr`, the ring,
`fill`, and the whole engine render path with its state moved to SRAM0.

| Measurement (0.58) | Value |
|---|---|
| 1 M-iteration register loop, audio interrupt off | 23.4 ms |
| same loop, audio interrupt on | 25.5 ms → **the interrupt now takes ~8 % of the CPU** (was ~47 %), about 500 cycles each |
| engine render, 64 frames, no voices | ~465 µs (was 1,058) |
| engine render, 64 frames, BD 505 pad hits | max 810 µs (was ~2,100) |
| underruns after boot | none |

Verified on the unit: samples play clean and the UI is responsive.
One voice still added ~350 µs per 64-frame block (1,451 µs of real time),
so only 3–4 voices would fit. The disassembly showed why: each frame made
four calls (`mulq15`, `softclip`) and the render path's locals and spills
went to the audio task's stack, which was still in SDRAM.

**Kernel 0.59**: audio task stack in SRAM0, `mulq15` / `approach` /
`softclip` forced inline (`DM_INLINE`), so the per-frame loops make no
calls, and the ring halved to 1024 frames to make room.

| Measurement (0.59) | Value |
|---|---|
| audio interrupt | ~8 % of the CPU (unchanged) |
| engine render, 64 frames, no voices | ~157 µs (was 465) |
| engine render, 64 frames, many pads held / retriggered | plateau ~1,256 µs mean, 1,451 µs max (= real time) |
| underruns | none |

The plateau is most likely the polyphony limit (`DM_DEF_POLY` = 16 voices).
That puts one voice at about 70 µs per 64 frames (~150 cycles per voice
per frame). With 16 voices the render takes ~87 % of real time, plus ~8 %
for the interrupt: no margin left for the UI or for effects.

Rules for the audio path from now on:
- no per-sample access to SDRAM except for reading sample data;
- per-sample state, buffers and the stack of the code that touches them
  live in SRAM;
- no function calls inside per-frame loops (check with
  `m68k-linux-gnu-objdump -d build/dm.elf --start-address=0xa0000000`);
- measure (`cpu_us`, the bench) before and after any change to the audio
  path.

## 5. Getting more out of the hardware: DMA, EMAC and the effects DSP

### 5.0 Clocks — read (manuals), consistent with measurements

Main CPU, PLLCR `0x12DBCC71` (set by the flash loader, `FUN_ffe01454`), decoded
with MCF5249 UM Table 4-2: CLSEL 1, CPUDIV 2, CRSEL 1 (Fin = Fxtal / 2),
AUDIOSEL 1, VCODIV 444, PLLDIV 7, VCOOUT 0, PLL on.
Fvco = Fin × (444 + 2) / (7 + 2).
With the limits of UM Table 4-3 (Fvco 200–400 MHz, Fcpu ≤ 140 MHz on the
BGA package), only an **11.2896 MHz crystal** fits (16.9344 MHz would give
Fvco 420 MHz):

| | Value |
|---|---|
| crystal | 11.2896 MHz (= 256 × 44.1 kHz) |
| Fvco | 279.7 MHz |
| **CPU** | **139.87 MHz** |
| bus | 69.9 MHz (CPU / 2; matches the ≈70 MHz from the TIMER1 set-up) |

Consistent with the 0.57 bench: 1 M `subq`/`bne` iterations took 23.37 ms,
so ~3.3 cycles per iteration at 139.87 MHz. A 64-frame block at 44.1 kHz
(1,451 µs) is ~203,000 CPU cycles: ~3,170 cycles per stereo frame, shared by
all voices, the interrupt and the UI.


Findings from the manuals and the stock firmware (2026-11-26). They are
research, not implemented yet. Each item says whether it was **verified**
on the unit, **read** in a manual or the stock code, or **inferred**.

### 5.0.0 The panel's rows are read after a real settling time (kernel 1.56)

**What was seen.** Under SLOOP the parameters on faders and knobs (ENV
AMT, ATTACK, DECAY, CUT…) changed with nobody touching them. The same unit
with JT-4000 was fine.

**Why.** The panel task scans one row of the key matrix and the analog mux
every `ROW_DWELL` passes of 1 ms (`vTaskDelayUntil`). When the task runs
late, `vTaskDelayUntil` catches up with passes back to back. Under SLOOP
the task runs late: its UI suspends the scheduler around the sequencer's
edits (`fm1_irq_off` = `vTaskSuspendAll`) and the CPU is busy. In that
case a row was read microseconds after the mux switched, and the ADC still
held the previous pot. The value jumped to another pot's position. The
application ("jump" mode, `ctl.c`) took the jump for a move and set the
mapped parameter.

**Fix.** A row is read only once `ROW_SETTLE_US` (1.5 ms) of real time
(`cpu_us`) has passed since the switch; otherwise the read waits for the
next pass. `panel_adc_late()` counts the reads put off.

**Measured.** In SLOOP's CPU log (`late`) about 5 reads a second are put
off, stopped or playing. With the fix nothing moves on its own.

**Rule.** Hardware that needs a settling time is timed in real time, never
in scheduler passes: a pass can come right after the previous one.

### 5.0.1 Profiling clock and the audio profile (kernel 1.56)

- `prof_t()` (kernel.h): TIMER0 free running at bus / 8 = 8.75 MHz,
  started in `hw_early_init`. One bus read; an interval is
  `(uint16_t)(prof_t() - t0)`, up to 7.4 ms.
- `audio_prof()` (audio.h), in DM_TEST and DM_RTSTATS builds: the audio
  task's loop, the application's render + post, the half-rate stage, the
  bodies of the three audio interrupts and their count, in prof_t counts.
- `cpu_us()` converts the tick timer's count with a multiply and a shift
  instead of a divide (exact for the 279 counts of the period).
- First reading (SLOOP CPU log): the audio task's own work `k` 6.6 %, of
  which the half-band stage `hb` 6.2 %; the audio interrupts 1.2 %
  (11.7k a second); the panel task 5.5 %.
- The half-band now runs on the EMAC (`dsplib/halfband.h`,
  `hb_up_emac`): both channels at once, MAC.W on the halves of the packed
  history, 32 MACs a frame. It gave its C model's words on the unit and is
  used with no fallback (`make CHECK=1`: `hb_check` at boot, a mismatch
  stops the app; OPTIMIZATIONS.md §2c). The packed history also halves its SRAM.
  `tools/halfband/check.sh` checks it word for word against 1.55.
- The panel task runs every 2 ms (`PANEL_MS`; it was 1 ms). The jog's
  quadrature moved to the tick interrupt (`vApplicationTickHook`,
  `scan_jog`, still 1 ms). A row is still held 2 ms and read after
  `ROW_SETTLE_US`. Key repeat, the slow debounce and the LED blink count
  in ms.
- The half-band's coefficients are immediates (they were read from the
  SDRAM at each tap). `AUDIO_HALF_ONLY` keeps the full-rate path
  (`fill_full`) out of SRAM0 for a port that runs only at 22.05 kHz.

### 5.1 DMA on the main CPU (MCF5249)

The MCF5249 has 4 DMA channels (UM ch. 14). Request sources (DMAROUTE,
MBAR2 + `0x188`, one byte per channel, UM Tables 14-7 to 14-12) — read:

| Channel | Hardware request sources |
|---|---|
| DMA0, DMA1 | `0x80` audio source 1, `0x81` audio source 2 |
| DMA3 | `0x80` UART1 (the link to the effects DSP) |
| any | software start (DCR START bit) |

Audio FIFOs and DMA (UM §17.5) — read:
- Only **PDOR3** (output, MBAR2 + `0x74`) and **PDIR2** (input) can be served
  by DMA. Each holds 16-bit left + 16-bit right in one long word
  (Table 17-28). The other FIFOs need more than one long word per sample.
- DMAConfig (MBAR2 + `0x9F`): bit 0 / bit 1 select, for DMA0req / DMA1req,
  "PDIR2 full" (0) or "PDOR3 FIFO empty" (1).
- The DMA can read SDRAM and **SRAM1** (`0xA0010000`, SPV = 1), but not SRAM0.

Routing (UM Tables 17-7 and 17-25) — read:
- Any IIS transmitter's `TXSOURCE` can be PDOR1/2/3 or the received data of
  IIS1/3/4 (hardware pass-through, no CPU). Example: IIS1 TX (codec DAC) =
  `0 011` PDOR3, or `0 101` IIS3 RcvData (what the DSP sends back).
- PDIR2's source (DataInControl bits 13,5:3) can be any receiver, including
  `0 101` iis3RcvData (the DSP's output).

What DMA would remove: the TX-empty interrupt (11,025 per second, ~8 % of
the CPU in 0.59). It would be replaced by one DMA-done interrupt per buffer.
For example, a ping-pong pair of 256 frames in SRAM1 gives ~172 interrupts
per second. Rockbox plays audio on the iRiver H1x0 (also an MCF5249) through
DMA to PDOR3 — read. The cost:
- output is 16-bit instead of 20-bit (the samples are 16-bit already);
- PDOR1 and PDOR2 are no longer written, so only one stereo stream leaves
  the CPU.

Other DMA uses:
- **UART1 → DSP on DMA3**: commands and bulk data (for example sample data
  or DSP code) to the DSP without the CPU.
- **Memory-to-memory** (software start): copying data from SDRAM to SRAM1
  in bursts. It might help the voice loop by moving sample data into SRAM1
  ahead of time, but resampling makes the read-ahead variable. Not
  evaluated.

### 5.2 EMAC on the main CPU and the voice loop (kernel 0.60)

The MCF5249 core has an **EMAC** (UM §3.2.2): 4 accumulators of 48 bits.
`mac.w`/`mac.l` issue in 1 cycle, against up to 4 for `muls.l`
(UM Table 3-13). GCC never emits MAC instructions. Semantics come from the
**ColdFire Family Programmer's Reference Manual, Rev. 3** (`docs/CFPRM.pdf`,
`.txt`): MACSR fields in Table 1-5 (S/U = 0 is signed), data alignment in
Figures 1-10 and 1-11, MOVE to ACC / MOVCLR pseudocode in chapter 6.

The voice loop (`app/core/engine.c` `render_voice`) since 0.60:
- The voice is rendered in sub-blocks of 16 frames. Envelope and gate
  advance once per sub-block, and the gain ramps linearly across it.
  Attack and fade stay exact. Decay and release apply the one-pole step
  once with k·m. The gate is still sample-exact, because the sub-block is
  cut at the note-off.
- The common case (forward, all frames read inside the sample and before
  the loop end) goes to `mix_span_mono` / `mix_span_stereo`
  (`app/core/mixspan.h`). Reverse, the last frames and loop wraps use
  `span_generic` with the same arithmetic.
- Per frame: `s = a + ((b − a)·f >> 15)` with f = Q15 fraction,
  `out = s · (g >> 16) >> 7`, gains in Q31 (Q15 << 16). There is no
  64-bit arithmetic: (b − a)·f < 2³¹.
- Both neighbouring samples are read with one long-word access. A
  misaligned one costs 2 word accesses (UM Table 3-9).

Implementations (`app/core/mixspan_cf.S`, in SRAM0):

| Version | How | Verified |
|---|---|---|
| `mix_span_*_c` | C reference (also the PC build) | host tests (`make host`) |
| `mix_span_*_mul` | `muls.l`, integer core only | **bit-identical** to C in 200,000 random and edge cases under `qemu-m68k -cpu cfv4e` (`make -C host cf`) |
| `mix_span_*_emac` | signed **integer** mode (MACSR = 0), only 16×16 products (`msac.w`/`mac.w`), which the accumulator holds exactly; MOVCLR returns ACC[31:0] | **qemu cannot verify it**: its EMAC model does not follow the CFPRM. With MACSR = 0 it zero-extends word operands; with S/U = 1 the interpolation is right but the products are doubled. Checked on the chip instead (below). |

Fractional mode was dropped: the manuals do not say whether a fractional
32×32 product is shifted left by one, and qemu (no shift) is not a
reference.

The EMAC version is in use, with no check and no fallback: on the unit it
gave 0 mismatches (below). `make CHECK=1` builds run `mixspan_check()` and
`mixspan_check_unity()` at boot (`app/ui/mixspan_sel.c`, 2,000 cases each
against the C reference); a mismatch stops the app (`check mixspan emac: n
bad`). MACSR is restored on
return (`muls` does not depend on MACSR). The context switch saves MACSR,
ACC0–3, ACCEXT01/23 and MASK (32 bytes per task, `EMAC_SAVE` /
`EMAC_RESTORE` in `portasm.S`; new tasks start with them zeroed): the
freeze / resample render in the UI task uses the same loops, and before
this an audio-task preemption could corrupt its accumulators.

**Measured on the unit (0.61, 2026-11-26):**

| | Value |
|---|---|
| boot check, EMAC vs C (20,000 cases) | **0 mismatches**, so the EMAC loop is used |
| boot check, MULS.L vs C | 0 mismatches |
| 400 spans × 16 frames (mono/stereo alternating, samples in SDRAM) | EMAC 8,448 µs, MULS.L 9,369 µs (EMAC ~10 % faster) |
| render, 64 frames, no voices | 58 µs |
| render, 64 frames, 16 stereo voices (8 s 24-bit loop, retriggered) | mean 1,070 µs, max 1,237 µs of 1,451 µs; no underruns |
| same test on 0.59 | mean ~1,300 µs, max 1,452–1,598 µs; 456 underruns |

That is ~63 µs per stereo voice per 64 frames: ~1 µs (~140 CPU cycles)
per voice-frame. EMAC and MULS.L differ by only ~10 %, so the arithmetic is
no longer the bottleneck. Most of the time goes to reading the sample data
from SDRAM: two long-word reads per stereo frame on the 16-bit bus with no
data cache. Next candidates: move sample data into SRAM1 ahead of the voice
loop (DMA bursts), and check the SDRAM controller timing set by the loader.

**EMAC filters** (`kernel/dsplib/fltemac.h`, `fltemac_cf.S`, `kernel/src/dsplib_init.c`; in `app/` until kernel 1.52):
the ladder (ladder / acid / warm), the SVF (lpf / bpf / hpf / peak /
scream) and the filtered voice's output into the mix run in signed
**fractional** mode (MACSR = 0x20, truncating, no saturation; the
caller's MACSR is restored). One `mac.l` (1 cycle issue) replaces each
`muls.l` (4 cycles) plus the shifts and fraction carries of the integer
loops, and the four ladder feedback terms are folded into one accumulator
(`u = x·ax + s1·c1 + … + s4·c4`, all Q31). States run 16× finer than the
integer filters (ladder sample × 4096, SVF × 1024), so no fraction carry is
needed. The SVF adds +2 after each `<<2` integrator product: without it
the floor's mean bias gave a DC offset ~1/g at low cutoffs. The noise
floor is a xorshift32. `fltemac.c` holds the C model (64-bit accumulator in
32-bit arithmetic, since there is no `__muldi3`). The PC build uses the
model; on the unit the assembly is used, with no fallback (the integer
loops are gone). A `make CHECK=1` build checks it against the model bit for
bit at boot (`check fltemac probe` must be 0: 0.5 × 0.5 reads 0x20000000;
`check flt_ladder|flt_mix|flt_svf: n`), a mismatch stops the app.

Against a float reference (same input, 35 SVF and 21 ladder settings,
loud and −36 dB halves), with the old integer loops as the baseline:
- Ladder: same output as the integer loop (levels within 2.5 %;
  differences ≥ 38 dB down except in self-oscillation, where the phase
  differs).
- SVF: mean SNR 71 dB, against 61 dB for the integer loop. Scream at high
  resonance now follows the ideal filter (57–66 dB, was 6–30 dB). The old
  loop damped its self-oscillation to ~0.6×, so scream at full Reso rings
  ~1.6× louder now.

A temporary system menu bench measured % CPU per mono voice, integer vs
EMAC, for lpf / scream / ladder / acid: filter + output into the mix on 64
frames, the best of 20 runs. It ran in the audio task (from `cpu_guard`
after the render was timed), so the stack was in SRAM as in a real
render, with its buffers in SRAM1. It was removed after these
measurements.

First version (run in the UI task: its stack and the buffers were in
SDRAM, no data cache), measured on the unit on 2026-12-09:

| filter | int | EMAC |
|---|---|---|
| lpf | 18.9 % | 13.4 % |
| scream | 19.6 % | 14.3 % |
| ladder | 31.1 % | 19.6 % |
| acid | 31.9 % | 18.2 % |

About 13 % of each row was the bench's own SDRAM traffic, the same for
all four.

In the audio task (SRAM stack and buffers), measured on the unit on
2026-12-09; boot check `ok L0 S0 M0`:

| filter | int | EMAC | gain |
|---|---|---|---|
| lpf | 6.6 % | 3.1 % | 2.1× |
| scream | 7.3 % | 3.9 % | 1.9× |
| ladder | 11.5 % | 5.9 % | 1.9× |
| acid | 11.5 % | 5.4 % | 2.1× |

1 % is ~27 cycles per frame, so the EMAC ladder costs ~160 cycles per
frame, filter and output into the mix together (estimate was ~110). 16
ladder voices needed 184 % of the CPU for the filters alone with the
integer code (the hang), and ~94 % with EMAC. With the voice loop
(~4 % per voice) that is ~9–10 ladder voices before the CPU guard cuts
(was ~6).

Writing new EMAC loops: `kernel/dsplib/emac.inc` (the instructions as
macros) and `kernel/tools/emacsim/` (a model of the CFPRM EMAC for qemu,
whose own EMAC is wrong; checked against this section's chip results:
`selftest.sh`). The rules every port follows: `../PORTING.md`.

Note: the Debian `m68k-linux-gnu` libgcc is built for 68020 (its
`__muldi3` uses the 64-bit `mulu.l`). It cannot run on ColdFire, so
ColdFire code here must not use 64-bit multiplies.

### 5.3 The effects DSP

**What it is — read + inferred.** It is booted by the MCF5253 boot ROM
protocol: boot records with sync byte `0x55`, command/size byte, 4-byte
address and 4-byte count, over I2C in slave mode (MCF5253RM §19.2.3 and
§19.2.5.2). `FUN_0000efd0` sends exactly that. So it is an MCF5253-family
ColdFire V2 (118.5 MHz as configured, §5.0 and below), EMAC, **128 KB of zero-wait SRAM** for code and
data, its own DMA and audio interface (MCF5253RM §1.5). The board has no
external memory for it, so everything it does lives in those 128 KB.

**Memory map (stock resident loader, `plaintext/EX_sections/sec_00708400.bin`,
sent to DSP `0x10018400`) — read:**
- `RAMBAR1 = 0x00710221` → SRAM1 at `0x710000`–`0x71FFFF`;
- VBR = `0x700000`, SP = `0x710000`, then a jump to `0x708478` → SRAM0 at
  `0x700000`–`0x70FFFF`;
- **PLLCR = `0x1242A045`** (waits for lock), so the DSP clock is set before
  any program part runs, including our own `dsp_own.S`. Decoded with
  MCF5253RM Table 4-2: CLSEL 1, CPUDIV 2, CRSEL 0 (Fin = CRIN), VCXODIV 42,
  PLLDIV 4, VCXOOUT 1 (Fvcxo), PLL on. Fvcxo = Fin × 2 × 42 / 4 = 21 × CRIN.
  Of the standard audio crystals, only **11.2896 MHz** meets the limits of
  Table 4-5 (Fvcxo 200–400 MHz, Fin/PLLDIV 2–8 MHz, Fcpu ≤ 140 MHz):
  Fvcxo = 237.1 MHz, **DSP CPU = 118.5 MHz**. Read in the 5249 format
  instead, the same value would give Fvco = 82.8 MHz, below the 5249's
  200 MHz minimum (UM Table 4-3). That confirms the 5253 register layout.
- Program parts arrive over UART1 (part 0 must be `0x20D8` bytes, entry
  `0x708C38`). A larger own program can be loaded by making part 0 a
  second-stage loader. Options: UART1 (divider 6: 69.9 MHz / (32 × 6) ≈
  364 kbaud ≈ 36 KB/s; can be fed by DMA3), or over the IIS link (§5.4).

**Links to the main CPU — verified in rounds 13–18:**

```
 main IIS2 TX (PDOR1)  ──▶ DSP IIS3 RX        one stereo pair, 44.1 kHz
 DSP IIS2 TX           ──▶ main IIS3 RX (PDIR3)   one stereo pair, 44.1 kHz
 main IIS1 TX (PDOR2)  ──▶ codec DAC          (the DSP's IIS1 TX does NOT reach the DAC)
 codec ADC             ──▶ main IIS1 RX and DSP IIS1 RX
 UART1                 ◀─▶ DSP (commands, program parts), GPIO edges for acks
```

So there are 2 audio channels each way. The DSP has no access to the
sample memory (SDRAM).

### 5.4 What the DSP can take over

1. **Effects (best fit).** This is the stock design: PDOR1 = effects send,
   PDIR3 = effects return, mixed by the main CPU (`0xA0000400`). The DSP
   runs reverb / delay / compressor / EQ on the send from its own SRAM.
   128 KB minus code gives about 1 s of mono 16-bit delay line, enough for
   a room/plate reverb and a short delay. It costs the main CPU nothing but
   the send mix. Limit: 2 channels, so one stereo send bus (or two mono
   sends: e.g. reverb L+R summed + delay).
2. **Master bus processing with zero per-sample work on the main CPU.**
   - The main CPU renders blocks and **DMA0** writes them to PDOR3.
   - Main IIS2 TX = PDOR3 sends the mix to the DSP (DSP IIS3).
   - The DSP processes it (compressor, EQ, reverb on the whole mix) and
     sends it back on its IIS2.
   - Main IIS1 TX `TXSOURCE` = IIS3 RcvData passes it to the codec DAC in
     hardware.

   The main CPU then has no audio interrupt at all, only DMA-done.
   Limit: 16-bit, and the DSP sees the final stereo mix only (no separate
   send). If the DSP stops, the output is silent, so this needs a fallback
   (switch IIS1 TX back to PDOR3).
3. **More voices on the DSP (weak fit).** The DSP would need the sample
   data in its own 128 KB, about 1 s of mono 16-bit audio in total, for
   example a few short one-shots such as hi-hats. Its result would have to
   come back on the only return pair, competing with effects. Only worth it
   for a fixed small kit. Not recommended as the main path to more voices.

### 5.5 Recommended order

1. **EMAC voice loop on the main CPU** (0.60, §5.2). Measure with the
   `render 64fr` log and the `mixspan` boot lines.
2. **DMA output via PDOR3** (ping-pong buffers in SRAM1). Removes the
   ~8 % interrupt. Verify first that the 16-bit output sounds right.
3. **DSP:** a second-stage loader, then an effect
   (reverb) on a send through the stock topology (option 1).
4. Option 2 (DSP in the main path) only if master processing is wanted.

### 5.6 Effects on the DSP: send / return (kernel 1.44, app 1.6.0)

Not measured on the unit yet: the numbers below are design values and
host-test results, to be checked with the log (`/CPU.LOG`, `fx` and `snd`
columns, see `app/ui/cpulog.c`).

**Signal path.**

```
 engine: voice x "FX send" (per kit sample, post vol/pan, x master) -> send bus
 send bus -> send_ring (SRAM1hi, 2048 fr) -IRQ-> PDOR1 -> main IIS2 TX -> DSP IIS3 RX
 DSP runtime: PDIR2 -> module (44100/div Hz) -> PDOR3 -> DSP IIS2 TX
 main IIS3 RX -> PDIR2 -DMA1-> in_blk[] -> x Return -> added to the output blocks
```

- PDOR1 has no DMA (UM 17.5), so the send is written by the "IIS2 TX FIFO
  empty" interrupt (secondary interrupt 3, INTBASE 64 -> vector 67, level
  6: FreeRTOS critical sections mask only up to 4), 4 frames per interrupt,
  ~11,025 a second. Format: 16-bit sample in bits 29..14 (Table 17-26).
  It starts once 512 frames are queued, so the send leaves at about the
  same time as the dry output (both are rendered 512 frames ahead).
- The return blocks are taken one per output block, 2 blocks behind DMA1.
  The wet latency is measured at boot with an impulse (DSP in
  pass-through): `lat` in the log, ~20 ms expected. Effects with a time
  parameter flagged `FXF_TIMECOMP` (delay "Time") get it subtracted.
- Guard: more than 400 send interrupts in one DMA0 block turns the send
  interrupt off (`st` in the `snd` column).
- **The level-6 interrupts run on their own stack in SRAM1 (1.60).** These are
  the send (11,025 a second), the input (up to 14,700, §5.7) and DMA1.
  - **Before:** an interrupt starts on the stack of the task it interrupts.
    Those stacks are in the SDRAM (FreeRTOS's heap, the idle task's), and each
    of these handlers saved and restored 8 to 13 longs there. On the emulator
    (PADLOOP, 44.1 kHz) that cost ~1.5 % of the CPU in the send alone.
  - **Now:** `ISR6_ENTRY` (audio.c) saves the task's SP in the stack's top word
    and moves to `isr6_stk` (160 B, `.sram1hi`; `.sram1m` with
    `AUDIO_AUX_SRAM1M`). It saves d0-d1/a0-a1 there and calls the handler,
    which is now a plain C function (`send_irq`, `input_irq`, `dma_in_irq`).
  - **What stays in the SDRAM:** the CPU's own 8-byte frame. The V2 core has
    one A7.
  - **Nesting:** level 6 never interrupts level 6. DMA0's interrupt (level 7,
    32 B) can come on top. The worst case uses 84 B (16 scratch registers +
    4 return + 32 for the input's handler + 32 for DMA0).
  - **Checks:** a magic word at the bottom; the audio task checks it every
    pass (`panic("isr6 stack")`). A fault in a handler still gets a readable
    report, because `exc_default` (start.S) moves to the reset stack (8 KB,
    unused once the scheduler runs) before `panic_exception`. A fault at boot
    is already on that stack and stays there.
- **The scheduler, cut down and in the SRAM left free (1.61).** FreeRTOS
  made for this chip: critical sections inline, the tick on its own stack
  with 4 registers saved, the EMAC by `movem`, the ready priorities as a
  bitmap, `configASSERT` as a trap. Replaced by our own in 2.0 (next item);
  `OPTIMIZATIONS.md` keeps its figures.
- **Our own scheduler, `rt` (kernel 2.0, `kernel/rtos/`).** FreeRTOS's API
  by name (`FreeRTOS.h`, `task.h`, `queue.h`, `semphr.h` map it onto
  `rtos.h`), so the ports build unchanged. What it is:
  - **Tasks are bits.** Up to 16 (`RT_TASKS`); a task's priority is its
    bit, bit 0 the top. `rt_bit_for` keeps the order of the FreeRTOS
    priorities (0-7): two home bits each, 7 at the top, and a task that
    finds them taken gets the nearest free bit that keeps the order. `rt_ready`, `rt_sleep` and each semaphore's or queue's
    `waiters` are bitmaps; the top task is `x & -x`, its TCB through
    `rt_tcb[]` and a de Bruijn hash (`tcb_of`: `mulu.w`, no FF1 on the V2).
    No time slicing: a task runs until it blocks or a higher one is ready.
  - **The tick** (TIMER1, level 3, `rt_tick`): onto `rt_kstack` (256 B, SRAM
    when room), 4 registers saved, the tick count, the jog's quadrature
    (`panel_jog_st` / `panel_jog_cnt`, panel.c), and `rt_until`, the ticks
    to the next timeout. Only when that reaches 0 does it look at the
    sleeping tasks. A switch it calls for is made at once, unless the tick
    interrupted a handler (the frame's IPL not 0): then the next tick looks
    again. A task that runs with the mask raised is not preempted by it.
  - **No idle task:** with nothing ready the CPU loops in `rt_idle` on
    `rt_kstack`; the tick leaves it when a task wakes.
  - **Contexts in the TCB** (136 B: `RT_CTX` d0-d7/a0-a6, `RT_EMAC`): a
    stack keeps only the exception frame. The SDRAM costs ~18 cycles a long
    written and ~24 read, and 15 registers on a stack in it were ~1,400
    cycles of a switch on the unit. `rt_tpool` (4 TCBs, SRAM when room)
    serves the tasks created with their stack on the heap; the kernel's
    tasks have static TCBs.
  - **Yield** (`TRAP #14`): d2-d7/a2-a6 saved, the scratch registers are the
    caller's. The tick's switch saves all 15.
  - **The EMAC lazily:** its registers change hands only when a task that
    uses it follows another one that did (`rt_mac`, the owner). A task
    created with `RT_NOMAC` in its priority never touches it (the panel);
    `tools/kcheck.py` checks that no EMAC instruction can be reached from
    the panel task or the handlers that come on any task.
  - **Masks:** the calls run at IPL 4 (the tick is 3), the caller's SR kept
    in a register. `taskENTER_CRITICAL` is that `move.w`; `vTaskSuspendAll`
    is `rt_lock++` (inline): the tick then neither switches nor needs a mask.
  - **Mutexes** inherit priority by proxy: a task waiting for one keeps its
    ready bit, and the dispatch (`rt_pick`) runs the owner in its place.
  - **Where the code is:** `rt_cf.S` holds what runs every tick, every
    switch and every frequent call, in three sections (`rt_core`: the tick,
    the jog, the wake-ups; `rt_switch`: the switch, the EMAC, delay-until;
    `rt_api`: notifications, delay, the semaphores' fast paths, resume-all);
    `rt.c` the rest (creation, queues, waits with timeouts, statistics);
    `heap.c` the heap (first fit, 16-byte blocks). 3.9 KB of code in all.
  - **Into the SRAM the port leaves** (`kernel/tools/rtsram.py`, the ports'
    link): the link runs once as it is, then the scheduler's variables, the
    periodic tasks' TCBs, `rt_core`, `rt_switch`, the kernel's stack, the
    pool, the vector table's copy (VBR at 0xA0000000, `start.S`), `rt_api`,
    the panel's stack and the rest go, in that order, to the first SRAM area
    with room (code only to the loaded ones); what does not fit stays in the
    SDRAM. `build/*.elf.rtsram.txt` lists it. NOLOAD areas get the moved
    data zeroed by `_start` (`_rtz_*`). `kernel_vbr` (board.h) is the live
    vector table for the `vbr[n] =` writes.
  - **Logs:** `DM_NOLOG` builds compile `klog` away (no call, no argument).
    `DM_TEST` / `DM_RTSTATS` builds add each task's run time
    (`uxTaskGetSystemState`) and the stacks' fill.

**Measured on the unit (1.44, reverb).** Runtime loads in 118 ms, reverb
in 64 ms; wet latency 755 frames (17 ms); status reports over the UART
arrive (the DSP -> main UART direction works). DSP load 71 % at 44.1 kHz
(longest frame 17-21 us of 22.7), 43 % at 22.05 kHz, 24 % at 11.025 kHz;
no DSP input overruns. Main CPU: the 1 M-loop bench went from 23.2 to
24.3 ms with DMA + send interrupt. Problem found: ~40 late send
interrupts a second (IIS2 TX underrun, `x`), each losing 4 frames, so the
send drifted ~156 frames/s behind until the ring overflowed. Cause
(likely): FreeRTOS's context switch ran at SR 0x2700, masking level 6.
1.45: the switch and `cpu_us` mask only up to level 5, and the DMA0
interrupt puts the send's read position back on the dry output's frame
whenever they are more than 12 frames apart (`sr` in the `snd` column).

**Measured with revdly (1.48).** 22.05 kHz: DSP load 48–53 %, longest
frame 21–25 us (the frame that runs both cores; absorbed by the FIFO
slack), 11.025 kHz: 31–34 %; no DSP overruns / underruns; send: 0 late
interrupts, 0 drops (the 1.45 fix holds); wet latency 785 frames.

**Fast RAM clean-up (1.49).** Release build by default (`make LOG=1` for
the logs). Out of SRAM0: the -Os copies of the SD read / write loops (the
-O2 ones are the default and stay), the access bench loop, the mixspan
boot-check buffer, the import resampler's `rs_taps` (non-real-time, runs
from the I-cache); the render timing in `fill` is compiled only with
logs. SRAM0 31,632 -> 30,452 B (2.3 KB free).

**Builds (1.50).** `make` = release: no logs, no tests, no measurements.
`make LOG=1` adds the logs (klog, /KERNEL.LOG, /AUDIO.LOG, the Log
screen). `make TEST=1` (DM_TEST) adds everything that tests or measures:
the test screens (audio test + capture, SD speed / write tests, pots,
keys, SD DMA probe, DSP probe), /CPU.LOG, the timing in the audio, SD,
stream, LCD and UI paths (`TEST_US()` is 0 otherwise), FreeRTOS run-time
stats, the boot benches and the mixspan check, the Status screen's load
figures, and the DSP runtime's load measurement and status reports
(FX_STATS; the runtime is built into build/dsp/ per variant). Measuring
needs `make clean; make TEST=1 LOG=1 image`. Release 1.50: SRAM0 30,240
B, .bss -105 KB (capture buffers), DSP runtime 2.9 KB.

**Delay pitch and crush (1.51, fxapi 4: 20 parameters).** In every delay
type (delay and revdly), on what goes into the line, so each repeat gets
it once more: Pitch -12..+12 semitones per repeat (two taps on a 2048-
sample line, 1024-sample window, read at 2^(n/12), triangular crossfade;
a 440 Hz sine comes out at 225 / 584 / 871 Hz for -12 / +5 / +12 on the
host), Bits 16 (off) .. 2 and Decim 1 (off) .. 16 (sample-and-hold). The
shifter lines take 8 KB (smaller pool first). The module slot is now
10 KB (revdly 7.4 KB + bss).

**Creative set (1.52, app 2.0.0, fxapi 5: 32 parameters, FXF_SYNC,
FXH_INSERT; slot 14 KB).** Checked on the host (dsp/fx code built
natively), not yet on the unit:
- delay (and revdly D.*): Sync (note values from the tracker's BPM, the
  main CPU sets Time, `dspfx_synced`), Scale (the Pitch steps walk a
  major / minor / pentatonic / minor pent / whole-tone scale, or octaves /
  fifths: 440 Hz -> 494, 554, 587, 659, 740, 880 in major), Tilt (each
  repeat darker / thinner), type reverse (blocks of Time backwards, two
  crossfaded heads, pitch kept), Freeze, Duck, Chorus;
- reverb (and revdly R.*): types spring and reverse (swell, cut), Shimmer
  (tail an octave up fed back, band-limited 300 Hz..5 kHz, capped near
  Size 100 and on spring so it always decays), Gate (80s gated reverb),
  Mod (slow chorus on the tail);
- granular (send A): 8 grains from a 32768-sample buffer, size / density /
  spread / pitch / random pitch (semis, oct+5th, octaves) / reverse /
  width / freeze / feedback;
- resonator (send A): up to four tuned combs (chord on root / octave),
  periods from a 44.1 kHz table (A3 = 220.5 Hz at every rate);
- tapestop (FXH_INSERT: the engine sends the whole mix and mutes the dry
  output; send mode 4): Stop brakes to a halt over Brake ms, off spins up
  over Start ms and crossfades back to the live mix.
Shared: `ps.h` (pitch shifter), `fxlib.h` `udiv` (no divide instruction:
the Makefile check now matches objdump's `divul` / `remul`; before 1.52 it
never matched).

**By blocks (kernel 1.58; on the unit with the 1.59 link, 2026-12-16).** The
runtime ran the module a frame at a time. Now it works on blocks of
`FX_BLOCK` = 48 link frames (24 at 22.05 kHz): the link goes to and from two
rings, the UART's bytes to a third, and the loop processes a block while the
next one comes in. Wet latency: + 96 frames
(2.2 ms), in what `dspfx_boot` measures and `FXF_TIMECOMP` takes off.
- `FXH_BLOCK` modules get the whole block and call `host->io()` between
  their stages; the others are called a frame at a time as before (+1 to 2
  points of load).
- **The link is an interrupt (1.59).** "PDIR2 full" (secondary interrupt 1,
  INTBASE 64 -> vector 65, level 6, `link_isr`) stores each frame that comes
  in and writes the output frame of that slot to PDOR3 at once. On the unit
  the DSP's TX FIFO does not take a frame written late: the 1.58 runtime,
  polling between the module's stages (up to ~25 us after the frame came),
  lost ~2,800 frames a second whenever a module ran (`tu` in ECHOFIELD's
  CPU.LOG; the fritura on the echo and reverb return), none in pass-through.
  More slack written ahead (3 or 5 frames), spacing the reads 2 us apart
  and looks every 23 us did not help. The 1.56 runtime (a frame a pass)
  wrote right after each read and was clean. The emulator does not
  reproduce the loss (`dspbench -S` models the FIFO by samples).
- Before it lowers the mask, `rt_main` silences what the DSP's resident
  loader left on (IMR all masked, INTPRI 0, INTERRUPTEN / INTERRUPTEN3 /
  GPIO_INT_EN 0, the UARTs' UIMR 0) and points the spurious vectors (24,
  SPURVEC) at an `rte`; vectors 2..255 go to `exc_catch`. The first 1.59
  image did not, and the runtime never answered (`dspfx runtime NO`): the
  kernel's `hw_early_init` rule (v0.41) holds on the DSP too.
- `host->io()` now drains the UARTs only: no stretch of code over
  `FX_IO_CYCLES` (2700) without it, `set_param()` included.
- Commands run between blocks. Before, a burst of parameters (a preset
  change) made the runtime miss UART bytes and audio frames: echofx 12
  bytes and 3 frames, sloopfx's Freeze 53 frames (`dspbench`); both 0 now.
- echofx by stages on the EMAC, the same words as before: 63.5 % of the DSP
  -> 35.6 % at 22.05 kHz, runtime included (`emu/out/dspbench`; OPTIMIZATIONS.md §2d).
- `make CHECK=1`: the runtime checks the DSP's own EMAC at boot and the
  main CPU panics on a mismatch (`check dsp emac: n bad`; 999 = no answer).
  `check dsp emac: 0` on `dp8` (1.58 and 1.59).

**DSP side (`dsp/fx/`).** `rt.c` (runtime, under 8 KB at 0x70B000, its rings at 0x70D000, sent to
dsp_own's loader) takes PDIR2 by interrupt, polls both UARTs, runs the module by blocks
and (FX_STATS builds) sends a status report about once a second, a byte every third block (one a block lost
bytes in the main CPU's polled UART1 receiver: nearly every report failed its sum). Modules are C files linked at `FX_SLOT` (0x700400,
8 KB) with a `struct fx_module` header (`fxapi.h`: name, up to 8
parameters with range / default / unit, `init`, `set_param`,
`process`). Memory for delay lines comes from `host->alloc`: pool A
0x70E000..0x720000 (72 KB, SRAM0 and SRAM1 are contiguous) and pool B
0x703C00..0x708000 (17 KB; the module slot grew to 10 KB in 1.51, 14 KB in 1.52). A block's scratch, `host->work`
(1.58, fxapi 6), is the 1 KB at 0x708000..0x708400 below the loaders. The rate divider (1..4) is the runtime's:
input averaged over `div` frames, output interpolated back, so a module
only sees `fs` and gets the same room / delay time in less memory.

| module | 44.1 kHz | 22.05 kHz | 11.025 kHz |
|---|---|---|---|
| reverb (Freeverb layout, 8 combs + 4 allpasses per side, pre-delay) | 68.5 KB | 34 KB | 17 KB |
| delay (stereo / ping-pong / mono, damped feedback), longest time | 0.42 s | 0.83 s | 1.67 s |

**Why loadable modules and not one parametric engine.** The scarce
resource is memory for delay lines, not code (a module is 1–2 KB and
loads in ~0.1 s at 36 KB/s). A single "delay-line network" engine would
cover reverb, delay, chorus and flanger only, would run every stage
whether used or not, and needs to grow into an interpreter for anything
else (compressor, bit crusher, filters, pitch). Each module still covers
variants through its parameters (delay: stereo / ping-pong / mono).

**Boot** (`dspfx_boot`): runtime sent; impulse must come back in
pass-through (latency) and must NOT come back after `FXM_MUTE` (proves
the runtime runs and hears commands: dsp_own would pass it through);
then reverb loaded, return 100. The UART is the DSP link from then on, so
klog's copy to it stays off. The DSP probe (system test menu) needs
dsp_own's loader and no longer works once the runtime runs.

**UI.** "FX send" per kit sample: sample settings, AMP page, or the
REVERB knob of track n (sample n of the bank, like fader / PAN). The
REVERB key (or MENU -> Project -> "FX (DSP)") opens the FX screen: effect, rate,
return and the module's parameters. Each effect keeps its own values
when switching; `project.ini` saves `fx`, `fx_rate`, `fx_return` and
`fx_<module>_p<n>` for every effect used.

**Types (1.46, fxapi 2).** A parameter with unit `FXU_LIST` names its
values in a `"a|b|c"` string in the image (`fx_param.list`, a DSP
address; the main CPU reads it from the blob). Reverb Type room / hall /
plate / ambience / chamber: the lines are allocated for hall and the
other types use a part of each (length scale, feedback range, damping,
allpass gain per type), switched live; feedback products are truncated
towards zero so tails decay to silence (rounding left a limit cycle).
**Both at once (1.48, fxapi 3: 16 parameters, `hflags`, `min_div`,
`host->avail`).** Module "revdly" = the reverb and delay cores
(`rev_core.h`, `dly_core.h`, also used by "reverb" and "delay"). Each kit
sample has two sends, "Rev send" (REVERB knob) and "Dly send"; the
REVERB knob drives, per sample (`rev_knob` RK_*, kit key `rev_knob =
dly|both|cut`, default reverb), Rev send, Dly send, both or the filter
cutoff: ASSIGN cycles the sample of the last REVERB knob moved and shows
"REV n -> ..." briefly (an overlay drawn by `lcd_flush`,
`lcd_set_overlay`; "(off)" = cutoff with the filter off; frozen samples ignore the knob on
cutoff, "(frz)"); sample
settings mark the target "K"; the
engine's send bus follows the loaded module's `hflags`: reverb = stereo x
Rev send, delay = stereo x Dly send, revdly = L mono x Rev send, R mono x
Dly send (the reverb is mono in anyway; the delay's "stereo" type gets
mono there). Route parallel (outputs summed) or serial (the delay also
feeds the reverb). `min_div` 2: 22.05 / 11.025 kHz only (the main CPU
raises the rate before loading it). The runtime's `alloc` now fills the
small pool B first, so the reverb's lines go there and the delay takes
the rest of pool A in one block (`avail`): 22.05 kHz reverb 34 KB +
delay 0.71 s stereo; 11.025 kHz reverb 17 KB + delay 1.67 s.
Project keys `fx_<module>_p<n>`, n up to 15.

Reverb "LPF" (1.47, index 6): a fixed one-pole low-pass (6 dB/oct, no
resonance) on the reverb's input, 500 Hz .. 20 kHz (20 kHz = off); the
coefficient 1 - e^(-2 pi f / fs) is computed on the DSP without a divide
(`lp1_coef`, fxlib.h, within 0.05 % of the exact value).
Delay Type stereo / ping-pong / mono / tape (wow +-3 ms, soft
saturation, darker) / multitap (1/4 L, 1/2 R, 1 both) / slapback (one
repeat, Time / 4, at most 120 ms).

### 5.7 The codec's input: INPUT A / B and the built-in mics (kernel 1.59)

Not checked on the unit yet: written from the stock firmware and the
manual, to be confirmed with the first image (ECHOFIELD's REC from the
input, its meter on the SAMPLE page).

**Path.**

```
 codec ADC -> main IIS1 RX -> PDIR1 -IRQ-> ain_ring (SDRAM, 2048 fr) -audio task-> [hb_down_emac at 22.05 kHz] -> app fn
```

- PDIR1 already listens to `iis1RcvData` (DataInControl 2:0 = 100, the
  stock value); nobody read it before 1.59 (it ran over all the time).
  It has no DMA (UM 17.5; DMA1 is busy with the DSP return on PDIR2), so
  its "full" interrupt reads it: secondary interrupt 0 (vector 64),
  level 6, full = 3 frames of 6 (DataInControl 7:6 = 10). The interrupt
  (assembly since 2.3, OPTIMIZATIONS.md 2i) reads 3 frames; with 3 more
  there it comes again: ~14,700 interrupts a second, and 3 frames (68 us) of slack for whatever delays
  it (the send interrupt has one). Overruns (`PDIR1UNOV`, InterruptStat
  bit 12) are counted in `audio_input_over`; the hardware keeps L and R
  in step (UM 17.4.4).
- Format: Table 17-26, the 20-bit sample in bits 29:10 with `~s s` above;
  the ring keeps 16 bits packed `L:R` (`(w << 1) >> 16`), as PDIR2 / the
  DAC words.
- The audio task (each pass, before the render) hands the new frames to the
  application's function, `audio_input_start(fn, ctx)`, up to 64 at a
  time, 24-bit scale, at `audio_rate()`. Not in step with the render
  (the render runs up to 512 frames ahead of real time, the input is real
  time). Before the render (2026-12-17): an application that mixes the
  input into its output (ECHOFIELD's "in to fx") reads it a fixed lag
  behind, at least the render's lead plus the block it renders (~5
  blocks, 14.5 ms); drained after the render, each pass's 2 ms came on
  top, and a late pass left the render without its frames. At 22.05 kHz through `hb_down_emac` (`dsplib/halfband.h`, the
  output's half-band read the other way, 31 taps, Q15: flat to 8.6 kHz,
  -6 dB at 11 kHz, the aliases under -55 dB above 13.5 kHz; MAC.W on the
  packed halves, the C model `hb_down_c` and `tools/halfband/check.sh`
  word for word; `BOOTCHECK("half-band down")` in CHECK=1 builds).
- Costs: SRAM0 ~170 B (the interrupt, `in_w`, its counter); the ring,
  the decimator's history and buffers ~9 KB in SDRAM. CPU only while an
  application listens.

**The input mode** (`audio_input_source(mode_a, mode_b)`): the input is
a stereo pair (the two built-in mics, or the jacks A / B), A = left,
B = right, each channel with its own gain (its knob, and its own mode
here). The stock INPUT SETTING per channel (`FUN_0000db10(ch, mode)`,
strings at `0x7245c`):

| Mode | stock text | GPIO_OUT 14 (A) / 17 (B) | codec 0x4F / 0x50 |
|---|---|---|---|
| `AUDIO_IN_MIC_LOW` | Internal MIC / Low | 1 (built-in mic) | 0x0C |
| `AUDIO_IN_MIC_HIGH` | Internal MIC / High | 1 | 0x16 |
| `AUDIO_IN_LINE_LOW` | Ext.Input,LINE / Low | 0 (the jack) | 0x0C |
| `AUDIO_IN_LINE_MID` | Ext. Input / Mid | 0 | 0x16 |
| `AUDIO_IN_LINE_HIGH` | Ext. Input / High | 0 | 0x20 |

Every mode also writes 0x57 = 0x11 (`FUN_0000d8a8(ch, 1)`) and 0x5A = 0
(`FUN_0000d9bc(ch, 0)`), as the stock does. On the jacks the hardware
comes first: a two-position LINE / MIC switch (the preamp's level) and
the gain knobs A / B; the codec's gain of the mode comes after them. The pins are set as GPIO outputs (FUNCTION /
ENABLE bits 14, 17: as the stock firmware leaves them, `AUDSTATE.TXT`).

**The codec.** On QSPI CS2 (`QSPI_CODEC`, kernel.h): the stock set-up
`FUN_0000d35c` (QMR 0xa012: 8 bit, mode 0, baud 18; QDLYR 0x1500; command
0xdb00: CONT, CS2 low), a queue `FUN_0000d4c0` of bytes: the register
(0x40..0x5A, 0x7D), then one or more values (the register increments).
The kernel keeps no shadow and writes only the input's registers: the
rest is the stock set-up, which `app_entry` runs before kboot
(`FUN_0000e5e4`, `FUN_0000e150`). It matches the stock firmware's
running state register for register (`AUDSTATE.TXT`, shadow at
0x219a88), so the ADC is powered (0x4A = 3) when the kernel starts.
`FUN_0000dfe8` is the codec's power-down (volumes and 0x4A to 0, then
0x49 / 0x48), TI's Table 4: the stock calls it before every power off. Until
2026-12-25 the kernel never did; now `hw_power_off` does (`audio_codec_off`, interrupts masked, ~0.8 s for VCOM), so
every port gets it once rebuilt.

**The codec's registers** are those of TI's PCM3793A / 94A (SLAS529A); the stock set-up (FUN_0000e5e4, FUN_0000e150) is its
Table 3. The kernel uses the codec as it finds it, as every port that sounds right does. Its SPI side is write only.

On the unit, 2026-12-23 (LOOPER, the first port with the input always open):

- Some boots gave exact zeros at the input for the whole session, and noise over an output that was digital silence; others
  did not. **Likely cause, not proven: the power cut with the codec up.** By the images' times, the first boot of each image
  (after an update, whose power off is the stock's) had the input good, and the three after a power off of the kernel's had it
  dead (`CPU.LOG`, 2026-12-23 / 25). The user also reports boots without any sound that a restart cures: same chip, not in a log yet.
- Its registers written again on top, without taking it down, made things worse: both rails for seconds (at every boot, two of
  two, `mic high`), and once deaf afterwards (peak 7 at `mic high`, 200-500 in a good boot) and taken for cured, as any bit
  counted as life.
- `audio_input_watch` (called by `sys_get_event`) takes 1 s of exact zeros for a codec that does not work: first `codec_probe`
  (below), then `codec_cycle` takes it down (Table 4), resets it and sets it up (Table 3), 1.2 s muted, then `audio_input_dead` = 3. The first
  0.5 s after a cycle does not count. A codec that is deaf but not at zero is **not** detected: read `pk` in the CPU log.
- 2026-12-25, the first boot of the image with the stock-like power off (after an update, so a stock power off before it):
  input good for 11 s, then **the collapse**: both ADCs past full scale for ~0.4 s, then the same waveform on both channels
  (the jack at high gain and the mic at its own, within 0.5 %), decaying over 4 s, then deaf (the mic 30 dB under its floor).
  No write to the codec then (the emulator, same settings: only the boot's four). So the power off is not the whole story.
  `audio_input_watch` now takes it (`collapse_watch`: in 300 ms, 40 twins and 6 frames at both rails, from a piece's last
  frame in `input_drain`): the output muted at once (250 ms after it began, on that recording), the codec cycled when it
  ends, 4 times a boot at most. Diagnostics in the CPU log: `col tw ra`, `fe` (PDIR1 words out of frame), `rs` (PDIR1
  L / R resyncs). Whether a cycle cures the deaf state is not known yet.
- 2026-12-25 b, two more boots (the image with the cycle): deaf from the first sample after the boot's writes; and good for
  0.55 s after them, then the rails for 5.5 s, the cycle, deaf. So the cycle does not cure it. What the recordings say: both
  ADCs go to full scale within 1-2 samples at the same instant (also a jack and a mic), flip between the rails and decay
  with the codec's own 4 Hz high-pass; deaf is real noise, sigma 1.7 LSB whatever the gain (good: 100-250). Ruled out, each
  measured: the monitor's feedback, the DSP's return in the input (|r| <= 0.04), a shifted sample format, RAM overlap, the
  GPIO lines (phantom, USB, LED OE, mic switches: as the stock's), the tuner (software after the kernel's raw input).
  Suspected then: the shared QSPI (the LCD's run ~1 us after a codec frame, the codec's clock at 510 ns under TI's 531 ns
  minimum). **Refuted the same day** by the image with the changes below (two boots, both bad) and by git: the commit of
  12-17 (kernel 1.59, ECHOFIELD's input working) already had the LCD's interrupt engine, the same input interrupt, the
  same `audio_input_source`. What that image's log and recording say:
  - boot 1: the first slam to the rails 0.24 s after the input opened, **before any write of ours** (the stock's state:
    jacks, 0 dB); more at 0.37 (the mic switches' step), 0.65, 1.11, 1.34 s; `codec_probe` twice (every ADC register
    written again): deaf after it. Boot 2: no slam, no answer to the mic switches, deaf (sigma 1.1 -> 2 with +20 dB: the
    gain's writes do arrive, a blip at each).
  - every bad boot is the same story: alive, a slam on both channels at once, dead until the power off; nothing written
    to the codec (registers one by one, reset, down and up) ever brought it back. So it is **not the registers' content
    and not LOOPER's writes**: what dies is ahead of the ADC's gain amplifier or inside the codec's analog side.
  Control, the same day: the 12-17 ECHOFIELD image (`ref/images/`, kernel 1.59, the one whose input worked) on the same
  unit: a loud noise at power on, which it never made (10 s in the log: jacks, input peaks 81 / 69, the application's
  own output at 18 -> 8 of 32,768 while the noise was heard). The same binary, another behaviour: **not a regression in
  what changed since 12-17**. The same image again on USB power instead of batteries: no noise at power on, and the input
  deaf for 150 s in every mode (peaks 2-6; 10-49 for a moment at each change of mode, so the switches and gains act).
  So the slams go with the supply and the deafness does not. Over the day the time alive before the slam only went down
  (1300 s, 11 s, 2 s, 0.5 s, 0.2 s, never). Last control: the original firmware (`DP008E22.101`): **no input works
  there either, its meters do not move.** So it is the unit, not our code: the ADC and its gain amplifier answer (noise,
  gain blips), the DAC plays, and no signal reaches them from either channel or source: what is common to all of that is
  ahead of the codec's gain amplifier (the input preamps or their supply). Whether anything of ours stressed it is not
  known: nothing we write goes there (codec registers within the data sheet, the two mic switches), and the first dead
  boot (12-23) was an image with the three ordinary input writes only. Not ruled out: a state that survives the soft
  power off (to try: batteries out and no USB for some minutes).
  Changed: `bus_quiet` before and after a codec frame, baud 36, a register a frame (the gains were one frame of three bytes,
  the register after them 0x51). And the codec is asked instead of guessed: `codec_probe` (after 1 s of zeros, after a
  collapse, or `audio_input_probe`) writes the ADC's registers again one at a time, then turns the mic switches over and
  back, the level after each in `audio_probe_row` (LOOPER: `! codec probe whyN stepN: pk avg` in the CPU log; its log
  builds also set the input up a part at a time at power on, `! input step N`, with the recorder running, and take the
  PHANTOM key for a probe). The step that brings the level back names the register; none: the cause is not in them.
- **2026-12-26 (kernel 2.4), the watch no longer holds anybody.** It runs inside `sys_get_event`, in the UI's task. LOOPER on the
  unit, a WAV being made into a loop: at 119 s the input slammed to the rails; the output was muted and `codec_probe` kept the
  UI 3 s (no CPU.LOG line at 120-122 s, `app` 1.3 %, the idle loop 32 %: the CPU was free). The probe's step 4 (0x5A and the
  gains written again) brought the rails back (peaks 32768 from that step on), so a second collapse and 3 s more. Now a
  collapse only gates the input (`in_gate`: the application gets zeros until 0.5 s after the last twin), the output plays on
  and the codec is not written; zeros get the registers again (< 1 ms), then `codec_cycle` a step a call; `codec_probe`
  runs only when asked for. LOOPER's emulator scenes `collapse` (a loop playing through it) and `codec` check that the UI's
  line of every second is there.
- `IN_PACK` took PDIR1's bits 30:15 instead of 29:14: the input was 6 dB low in every port (a take clipped flat at 16,384).
- `AUDIO_SPY` (LOOPER's LOG=1 builds, `looper/ui/spy.c`): the input's words, the output blocks and the DSP's return to a WAV on the
  card, to tell a noise of the core or the DSP from one made after them.
- Emulator: `codec 51=30` in a `-i` script, or `EMU_CODEC`.

## 6. Leaving the kernel: audio state reset

A jump to the flash (`hw_reboot_stock`, used by "Modo update" and
"Reiniciar (TASCAM)") is not a hardware reset, so MBAR2 keeps its state.
From kernel 0.31 to 0.54 the stock firmware then hung, because it found the
IIS links running with INTERRUPTEN bit 4 set and the DSP running our
program. Since 0.55, before jumping, `hw_reboot_stock`:

- sets the mute bit (GPIO_OUT bit 7 = 1);
- holds the DSP in reset (bit 5 = 0) for a short pulse;
- clears INTERRUPTEN, INTERRUPTEN3 and GPIO_INT_EN;
- sets IIS1–4 CONFIG to their reset value `0x0FC8` (UM §17);
- clears the audio status flags (MBAR2 + `0x98`) and GPIO_INT_STAT;
- resets and disables UART1 (the link to the DSP).

Verified on the unit with 0.56: update mode works again.

## 7. Pending work

Collected 2026-11-26. Nothing in this section is implemented yet unless it
says so. Numbers marked *to measure* must be measured on the unit before
they are used for sizing.

### 7.1 Performance (see §5)

| # | Item | Expected gain | Notes |
|---|---|---|---|
| P1 | Check the SDRAM controller set-up left by the flash loader (timing, page mode) against MCF5249 UM ch. 8 | everything that touches SDRAM | **Checked (2026-12-15), nothing to gain:** the loader writes DACR0 = 0xA264 and DCR = 0x8244, so continuous page mode is already on, with the CAS setting this bus needs. |
| P2 | Sample data into SRAM1 by DMA ahead of the voice loop | most of the ~140 cycles per voice-frame (0.61 measurement) | The DMA reaches SRAM1 only. The read-ahead per voice depends on pitch (step). |
| P3 | Audio output by DMA through PDOR3 | the ~8 % of the TX-empty interrupt | 16-bit output; PDOR1 (send to the DSP) no longer fed (§5.1). |
| P4 | DSP second-stage loader | programs larger than the 0x20D8-byte part 0 | UART1 at ~36 KB/s, can be fed by DMA3 (§5.3). |
| P5 | Effects on a send in the DSP (reverb, delay, compressor) | effects at almost no main-CPU cost | Stock topology: PDOR1 send, PDIR3 return (§5.4, option 1). |
| P6 | Master-bus processing in the DSP | no per-sample interrupt at all on the main CPU | Needs P3; IIS1 TX = IIS3 RcvData (§5.4, option 2). |
| P7 | Voices on the DSP | low | Samples would have to fit in its 128 KB (§5.4, option 3). |

Suggested order: P1, P2, P3, then P4 and P5.

### 7.2 Sample memory: RAM or stream, chosen by the user

Today (`app/core/smplib.c`): a file whose int16 data is ≤ `SMP_PRELOAD_MAX`
(3 MB) is loaded whole. A larger one keeps only its first `SMP_HEAD_FRAMES`
(65,536 frames, ~1.5 s), and **nothing streams the rest yet**: the voice
stops at the end of the head. The SD stream service exists
(`kernel/src/stream.c`: a task, rings, open/close requests), but the engine
does not use it.

To do:
- A per-slot choice **RAM / stream / auto**, stored in the kit file.
  "auto" keeps the current rule (whole if ≤ 3 MB). "RAM" fails with a
  message when it does not fit. "stream" always streams.
- Streamed playback in the engine: a streamed voice reads the head from
  memory, then continues from its stream ring. One stream per track, so a
  retrigger restarts it. Polyphony on a streamed track is 1, plus the fade
  of the previous voice played from the head.
- The kit shows per slot whether it is in RAM or streamed and how much
  memory it uses.

### 7.3 Streaming all 8 tracks in stereo, with memory reserved for it

Requirement: 8 stereo tracks streaming at the same time must always work,
so the memory they need is **reserved at boot**. RAM samples get only the
rest of the pool and cannot take it.

Bandwidth from the card:

| Source format | Per track | 8 tracks |
|---|---|---|
| 16-bit stereo 44.1 kHz | 176.4 KB/s | 1.41 MB/s |
| 24-bit stereo 44.1 kHz | 264.6 KB/s | 2.12 MB/s |

**Measured (0.61, user's card, MENU → "Prueba velocidad SD", 8 KB
reads): 592 KB/s, worst 8 KB read 16 ms.** That is too slow even for 8 mono
16-bit tracks (706 KB/s).

Where it goes (MCF5253RM §13.5, our `sdhost.c`):
- SD clock: `set_clock(2)` → high and low periods of CLOCKCOUNT + 1 = 3 bus
  clocks each (Table 13-9) → 69.9 MHz / 6 = **11.65 MHz**, 4-bit bus →
  ~5.8 MB/s raw.
- 8 KB in ~13.8 ms = 0.86 ms per 512-byte block, of which the data itself
  is ~88 µs. The rest (~770 µs per block) is the per-block command and
  card access latency: the driver reads every block with its own CMD17.
- The manual gives the multi-block sequence (§13.5.7.2, CMD18 with
  BLOCKCOUNT data packets, then a stop command). One command and one
  access latency per read instead of per block is the main fix. It is
  still an open item in `from_scratch` ARCHITECTURE §14.
- Clock: CLOCKCOUNT = 1 would give 17.5 MHz, still within the 25 MHz of
  default-speed SD. A later step.
- No DMA for the flash media interface: not in the 5249 manual, and the
  1.0x probe of every undocumented DMAROUTE value confirmed it (§7.3.1).
  The CPU moves every word through the data registers, so the per-word
  loops must be cheap.

Targets: 706 KB/s (8 mono 16-bit), 1,411 KB/s (8 stereo 16-bit),
2,117 KB/s (8 stereo 24-bit).

**Speed test 0.62** (MENU → "Prueba velocidad SD": the same 2 MB read raw
in each set-up, checksum compared with set-up A):

| Set-up | 64 KB requests | 8 KB requests | Data |
|---|---|---|---|
| A: CMD17 per block, 11.65 MHz | 1,319 KB/s | 1,333 KB/s | reference |
| B: CMD18, 11.65 MHz | 2,900 KB/s | 2,666 KB/s | identical |
| C: CMD18, 17.5 MHz | **3,676 KB/s** | **3,282 KB/s** | identical |
| D/E: high speed, 35 MHz | not run | | "group 1 = 0" was a **parse bug** (see §7.3.1): the card does support it |

Set-up A already more than doubled the old 592 KB/s. The difference is the
new receive loop: long-word stores, and no time check on every word.
Set-up C covers 8 stereo 24-bit tracks (2,117 KB/s) with ~55 % margin at
8 KB requests. High speed is not available as sent: either the card does
not offer it, or the CMD6 status needs a closer look (query mode, support
bits).

**Since 0.63** normal reads use set-up C (CMD18 at 17.5 MHz, `RD_DIV` in
`sdhost.c`). Verified on the unit: reads work and are faster. Writes keep
CMD24 at 11.65 MHz (`WR_DIV`) until a write test passes. The speed test
also logs the CMD6 query (`CMD6 q mA… sop… sel…`), to see whether the card
offers high speed.

**0.64–0.65, not yet tested on the unit:**
- MENU → "Prueba escritura SD": writes `/WTEST.BIN` (2 MB in 8 KB
  `f_write` calls), reads it back and compares every byte, deletes it and
  checks that the free cluster count is unchanged.
- In the speed test, F4 "WAV" reads 2 MB of the largest WAV under
  `/DRUMS/SAMPLES` four ways: `f_read` 8 KB unaligned (as `stream.c` does
  today), 8 KB aligned, 32 KB aligned, and raw by extents (FatFs fast-seek
  CLMT, `FF_USE_FASTSEEK` = 1, then `sd_read` of the file's own sectors in
  64 KB requests). The results decide how streaming will read the card.
  Note that FatFs `f_read` never crosses a cluster boundary in one call
  (`ff.c`, "Clip at cluster boundary"): at most 32 KB per request on this
  card.

#### 7.3.1 SD driver: final state (kernel 1.02) and how it was found

All numbers measured on the unit (user's card: SDHC U1, 32 GB, "SS32G"),
with the audio running unless noted; every test writes its numbers to
`/KERNEL.LOG`.

| | Before (version) | 1.02 |
|---|---|---|
| Raw read, 64 KB requests | 2.1–2.3 MB/s (0.94–1.00) | **3.9–4.2 MB/s** |
| Raw read, audio + panel paused | 2.8 MB/s (0.98) | **5.3 MB/s** |
| FatFs `f_read`, 32 KB cluster-aligned | 3.6 MB/s (0.65 F4 test) | **4.14 MB/s** (97–98 % of raw) |
| Write, 32 KB `f_write` | 247 KB/s (0.65, 8 KB, CMD24) | **2.05–2.1 MB/s** |
| Write, 8 KB `f_write` | 247 KB/s (0.65) | **1.69 MB/s** |

(0.62 logged 3.6 MB/s raw for mode C; 0.94–1.00 measured 2.1–2.3 with the
SRAM read loop of 0.94 — the regression explained below.)

What is in the driver now (`kernel/src/sdhost.c`, built with **-O2**):

- **High Speed at boot**: `sdh_enable_hs()` (called by `sd_init` /
  `sd_reinit`) sends CMD6 switch and runs reads and CMD25 writes at
  CLOCKCOUNT 0 = 69.9 / 2 = **35 MHz**, sampling on the falling edge
  (both edges verified). A read or write that fails at 35 MHz is retried at
  17.5 MHz and the driver stays there (`hs_drop`, logged
  `sdh: … error at 35 MHz -> 17.5 MHz`).
- **CMD6 status parse**: bits [379:376] (function selected in group 1) are
  the **low** nibble of status byte 16 (byte b holds bits 511-8b ..
  504-8b). 0.62–0.93 read the high nibble (group 2) and concluded "no HS".
- **Reads**: CMD18 + CMD12. After the first packet each packet goes through
  `pull_sram_o2` (in SRAM0, optimised -O2: all loop variables in
  registers).
- **Writes of more than one block**: ACMD23 (pre-erase count, a hint,
  +11 % at 32 KB) then CMD25, packets through `push_sram_o2`, then CMD12 and
  wait busy (5253RM §13.5.7.3). On an error: recover, the same blocks again
  the verified way (CMD24 per block at 11.65 MHz), CMD25 off until reboot.
  Single-block writes (FAT sectors) use CMD24.
- `TX1EMPTY` / `RCV1FULL` in FLASHMEDIAINTSTAT are **levels**: there is
  nothing to clear per word (5253RM §13.5.4).

How the time per word was found (each step = one install, all variants in
one test since 1.00):

1. 0.92: per-phase write timing → 84 % of the time was sending the data,
   card busy ~1 %. The loop called `wait_int()` and built each word from
   four byte loads → 0.76 ms per 512-byte packet.
2. 0.93: tight loop → writes 3× faster (1.4–1.7 MB/s).
3. 0.95: FreeRTOS run-time stats during the tests: the test task had 85 %
   of the CPU (audio 8 %, panel 5 %) → not CPU theft.
4. 0.96: access bench (`sdh_bench`, MENU → SD DMA probe): flash media
   registers 10–11 cycles to read, 5 to write; SDRAM 25 read / 9 write;
   SRAM 4. The loop's work was ~40 cycles per word, but a word took ~200.
5. 0.97–0.99: per-packet read phases: the card is fast (gap + latency +
   tail ~0.02 ms per block); the ~1.2 µs per word was the same at 11.6,
   17.5 and 35 MHz. Pausing audio + panel gained 24 %; idle loops between
   polls changed nothing.
6. 1.00: clock sweep with the old generic loop vs the simple SRAM loop:
   the generic loop scaled with the clock, the SRAM loop sat at ~121 µs per
   packet at any clock.
7. 1.01: the same loop body built four ways: generic, SRAM -Os, SDRAM,
   SRAM -O2. **-Os reloaded the loop's arguments from the task stack (in
   SDRAM, ~25 cycles a load) on every word**; -O2 keeps them in registers:
   reads 3.3 → 5.1 MB/s, writes 1.76 → 1.98 MB/s.

Things that were tried and are **not** possible / not worth it:
- **DMA for the SD interface**: the 5253 manual's chapter 13 says "use a
  DMA channel on FLASHMEDIADATA1/2", but neither chip routes a flash-media
  request (5249 Tables 14-9..14-12; 5253 Table 14-4..14-7 has only ATA,
  audio, UART). Probe (0.96, DMA2, every DMAROUTE value 0x00–0x0F,
  0x82–0x8F): 0x00–0x07 fire at once with garbage (always-asserted
  requests), the rest never fire.
- **Raw (extent) reads instead of FatFs**: +2–3 % over `f_read` of 32 KB
  cluster-aligned pieces.
- Sampling on the rising edge, idle loops between polls, destination in
  SRAM1: no gain once the loop is right.
- The stock driver (`sec_a001d530.bin`: read `0xa001e404` →
  `0xa001e0c8` → loop `0xa001d83c`; write `0xa001e388`, which also sends
  ACMD23 via `0xa001e330`) polls FLASHMEDIAINTSTAT per word with more
  bookkeeping: not faster.

Left on the table: the audio interrupt + render take ~17 % and the panel
task ~7 % of the time of a long read (moving the audio output to DMA,
§5.1, would give most of it back).

Diagnostic screens kept in the system menu: **SD speed test** (modes A–E,
read-loop matrix, HS write; F4 = WAV FatFs vs raw), **SD write test**
(8 KB / 32 KB passes, pre-erase on/off, send-loop variants, verify, free
space), **SD DMA probe** (DMA probe + access bench). All append to
`/KERNEL.LOG`.


Memory per streamed track (int16 in memory):
- **head**: the first frames of the sample (instant start on a trigger),
  plus, for loops, the frames after the loop start (seamless wrap);
- **ring**: the read-ahead that covers the card's worst-case latency with
  8 tracks reading.

At 176.4 KB/s per stereo track, each second of head or ring costs 176 KB
per track, **1.41 MB per second for 8 tracks**. The pool is ~5.9 MB
(`0x10000`–`0x5F0000`). The seconds must come from measurement: card
throughput and worst-case read time with 8 tracks.

Lessons from the stock firmware and the seamless-repeat patch (gapless v8,
which plays 8 tracks with seamless loops of any length on this unit;
`FWKIT.md`):
- The stock player keeps a 3.34 s ring for its 8 (mono) tracks.
- A loop wrap needs the frames after the loop start already in memory for
  as long as the refill takes. With 8 tracks, the refill after the wrap
  took ~1.17 s, so a cache over ~1.6 s was needed (2.2 s used).
- Limit the reads in flight. The stock disk task accepts at most 2
  read-aheads, and a 3rd one corrupted the queue. Never read past the
  loop end.
- A chunk read for all 8 tracks taking longer than the audio it holds
  (1.14 s for 1.11 s) means no slack: the ring has to be larger than two
  chunks.

To do:
1. Measure the card: throughput and worst-case read time, with 8 files
   read in turns.
2. Add multi-block reads (CMD18) to the SD driver if the throughput is
   short.
3. Size head and ring from those numbers, and reserve
   `8 × (head + ring)` at boot.
4. Implement streamed voices (§7.2) with seamless loop wrap.

### 7.4 Sample settings without a user interface

Since app 0.8 every **sample of the kit** has its own settings
(`struct sound_params` in `kit.s[i].p`, §8). The engine and the kit file
support these, but only volume (fader) and pan (pot) of the bank's 8
samples can be set on the unit, and they now act live on sounding voices:

| Setting | Where | Values |
|---|---|---|
| **Playback mode** | `sound_params.mode` | `PM_ONESHOT` (plays to the end), `PM_GATE` (stops on release), `PM_LOOP` (loops while held; whole sample when the file has no loop points) |
| Tune, fine | `tune`, `fine` | ±24 semitones, ±50 cents |
| Envelope | `attack`, `decay`, `sustain`, `release` | 0–127 |
| Velocity sensitivity | `vel_sens` | 0–127 |
| Choke group | `choke` | 0 = none, 1–8 |
| Reverse | `reverse` | on/off |
| Play region and loop points | `kit_slot.start/end/loop_start/loop_end` | frames |

**Done** (app 1.12, extended up to 1.4.0): the sample settings screen
(HOME → F2 EDIT) edits every setting; the full list is in §10.

### 7.5 Other

- **USB mode exit warning**: since 0.61 the card returns to the unit as
  soon as the user leaves USB mode. If the PC has not unmounted it, its
  writes can be lost. That happened on 2026-11-26: fsck found the FAT
  dirty bit set and a broken directory `/DRUMS/SAMPLES/qeloops` with 81 MB
  of orphaned clusters. Proposal: on leaving, read the boot-sector state
  byte (offset 0x41, the dirty bit Linux sets while mounted) and show
  "la PC no expulsó la tarjeta", without adding a confirmation step.

### 7.6 Restart / Update mode from the menu: cause not understood (open)

Added 2026-11-28, kernel 1.43 / app 1.0.9. **The fix works, but the cause
is unknown.** The open task is to find out what actually happens.

Symptom (1.0 to 1.0.7): "Restart (TASCAM)" and "Update mode (TASCAM)"
stayed on "Restarting..." for good. The unit has no power LED, and the
screen was never cleared, so the flash loader never got as far as its LCD
init (`FUN_ffe020a4`). Power off always worked. UPDATE MODE from the key
combo at power-on always worked. Every build with logging restarted;
every build without logging (`make NOLOG=1`) hung. The kernel always
reached the jump.

Builds tested on the unit:

| Build | Change | Restart |
|---|---|---|
| 1.0.1 logs, 1.0.4 logs | full logging | works |
| 1.0.2 | NOLOG + `SUBALIGN(4)` (fixed the slow boot) | hangs |
| 1.0.3 | card to idle (CMD0) before the jump, bounded SD lock, LED first | hangs (kernel reaches step 4 = the jump) |
| 1.0.4 | NOLOG, `klog` sends to UART 0x1C0 only | hangs |
| 1.0.5 | NOLOG, `klog` RAM ring + UART (no files, no CPU.LOG task) | works |
| 1.0.6 | NOLOG, `klog` does nothing, data/bss addresses identical to 1.0.5 (only `.text` shifted by 8 bytes) | hangs |
| 1.0.7 | NOLOG + reset-like jump (CACR invalidate/off, VBR = 0xFFE00000, MACSR 0, SP/PC from the flash vectors) | hangs |
| 1.0.8 | 1.0.7 + inside `hw_reboot_stock`: an LCD redraw (`lcd_raw_flush`) at each step, the loader's PLL write + lock wait and CS0 set-up done before the jump, QSPI registers reset just before the jump | **works** |
| 1.0.9 | 1.0.8 without the step digits (same redraws) | **works** (release) |

What was ruled out: UART traffic on the DSP link (1.0.4), the
data/bss layout (1.0.6), and the instruction cache / VBR left by kboot
(1.0.7, not enough on its own). The flash loader reads only `0x440000`
from RAM (`FUN_ffe012c0`). It never writes CACR: `FUN_ffe01220` only
returns 0x81000500. Its reset code at `0xFFE00040` sets RAMBAR0/1, MBAR,
MBAR2 and SP = 0xA0018000.

What 1.0.8 added, and therefore the candidates for the real cause:
- time spent between stopping the hardware and the jump (each
  `lcd_raw_flush` is 8 LCD pages over QSPI);
- QSPI traffic just before the jump, then QSPI reset to its reset values;
- the PLL rewritten to the same value (0x12DBCC71) and relocked before the
  loader does it again;
- CS0 set up as the loader does (`FUN_ffe01428`).

Since 1.0.5 worked and 1.0.6 did not, with only `klog`'s RAM writes and
an 8-byte code shift between them, the hang looks like a race or a
marginal state at the jump, not a single wrong register. **Do not
simplify the `hw_reboot_stock` / `reboot_mark` sequence without retesting
Restart and Update mode on the unit.**

To find out: one build per candidate, each removing one of the four
1.0.8 additions, tested with Restart and Update mode. Look first at things
that keep running across the jump and that a power-on reset would clear:
DMA channels still busy (writing DCR = 0 may not stop a transfer in
progress), the bus monitor enabled through SYPCR (write-once, it stays on
through the soft reset; at power-on it is off), the PLL, and the SDRAM
controller being reprogrammed by `FUN_ffe013a0` while something still
accesses SDRAM.

---

## 8. Application model: projects, kit, patterns (app 0.8, kernel 1.02)

Rules set by the user (and kept in this order of priority):
- Everything on the card is **plain text, editable by hand**.
- **No backward compatibility** while this is in testing: a format change
  replaces the old one outright (no importers, no legacy code).
- One kit per project for now, any number of patterns.
- On-screen labels in English.

### 8.1 Files

```
/DRUMS/drums.ini                       project = <last opened project>, ram_limit_kb,
                                       import_16bit, polyphony (System menu, 1..20)
/DRUMS/PROJECTS/<project>/
    project.ini                        kit, pattern (current), master
    KITS/<kit>.kit                     the project's kit
    PATTERNS/<name>.pat                one file per pattern
    SAMPLES/*.wav                      the project's own copies of its samples
    MIDI/<pattern>.mid                 Export MIDI (only when asked)
```

Kit (`format = dmkit 2`, `app/core/files.c`): `[kit]` name, size (8..128,
a multiple of 8, default 64); one `[sample N]` section per sample with a
file: `file = SAMPLES/x.wav` (**relative to the project folder**), vol pan
tune fine attack decay sustain release velsens choke mode reverse,
`region = a b`, `loop = a b`, plus the keys of §10.6.

Pattern (`format = dmtrk 1`, `app/core/patfile.c`): `[pattern]` length,
bpm, spb, mute; `[events]` one line per event, written as the TRACK EDIT
screen shows it:

```
; step track = note inst vel gate  (inst/vel/gate hex, gate 06 = 1 step)
00 T1 = C-4 01 64 06
```

The loader accepts lower case, flats (`Db5`) and missing vel/gate; lines it
cannot parse are skipped.

### 8.2 Kit = one flat list of samples

- Samples 1..size, no preset names, each with its own sound settings.
- **Banks only group samples for the pads**: bank b = samples b·8+1 ..
  b·8+8. REC1-8 play (and select) the bank's samples; fader / PAN n set
  volume / pan of the bank's sample n.
- The tracker's INST column stores the **real position** 1..size (hex).
  The header field B1..Bn (tracker library: `ed.banks`, `ed.bank`) and F4
  BNK choose which bank the pads insert. Home and tracker share the bank.

### 8.3 Saving

- **Autosave** (`app.c`, `autosave_poll`): an FNV hash of the kit and of
  the current pattern every 400 ms; a change is written 1.5 s after the
  last edit. MENU → Project → Save writes everything on request.
- Saved before: the system menu (USB mode may take the card), power off
  (POWER held asks first, `sys_set_shutdown_hook`), any project / pattern
  operation.
- **Back from USB mode** (`storage_back`): the kit and pattern in memory
  stay, unless the PC changed their files (size or FAT stamp differs from
  what was last written or read, `dm_stat`); a file that is missing or
  unreadable is written again from memory. **A file that cannot be read is
  never overwritten with defaults.**

### 8.4 Samples come into the project

- Picking a WAV (HOME → F4 SAMPL) loads it **from where it is** at once,
  and the kit gets its final name in `SAMPLES/` right away
  (`project_plan_sample`): same name + same size already there → that
  file; same name, other size → `name-2.wav`.
- A background task (`app/ui/bgcopy.c`, priority 1, below the UI) copies
  the file: to `name.wav.part`, renamed when complete, so a half copy never
  has the real name. FatFs is reentrant (`FF_FS_REENTRANT`).
- `bg_wait()` (progress "Copying samples") before USB mode, power off and
  project operations.
- MENU → Project → **Clear unused samples** deletes files in `SAMPLES/` that no kit
  of the project uses — only when asked.

### 8.5 Controls (summary)

- HOME: flat sample list, title `Proj: <name>` … `Bank NN`; F1 CLEAR,
  F2 INFO, F3 free, F4 SAMPL; PLAY previews.
- MENU: main menu — Project (the project menu) / System (the system menu).
  The System menu's app items: Polyphony (1..20 voices, default 16,
  `drums.ini` polyphony, applied at boot and when changed; the CPU guard
  may cap it lower), Import 16-bit, Resample imported, Env.
- MENU → Project → **Export MIDI**: the current pattern → `MIDI/<pattern>.mid`
  in the project folder (`app/core/midifile.c`).  SMF format 1, 480 PPQ, one
  pass of the pattern rendered by the tracker player itself (chords, phrases,
  swing, ties, mono cut per track; muted tracks left out).  Track 0 = tempo +
  pattern name, then one track per sample used ("NN name"), each on its own
  channel (10 skipped); C-4 = MIDI 60.  Up to 3072 notes (buffer from the
  sample pool).
- TRACK EDIT key: first press = tracker, again = pattern menu (toggles).
- Tracker: REC key = edit on/off (REC LED); F1 INS, F2 TOOL (step
  tools, §11), F3 TRK (filter ALL/T1..T8), F4 BNK. Stopped: pads insert at the cursor. Playing with REC
  on: **realtime record**, quantised to the nearest step of what is heard
  (`trk_play_nearest`, compensated by `audio_queued()`); an early hit is
  written after the player has passed its step, so it does not sound
  twice. Playing with REC off: pads only play.
- STOP (any screen): stops the tracker; when it is already stopped, every
  voice still sounding fades out in 64 frames (`engine_fade_all`).

---

## 9. Mistakes made, and how not to repeat them

Kept so that the same errors are not made again. Each one cost at least
one install on the unit.

**Diagnosis**
1. *Guessing instead of measuring.* The SD hunt took 0.92 → 1.02 because
   several rounds tested one theory each. **Put every plausible theory into
   one diagnostic build**, each variant logged, with a control.
2. *Wrong conclusion from a parse bug.* "No High Speed" stood for 30
   versions because the CMD6 status nibble was read from the wrong half of
   the byte. **When a feature "is not supported", check the decoding
   against the spec bit numbering first** (byte b = bits 511-8b..504-8b).
3. *Assuming SRAM code is always fast.* Moving the read loop to SRAM made
   reads slower: at -Os the compiler reloaded the loop's arguments from the
   SDRAM stack on every word. **Check the generated assembly of every hot
   loop** (`m68k-linux-gnu-objdump -d build/dm.elf`), and build hot code
   at -O2.
4. *Comparing numbers that measure different things.* The write test's
   "read" includes the verification; it was put next to raw read speed and
   looked like a FatFs problem. **Say exactly what each number includes.**
5. *Bad timer arithmetic.* `cpu_us()` could step back ~1 ms when the tick
   was pending (fixed: never goes backwards). A first bench disabled
   interrupts for 4 ms, which `cpu_us()` cannot measure (it needs the
   tick); a measurement with interrupts off needs its own free-running
   timer (TIMER0 at bus/16 was used).
6. *Results only on the LCD.* The user read 355 KB/s where the log said
   555, and lines were cut at 21 columns. **Every diagnostic writes all its
   numbers to a file** (`fs_log_append("/KERNEL.LOG")`) before showing
   them, and the screen keeps lines short (≤ 18–20 characters). The WAV
   test forgot to append its results (fixed in source after 1.02).

**Code edits**
7. *Text anchors that were not unique.* Scripted edits replaced the first
   match of a string that appeared twice: the REC LED update ended up in
   the pad handler (LED only changed on a pad press, 0.83), and a
   statistics line ended up in `read_multi` instead of `write_multi`
   (bogus "stp" numbers, 0.92–0.94). **Make every anchor unique (include
   the function's own lines) and re-read the result.**
8. *A header line mangled by `sed`* (several comments glued onto one
   declaration in `kernel.h`). Prefer exact-match edits over regex
   substitutions on headers.
9. *Missing FreeRTOS options:* `vTaskSuspend` needs
   `INCLUDE_vTaskSuspend 1`; run-time stats need
   `configGENERATE_RUN_TIME_STATS` and a counter.

**Data safety**
10. *Writing defaults over a file that could not be read* (0.73): after USB
    mode the kit and pattern were reloaded, a failed read produced an empty
    kit, and it was saved over the user's file. **Never overwrite an
    existing file after a failed read; keep what is in memory.**
11. *State lost across USB mode:* changes were only in memory when the card
    went to the PC. **Save before anything that may take the card away**
    (system menu, power off).

**Product decisions**
12. *Redesigning the model without asking* (tracker 0.71): when the user's
    description is ambiguous, ask before changing data models.
13. *Interpreting a vague report:* "no me deja pisar el sample" was read as
    HOME adding to the next free slot; say what was assumed, so the user
    can correct it.
14. *Compatibility work nobody wanted:* an importer for the old kit format
    was written and then removed at the user's request. In this testing
    phase, **replace formats outright**.

**Hardware facts confirmed on the way** (so they are not re-investigated)
- Flash media registers: 10–11 CPU cycles per read, 5 per write; SDRAM
  25 / 9; SRAM 4 (at 140 MHz).
- No DMA request for the SD interface on the MCF5249.
- The card (SDHC U1) does High Speed at 35 MHz on both sampling edges.
- The REC key is `K_REC` with LED `LED_RECKEY`; TRACK EDIT = key code 0x07.
- Audio interrupt at level 7 cannot be masked by `irq_disable()`; to stop
  it, clear INTERRUPTEN bit 4 (`audio_pause`).

---

## 10. Sound engine: modes, wavetable, filter, P-6 features (app 1.1–1.4)

Everything here is per kit sample (`struct sound_params`, `app/core/dm.h`),
edited on HOME → F2 EDIT (`app/ui/scr_sample.c`) and saved in the kit
(§10.6). The render code is `app/core/engine.c`; host tests are in
`host/test_dm.c` (`test_wavetable`, `test_filter`, `test_creative`).

State on the unit: 1.1.0–1.1.1 heard (stepped sweep, fixed by 1.2.0);
1.2.0, 1.3.0 and 1.4.0 are **untested on the unit**. CPU cost on the
unit of the filter, the real-time crossfade and the grains is not measured
(NOLOG builds have no CPU.LOG).

### 10.1 Playback modes

| Mode | Kit value | Behaviour |
|---|---|---|
| One-shot | `oneshot` | plays to the end (a tracker gate still ends it) |
| Gate | `gate` | stops on note-off (then the release) |
| Loop | `loop` | loops the loop region while held |
| Wavetable | `wave` | §10.2; held like gate |
| Granular | `grain` | §10.4; held like gate |

`wave` and `grain` need the whole sample in RAM (`PM_RAM_ONLY`): choosing
the mode loads it whole (`app_set_stream(i, 0)`), assigning a file to a
slot in these modes and `kit_resolve` never stream it. A streamed sample in
these modes plays as a normal sample and the screen shows `wave(strm!)` /
`grain(strm!)`.

### 10.2 Wavetable (`wave`, app 1.1–1.2)

- The play region is cut into frames of **WT size** samples (`wt_size`:
  0 = the file's `clm ` chunk, else 2048; k = 128 << (k−1)). One frame
  loops as a single cycle; tune 0 = C-4 (261.63 Hz, `c4_step`) whatever
  the frame size.
- **WT pos** (0..127) = frame at envelope 0; **Env>Pos** (±127) = how far
  the amplitude envelope moves it (127 = the whole table). **Env>Amp** 0
  (AMP page, since 1.5 an amount for every mode, §10.6) = full level, the
  envelope only moves the position (decay to sustain 0 keeps the voice).
- Without the options below, the frame changes only at the cycle wrap,
  where frames of a table meet (1.1.1; a change mid-cycle clicks, measured
  on "80's PWM.wav": neighbour frames differ by up to ~1.0 at the same
  phase). With few frames the sweep is audibly stepped (1.1.1 on the
  unit), hence:
  - **WT xfade**: real-time crossfade of the two frames around the
    position; the pair changes exactly where the position crosses a frame
    (`span_wave`, two passes of the voice loop: ~2× CPU).
  - **WT frames** 64/128/256: in-between frames precalculated once
    (`app/core/wavetable.c`), no CPU, more RAM.
  - **WT mipmap**: one band-limited copy per octave (integer FFT, level L =
    n >> L samples, harmonics ≤ len/4), the level chosen per note
    (`wt_level`): no aliasing, ~2× RAM; frame sizes 32..4096, powers of 2.
- Tables are built by the UI task (`wt_poll` in `app.c`) 400 ms after the
  settings stop changing; the old table is removed from voices with
  `engine_kill_table` before it is freed. `*` after the value on screen =
  no table (being built, no memory, or nothing to add).

### 10.3 Filter (app 1.3, types and follow in 1.4)

- TPT / Simper state-variable filter, integer only (`filter_mix`, SRAM,
  `-O2`). The voice is rendered at unity gain into `E.ftmp`, filtered,
  then gains / pan are applied into the mix. Coefficients once per
  sub-block (32 frames) from `cutoff*8 + envelope*Env>Flt + fofs`
  (1/8 steps), table `flt_g` (20 Hz..18 kHz exponential, `kernel/dsplib/flttab.c`).
  The products need rounding: plain shifts left a −46 dB floor at low
  cutoff and high resonance.
- **Filter**: `off`, `lpf`, `bpf` (k·bp, unity gain at the cutoff),
  `hpf`, `peak` (x + 3·k·bp: +12 dB at the cutoff, width from Reso).
  On/off is taken at the note start (state); the type, Cutoff, Reso and
  Env>Flt follow live.
- Analog-style types (saturating; `ladder_run`, `fsat`):
  - `ladder`: 4-pole 24 dB low-pass, Moog-style: four TPT one-poles, the
    feedback solved without delay for the linear part (y4 from the stage
    states), the ladder input soft-clipped (u − u³/3L², then 2L/3), so the
    resonance saturates and self-oscillates (k up to 4.5, from Reso ~113)
    without blowing up. The bass drops as Reso rises (input × (1 + k/4)).
  - `acid`: the same core tapped after 3 stages (18 dB), clipped 2× harder,
    k up to 3.9 (rings hard, does not whistle), bass partly kept (× 1 + 0.6k):
    squelchy, TB-303-style with Env>Flt and short F.decay.
  - `warm`: 4-pole, OTA / cascade style, bass kept (input × (1 + k)).
  - `scream`: the SVF with its band-pass state clipped and k down to 0.01:
    12 dB, a screaming, saturated resonance (MS-20 style).
  The ladder runs at sample × 256 (2^23 full scale) and carries each
  stage's fraction (Q15) to the next frame: at low cutoffs a stage moves
  less than one unit per frame and small signals would stop there (no
  self-oscillation below ~1 kHz). A noise floor (~−100 dB, LCG) at its
  input starts the oscillation as in hardware. Cost ≈ 3× the SVF per
  filtered voice; frozen copies bake it in. The feedback is folded per
  call (`u = sat(A·x − KB·S′)`, A = (1 + k·cmp)·D, KB = k·D·B, using
  1 − k·G⁴·D = D) and the loop is built once per type (`ladder_ch`;
  the EMAC loop replaces it when it checks, §5.2):
  161 instructions / 22 MULS per frame on the unit, was ~170 / 28 with
  twice the stack spills; output the same as before (levels within
  0.05 %, differences ≥ 55 dB down except self-oscillation phase).
- **CPU guard** (`cpu_guard`, `engine_set_clock(cpu_us)`): the audio task
  has the highest priority, so a render slower than real time froze the
  whole unit (many voices with ladder filters did). Every render call is
  timed. The output queue holds 512 frames, so short peaks (a chord
  change: the old chord fading while the new one starts) are absorbed:
  time over real time is counted as debt and paid back by lighter calls.
  The costliest sounding voice (ladder > other filters > grain / wave >
  plain; stereo filtering ×2; a paraphonic group member counts without
  filter; then the oldest) fades out and the polyphony is capped one below
  what sounded when the debt passes 3 calls' worth and still grows, or the
  load averaged over ~16 calls passes 88 % and the current call is above
  it too. The cap comes back one voice per ~0.1 s under 70 %. The UI shows
  "CPU full: voice cut". Kernel safety net: when the audio task has
  rendered QBLK blocks in one wake-up and is still behind, it sleeps one
  tick (`audio_overloads`, in the dma log line). The first version (shed
  on one call over 110 % or ~4 calls over 80 %) cut chord notes on every
  chord change with filters (2026-12-10).
- **Paraphonic filter** (`form_groups`, `grp_orphan`): the notes of a
  chord (same tracker channel and sound, started on the same frame, same
  velocity, pan and envelope state) share one filter. Each note renders
  at unity gain into the group's buffer (`GB`, 4 groups × 64 frames in
  SRAM1); the leader (the group's last voice in render order) filters the
  sum once with its cutoff (key follow: its note) and applies the shared
  envelope and pan. A 4-note chord costs one filter instead of four.
  Linear filters (lpf / bpf / hpf / peak) sound the same as a filter per
  note (host test: 60 dB SNR); ladder / acid / warm / scream saturate the
  chord as a whole, like an analog paraphonic synth. Groups of 3+ go in at
  half level, out doubled, so the drive is about one note's. A joining
  note's filter state is added to the leader's; a note that leaves (faded
  by the guard, stolen) starts from an empty filter. When the leader's
  sample ends first, the members' frames left in the segment are filtered
  with its last gains and another member takes the state over. Segments
  are cut at 64 frames (the buffers' size; the device renders 64 per
  call). Strums (notes 12 ms apart) and unison / grain voices are not
  grouped.
- **Flt key** (0..127): the cutoff follows the note, 127 = 1:1 (~8.63
  eighth steps per semitone). **Flt vel** (0..127): cutoff moves ±Flt vel
  steps around velocity 64. Both computed once per note (`v->fofs`).
- Mono voices filter one channel; grain voices are panned per grain, so
  they filter both (`v->fch`).
- **Filter envelope** (app 1.5): its own ADSR + mode (`f_mode f_attack
  f_decay f_sustain f_release`, kit keys `flt_mode flt_attack flt_decay
  flt_sustain flt_release`), the same kind as the amplitude one (adsr /
  adr / cyclic, times from `tab_time_ms`). Until 1.4 the cutoff followed
  the amplitude envelope; a kit without these keys gets a copy of its
  amplitude envelope on load (`kit_load`), so it sounds the same. Voice
  state `fst fe finc fsus fdk frk fmode`, advanced once per sub-block
  only when the filter is on (`fenv_advance`); the steady 128-frame path
  waits for it to reach sustain. Note-off releases it with the amplitude
  one. Env OFF (system menu test) holds it at 1.0, as before. Cost:
  ~30 B per voice in SRAM0 (build: 29,472 of 32,768 B).

### 10.4 Granular (`grain`, app 1.4)

Taken from the Roland P-6 granular pad (manual `P-6_eng01_W.pdf`,
pp. 34–37 and SAMPLE EDIT (VOICE) p. 106). Note: the P-6 has **no
wavetable engine**; 1.4.0 takes its granular sampler and the creative
SAMPLE EDIT ideas (§10.5).

| Setting | Key | Values | Meaning |
|---|---|---|---|
| G pos | `g_pos` | 0..127 | head start point in the play region |
| G speed | `g_speed` | −80..80 (×0.05 = ±4.00) | head speed; 0 = frozen; past either end the head goes back to G pos |
| G size | `g_size` | 0..127 = 2 ms..2 s, exponential | grain length (`engine_grain_ms10`) |
| G dens | `g_dens` | 1..16 (×0.5 = 0.5..8.0) | grains overlapping: a new grain every 2·size/dens |
| G shape | `g_shape` | 0 flat, 1..100 | window: peak at shape % of the grain (1–49 fade out, 50 triangle, 51–100 fade in); flat has short ramps |
| G spread | `g_spread` | 0..100 % of the region | random start after the head (before it when the speed is negative) |
| G reverse | `g_rev` | 0..100 % | probability of a grain playing backwards |
| G jitter | `g_jit` | 0..100 % | random timing, ± % of the interval |
| G keyf | `g_keyf` | 0..127 | 127 = same source length on every note (shorter grains on high notes), 0 = same time |
| G start | `g_start` | `cold` / `hot` | cold: grains build up; hot: full density at once (staggered window phases) |

Implementation (`engine.c`):
- A grain voice holds the head, the amplitude envelope and up to
  `GR_MAX` = 8 grains in `G[voice]` (on-chip SRAM1, §2.1). When all 8 are
  busy, a grain due is skipped.
- `grain_start` reads the settings at that moment, so **all grain
  settings follow live** while the note sounds. Each grain gets its own
  detune, pan (auto pan) and level (Lvl jitter) (§10.5).
- A grain reads the source at the note's pitch (`gstep`, × pitch
  envelope). It is placed so it fits in the region; one that would leave
  the region (pitch envelope) is stopped.
- `span_grain` per sub-block: starts the grains due (exact frame offset
  inside the sub-block, `wait`), mixes each with its window ramped
  linearly over the sub-block × the voice gain × its pan/level gain
  (`gmul`); forward grains use the EMAC voice loops (`mix_span_mono/
  stereo`), backward grains a per-frame loop. Then the head moves.
- Stereo samples give stereo grains; the P-6 uses only the left channel.
- Grain voices always work in 32-frame sub-blocks (no 128-frame steady
  path) so short windows stay smooth.
- The release keeps creating grains (the cloud fades out); a fade
  (stolen / choked / STOP) does not.
- CPU: each sounding grain costs about one voice. At G dens 8 one note
  ≈ 8 voices. Not measured on the unit.

### 10.5 Envelope modes, pitch envelope, per-note randomness, chop (app 1.4)

From the P-6 SAMPLE EDIT pages (P.ENV p. 98, VOICE p. 106–108, FILTER
p. 110, MIXER p. 112):

- **Env mode** (`env_mode`): `adsr`; `adr` = the release starts when the
  decay reaches the sustain level, held or not; `cyclic` = attack → decay
  → attack … while held. "Reached" = within 1/128 of the sustain level
  (`ENV_NEAR`; the one-pole decay only gets there asymptotically). With
  attack 0, cyclic is a falling sawtooth. Since the amplitude envelope also
  drives WT pos and the cutoff, cyclic is an LFO for wavetable sweeps and
  level / WT pos wobbles (with Env>Amp 0 the level stays constant); since
  1.5 the filter has its own envelope (§10.3).
- **Pitch envelope** (`pe_*`): its own ADSR (P.attack, P.decay, P.sustain,
  P.release, times as the amplitude envelope) and mode (P.mode). **P.depth**
  ±48 semitones at the envelope peak, 0 = off. As on the P-6 the sustain
  level is the note's own pitch: offset = depth × (env − sustain). **P.vel**
  scales the depth by velocity (127: velocity 1 ≈ no change). The step is
  recomputed once per sub-block (`pitch_now`); for grain voices it scales
  every grain.
- **Rnd detune** (`detune`, 0..100 cents): random ± per note, per grain in
  grain mode.
- **Auto pan** (`autopan`): `alt` (L/R alternately), `swing` (8-note
  sweep L→R→L), `rnd`; per kit sample note counter `E.apc`; per grain in
  grain mode (the voice is then centred and grain gains normalised so the
  centre is unity). Overrides Pan while on.
- **Lvl jitter** (`lvl_jit`, 0..100 %): random level drop per note / grain.
- **Chop** (`chop`, 2..64, not in wave / grain): the region is cut into
  equal slices; the note picks one (C-4 = the first, wrapping both ways)
  and plays it at the sample's own pitch (tune / fine still apply). The
  slice is also the loop region in loop mode. Streamed samples start the
  stream at the slice (not covered by a test).
- **Unison** (`unison`, off / 2..10, GEN page) and **Uni detune**
  (`uni_detune`, 0..100 cents, default 20; row shown while unison is on):
  oscillator j of n gets x = (2j − (n−1)) / (n−1) ∈ [−1, 1]: + x·uni_detune
  cents, pan x·40, level 1/√n. In every mode but grain the oscillators
  live **inside one voice** (`init_voice` sets `v->nu`, state in
  `UO[voice][j]`: pos / frac / wbase, pitch ratio, L/R gain normalised to
  centre = 1): per sub-block `render_voice` advances the envelopes once,
  then swaps each oscillator into the voice's pos / frac / step / wbase and
  calls `span_one` into the same buffer (the mix, or `ftmp` when filtered,
  then **one** filter pass, stereo: `fch` 2). The voice ends when every
  oscillator has ended. Cost per extra oscillator: one interpolated sample
  read (no envelope, filter, voice slot). Wave mode: oscillators start at
  random phases in their cycle (free-running supersaw). Grain mode plays
  unison as n voices (`start_voice`, stealing as for n notes, capped at
  the polyphony; spread via `upan` / `vg`, auto pan drawn once). Streamed
  samples play one voice. Frozen: unison is **baked** into the freeze /
  resample copy (stereo; grain voices run in turn on the spare slot, 128
  frames each, state and grains swapped, into one int32 mix; wave phases
  spread by the golden ratio, the same every time),
  and the copy plays as one voice. The fields are after `rev_knob`; `fz_key`
  adds them only while unison is on, so older copies keep their key.
- All random values come from one xorshift32 in the engine (`rnd`).

Not taken from the P-6: envelope time key follow, mute groups (choke
groups already exist), the output-bus / send settings (no effects yet).

### 10.6 Settings screen and kit keys

Since app 1.5 the screen has four pages (F1 = next, <<| |>> with edit
off = previous / next; HOME = back): **GEN** (mode, unison / uni detune,
freeze / resample, wavetable / grains, chop, choke, reverse, region / loop, memory, file),
**PTCH** (tune, fine, detune, pitch envelope: Env>Pitch = P.depth ±48 st,
P.vel, P.*; rows always shown), **FILT** (filter and its envelope F.*),
**AMP** (volume, pan, auto pan, level jitter, Vel sens, Env>Amp,
amplitude envelope A.*). It opens on GEN; each page keeps its own
selection.

**Env>Amp** (`amp_env`, −127..127, default 127; replaces the wave-only
`env_amp` on / off, no compatibility: an old wave kit with `env_amp = 0`
needs Env>Amp set to 0 again): level = 1 − |a|/127 · (1 − e) for a ≥ 0,
with e inverted (1 − e) for a < 0. 127 = as before, 0 = the envelope moves
nothing (it still drives WT pos), −127 = silent at the top, full at the
bottom. A voice ends at sustain 0 only with 127. The release always fades
to silence: at note-off (or ADR) the level is kept (`rl0`) and multiplied
by its own release gain `rg` (1 → 0 at the release time); the voice ends
when `rg` is below −60 dB. A fade (steal / choke / STOP) starts from the
level it sounds at. Voices with 127 take the old path unchanged.

The screen shows only rows that do something now (`shown()` in
`scr_sample.c`): WT rows only in wave, G rows only in grain, Chop and
Reverse not in wave / grain, P.* rows only while P.depth ≠ 0, filter rows
only while the filter is on, Loop start / end only in loop. The selected
setting stays selected when rows appear or disappear.

Kit keys added since app 1.0 (all in `[sample N]`, `app/core/files.c`;
every key is always written):

```
mode = oneshot | gate | loop | wave | grain
wt_size wt_pos env_pos wt_xfade wt_frames wt_mip              (1.1–1.2)
amp_env, flt_mode flt_attack flt_decay flt_sustain flt_release (1.5)
freeze fz_len                                                  (1.5)
filter = off | lpf | bpf | hpf | peak | ladder | acid | warm | scream, cutoff reso env_flt
flt_key flt_vel                                                (1.4)
env_mode = adsr | adr | cyclic                                 (1.4)
pe_mode = adsr | adr | cyclic, pe_attack pe_decay pe_sustain pe_release pe_depth pe_vel
detune, autopan = off | alt | swing | rnd, lvl_jit, chop
unison uni_detune
g_pos g_speed g_spread g_dens g_shape g_size g_rev g_jit g_keyf, g_start = cold | hot
```

Defaults (`sound_defaults`): attack 0, decay 0, sustain 127, release 0 (app 1.5: was decay 10 s, release 40), filter off, cutoff 127, env_mode adsr,
pitch envelope off (pe_decay 60, pe_release 40), G speed +1.00, G dens 2.0,
G shape 50, G size 70 (~90 ms), everything else 0 / off.

### 10.7 Tests (`host/test_dm.c`, `test_creative`)

Grain cloud steady at 440 / 880 Hz, reversed grains, head forward /
frozen / backward (level ramp sample), hot vs cold start, release ends the
voice, auto pan per grain; 300 notes with random settings of every new
parameter, every mode, random pitch / velocity and note-offs, under ASan
(no read outside a sample); cyclic envelope (≥ 4 attacks in 0.9 s), ADR
ends while held, pitch envelope +12 → note pitch and its velocity scaling;
HPF / BPF / peak responses, key follow, filter velocity; chop slice
levels and wrapping; auto pan alternation; kit round trip of every key.

### 10.8 Sample freeze and import preview (app 1.5)

**Freeze** (`freeze` / `fz_len` in `[sample N]`; `app/core/freeze.c`,
`engine_freeze_render`, `fz_poll` in `app.c`): the slot plays a copy
rendered once with its settings, as a plain voice (no filter, grains,
crossfade or pitch envelope per note; the note's pitch is only
resampling). On / off is lossless: off drops the copy, the sample and its
settings are never touched. Turning it on renders at once; a baked
setting changed while on renders again 1.5 s after the last change (the
old copy plays until then).

- Baked (C-4, velocity 127): region, tune / fine, reverse, mode, filter
  with key / velocity follow, amplitude envelope shape (attack, decay,
  sustain, mode), pitch envelope, wavetable, grains (with their per-grain
  randomness), the project's Env on / off.
- Live on the copy: the note, Vel sens, volume, pan, release, choke,
  detune, auto pan, level jitter (they are not in `fz_key`). Unison is
  baked (all its voices in the copy).
- One-shot: rendered until the voice ends (≤ 30 s, `FZ_MAX_SECS`). Gate /
  loop / wave / grain: rendered held for **Frz len** (0.5–16 s, no
  release: it is applied live); a note held longer ends there (256-frame
  fade at the end of the copy). Not with Chop.
- Output mono unless the sample is stereo or grains are auto-panned.
- **Saved in the project**: each render is written to
  `<project>/FROZEN/NN.wav` (NN = kit sample), a plain 16-bit PCM WAV
  with a `dmfz` chunk ("FRZ1", key, rate) before the data; written to
  `.part`, then renamed. Opening the project (or coming back from USB)
  loads it instead of rendering when its key still matches; otherwise it
  renders and overwrites it. Freeze off deletes the file. The key
  (`fz_key`) has no pointers, so it is the same from one session to the
  next: baked settings, sample file name, frames, rate, channels, bits,
  region / loop, wavetable table (frames, levels) and Env on / off. The
  effect sends (Rev / Dly send) are zeroed in the key: they feed the
  external FX live, so changing them does not re-render. A
  wave slot with WT frames / mipmap waits for its table before loading or
  rendering. A sample replaced on the PC with the same name, length and
  format is not noticed (turn freeze off and on).
- The render runs in the UI task on a spare voice `E.v[DM_MAX_VOICES]`
  (never mixed by `render_block`) with its own grain row and its own
  filter scratch (`fz_ftmp`), so the audio task can preempt it at any
  point. Cost: +280 B in SRAM0, +240 B in `.sram1hi`. A streamed sample is
  loaded whole while it renders, then goes back to head + stream.
- Host test `test_freeze`: frozen vs live note (filter, resonance,
  envelopes, pitch envelope, tune) differ by ≤ 0.01 % of the peak (only
  the filter's tail after the sample end differs: the live engine cuts
  it at its block end).

**Resample** (row "Resample" ->NN, F4 DO IT; `app_resample` in `app.c`):
the sound of a kit sample as its freeze copy (that copy when it is up to
date, else rendered the same way) is written as a plain 16-bit WAV
`SAMPLES/<name>_rs.wav` (`_rs2`, … when taken; `fz_save` with key 0: no
`dmfz` chunk) and put in kit sample NN (default: the first empty one
after it). NN gets the source's live settings (volume, pan, Vel sens,
release, choke, detune, auto pan, level jitter) and neutral ones for the
rest (`fz_resample_params`; one-shot stays one-shot, held modes become
gate), so it plays exactly like the frozen source (host test: bit for
bit). The source is not touched: from then on the two are separate, and
the new one can be processed again (filter, grains, …) and resampled.

**Import preview** (`screens.c`): in the sample browser F3 / PLAY play the
selected WAV as it is (its own rate, default settings) on a slot that is
not part of the kit (`engine_preview`, inst `ENG_PREVIEW`); it is opened
as head + stream, so a long file takes little RAM. Moving, STOP, picking
or leaving stops it; STOP again leaves. F4 picks (PLAY on a folder opens
it).

---

## 11. Tracker: chords, phrases, swing, tools (ideas from the J-6)

What was taken from the Roland J-6 (manual and its 100 chord-set files in
`ideas/`) and how it fits the tracker, which stays a plain list of events:

- **Chord sets** (`CHD` column, 00 = the note alone, 01..64 hex = sets
  1..100): the note's key C..B picks a voiced chord of the set (2..4
  notes, the J-6 voicings with their voice leading), its octave moves it
  (C-4 = as listed: the bass of the C chord on the sample's own pitch).
  Table generated from the `.progression` JSON files by
  `tracker/gen_chords.py` → `tracker/trk_chords.c` (notes relative to
  MIDI 48). Genres: Pop, Jazz, Blues, Trad, Cinematic, Synthwave, Trance,
  House, Techno, Gospel/R&B, Lofi, Funk, Neo Soul, Bossa, Classical,
  Modern, stacks and utility triads.
- **Phrases** (`PHR` column, 00 = none, high digit style 1..9, low digit
  variation 1..C), `trk_phrase.c`: 1 Arp 8 / 2 Arp 16 (up, up&down, down,
  2-octave versions; 7..C triplets), 3 Beat (the chord again every 2 bars
  .. 1/16, and triplets), 4 Rhythm (one-beat 16th figures o___ .. _ooo),
  5 Rhy 16 (two hits in four 16ths, then 3-16th syncopations), 6 Comp /
  7 Comp Rh (bass + chord comping, one bar), 8 Strum / 9 Strum Rh (down /
  up strokes, 12 ms between strings). Styles 1..5 follow the J-6 phrase
  list; 6..9 are our own patterns in a one-char-per-16th notation (C
  chord, B bass, U chord over the bass, D/P strum down/up, '-' hold, '.'
  rest, upper case = accent = the event's VEL, lower case = 3/4).
  A phrase plays **up to the track's next event** (the whole loop if
  none) and is locked to a 1/48-beat grid counted from the playback
  start, so an event on an off step waits for the phrase's next hit and
  every track grooves together. With a phrase, **GATE is each hit's
  length** (at most up to the next hit; 00 `==` = up to the next hit,
  less 1/16 of it). The header shows it when the cursor is on GATE
  ("Hit: 1+3/6 step"). Shorter hits free voices sooner. Until 2026-12-10
  GATE was the phrase's length and each hit ran to the next one; older
  patterns with phrases now run their phrase to the next event. Phrases on
  a single note work too: ratchets / rolls / figures on drum hits.
- **Tie**: GATE 00 (shown `==`) holds the note / chord until the
  track's next event (the J-6 HOLD); none → the whole loop.
- **Swing** (header `S`, 50..75): odd steps late by (2·S − 100) % of a
  step (66 ≈ triplet feel); phrase hits on odd 16ths too. Pattern key
  `swing`.
- **Tools** (F2): insert / delete step, copy / paste step, double length
  (J-6 DUPL), clear — on every track in ALL (insert / delete change the
  length), only the shown track in Tn (it slides inside the length).
- A new event on a track takes CHD / PHR from the track's previous event
  (a chord track stays one; drums do not pick up chords).
- The top line explains the cell under the cursor on CHD / PHR (set
  number, genre and the chord's notes; phrase style and its pattern).

Player (`trk_play.c`): times are Q8 frames from the block start, `t_next`
signed (swing can put a step past the block end). An event with a phrase
starts a run on its track (`p->run[t]`: chord notes, grid position `pt`,
its time `tb`, the gate end); the process loop emits, in time order,
whichever comes first: the next step (ties go to the step, which replaces
the run), a run's next hit, or the next note of a strum. Chord notes and
strums carry `poly` → `dm_event.nocut` (engine: does not cut the track's
other notes; `engine_trigger_gate(..., chan | ENG_NOCUT)` for previews);
a new hit / note on the track cuts as before (mono tracks).

Pattern file: `swing = N`; events `step Tn = note inst vel gate [chord
phrase]` (the last two only when set; hex).

Tests: `tracker/test` (chord voicing, arpeggio order and timing, 2-octave
arp, strum spacing, beat-grid start, tie, swing, tools, inheritance, the
hint line; the library still links against nothing), `host/test_dm.c`
(pattern round trip with the new keys, chord notes sharing a track).


---

## 12. Kernel services shared with other applications (kernel 1.54)

The kernel in `kernel/` also runs the JT-4000 synth (`../jt4000`) and
ECHOFIELD (`../echofield`), which build against this folder. The parts both applications need are kernel
services now:

| Service | Files | What |
|---|---|---|
| DSP library | `kernel/dsplib/` (`dsplib.h`) | the EMAC filter loops and their C models (moved from `app/core/fltemac*`, `flttab.c`), the `flt_g` cutoff table, a ready ladder filter (`vaflt_*`: cutoff + resonance → coefficients, the same design as `ladder_run`), pitch → phase increment (`dsp_pitch_inc`, no 64-bit), sine / exp2 / envelope-time / LFO-rate tables (`dsptab.c`, generated by `kernel/tools/gen_dsptab.py`), fixed-point helpers. Portable: the host tests build it too. |
| DSP library boot | `kernel/src/dsplib_init.c` | the EMAC check that `app/ui/fltemac_sel.c` did, now run by `sys_task` before `app_main` (same log line `fltemac probe ...`). |
| Files | `kernel/src/kfile.c` (`kfile.h`) | whole-file read, safe write (`.TMP` then rename), `mkdir -p`, sorted listing by extension. |
| Panel controls | `kernel/src/ctl.c` (`ctl.h`) | the 25 faders / knobs as one numbered set with change detection ("jump" mode). |
| Output stage (1.54) | `kernel/src/audio.c` (`audio_post`) | a hook on the whole mix: called in the audio task after the effects return is added, before the output is packed; it may change the samples (24-bit scale). ECHOFIELD runs its automatic level, limiter, output level and RESAMPLE there, so they see the dry signal and the DSP's echo / reverb together. Nobody else sets it. |
| Audio input (1.59) | `kernel/src/audio.c` (`audio_input_*`) | the codec's input (INPUT A / B or the built-in mics, the stock input modes) to a function of the application, at the audio rate (§5.7). ECHOFIELD records its takes from it and mixes it into its effects chain. |
| Sample editor (2.5) | `kernel/src/seditui.c` (`seditui.h`), `kernel/dsplib/sedit.c` (`sedit.h`) | a sample made a loop without a seam: the outline, start, end, bars, tempo, volume, how the end meets the start, and AUTO, that finds them from the hits. The screen reads the sample through a function of the port, writes the preview into a ring the port's audio task plays, and gives back a `se_par_t`; `se_read` makes the loop from it, the same code for the preview. No static SRAM: 200 KB of the pool while it is open. LOOPER uses it (`ui/wave.c`, the whole port side in 90 lines). Tests and the scoring of AUTO on real loops: `kernel/tools/sedit/`. |
| FX editor | `kernel/src/fxui.c` (`fxui.h`) | the DSP effect screen of `scr_fx.c` without the project, plus a binary snapshot of the effect settings. The drum machine still uses its own `scr_fx.c` (the snapshot lives in its project file). |

The drum machine's image is unchanged in behaviour: only the place of the
filter files and of the boot check moved.
