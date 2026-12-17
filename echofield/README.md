# ECHOFIELD for the TASCAM DP-008EX

A port of [ECHOFIELD FM-1](https://github.com/Philip-Bos/echofield-fm1)
(Philip Bos, MIT), a granular sampler, to the DP-008EX on our kernel
(`../drum_machine/kernel`, 1.59+).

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
| TAPE: wow 2.5 ms and flutter 0.15 ms times TAPE (~1 cent at its default: nothing to hear), saturation x 1 / tanh(sat) (TAPE was a gain of up to 4: louder, not taped) | an insert on the CPU, before the filter (not a send: the dry goes through it). The tape is in whole from TAPE 0.25 (as its mix); the wow, the flutter and the wear follow that, each on its row squared: wow up to +-50 cents (0.55 Hz), flutter up to +-24 cents of its 7.3 Hz sine plus a wandering noise (20 Hz), the wear up to a drop-out a second, -16 dB. The delay centred at 10 ms (moving a row bends no pitch), ramped frame by frame (the FM-1's steps every 8 frames buzzed at these depths). Saturation x 1 / sat: unity for a quiet signal, the peaks squeezed. `host/tapetest` measures it |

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
qemu's own EMAC is wrong). They gave the models' words on the unit, so
the firmware uses the EMAC ones with no check and no fallback; `make
CHECK=1` checks them again at boot (`core/fxk_check.c`, `ef_emac_check`;
a mismatch stops the app with `check fx ... emac: n bad`). The rest of the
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
matches the FM-1's `half_rate` within 0.5 dB down to -70 dB. It runs by
stages over 24-frame blocks, its products on the DSP's EMAC (kernel 1.58);
`host/blktest` compares it word by word with the frame by frame version
(`host/echofx_ref.c`).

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
| TRACK EDIT | SAMPLE (start, end, listen, the input: input, channels, in to fx, in level, in dry, then rec from; jog on "sample" opens the browser: folders and WAVs anywhere on the card, FACTORY in /ECHOFLD/SAMPLES; F1 up, F4 / PLAY pick. A WAV from outside SAMPLES is copied there first, unless a file of the same name and size is there) |
| EQ | SPACE (reverb, echo, shimmer, width) |
| on pages | <<\| / \|>> picks the row, jog changes the value |
| REC 1-8 | notes: the scale degrees of ORACLE's root and scale |
| PLAY | drone on / off |
| STOP | all off |
| REC | record a new source: start or stop (30 s max, 22.05 kHz mono, saved in SAMPLES and used as the source). What it records is SAMPLE's "rec from": `resample` (the output as heard, before MASTER: RSnnn.WAV), `resamp+in` (the same, with the input in the chain while the take runs, as "in to fx" on: RInnn.WAV) or `input` (the input itself, SAMPLE's "input" and "channels": INnnn.WAV from the jacks, MCnnn.WAV from the built-in mics) |
| REPEAT | FREEZE |
| UN/REDO | undo the last preset, RANDOM or undo |
| ASSIGN | tap: RANDOM on the page (on HOME: everything); hold: RANDOM everything; held + PAN k: lock or unlock row k |
| REVERB held + REC 1-8 | punch: FREEZE, REVERSE, OCT+, OCT-, STUTTER, HUSH, BLOOM, SHIMMER |
| REVERB held + <<\| / \|>> / REPEAT | punch: TAPESTOP, SWEEP, THROW |
| REVERB alone | SPACE |
| MENU | system menu (and "Grains max") |

The input (kernel 1.59 `audio_input_*`, `../drum_machine/ARCHITECTURE.md`
§5.7) is a stereo pair (the two built-in mics, or the jacks A / B;
A = left, B = right), each channel with its own gain knob; on the jacks
the hardware LINE / MIC switch comes first. SAMPLE's rows:

| Row | Values |
|---|---|
| input | `jack low / mid / hi` (the INPUT A / B jacks, the codec's gain after the switch and the knobs), `mic low / high` (the built-in mics): the stock INPUT SETTING's levels, both channels |
| channels | `A`, `B` or `A+B` ((A + B) / 2): mono, for the take and for the chain |
| in to fx | `off` / `ON` (jog up / down): the input into the chain, over the drone (`IN` on HOME's status) |
| in level | `off`, `-24` .. `+30 dB` (0 dB: as the codec gives it): the input's level into the chain, before the tape, the filter, the dry and the send. The drone is usually 20-25 dB over a quiet input: raise it here. `off`: none into the chain (its dry alone) |
| in dry | `off`, `-30` .. `+30 dB`: the input clean, straight to the output (past the tape, the filter, the dry factor and the send; after LEVEL, as the rest), at the chain's lag. 0 dB: as loud as the input in the chain at 0 dB without SPACE's dry factor |
| rec from | `resample`, `resamp+in`, `input` (REC above) |

A take from the input: no DC (one pole at ~14 Hz), brought up to -1 dBFS
at the end (+24 dB at most: one jack alone, or a quiet source, comes out
at full level). The gain knobs A / B act as on the stock firmware. On
SAMPLE, and while a take from the input records, row 6 shows the
input's level, L (A) and R (B) side by side (the letter turns to `!`
when that channel reaches the ADC's top): set each knob there.

**In to fx** (`ef_in_mix`): the chosen channels, mono, no DC, are added
to the grains after their gate (PLAY, the keys: the input is not gated)
and before TAPE: through the tape, the filter, the drive and the effect
send (reverb, echo, shimmer), at unity: the knobs A / B set its level
against the drone (the automatic gain then acts on the whole mix). The
render runs 4 blocks (11.6 ms) ahead of the output and the input comes in
real time, so the render reads it a fixed lag behind, measured, not
guessed: for 250 ms after it is turned on the input is silent while the
render keeps its worst slack, then the read position is set 24 frames
(1.1 ms) from running out and it fades in (10 ms). The lag in the ring is
15.7 ms (346 frames; `host/intest`), ~17 ms from the jack to the output
with the codec and the half-band filters. Each second the worst slack is
checked again (an output drop-out makes the lag grow: it moves back
behind a 10 ms fade); a read whose frames are not there (the input lost
some) cuts and measures again. With `resamp+in` the input runs all the
time (silent, its lag kept), so a take starts with it at once. CPU.LOG's
`in` columns: `mx` heard, `w` the worst slack, `lag`, `cut`, `mv`.

The input runs (the kernel's interrupt, ~14,700 a second, and its
decimator) on SAMPLE, while a take uses it, with "in to fx" on, and with
"rec from" `resamp+in`; never otherwise. Its ring is 2 KB in SRAM1's
middle area, its mix loop in SRAM1's top (both empty before; SRAM0 is
full, the crackle went there too).

Files go in `/ECHOFLD`: `SESSION.BIN` (what plays, saved 2 s after a change
and at power off), `PRESETS.BIN` (16 user presets), and `SAMPLES/`. WAV
files are read as 8/16/24/32-bit PCM or 32-bit float, mono or multichannel
(mixed down), up to 96 kHz (anything over 48 kHz is halved), and at most
~23 s at 44.1 kHz.

## Licensing

The engine, the parameters and the presets come from ECHOFIELD FM-1 and
keep its MIT license (`LICENSE`, Copyright (c) 2026 Philip Bos), as does
this port. The factory sounds (`factory/`) are CC0-1.0.
