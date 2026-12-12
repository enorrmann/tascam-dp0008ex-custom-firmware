# SLOOP for the TASCAM DP-008EX

A port of SLOOP (`../../sloop-fm1`, the FM-1 groovebox: three synth
parts and a drum track, step / live recording, punch-in effects, sections
and a song arranger; GPL-3.0, Leo Kuroshita / Hügelton Instruments) to the
DP-008EX on our kernel (`../drum_machine/kernel`, 1.55+).

    make image      out/sloop.101, and out/sdroot/SLOOP/SAMPLES.BIN for the card
    make -C host    PC tests against SLOOP's own host render (host/README.md)
    make image LOG=1   the same with the kernel log and /SLOOP/CPU.LOG: a line a second, the whole CPU,
                       SLOOP's render by section, the UI, voices, engines, each task's share (columns: ui/cpulog.c)
    tools/bench/run.sh the render in qemu: instructions by function, the code a block runs (tools/bench/README.md)

Copy `out/sdroot/SLOOP/SAMPLES.BIN` to `/SLOOP/` on the card (the sample
sets: they do not fit the image; without it the SAMPLE and GRAIN engines
are silent and the screen says "Samples: missing" in the menu).

Hold no key at power on: SLOOP. Hold any key: the stock firmware.

## Port

