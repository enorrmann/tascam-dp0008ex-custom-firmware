# JT-4000 on the DP-008EX

A polyphonic synth modelled on the Behringer JT-4000 Micro, running on the
custom kernel of `../drum_machine/kernel` (same boot path: kboot, F1+F4
held = stock firmware).

Source of the JT-4000 facts: the 64-byte preset record, the CC map and the
SysEx format of the stock firmware 1.1.5, as documented in
[HelgeSverre/jt4000-sdk](https://github.com/HelgeSverre/jt4000-sdk)
(`docs/FIRMWARE-MAP.md`, `docs/SYSEX.md`). Those docs do not cover the stock
DSP, the arpeggiator or the settings menu, so the sound engine and the
arp / sequencer here are this port's own (see "What is invented" below).
The factory bank is the JT's own, read out of the stock firmware image.

```
make            build/jt.bin
make image      out/jt4000.101   (flash like the drum machine's image)
make host       PC tests + WAV renders in host/out (every factory preset, arp, seq, unison)
LOG=1 / TEST=1  kernel log / kernel test screens, as in the drum machine
```

The ported engines in the image: `ENGINES` in the Makefile (now `trance acid
wavetable soundbox`; the JT-4000 engine is always in).  The others stay in
`eng/` and build again with e.g. `make image ENGINES="trance acid zapbox"`.
ENGINE.BIN keeps the engine by name, so a build without it starts the JT-4000.
The engines with voices (TRANCE, WAVETABLE, SOUNDBOX) run under a CPU guard
(`xeng.h`): over 85 % of the block's time
the oldest voice fades out fast and the polyphony drops by one.

## Sound engine (`core/synth.c`)

Per voice: OSC1 (OFF, TRIANG, SQUARE, PWM, SAW, SUPSAW, FM, NOISE), OSC2
(OFF, TRIANG, SQUARE, PWM, SAW, NOISE), coarse ±12 st, fine 0..+100 ct,
ring mod (switch + amount), balance; 24 dB ladder VCF (kernel dsplib, EMAC)
with its ADSR and amount; VCA ADSR; portamento (PORT) or glissando (GLIS).
Global: LFO1 (TRIANG / SQUARE / S&H → pitch or VCF), LFO2 (→ PWM / OSC1
param, extra destinations below).

- Saw and pulse are band-limited (polyBLEP); supersaw = 7 saws, OSC1 Param =
  detune (and side level); FM = sine phase-modulated by OSC2 (OSC1 Param =
  depth), or by itself when OSC2 is OFF (Param = feedback).
- Poly (1..16 voices, 4 like the JT; MENU → Polyphony or SETTINGS → Voices), Mono (last-note, legato) and Unison
  (all voices on one note, detuned), stereo spread (SETTINGS Spread, 0 =
  all centre: mono centred, unison voices fanned out evenly, poly by the
  key, C4 centre and two octaves down / up = full left / right).
- 44.1 kHz, sub-blocks of 16 frames; oscillators, mixing and the VCA in
  SRAM0. A CPU guard drops one voice when a block takes over 85 % of its
  time (shown as "CPU n" on the home screen) and gives it back after ~1 s.
- DSP effects (reverb, delay, revdly...) of the kernel: per-preset sends A
  (reverb) / B (delay).

## Presets and files

Preset = the JT-4000's 64-byte record. Banks and presets travel as JT-4000
SysEx in both directions:

| File | |
|---|---|
| `/JT4000/BANK.SYX` | the 32 presets, JT-4000 "all presets" dump (cmd 10). Written with the factory bank at the first boot. |
| `/JT4000/SYX/*.syx` | ASSIGN → Import: a bank dump (replaces the bank after asking) or a single preset (cmd 15, into the edit buffer: Store to keep it). A raw 2048-byte bank also works. |
| `/JT4000/SYX/BANK_JT.SYX`, `<NAME>.SYX` | ASSIGN → Export, with this port's extras cleared (safe for a real JT-4000). |
| `GLOBAL.BIN`, `SEQ.BIN`, `FX.BIN` | settings, the 8 sequences, the DSP effect (saved 2 s after a change, before the system menu and at power off). |

Extras of this port live in bytes the JT-4000 does not use (23..30), where
0 = the JT's behaviour, so a real JT dump sounds the same here: filter type
(ladder / acid 18 dB / warm), key tracking, LFO2 destination (PWM, pitch,
VCF, VCA), analog drift, FX sends A / B, filter envelope invert, level trim.
They show a `+` on the parameter pages.

## Panel

| Control | |
|---|---|
| REC1-8 | keyboard: the degrees of the scale from the key (SETTINGS: Key, Scale, Octave) |
| Faders 1-8 | F.Attack F.Decay F.Sustain F.Release, Attack Decay Sustain Release |
| PAN 1-8 | Cutoff, Resonance, Env Amt, LFO1 Speed, LFO1 Amt, LFO2 Speed, LFO2 Amt, Portamento |
| REVERB 1-8 | OSC1 Wave, OSC1 Param, OSC1 Tune (±24 st; a real JT gets ±12 on export), OSC2 Wave, OSC2 PWM, OSC2 Tune, OSC2 Fine, Balance |
| MASTER | output level |
| HOME | preset screen: jog = preset (edits are dropped, as on the JT), <<\| \|>> = octave |
| F1-F4 | OSC / LFO / VCF / VCA pages: jog = row, <<\| \|>> = value -/+, REC (or the same F key) = edit, then jog = value |
| METRO | ARP page (Arp, Mode up/down/up-down/random/as played, Octaves, Rate 1/4..1/32 + triplets, Gate, Latch, Tempo, Swing); METRO again = arp on/off |
| REPEAT | arp latch on / off |
| TRACK EDIT | step sequencer: jog = step, REC = step record (pads write and advance), <<\| \|>> = note -/+, F1 rest, F2 tie, F3 accent, F4 length / rate / gate / slot / copy / clear / keys transpose |
| PLAY / STOP | sequencer start / stop; STOP when stopped = all notes off (also clears the latch) |
| EQ | SETTINGS: voice mode, voices, unison detune, spread, legato, key, scale, octave, tune, chord memory (Chord, Notes, Learn: press the chord on the pads), seq transpose, CPU load |
| REVERB | DSP effect screen (kernel fxui) |
| ASSIGN | preset menu: store, rename, revert, init, import / export .syx, factory bank |
| UN/REDO | compare: stored preset ↔ your edits (LED on = edited) |
| MENU | system menu (USB mode, restart, power off...) |

Knobs work in "jump" mode: a knob changes its parameter only when it moves.

## What is invented

The JT-4000's stock DSP and its envelope / LFO curves are not decoded. Here:

- envelope times 0..99 → 1 ms .. 10 s (cubic: 30 ≈ 0.28 s, 50 ≈ 1.3 s); LFO
  speed 0..99 → 0.05 .. 40 Hz; portamento 1..99 → 4 ms .. 3 s;
- LFO wave 3 = S&H (the stock name table is TRIANG SQUARE SAWT RAMP S&H, the
  preset allows 0..2: not decoded which), LFO1 destination 0 =
  pitch, 1 = VCF; LFO2 → PWM by default;
- the factory bank is the JT-4000's own (read out of the stock firmware
  image, `tools/gen_factory.py`); how it sounds depends on the curves above;
