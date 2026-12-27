# LOOPER

Eight stereo loops recorded in bars, a metronome, an insert effect a track on the CPU (with FREEZE) and the send effects on
the DSP, on the DP-008EX: an application of the
shared kernel (`../drum_machine/kernel`, 2.3). How to play it: [MANUAL.md](MANUAL.md) (Spanish).

```sh
make image            # out/looper.101 (LOG=1: /CPU.LOG on the card's root; CHECK=1: the EMAC / DMA checks at boot)
make host             # the engine on the PC (host/README.md), ~20 s
make bench            # the engine's EMAC code on the emulated chip against the C models, ~15 s
make emu              # the image on the emulated unit: takes recorded and played back (tools/bench/README.md), ~2 min
```

**State (2026-12-26):** being tried on the unit; the samples, the voice tuner, the free tempo, the inserts and FREEZE on the
emulator only so far. The
emulator has no DSP: the send bus is checked up to what the engine writes in it.

## Length

A loop is as long as the card has room for: 1, 2, 4 .. bars, up to a 2 GB file (3.4 hours). Memory never limits it.
Recording and playback both stream: a take goes to the card while it comes in, a loop longer than its 4 s of memory is
read ahead while it plays. The card runs in **High Speed, 35 MHz** (the kernel's default since 0.94, the most this chip
gives: its 69.9 MHz bus / 2). `CPU.LOG` has it: `sd35`, or `sd17` if the card did not take it or failed at it.

## How it works

- **Time** (`core/lp.h`). A bar is a whole number of frames, a loop 1, 2, 4 .. bars: loops never drift. The cycle is
  the longest loop; a recording starts at its bar 1. The render is cut at beats, so everything lands on its frame
  whatever the block's size (`host`: blocks of 128, 64, 32 and 16 give the same output).
- **The tempo moves at any time** (`lp_tempo`). The bar's length changes and the place in it is kept to 1/4096 of a frame;
  every player (`lp_ply_t`) goes on from the place the bar gives, at `its bar / the bar` frames a frame, linear between two
  (`mix_span_stereo`): a tape. At its own tempo it is its samples again, bit by bit. A take across a tempo change is
  written at the bar's rate as it comes in (`take_in`), so it lies on its bars.
- **Versions** (`ui/app.c versions`, `ui/import.c do_version`). A loop whose `fit` is not repitch, or that is frozen, is
  made again in the background from its take, 0.3 s after the last change: `S<track>_<id>.WAV`, one a take. The engine reads
  it into a ninth player beside the track's, runs it silent until it is all there and crossfades (`lp_swap`). What the user
  asks for (an import, MAKE, defrag) stops it. An `S` file no take has is removed when the song opens.
- **The inserts** (`core/insfx.c`): PADLOOP's effects (`../padloop/core/mfxcf.c`) with eight instances, state and scratch in
  SRAM1's top, code in the SDRAM. A track's loop goes into its own bus, through the effect and then its gains (`ins_out`).
  Delay lines come from the pool (1 MB in all, `ins_mem`), given and taken back by the UI task. An insert with nothing
  coming in sleeps after 1.5 s of silence. **The guard** (`lp_busy`): over 11/16 of the block's time for 90 ms, the last one
  turned on is cut and the UI says so.
- **FREEZE** (`core/insoff.c`, a second copy of the effects for the background task). The loop goes round 8 s before it is
  written (1 s for effects without memory), so its echoes are in it from frame 0, at half level (`LP_WET`: played at twice
  the gain) for what goes over full scale. Going back, the insert is fed 3 s silent first, so its echoes are there.
- **STOP** while recording: the smallest power of two of bars that holds what was played as it was *heard*, with a
  quarter of a beat of grace (`lp_pow2_bars`).
- **A take lies on the bar the player heard.** The input's frames are numbered with the output frame being heard
  (`lp_input`). `LP_IOLAT` is what that count cannot see: 16 frames of FIFOs (measured on the emulator) + 40 of the codec's
  filters (**an estimate: to be measured on the unit** with a cable from the output to the input).
- **The threshold** (`thr`). Stopped, the input going over it starts the transport: bar 1 is 256 frames (6 ms) before, taken
  from the input's ring. Running, an empty track records from every bar 1 its take could have and starts again at the next
  one while nothing goes over: what is kept is in time wherever in the cycle the player comes in (up to a quarter of a
  beat before a bar 1 counts as on it).
