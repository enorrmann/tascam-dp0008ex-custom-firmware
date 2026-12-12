# ECHOFIELD for the TASCAM DP-008EX

A port of [ECHOFIELD FM-1](https://github.com/Philip-Bos/echofield-fm1)
(Philip Bos, MIT), a granular sampler, to the DP-008EX on our kernel
(`../drum_machine/kernel`, 1.54+).

    make image      out/echofield.101
    make host       PC tests against the FM-1's engine (host/README.md)
    make bench      qemu: the loops (integer and EMAC) vs their C models, instructions per function

Hold no key at power on: ECHOFIELD. Hold any key: the stock firmware.

## Port

| FM-1 | DP-008EX |
|---|---|
| float engine, 2 cores at 360 MHz | fixed point (Q16 parameters, Q15 audio) on one 140 MHz ColdFire without an FPU |
| ADPCM source decoded per grain from flash | 16-bit PCM in SDRAM; every grain copies 256-sample blocks into its own SRAM cache, shared: a block another grain holds is read there |
| 32 grains | 24 max (default 16; the CPU guard sheds grains on the worst block over 90 %) |
| 44.1 kHz | the engine at 22.05 kHz (`core/efrate.h`; the kernel's half rate: a half-band FIR back to 44.1, flat to 8.6 kHz): half the work a second; on the unit it removed the drop-outs every preset had at 44.1 kHz |
| echo, FDN reverb, shimmer at 22 kHz | a module on the effects DSP (`dspfx/echofx.c`), fed by the effect send, at rate divider 2; echo line at full rate (12-bit packed) |
| automatic gain, limiter, LISTEN, RESAMPLE after the reverb | `ef_post`, on the kernel's `audio_post` hook (the dry mix + the DSP return) |

Optimizations specific to the platform (no data cache, 16-bit SDRAM,
EMAC; the rules: `../PORTING.md`): the per-sample loops are ColdFire
assembly in SRAM0, their multiplies on the EMAC (signed fractional mode:
the Q shifts are free, left and right in different accumulators):
the grains (`core/grain_emac.S`) and the effects chain and `ef_post`
(`core/fx_emac.S`: play gain + DC blocker + tape write, tape read /
saturation / tone / wear / mix, hiss, drive + send + dry, the output
stage). Each has its C model (`core/fxk.h`), the PC build's code and the
reference both versions must match word for word, and an integer version
(`grain_cf.S`, `fx_cf.S`). `make bench` checks both against the models in
qemu, the EMAC one on the EMAC model (`../drum_machine/kernel/tools/emacsim`:
qemu's own EMAC is wrong). At boot the unit checks the EMAC loops against
the models again (`core/fxk_check.c`, `ef_emac_select`; log line
`emac fallas in . tape . hiss . out . post . grain .`) and uses each
one only if it is exact, the integer one otherwise. The rest of the
per-sample code is compiled at -O2 into SRAM0 (`EF_HOT`); the state lives
in SRAM (`EF_FASTD`, `EF_S1`, `EF_S1H`). The window and the pan are linear
ramps over 8 to 32 samples. The SVF filter is dsplib's EMAC one, updated
every 8 samples. A divide only runs when a run reaches the end of a block;
the control rate's divides take one or two hardware steps (`udivs`). The
CPU guard measures the render and `ef_post` together, per block: a grain
off when the worst block of 200 ms is over 90 % or the mean over 75 %, two
over 100 % or after a drop-out; back under 75 % / 60 %. The title shows
the worst block's %; the home page's row 5 `g` the grains (`!` some shed),
`a` the mean %, `x` the drop-outs (the kernel's underruns) since the preset.

The rate: every constant that depends on it is written from `EF_SR`
(`core/efrate.h`; the asm's coefficients `FXK_*` there too, the models
in `core/fxk.h` use the same). The PC build at 44.1 kHz:
`make -B SR=44100` in `host/`.

Checked on PC (`host/`): every factory preset is within ~1 dB RMS and 0.35
octave of spectral centroid of the FM-1's float engine (at 22.05 kHz
against the reference cut at 10 kHz: `REF_LP=10000 ./allpresets.py`). The DSP module
matches the FM-1's `half_rate` within 0.5 dB down to -70 dB.

## Panel

| Control | Function |
|---|---|
| faders 1-8 | POSITION, TEXTURE, SCATTER, DRIFT, EVOLVE, HARMONY, ATTACK, RELEASE |
| REV knobs 1-8 | REVERB, ECHO, CUTOFF, RESONANCE, TAPE, SHIMMER, WIDTH, PITCH |
| PAN knobs 1-8 | the open page's rows 1-8 (presets and mode: jog only) |
| MASTER | output level |
| HOME | preset screen: jog picks a preset (it loads when the jog stops), <<\| / \|>> = mode. HOME again opens the preset menu (store, rename, delete, init, random name, random patch: RANDOM everything but the locked rows, factory reset: erases the 16 user presets and the locks, loads F01; the samples on the card stay) |
| F1-F4 | SOUND, GRAIN, COLOUR (filter, tape), KEYS (attack, release, gate/latch, octave, grains) |
| METRO | ORACLE |
| TRACK EDIT | SAMPLE (start, end, listen; jog on "sample" opens the browser: folders and WAVs anywhere on the card, FACTORY in /ECHOFLD/SAMPLES; F1 up, F4 / PLAY pick. A WAV from outside SAMPLES is copied there first, unless a file of the same name and size is there) |
| EQ | SPACE (reverb, echo, shimmer, width) |
| on pages | <<\| / \|>> picks the row, jog changes the value |
| REC 1-8 | notes: the scale degrees of ORACLE's root and scale |
| PLAY | drone on / off |
| STOP | all off |
| REC | RESAMPLE: start or stop (30 s max, saved as SAMPLES/RSnnn.WAV and used as the source) |
| REPEAT | FREEZE |
| UN/REDO | undo the last preset, RANDOM or undo |
| ASSIGN | tap: RANDOM on the page (on HOME: everything); hold: RANDOM everything; held + PAN k: lock or unlock row k |
| REVERB held + REC 1-8 | punch: FREEZE, REVERSE, OCT+, OCT-, STUTTER, HUSH, BLOOM, SHIMMER |
| REVERB held + <<\| / \|>> / REPEAT | punch: TAPESTOP, SWEEP, THROW |
| REVERB alone | SPACE |
| MENU | system menu (and "Grains max") |

Files go in `/ECHOFLD`: `SESSION.BIN` (what plays, saved 2 s after a change
and at power off), `PRESETS.BIN` (16 user presets), and `SAMPLES/`. WAV
files are read as 8/16/24/32-bit PCM or 32-bit float, mono or multichannel
(mixed down), up to 96 kHz (anything over 48 kHz is halved), and at most
~23 s at 44.1 kHz.

## Licensing

The engine, the parameters and the presets come from ECHOFIELD FM-1 and
keep its MIT license (`LICENSE`, Copyright (c) 2026 Philip Bos), as does
this port. The factory sounds (`factory/`) are CC0-1.0.
