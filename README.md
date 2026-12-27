# TASCAM DP-008EX custom firmware

A new operating system for the TASCAM DP-008EX 8-track recorder, and the
instruments that run on it. The unit's update file format was fully
recovered (`FIRMWARE_FORMAT.md`), so a custom image installs like a stock
update and boots **next to the untouched stock firmware**: hold no key at
power-on for the custom firmware, hold any key (e.g. F1 + F4) for TASCAM's.

| Image | What it is | Folder |
|---|---|---|
| `launcher.101` | **flash this one once**: it lists the programs (`.dpa`) in the card's `/APPS` and starts them, no update for a new build | `launcher/` |
| `drum.101` | sample drum machine / tracker | `drum_machine/` |
| `jt4000.101` | polyphonic synth (JT-4000 model) plus engines ported from the JT-4000 SDK | `jt4000/` |
| `echofield.101` | ECHOFIELD FM-1 granular sampler | `echofield/` |
| `looper.101` | LOOPER: eight stereo loops in bars, metronome, send effects | `looper/` |
| `sloop.101` | SLOOP FM-1 groovebox | `sloop/` |
| `kernel.101` | the bare kernel (menu, SD, USB, panel tests) | `from_scratch/` |

Each port builds with `make image` in its folder and writes
`out/<name>.101`. `make app` writes the same thing as a program for the
launcher, `out/<name>.dpa`.

## The hardware

| | |
|---|---|
| CPU | Freescale MCF5249, ColdFire V2 at 139.87 MHz, no FPU |
| Multiplier | EMAC: 4 × 48-bit accumulators, MAC in 1 cycle |
| Caches | 8 KB instruction cache, **no data cache** |
| Memory | 96 KB on-chip SRAM (SRAM0 32 KB + SRAM1 64 KB, 1 cycle); 8 MB SDRAM on a 16-bit bus (~25 cycles a read) |
| Effects DSP | a second processor behind I²S, loaded with our own modules |
| Panel | 128×64 LCD, jog wheel, 25 faders / knobs, keys with LEDs, 8 REC pads |
| Storage | SD card (FAT32), USB card-reader mode |

## The engine: kernel and audio platform

The shared platform is `drum_machine/kernel/` (kernel **2.0**). It grew
out of `from_scratch/` (boot and drivers) and every port builds against it.

**Base system** (`from_scratch/ARCHITECTURE.md`)
- **kboot**: a patch to the stock firmware's boot (built with `fwkit/`)
  that chooses between the custom kernel and the stock firmware from the
  keys held at power-on. The stock updater, INIT and TEST modes stay
  reachable, so a broken kernel never bricks the unit.
- **Its own scheduler, `rt` (kernel 2.0):** FreeRTOS's API by name, made
  for this chip. Tasks are bits (16, bit 0 the top), contexts in the TCBs,
  no idle task, a tick that wakes nobody most of the time, the EMAC
  switched only between tasks that use it. 3.9 KB of code (FreeRTOS was
  13 KB), its hot path in assembly and in the SRAM each port leaves free
  (`drum_machine/ARCHITECTURE.md` §5.6).
- Drivers written from scratch: LCD, keys, jog, the 25 pots (with a real
  settling time on the analog mux), LEDs, POWER key and power latch, native
  SD on the flash media interface, USB card-reader handover.
- **FatFs R0.16** (FAT32, long names). SD writes are refused outside the
  FAT volume, so the stock song area is never touched.
- System menu shared by every app: USB mode, update mode, restart into
  TASCAM, power off.

**Audio** (`drum_machine/ARCHITECTURE.md` §3–§5)
- Codec output by DMA from SRAM1. The audio task renders 64-frame blocks
  (1,451 µs at 44.1 kHz, ~203,000 cycles) into a ring kept 512 frames
  ahead.
- **Half-rate mode** (`audio_start(22050, …)`): the app renders at
  22.05 kHz and the kernel upsamples to 44.1 kHz with a 31-tap half-band
  FIR on the EMAC. It halves the per-sample work of engines that do not
  need the top octave (ECHOFIELD, SLOOP).