| FM-1 | DP-008EX |
|---|---|
| 44.1 kHz, two cores | 22.05 kHz on one 140 MHz ColdFire (the kernel's half-rate mode: render and post at 22.05 kHz, a half-band upsampler to 44.1 kHz) |
| integer engine | the same code (`core/`, SLOOP's, unity build `port/sloop.c`), every per-sample and per-block constant made rate-true (below) |
| delay and reverb in `fx_buses` | a module of the effects DSP (`dspfx/sloopfx.c`): the same delay line and FDN reverb, lengths halved; the chorus stays on the CPU |
| 8 voices | 8, lowered to 2 while the CPU is over 88 % (back at under 70 %) |
| samples in flash | `/SLOOP/SAMPLES.BIN` loaded into SDRAM at boot |
| 64-bit helpers of libgcc | `port/lib64.c` (32 x 32 hardware paths) |

The rate: the tables (`tools/gen_tables.py`, `SLOOP_FS=22050`) are
generated at the render rate; what the core counts in samples or blocks
is converted where it is (`FS * 2 == 44100` blocks, marked "DP-008EX"):
the limiter's hold and release, the DC blockers and low cuts, the track
INSERT's delays, phaser coefficients and CRUSH hold, DIST's filters, the
formant filters, GRAIN's grain length and decode budget, WHEEL's fold
point, rotor and click, LOFI's sweep / arpeggio / vibrato and filter,
SAMPLE's tone filter, NOISE's drift and dust rate, PHYS (the modal Q per
cycle, the string loop's DC blocker, dispersion threshold, burst level and
loss pre-warp, the sympathetic strings' RT60).

Memory: the 5249 has no data cache; everything read every sample is in
SRAM: the tracks and their voices, the drums, the engines' state
(arenas in SRAM1), the mix buses, the INSERTs, the limiter, the filters,
the slicer, the punch-in state, the sine and tanh tables (`SL_S0`,
`SL_S0R`, `SL_S1`, `SL_S1H` in `port/plat.h`; `tools/sramsize.py
build/sl.elf` shows the use). The rest of what the audio reads every block
(`song`, the DC blockers' and the master's states, `IMA_STEP`, `SVF_G`,
`LEVEL_Q12`, FM6's envelope tables, ~6 KB in ~190 objects) is found by
`tools/hotdata.py` and moved to SRAM0 at link time (`build/hot_list.txt`
says what and who reads it). The scratch buffers written before they are
read (the mix accumulators, the chorus line, the drum buffers) are in
SRAM1, zeroed by `sl_init`.

Only hot things are in SRAM (PORTING.md rule 19). The rest moved out:
- The tracks' sequencer data (pattern, micro, locks, fills, the held
  steps) is in the SDRAM: `trk_sq[]`, `TSQ(t)` in `core/core.h`.
  `make -C host seqcheck` checks it through a project file and back.
- The INSERTs' state (4 KB) is in SRAM1's middle area (`SL_S1M`), the
  limiter in SRAM1 high.
- The code that runs every block is in SRAM, out of the I-cache's
  refills (rule 18). `Makefile` names the functions: `HOT1` goes to
  SRAM1's top 12 KB, `HOT0` to SRAM0. They are now the drums, FM6's render,
  the slicer, the DJ filter's coefficients, the part mixer and the output
  stage. `tools/bench/run.sh` shows the code each block runs.

The loops on the EMAC (`port/slk.h`, PORTING.md rules 2, 3, 12): FM6's
operators and voice output (one 64-bit product a sample each in the
core: `__muldi3` on the ColdFire) and the SAMPLE voice (ADPCM decode,
interpolation, drive, tone, level). Each has its C model (the core's
code), an integer form (the fallback) and the EMAC form, checked in qemu
(`tools/emac/check.sh`) and on the chip at boot (`slk: emac` in the log).
The PC build runs the models, and `host/golden.py` checks that every engine
renders the same as before. The other 64-bit products (FM6's per-block
pitch and levels, the limiter, the click) use the kernel's intrinsics
(`drum_machine/kernel/dsplib/cfint.h` through `port/plat.h`). The boot
log line `slk:` also reports `cfint` (their EMAC check).

Checked on PC (`host/`): the port at 44.1 kHz is sample-identical to
SLOOP's host render; at 22.05 kHz 143 of the 153 factory presets (as
chords, with their sends) are within 1.5 dB RMS and 0.3 octave of
centroid. The rest: DIGITAL's high-feedback presets (CLAV, TRAP BELL)
alias more at 22.05 kHz (brighter); a few PHYS strings are darker
(the 44.1 kHz loop's highs); NOISE's LFSR presets ~2 dB apart.

## Panel

| Control | Function |
|---|---|
| F1-F4 | select track 1, 2, 3, DRUMS (the pads play it, the pages edit it) |
| faders 1-4 | levels of tracks 1, 2, 3 and the drums |
| faders 5-8 | attack, decay, sustain, release of the selected track |
| REV knobs 1-8 | rev send, dly send, cutoff (the engine's tone control), resonance, env amt, lfo rate, lfo amt, glide |
| PAN knobs 1-8 | the open page's rows 1-8 (sound, engine, octave: the jog only) |
| MASTER | output level |
| on pages | <<\| / \|>> picks the row, the jog changes it; a page key again opens its group's next page |
| HOME | SOUND: the sound, the engine, the octave, the engine's eight values |
| PHANTOM | ENV, LFO, LFO 2 |
| TUNER | SCALE, VOICE |
| RECMODE | ARP |
| EQ (or REVERB tapped) | MIX, SPACE (delay, reverb, chorus), FX (dist, insert), SLICER |
| METRO | TEMPO, MASTER (dust, duck, dj filter, roll, drum level and sends) |
| INPUT | TEXTURE |
| TRACK EDIT | STEPS (drums: a grid the pads toggle; synths: notes from the pads, REPEAT = rest) |
| I/O | SONG: sections A-D (load, store, clear), loop / song, the song's steps, projects (save, load, new: REC runs the row) |
| REC 1-8 | synths: C4..C5 on the scale; drums: sounds 1-8 / 9-16 (<<\| / \|>> on HOME) |
| PLAY / STOP | play / stop; STOP stopped: all notes off |
| REC | record (stopped: armed, the first note starts it); held 1.5 s: the track's pattern cleared |
| REPEAT held | note repeat (the pads roll) |
| UN/REDO | tap: undo / redo; held + pads: erase those notes |
| REVERB held + REC 1-8 | punch-in effects (<<\| / \|>>: 4 banks of 8) |
| ASSIGN held + REC 1-4 | mute tracks 1-4 |
| MENU | system menu |

The title shows the track, the page and the CPU load (`!`: an overload in
the last 2 s). Nothing on the screen moves by itself: a redraw costs audio
CPU.

Files in `/SLOOP`: `SAMPLES.BIN`, `SESSION.BIN` (what plays, the sections
and the song; written 3 s after a change and when MENU opens),
`PROJ01.SLP` .. `PROJ16.SLP` (saved projects).

## Licensing

SLOOP's code, presets and generators keep their licenses (GPL-3.0; the
PHYS models MIT, DaisySP; `LICENSING-SLOOP.md`); this port is GPL-3.0.
