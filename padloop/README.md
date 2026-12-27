# PADLOOP

The Roland SP-404MKII's workflow (Reference Manual v5.50) on the DP-008EX, on the shared kernel
(`drum_machine/kernel`): the same options, names, values and behaviour; only the controls differ. **`SP404.md`** is the
spec: the control map, what is the same, what differs, what is left out and why. **`MANUAL.md`** (Spanish) is the
user's guide. Version 2.0 brings here what was built for the Zoom R24's PADLOOP, which itself came from version 1.1 of
this one. 1.x projects are read and converted (the old file is kept beside: `PROJECT.V1`).

```sh
make                 # build/pl.bin (kcheck)
make image           # out/padloop.101   (LOG=1: /CPU.LOG, a line a second; CHECK=1: the EMAC checks at boot)
make image SR=22050  # out/padloop22.101: the engine at 22.05 kHz (build22/, projects in /PADLOOP22)
make host            # the PC tests (host/README.md)
make bench           # the EMAC voice loops against their model on the emulated chip (tools/bench/README.md)
```

## What it does

- **80 pads**: 10 banks (A–J) × 8 pads on REC1–REC8 (switches: no velocity). Each pad plays a file of its project (mono
  or stereo, at the engine's rate, 16-bit, any length: in memory up to 1 MB, longer ones streamed from the card) with
  the SP's parameters: SPEED, PITCH, FINE, VOLUME, PAN, BPM, VINYL MODE, VARI MODE (time-stretch, samples in memory),
  groove, bus, start / loop / end, GATE, LOOP (ping-pong), REVERSE, one-shot, envelope, mute group, pad link, FIXED
  VELOCITY; 16 VELOCITY (8 steps), CHROMATIC, Pad MUTE, ROLL, PAUSE, BANK VOLUME, BANK PROTECT, LIVE MODE.
- **Patterns**: 80, 1–64 bars: real-time recording with rehearsal and erase, TR-REC with substeps, HOLD STEP,
  microscope and tap recording, quantize with undo, loop range, DUPLICATE, CROP, EFX and pad-mute motion, 16 chains,
  BOUNCE, MULTIPAD export. A pattern started while another plays waits for its end. A late tick is played late, never
  lost.
- **Sampling**: REC (the input, with INPUT FX), RESAMPLE (the mix), SKIP BACK (12 s at most here), into an empty pad;
  count-in, END Snap, up to 240 s, written straight to the card.
- **SAMPLE EDIT**: start / end on the waveform with zoom and zero-cross snap, TRUNCATE, NORMALIZE, EMPHASIS (new files),
  markers, AUTO MARK, ASSIGN TO PAD, SAMPLE MERGE, tempo detection.
- **Looper** (MARK Function Looper; the pedal is its REC): free or 1/2/4/8 bars (8 s at most), auto-trigger, PLAY-RATE,
  overdub with feedback, undo / redo.
- **Effects**: the manual's 46 on BUS 1–4 and the input, routing TYPE A / B, side chain, favorites, DIRECT FX, EFFECT
  GRAB, MUTE BUS (`core/mfx.c` the parameters, `core/mfxcf.c` the processors, on the CPU). The kernel's DSP effect
  stays as an extra: a send or an insert of the whole mix.
- **Projects**: 100 (`/PADLOOP/P00 .. P99`), saved 3 s after a change (a pad hit only selects and does not trigger a
  save). A save writes `PROJECT.BIN` only: every sample is already a file of the folder (`S0001.WAV`.., written when
  it came in: import, take, skip back, loop, edit) and two pads can share one. Files no pad uses are removed at the
  save. Save as copies the files into the other folder; new project empties the slot it is made in.
- **WAV import**: any rate from 4 to 192 kHz, 8/16/24/32-bit or float, mono or stereo, any length. It runs in the
  background (a task below the UI): the pads and the UI go on, the pad takes the file when it is done (home screen:
  `IMPORT A1 42%`). The rate is converted once there with a windowed sinc (the drum machine's kernel, ~80 dB), 24-bit
  and float with TPDF dither. USB, power off and project operations wait for it. **A project folder without
  `PROJECT.BIN` loads its `A1.WAV .. J8.WAV` files as pads** (imported into `S*.WAV` at that load), so you can build
  a kit on the PC.

Not implemented: DJ mode, the sound generator, MIDI and CUE (this unit has neither), pad velocity (`SP404.md`).

## Panel

The full map is in `SP404.md` §0 and `MANUAL.md` §2. All of it is in one file, `ui/keymap_dp008.c`: the rest of the UI
names the SP's controls (`ui/spkeys.h`), never a key of this unit, so another device needs only its own key map.

## Design (PORTING.md, OPTIMIZATIONS.md)

- **Engine rate: a build option** (`core/plrate.h`, `PL_SR_HZ`; `make SR=`). **44.1 kHz** by default, as the drum
  machine: the whole band, the DSP effect at divider 1; one render call a DMA block (kernel 2.2 `AUDIO_CHUNK=128`), the engine's block 128 frames (64 at 22.05 kHz), every event at its frame (OPTIMIZATIONS.md §2h).
  **SR=22050**: the kernel's half rate (PORTING rule 6: the output brought up to 44.1 kHz, the input down;
  `AUDIO_HALF_ONLY`), half the CPU per voice and twice the seconds of memory, samples cut at ~10 kHz. The skip-back
  and looper limits keep the same memory at both (12 / 8 s, 25 / 16 s). Each rate has its own build folder, image
  and card folder (`/PADLOOP`, `/PADLOOP22`): a project's samples are at its build's rate. Emulator, 16 voices
  (`emu_play.sh`): 50 % of the CPU at 44.1, 37 % at 22.05.
- **Every per-sample product on the EMAC** (`core/plmath.h`, `cf_q15` / `cf_q31`): voices, effects (the sine
  table copied into SRAM1), looper, input, metronome. **The hot code and every word it touches a block in SRAM**
  (found with `dp8`'s `EMU_SDRAM`), the audio callbacks included; **the SDRAM by 16-byte lines only**, at any offset
  (`sd_put`, `sd_view`): takes, skip back, looper. OPTIMIZATIONS.md §6d.
- **Voices on the CPU, send effects on the DSP.** Voice mixing uses the drum machine's EMAC span loops
  (`mixspan_cf.S`) in SRAM0. Each voice's sample window is staged from SDRAM into SRAM by 16-byte lines
  (`cf_lines`). Reverse plays through the same loops with negative steps (`core/plcheck.c` checks that case;
  `CHECK=1` boot check, no fallback).
- **Samples the drum machine's way** (OPTIMIZATIONS.md §6, PORTING rule 28):
  - every file is written by `ui/wout.c`: preallocated contiguous (`f_expand`), 32 KB writes at 32 KB offsets,
    `.part` renamed when whole;
  - reads are 32 KB at cluster-aligned offsets, the bytes swapped by the SD loop straight into place
    (`sd_read_le16` through a fast-seek map, `ui/sfile.c`), so a load is only a read;
  - a sample in memory is a 16-aligned pool block with `PL_PADF` zero frames after it (the interpolation's next frame);
  - a sample over 1 MB (or when the pool runs short) is **streamed**: the pad keeps a head (the region's first
    170 ms, in play order: forward, reverse, loop, ping-pong) and a ring of 64 KB a voice, 8 streams, filled by the
    disk task (`ui/disk.c`, priority 5) through `core/strm.c`; the head is made again 250 ms after the region stops
    moving;
  - DMA3 copies the next voice's window into SRAM1 (`ui/prefetch.c`, the drum machine's, line-rounded, BWC 1) while
    the CPU mixes the current one; a DMA error stops the app;
  - a take (REC / RESAMPLE) goes through a 64 K-frame ring to the card by the disk task: no take is limited by memory.
- **The whole render path is in SRAM** (`.sram.text`, `.sram1.text`) and makes no libc calls (built with
  `-fno-tree-loop-distribute-patterns`). The effects use the EMAC SVF (`dsplib/flt_svf`).
- **The effects run on the CPU** (`core/mfxcf.c`), one instance a bus and one for the input, nothing when off. Their
  small state is in SRAM, their delay lines in the pool (taken when an effect that needs one is chosen, by the UI task).
  Cost, emulator, over a loop playing (4 %): most 4–20 %; Cloud Delay ~50; Hyper-Reso, Ha-Dou, Reverb, SX Reverb
  35–40; SBF ~25. Two heavy ones do not fit: the guard sheds only voices, so it says `CPU: EFX too heavy`.
- **CPU guard** (shared with ECHOFIELD / SLOOP): the oldest voices are shed above 90 % worst / 75 % mean, and right
  after a dropout.
- **No 64-bit arithmetic** anywhere it links (no `__muldi3` / `__udivdi3`).
- The import's sinc runs in SRAM too (`rs_run`, `decode`, `emit` in `.sram1.text`; window, row and buffers in SRAM1;
  `rs_dot`, 8 taps a turn on the EMAC, its C model in the kernel's `dsplib/rsdot.c`, `CHECK=1` boot check).
- Logs go in the card's root: `/CPU.LOG` (LOG=1 builds) holds one line a second (load, voices, engine parts,
  prefetch `pf`/`hit`, streams `ss`, take `tk`, input, peaks, DSP, tasks), plus `!` events (load, import, take,
  save with their times) and `#` state changes.

## Files

| path | what |
|---|---|
| `core/pl.h`, `core/engine.c` | the engine: pads, voices, commands, beat clock, sequencer, rolls, metronome, capture, skip-back, looper, input |
| `core/mfx.[ch]`, `core/mfx_wire.h` | the SP's 46 effects: names, parameters, ranges, how a value is shown |
| `core/mfxcf.[ch]` | the effects' processors on the CPU (EMAC) |
| `core/bpmdet.[ch]` | tempo detection, 32-bit arithmetic |
| `core/seq.[ch]` | pattern editing: quantize, insert, erase, copy, double |
| `core/smp.[ch]` | sample tools: peaks, normalize, tempo guess, chop equal / by attacks |
| `core/plcheck.[ch]` | the EMAC span loops against their model, reverse included |
| `ui/app.[ch]`, `ui/appi.h` | the UI: pages, menus, panel, CPU guard, session; what its other files use |
| `ui/spkeys.h`, `ui/keymap_dp008.c` | the SP's controls, and this unit's keys, LEDs and knobs as them |
| `ui/ptn.c` | TR-REC, microscope, quantize, chains, pattern copy, BOUNCE |
| `ui/smpedit.c` | markers, AUTO MARK, ASSIGN TO PAD, SAMPLE MERGE, zoom |
| `ui/efx.c` | what each bus has, favorites, EFX SETTING |
| `core/strm.[ch]` | the stream reader: a streamed pad's frames in play order into its ring (the disk task) |
| the kernel's `dsplib/rsdot.[ch]` | the import sinc's dot product: EMAC, its C model and check |
| `ui/proj.c` | projects: `PROJECT.BIN`, the samples (files, heads, streams), clean-up |
| `ui/wav.[ch]`, `ui/browse.c` | WAV import (sinc), reads, writes, copies, peaks; the file browser |
| `ui/sfile.[ch]`, `ui/wout.c` | reads by cluster through a fast-seek map; the writer (`f_expand`, 32 KB, `.part`) |
| `ui/disk.[ch]` | the disk task: stream reads, take writes |
| `ui/bgimp.[ch]` | the import task (below the UI) |
| `ui/prefetch.[ch]` | DMA3: the next voice's window into SRAM1 |
| `ui/cpulog.[ch]` | `/CPU.LOG` |
| `ui/mixsel.c` | the span loops in use and their boot check |
| `kboot/`, `tools/` | the boot loader copy, payload packer, SRAM report; `tools/bench/` (README) |
| `host/` | PC tests (README) |
