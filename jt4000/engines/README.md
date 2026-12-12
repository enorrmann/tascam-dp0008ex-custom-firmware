# Engines for porting to the DP-008EX JT-4000

Everything https://jt4000.vercel.app/ offers (its `firmware/manifest.json`,
downloaded 2026-12-10, every file checked against the manifest's SHA-256),
plus the source of the SDK engines.

| Folder | What |
|---|---|
| `sdk/` | source of [HelgeSverre/jt4000-sdk](https://github.com/HelgeSverre/jt4000-sdk) `sdk/` (MIT, `sdk/LICENSE`): `examples/<engine>/` per engine, `include/` + `src/` = its DSP library (`jt_dsp.h`: oscillators, SVF, envelopes, LFO, reverb, grains, tape...) and the hardware layer of the JT-4000 (STM32G431, float, 32 kHz) |
| `sdk-web/` | the site's simulator (runs the engines' `.wasm` builds in a browser) |
| `bin/` | the site's builds: `<engine>.bin` (JT-4000 flash image) and `<engine>.wasm` (simulator). Reference for how each engine should sound: open the site, or `sdk-web/`. |
| `stock/` | Behringer's stock images as distributed (`*_CRY_*.bin`, encrypted) |
| `stock/decrypted/` | the same, decrypted (`tools/stock_decrypt.py`: Speck-64/128 CBC, key from the SDK's docs/FIRMWARE.md). Image loads at 0x08008000. |
| `stock/FACTORY.SYX` | the factory bank found in the stock image (`../tools/gen_factory.py`), now this port's factory bank (`../core/factory.c`) |
| `docs/` | the SDK's reverse-engineering notes (FIRMWARE-MAP, SYSEX, FIRMWARE, VERSIONS, HARDWARE...) |

Stock firmware: Behringer's copyright. Kept here for study only; do not
publish it with this repository.

Porting notes: the SDK engines are float C at 32 kHz with a 128x32 OLED,
16 touch keys, 2 knobs and an analog filter after them. On the DP-008EX
(ColdFire, no FPU, 44.1 kHz) they need fixed point (see `../../drum_machine/kernel/dsplib`),
the panel mapped to the pads / faders / knobs, and the analog filter
replaced by the dsplib ladder.

## Engines

| Engine | Kind | Description | Source |
|---|---|---|---|
| drone | sdk | An additive drone: the 16 keys are 16 partials | `sdk/examples/drone` |
| choir | sdk | A pad made from frozen speech, up to four voices | `sdk/examples/choir` |
| strum | sdk | A 16-string physical-modeled strumplate, autoharp and MIDI harp | `sdk/examples/strum` |
| wavetable | sdk | A four-voice Virus wavetable synth with 3D OLED visualization | `sdk/examples/wavetable` |
| trance | sdk | A supersaw with a trance gate and built-in riffs | `sdk/examples/trance` |
| spore | sdk | A genetic pocket Synplant: breed 16 mutant branches around a living spore | `sdk/examples/spore` |
| bioswarm | sdk | An alien forest and insect physical modeler: vocal tract, chitin swarm and noise wind | `sdk/examples/bioswarm` |
| rungler | sdk | A pocket Benjolin chaos acid synth with an 8-bit shift register and Lissajous scope | `sdk/examples/rungler` |
| zapbox | sdk | A 2000s psy/goa FX raygun: darkpsy FM, laser disperser and Bode spiral delay | `sdk/examples/zapbox` |
| acid | sdk | A 303-style bassline machine with accent and slide; saves its patterns and follows MIDI clock | `sdk/examples/acid` |
| groove | sdk | A six-track groovebox: drums, bass, lead and a voice | `sdk/examples/groove` |
| gatehouse | sdk | An 80s gated-reverb drum and chord-stab box: reverb tails cut off on every hit | `sdk/examples/gatehouse` |
| override | sdk | A Buffer Override, "I Wish" micro-loop freezer and Geometer glitch deck | `sdk/examples/override` |
| speak | sdk | A talking typewriter: 267 words, spoken or sung at any note | `sdk/examples/speak` |
| simon | sdk | A memory game with melodies and a talking opponent | `sdk/examples/simon` |
| soundbox | sdk | An ambient sound box that plays itself | `sdk/examples/soundbox` |
| demo | sdk | A demoscene-style demo: music, pictures and speech, then a synth to play | `sdk/examples/demo` |
| tone | sdk | A playable monosynth voice: one oscillator through the analog filter | `sdk/examples/tone` |
| hello | sdk | The starting point for a new firmware: text on the display and USB | `sdk/examples/hello` |
| panel | sdk | A panel explorer that shows the knobs, the key scan and the buttons | `sdk/examples/panel` |
| stock 1.1.1 | stock | Behringer's factory firmware 1.1.1 for the JT-4000 Micro | `stock/decrypted/JT-4000_INTFLASH_CRY_V111.bin` |
| stock 1.1.2 | stock | Behringer's factory firmware 1.1.2 for the JT-4000 Micro | `stock/decrypted/JT-4000_INTFLASH_CRY_V112.bin` |
| stock 1.1.4 | stock | Behringer's factory firmware 1.1.4 for the JT-4000 Micro | `stock/decrypted/JT-4000_INTFLASH_CRY_V114.bin` |
| stock 1.1.5 | stock | Behringer's factory firmware 1.1.5 for the JT-4000 Micro | `stock/decrypted/JT-4000_INTFLASH_CRY_V115.bin` |
| stock M 1.1.6 | stock | Behringer's factory firmware 1.1.6 for the JT-4000M | `stock/decrypted/JT-4000M_INTFLASH_V116_CRY.bin` |

## From the stock image (for the port)

- Wave name tables: OSC1 OFF TRIANG SQUARE PWM SAW SUPSAW FM NOISE; OSC2 OFF
  TRIANG SQUARE PWM SAW NOISE; LFO TRIANG SQUARE SAWT RAMP S&H (the preset
  allows 0..2: which three is not decoded yet).
- Menus of 1.1.5 / M 1.1.6 not in the port yet: ARP SET (UP / DOWN / UP&DOW
  x octaves), MOTI(F), BPM, SCAL(E), SWIN(G), SOUR(CE) (USB / INT);
  rates 1/8, 1/8T, 1/16, 1/16T, 1/32; KEY OCT / HOLD; CHO(RD) ENAB / SET;
  VCF TRIG; MIDI TXCH / RXCH / VELO / CC; bulk / single SysEx send; factory
  reset. Decoding their values needs the menu code (Ghidra, SDK `ghidra/`).