- arp, sequencer, chord memory, scale keyboard, unison and the extras above
  are this port's design (the JT's own arp / settings block at EEPROM
  0x7F40 is undocumented).

## Ported engines (`eng/`)

MENU → Engine (also SETTINGS → Engine, and ASSIGN → Engine) switches the synth between the
JT-4000 engine and an engine ported from the SDK; the choice and the
engine's values are kept in `/JT4000/ENGINE.BIN`.

**TRANCE** (`eng/trance.c`, from `engines/sdk/examples/trance`, MIT): 4
voices of supersaw (7 saws) / saw / square + sub, a resonant SVF with its
envelope, a trance gate, riffs and an arpeggiator, a tempo-synced tape
delay and a reverb; no analog filter after them (its own filters only).
The delay and reverb are the DSP effect picked with the REVERB key, fed
by the preset's rev send / dly send (EQ = MIX page, REVERB knobs 1 / 2).
It is fixed point (no FPU on the MCF5249): Q20 audio,
Q30 envelopes, the SVF on the EMAC, render in SRAM, any sample rate (44.1
kHz here; the SDK runs at 32 kHz). `make -C host trance` compiles the
SDK's float original next to it and compares them at 32 kHz: the same
output to 53-69 dB for the first 300 ms of every preset, same level.

Panel with TRANCE: jog = row (EDIT: value), <<| |>> = -/+, F1/F2 =
page, F3 = next preset, F4 / REC = EDIT, PAN 1-8 = the page's rows,
faders = filter envelope (1-3) and amp envelope (5-8), REVERB 1-8 = rev
send, dly send, cutoff, resonance, env amt, lfo rate, lfo>cut, glide
(KNOB_ASSIGN.md), REC1-8 = keys (playing
a key starts the riff or arp), STOP = all off, ASSIGN = engine and
preset menu, MASTER = level. RIFF page, play = tracker: the JT's TRACK
EDIT tracker (J-6 chords and phrases, the same patterns in /PATTERNS)
plays TRANCE instead of its riffs / arp: TRACK EDIT opens it (again: the
pattern menu), PLAY / STOP start and stop it, the pads play straight,
and the trance gate and the DSP delay follow the tracker's tempo.

## Layout

| | |
|---|---|
| `core/jt.h` | patch format, parameters, API |
| `core/patch.c` | parameter table + CC map, validation, factory bank, SysEx, settings |
| `core/synth.c` | voices, oscillators, filter, envelopes, LFOs, CPU guard |
| `core/player.c` | keys, chord, arpeggiator, sequencer, clock (audio context, command queue) |
| `ui/app.c` | screens, panel, files |
| `eng/xeng.h`, `ui/xeng_ui.c` | the ported-engine interface and its screen |
| `eng/trance.c` | TRANCE (SDK trance example, fixed point) |
| `core/factory.c` | the stock factory bank (generated) |
| `host/` | PC tests; `make test_sbgrains`: SOUNDBOX's grains on the DSP against `xd_grains_next`, word for word |
| `dspfx/` | the engines' own DSP modules: `gatevrb` (GATEHOUSE), `spiral` (ZAPBOX, OVERRIDE), `sbgrains` (SOUNDBOX: revdly + its grain cloud on the link's third send, kernel 1.58 `FXH_MUX`) |
| `engines/` | every engine of jt4000.vercel.app (SDK sources, builds, stock images) to port later: `engines/README.md` |

Kernel services used (and added for this, kernel 1.53): `dsplib`, `kfile`,
`ctl`, `fxui` — see `../drum_machine/ARCHITECTURE.md` §12.

## Not verified on the unit yet

Everything here was tested on the PC only (`make host`: SysEx round trip,
pitch within 0.2 ct, arp timing, levels, filter at full resonance). To
check on the unit: the CPU load with 4 / 8 / 16 voices and supersaw (SETTINGS →
CPU / Voices), the knob mapping, and the level of the factory sounds.