- **The first hit** (`lead`). A player is often ahead of the click, and what came before bar 1 was lost but for 256 frames,
  faded in. Now the last 93 ms before a take are kept (`hist`, `pre`); if a sound begins in them (12 dB over what was
  before it) the loop's end is replaced from there, so the hit sounds whole and where it was played. PLAY starts that much
  before bar 1. The take's header has it (`LEAD`), for a loop loaded from the card.
- **The seam.** The loop's last 256 frames are crossfaded into the 256 that came in before its bar 1 (`core/store.c`).
  The input always runs for that, ~7 % of the CPU.
- **Card and memory** (`core/store.c`, `ui/disk.c`). A track has 15 blocks of 32 KB. A loop that fits stays in
  memory. A longer one keeps its first 0.74 s there (a start never waits) and the rest is read ahead. A take's file
  starts empty when the track is armed and grows 1 MB a step, 47 s ahead of the take: no size to guess, no free run
  needed. Its runs on the card are kept in a table, so the blocks go straight to their sectors. The samples start at byte 32768: every block is one aligned 32 KB command.
- **Samples** (`core/sample.c`, `ui/import.c`, `ui/browse.c`). A task below the UI (priority 1) with what the loops and the
  takes leave. A WAV goes through the resamplers' sinc into `SRCn.WAV` (a take's format, kept for the session), and from
  there every edit is made again: `stretch` lays grains on the attacks (each hit once, on its time), `repitch` is the
  resampler, `cut` neither; the end is made to meet the start. The result, `EDIT.TMP`, becomes the track's take
  (`disk_adopt`) and the take before it goes to UN/REDO. The range is moved with the kernel's sample editor (`ui/wave.c`, `seditui.h`:
  2026-12-27, emulator only), its preview a ring the audio task plays (`lp_preview_ring`); the seam and the silence of a range
  that goes past the sample are `se_read`'s, the same code for what is heard and what is made. **Defrag**: every file it writes takes one free run of the FAT
  (`free_run`), looked for 32 KB of FAT at a time; the song menu rewrites the takes that are in pieces.
- **The voice tuner** (`core/tune.c`), on the CPU: the codec's input comes into it (IIS1 to PDIR1), not into the DSP. The
  pitch by autocorrelation, followed every 5.8 ms; the correction, a delay line read faster or slower that jumps whole
  periods. It is 384 frames late: the take's place in time counts them. Pitch within a cent, output within 0.4 (`host`,
  `tune`).
- **Songs** (`core/song.h`): `/LOOPER/SONGnn/SONG.BIN` (LPS2; LPS1 is read) + `T<track>_<id>.WAV`. A take goes under a new name and the song
  is written after it: a power cut loses at most the take coming in.
- **Effects.** The kernel's DSP modules (`fxui_screen`), a send a track after its fader.

## Load (emulator: seven loops from the card + the eighth recording)

The figures of 2026-12-23: 38.5 % of the CPU: the card's reads 16 %, the mix 5 %, the input 7 %, the take's writes 4 %. With
the players of 2026-12-26 and `LOG=1`: 47.4 % (~4 % is formatting CPU.LOG; the input's interrupts 2.2 %). The
engine's own data in the SDRAM: 0 (`EMU_SDRAM`). No underrun; the least a stream had ahead: 0.7 s (`host`, `card`), and
it stands stalls of 400 ms of the card.

The voice tuner adds ~16 % while it corrects (43.7 % in all with seven loops and a take, `tuner`): the sinc 7 %, the delay
line 3.4 %, the pitch 5 %.

The sample editor (`hands`): 8 s of sample read in 0.7 s, AUTO 0.26 s, the preview never less than 55 ms ahead.

An import takes about as long as the sound lasts while a loop plays and a track records (7 s of 48 kHz, 24 bits: 6.9 s, and
3.7 s more to stretch it; `busy`): the loops, the takes and the keys come first.

| file | what |
|---|---|
| `core/engine.c` | audio task: transport, tracks, take, monitor, click, master |
| `core/store.c` | disk task's scheduler: the most urgent block; the seam |
| `core/song.c` | SONG.BIN, the takes' WAV header |
| `core/sample.c` | the samples: stretch, resampling, pitch, attacks (portable) |
| `core/tune.c` | the voice tuner |
| `core/insfx.c`, `core/insoff.c` | the tracks' inserts; FREEZE's render |
| `ui/import.c` | the background task: import, render, defrag, versions; `ui/browse.c` the browser; `ui/wave.c` the sample editor on a track |
| `ui/app.c` | screens, panel, songs; `ui/disk.c` files; `ui/boot.c` DMA and boot checks; `ui/cpulog.c` |