- **`audio_post` hook**: a stage on the whole mix after the DSP return
  (ECHOFIELD's automatic gain, limiter and resample live there).
- **Effects DSP, send / return**: an I²S send bus to the second processor,
  which runs our own runtime and one effect module at a time, by blocks,
  with the audio link on its own interrupt (1.59); its output is
  mixed back in with the measured latency compensated. Modules in
  `drum_machine/dsp/fx/`: reverb, delay, reverb + delay, granular,
  resonator, tape stop. Ports add their own (`echofield/dspfx`,
  `sloop/dspfx`, `jt4000/dspfx`: gated reverb, Bode spiral delay).
- Profiling: `cpu_us()` / `prof_t()`, the audio task's and interrupts'
  share (`audio_prof`), underrun count; per-port CPU logs on the card.

**Services for apps** (`drum_machine/ARCHITECTURE.md` §12)
- `dsplib/`: EMAC filter loops (ladder, SVF) with their C models and a boot
  check, cutoff / pitch / sine / exp2 / envelope / LFO tables, and
  `cfint.h`, the arithmetic intrinsics (64-bit products without
  `__muldi3`, the EMAC's Q31 product in C, saturation).
- `kfile` (whole-file read, safe write via `.TMP` + rename), `ctl` (the
  25 controls as one numbered set, "jump" mode), `fxui` (the DSP effect
  editor screen), `uikit` / `gfx` (screens and drawing).

**How a port is made fast** — the rules in [`PORTING.md`](PORTING.md),
all from measurements on the unit (the figures: [`OPTIMIZATIONS.md`](OPTIMIZATIONS.md), **very important**):
- Hot code and data in SRAM; everything else in SDRAM, moved by 16-byte lines (`movem` bursts) and 16-aligned.
- Multiplies on the EMAC.
- Each hot loop in assembly with a C model, checked in qemu and once on
  the chip (`make CHECK=1`); then used with no fallback, a fault stops the app.
- Run at 22.05 kHz where possible.
- Measure the worst block, not the mean, and shed voices under a CPU guard.
- Prove the sound did not change with golden renders on the PC.

## The ported engines

### Drum machine (`drum_machine/`, app 2.0.0)

The project's own instrument, the first app on the kernel. A sample-based
drum machine with a tracker-style sequencer:
- Kits of up to 128 samples, loaded from WAV.
- Per sample: one-shot / loop / wavetable / granular playback, a filter
  with its envelope and follow, envelope modes, pitch envelope, per-note
  randomness and chop (P-6 inspired features).
- Sample freeze and import preview, and RAM or streaming from the card.
- Tracker with chord sets, phrases (arps, strums, rhythms), tie and swing,
  taken from the Roland J-6.
- Per-sample send to the DSP effects. MIDI file export.
- Projects, kits and patterns are plain text files on the card.

Docs: [`drum_machine/ARCHITECTURE.md`](drum_machine/ARCHITECTURE.md).

### JT-4000 (`jt4000/`)

A polyphonic synth modelled on the Behringer JT-4000 Micro: 1–16 voices,
poly / mono / unison, two oscillators (supersaw, PWM, FM, ring mod), a
24 dB ladder VCF on the EMAC, ADSRs, two LFOs, arpeggiator, step sequencer,
chord memory. Presets are the JT-4000's own 64-byte records and travel as
JT-4000 SysEx. The factory bank was read out of the stock JT firmware.

On top of it, MENU → Engine switches to an engine **ported from the JT-4000
SDK** ([HelgeSverre/jt4000-sdk](https://github.com/HelgeSverre/jt4000-sdk),
MIT). The originals are float C at 32 kHz on an STM32. Here they are
fixed point (Q20 audio, the SVF on the EMAC), driven by a 32 kHz host
(`eng/xhost.c`). They share the SDK's building blocks (`eng/xdsp.c`) and
its LPC speech (`eng/xlpc.c`), with panels mapped to the pads, faders and
knobs. Each follows its example's render line by line.

| Engine | What it is |
|---|---|
| TRANCE | supersaw (7 saws) / saw / square + sub, resonant SVF, trance gate, riffs and arpeggiator; plays the J-6 tracker. Compared with the float original: 53–69 dB agreement |
| ACID | TB-303 style bass line with accent and slide, kick and hat, 16-step × 6-layer grid |
| WAVETABLE | 4 voices, 16 wavetables of 16 morphing frames, phase warp, detuned second oscillator, sub, arp, delay, reverb |
| SOUNDBOX | ambient box that plays itself: four voices, filter, echo, grains an octave up, reverb |
| DRONE | up to four notes of 16 sine partials, gliding between 16 scenes |
| CHOIR | frozen LPC speech as a pad, up to four voices |
| SPEAK | talking typewriter: LPC words at notes, sentences that play back |
| STRUM | 16 waveguide strings (harp, steel, koto, clav, e-bow, bell) tuned to a chord, strummed from the pads |
| GATEHOUSE | 80s gated-reverb drum and chord-stab box |
| GROOVE | six-track groovebox: kick, snare, hat, acid bass, plucked lead, LPC voice |
| OVERRIDE | glitch deck: Buffer Override, stutter, tape stop, Geometer, IWISH micro-loops, auto-glitch sequencer |
| RUNGLER | Benjolin chaos synth: two VCOs, 8-bit shift register, SVF, wavefolder, disperser |
| SPORE | genetic FM "Synplant": breed mutant branches around a 16-gene seed |
| BIOSWARM | alien forest: vocal tract, chitin resonators, singing noise, Bode shifter |
| ZAPBOX | psy / goa FX raygun: six FX engines, Bode spiral delay, S&H chatter |

The image holds the engines named in `ENGINES` in the Makefile (default
`trance acid wavetable soundbox`). The others build with, for example,
`make image ENGINES="trance acid zapbox"`. Engines with voices run under
a CPU guard. Docs: [`jt4000/README.md`](jt4000/README.md),
[`jt4000/engines/README.md`](jt4000/engines/README.md).

### LOOPER (`looper/`)

Eight stereo loops recorded in bars from the inputs, with a metronome and the DSP's send effects. Emulator only so far.

Docs: [`looper/README.md`](looper/README.md), [`looper/MANUAL.md`](looper/MANUAL.md) (Spanish).

### ECHOFIELD (`echofield/`)

A port of [ECHOFIELD FM-1](https://github.com/Philip-Bos/echofield-fm1)
(Philip Bos, MIT), a granular sampler.
- The FM-1's float engine on two 360 MHz cores becomes fixed point on one
  140 MHz ColdFire.
- Up to 24 grains at 22.05 kHz. Each grain caches 256-sample blocks in
  SRAM, and the grains share those caches.
- Grain and effect loops in EMAC assembly, checked on the chip (`make CHECK=1`).
- Echo, FDN reverb and shimmer run as a DSP module.
- Factory presets match the original within ~1 dB RMS.

Docs: [`echofield/README.md`](echofield/README.md).

### SLOOP (`sloop/`)

A port of SLOOP, the FM-1 groovebox (Leo Kuroshita / Hügelton
Instruments, GPL-3.0): three synth parts and a drum track, step / live
recording, punch-in effects, sections and a song arranger.
- SLOOP's own integer core, made rate-true for 22.05 kHz.
- Hot data found by tool (`tools/hotdata.py`) and moved to SRAM.
- FM6 operators and the SAMPLE voice on the EMAC.
- Delay and reverb as a DSP module.
- At 44.1 kHz it is sample-identical to SLOOP's host render.

Docs: [`sloop/README.md`](sloop/README.md).

## Repository map

| Path | What |
|---|---|
| `FIRMWARE_FORMAT.md` | the `.101` update format: substitution cipher + LZSS, fully recovered |
| `fwkit/`, `FWKIT.md` | toolkit to unpack, patch (asm or C) and repack the stock firmware |
| `patches/`, `release/` | patches to the stock firmware (gapless repeat) and their releases |
| `from_scratch/` | the original bare kernel and its architecture notes |
| `drum_machine/kernel/` | the shared kernel every port builds against |
| `PORTING.md` | how to make a port fast on this chip |
| `OPTIMIZATIONS.md` | **very important**: what memory, DMA and I/O cost on the chip (measured), and the kernel tools for it |
| `tracker/` | the tracker library (chords, phrases, player) |
| `decompiled/`, `ghidra_*` | decompiled stock firmware and Ghidra projects |
| `docs/` | MCF5249 / ColdFire manuals |

## Build and install

```
sudo apt install binutils-m68k-linux-gnu gcc-m68k-linux-gnu python3
cd <port> && make image        # out/<port>.101
```

To install:
- Copy the `.101` to the card's `UTILITY` folder over USB (or from the
  kernel's **USB mode**).
- Power on holding REPEAT + UN/REDO for the stock UPDATE MODE, or pick
  **Update mode** from the system menu.
- Choose the file and confirm.

With `launcher.101` in the flash, a port is installed by copying its `.dpa`
(`make app`) to the card's `/APPS`; its system menu's **Programs (SD)** goes
back to the list (`launcher/README.md`).

Most ports also build PC tests and renders with `make host`.

## Licensing

Each port keeps its origin's license:
- ECHOFIELD and the JT-4000 SDK engines: MIT.
- SLOOP: GPL-3.0 (`sloop/LICENSING-SLOOP.md`).
- FatFs: ChaN license. (FreeRTOS, MIT, up to kernel 1.61.)

Not to be published with this repository: the stock TASCAM and Behringer
firmware images. They are kept for study only.
