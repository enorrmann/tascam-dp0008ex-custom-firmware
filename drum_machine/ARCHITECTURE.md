# DP-008EX drum machine — architecture

This document covers what the drum machine adds to, or changes in, the
custom kernel from `from_scratch/`. The base kernel (boot through kboot,
FreeRTOS port, LCD, panel, SD, USB, image build) is described in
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
| `0x00620A58`–`0x00751680` | ~1.2 MB | `.bss` (FreeRTOS heap, capture buffers, …) and the boot stack |
| `0x007FFFF0`–`0x007FFFF7` | 8 B | kernel → kboot request (`"UPDT"` / `"STCK"` + complement) |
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
- `audio_task` (FreeRTOS, priority 6, every 1 ms tick) keeps `FILL` frames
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

At boot `mixspan_select()` (`app/ui/mixspan_sel.c`) runs `mixspan_check()`
(20,000 cases against the C reference) on both versions, times both, and
logs:
```
mixspan emac fallas <n> <us>
mixspan muls fallas <n> <us>
mixspan usa emac|muls
```
The EMAC version is used only if it has 0 mismatches. The accumulators are
not saved on task switches. Only the audio task uses them, and MACSR is
restored on return (`muls` does not depend on MACSR).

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
| P1 | Check the SDRAM controller set-up left by the flash loader (timing, page mode) against MCF5249 UM ch. 8 | everything that touches SDRAM | Cheapest first step: read the registers, compare with the manual. |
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
/DRUMS/drums.ini                       project = <last opened project>
/DRUMS/PROJECTS/<project>/
    project.ini                        kit, pattern (current), master
    KITS/<kit>.kit                     the project's kit
    PATTERNS/<name>.pat                one file per pattern
    SAMPLES/*.wav                      the project's own copies of its samples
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
  last edit. PROJ → Save writes everything on request.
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
- PROJ → **Clear unused samples** deletes files in `SAMPLES/` that no kit
  of the project uses — only when asked.

### 8.5 Controls (summary)

- HOME: flat sample list, title `Proj: <name>` … `Bank NN`; F1 CLEAR,
  F2 INFO, F3 PROJ, F4 SAMPL; PLAY previews.
- TRACK EDIT key: first press = tracker, again = pattern menu (toggles).
- Tracker: REC key = edit on/off (REC LED); F1 INS, F3 TRK (filter
  ALL/T1..T8), F4 BNK. Stopped: pads insert at the cursor. Playing with REC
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
  (1/8 steps), table `flt_g` (20 Hz..18 kHz exponential, `flttab.c`).
  The products need rounding: plain shifts left a −46 dB floor at low
  cutoff and high resonance.
- **Filter**: `off`, `lpf`, `bpf` (k·bp, unity gain at the cutoff),
  `hpf`, `peak` (x + 3·k·bp: +12 dB at the cutoff, width from Reso).
  On/off is taken at the note start (state); the type, Cutoff, Reso and
  Env>Flt follow live.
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
- **Detune** (`detune`, 0..100 cents): random ± per note, per grain in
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
- All random values come from one xorshift32 in the engine (`rnd`).

Not taken from the P-6: envelope time key follow, mute groups (choke
groups already exist), the output-bus / send settings (no effects yet).

### 10.6 Settings screen and kit keys

Since app 1.5 the screen has four pages (F1 = next, <<| |>> with edit
off = previous / next; HOME = back): **GEN** (mode, freeze / resample,
wavetable / grains, chop, choke, reverse, region / loop, memory, file),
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
filter = off | lpf | bpf | hpf | peak, cutoff reso env_flt    (1.3–1.4)
flt_key flt_vel                                                (1.4)
env_mode = adsr | adr | cyclic                                 (1.4)
pe_mode = adsr | adr | cyclic, pe_attack pe_decay pe_sustain pe_release pe_depth pe_vel
detune, autopan = off | alt | swing | rnd, lvl_jit, chop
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
setting changed while on renders again 400 ms after the last change (the
old copy plays until then).

- Baked (C-4, velocity 127): region, tune / fine, reverse, mode, filter
  with key / velocity follow, amplitude envelope shape (attack, decay,
  sustain, mode), pitch envelope, wavetable, grains (with their per-grain
  randomness), the project's Env on / off.
- Live on the copy: the note, Vel sens, volume, pan, release, choke,
  detune, auto pan, level jitter (they are not in `fz_key`).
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
  region / loop, wavetable table (frames, levels) and Env on / off. A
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
