# PADLOOP bench tools

Run from `padloop/` (`make bench` runs `span_check.sh`).

The `emu_*.sh` scripts run the 44.1 kHz build (`build/`, `out/padloop.101`, the kit in `/PADLOOP`); `SR=22050` runs
the half-rate one (`build22/`, `out/padloop22.101`, the kit in `/PADLOOP22`: `mkkit.py` writes to `$PLDIR`). Their
default `AT` follows the rate: the emulated card loads the kit by ~30 s at 44.1 kHz (its files are twice the size),
~18 s at 22.05.

**Shorter runs:** `SD=card.img AT=6` (`emu_play.sh`: `AT=0`) starts from a card whose kit is already loaded and saved,
24 s less. Any run's `sd.img` does, once its project was saved (a kit folder is imported again at every start until
something changes: look for `PROJECT.BIN`). A key must be down 60 ms or more: the panel takes ~32 ms to see it.

| tool | what |
|---|---|
| `span_check.sh` | The voice loops (`drum_machine/app/core/mixspan_cf.S`, EMAC) and the import sinc's `rs_dot` (`core/rsdot.c`, EMAC, 20000 random rows) against their C models on the emulated chip (`emu/out/cfrun`, its EMAC model checked against the chip; qemu's EMAC is wrong). It covers the calls this engine makes, reverse (negative steps) included (`core/plcheck.c`), and the drum machine's own checks. Exit 0 means every case matched word for word. A `CHECK=1` image runs the same checks at boot on the unit (`ui/mixsel.c`, `pl_emac_check`) and panics on a mismatch: there is no fallback. |
| `span_check.c` | The ColdFire program behind `span_check.sh` (it uses jt4000's bench runtime, `jt4000/tools/bench/rt.c`). |
| `mkkit.py DIR` | Writes a test kit generated here (no samples from anywhere else) to `DIR/PADLOOP/P00/A1.WAV .. A8.WAV` (`PLDIR=PADLOOP22`: the 22.05 kHz build's folder): kick, snare, hat (44.1 kHz 16-bit mono), a chord loop (48 kHz 24-bit stereo, 2 s), a bass note (22.05 kHz 16-bit), a noise sweep (96 kHz float stereo), a 20 s stereo pad already at 22.05 kHz 16-bit (1.7 MB: streamed), a 14 s stereo arpeggio at 44.1 kHz (imported, 1.2 MB: streamed); and `DIR/IMP.WAV` (8 s stereo 48 kHz 24-bit) for the import menu. A project folder with no `PROJECT.BIN` loads its `A1.WAV ..` files as pads, so the kit also works on a real card. |
| `emu_play.sh [SECS]` | Runs `out/padloop.101` on the emulated unit (`emu/out/dp8`) with a card holding the kit. It plays the pads (single hits, A7 / A8 streamed, a roll, then a hit every 60 ms) and prints the CPU per function from `$PROF` seconds on (default 17 + `AT`), the audio peak for each phase, any fault, the project's files on the card after the run (`-w`) and the `!` / `#` lines of `/CPU.LOG` (a `LOG=1` image). `AT=N` starts the keys N s later (the emulated card has 512-byte clusters: the kit's import takes ~15 s there); `IMG` / `ELF` run another image (a `CHECK=1` build). It keeps `out.wav`, `lcd.png`, `klog.txt`, `sd.img` and `CPU.LOG` in `$KEEP` (default `./emu_out`). The DSP is not emulated, so the send effects are silent: the figures are the main CPU's. `EMU_SDRAM=N` adds every SDRAM data access by function and the top N sites (emu/README.md): hot code in SRAM must not show there. |
| `emu_ui.sh [SECS]` | The panel of `MANUAL.md` on the emulated unit, once the kit is loaded (`AT`, default 30 s; 20 at 22.05): the soft keys' second page, PITCH/SPEED with a PAN knob and the jog, the bank on a page, DIRECT FX and MFX, pattern recording with the pads playing samples, rehearsal, TR-REC, MARK Function Looper, the looper on the pedal and its DEL, CHROMATIC, UTILITY by SHIFT + pad 13. It keeps the LCD after each step (`uiNN_*.png`) in `$KEEP` (default `./emu_ui`) and prints the audio peak of each phase and the `/CPU.LOG` events. |
| `emu_preview.sh [SECS]` | The import browser's preview on the emulated unit (`AT`, default 30 s; 20 at 22.05): IMPORT SAMPLE, pad A1, `/IMP.WAV` (48 kHz 24-bit stereo, L 220 Hz, R 330 Hz). It is heard by itself once the jog rests, PLAY again, the jog stops it, F3, STOP stops it, STOP leaves; A1 must be the kick again; then the import (F4 picks, F4 replaces A1) and A1 played once converted. It prints each phase's frequency (zero crossings), peak and longest quiet run (a voice past the frames read would leave a hole), the `/CPU.LOG` events and keeps the LCD at each step (`pvNN_*.png`) in `$KEEP` (default `./emu_preview`). The emulated card has 512-byte clusters: its reads are much slower than the unit's. |
| `emu_import.sh [SECS]` | IMPORT SAMPLE on the emulated unit: once the kit is loaded (`AT`, default 30 s; 20 at 22.05) it imports `/IMP.WAV` into A1 and plays pads A2–A6 meanwhile. It prints the audio's peak each second (it must not stop), the project's files and the `/CPU.LOG` events (queued, converted with its time, loaded, saved), and keeps the LCD at each step (`stepN.png`) in `$KEEP` (default `./emu_imp`). |

Emulator figures are the cycle model's; the unit's own figures come from `/CPU.LOG` (a `LOG=1` image).

## What the emulator showed: samples from the card (2026-12-17, LOG=1, not yet on the unit)

- **The kit's load** (six imports, two of them 14-20 s streamed pads): 14.7 s on the emulated card, all of it the
  512-byte clusters (FatFs reads 512 B a command there; the unit's cards have 32 KB clusters).
- **The import's sinc first ran from the SDRAM** (CPI 7.9, still converting at 24 s). With `rs_run`, `decode`,
  `emit` in SRAM1's code area, the window, row and buffers in SRAM1, the row copied only when the phase changes and
  `rs_dot` 8 taps a turn: `rs_dot` CPI 1.9, and the whole kit converted in time.
- **The kernel's half-band is not an import decimator:** from 48 kHz it lets a 14 kHz tone through at −36 dB (it is
  flat to 8.6 kHz, made for the output stage). The import uses the sinc alone, as the drum machine does: −70 to
  −87 dB (`./test_pl sinc`).
- **Streaming:** A7 and A8 played from their heads and rings: `ss` 32 KB reads, every one straight into the ring
  (`dir` = `rd`), `under 0`, `err 0`; prefetch `hit` = `pf`; no underrun.
- **The import in the background** (`emu_import.sh`): 8 s of 48 kHz 24-bit stereo in 9.1 s while pads played; the
  import task took the free CPU (~78 %), the audio and the UI went on (`tk` line), the pad then held the new file.
- Two bugs found here and fixed in the engine: a streamed voice stopped where its head ended (the span's limit was
  taken for the sample's edge), and a stream slot reused kept the old stream's end-of-file flag.
- **The review against PORTING / OPTIMIZATIONS** (2026-12-17): `-DAUDIO_HALF_ONLY` (rule 19: the kernel's
  full-rate `fill_full` left SRAM0, ~1 KB freed); the note-on's 64/32 divide is `cf_udiv64` inline, not a call to
  `dsp_udiv64` in the SDRAM (rule 17); `bfx_run` clears a new effect's state by longs, not `memset` (no libc call
  from SRAM: only `pf_wait`'s `panic` is left); the card's static buffers are `KBSS16` (§2 rule 3); the import
  moved to a task below the UI (§6a.1); the UI no longer scans the 80 pads every loop for heads to make.

## What the emulator showed (2026-12-17, before the first test on the unit)

- **WAV import was ~4400 cycles per input frame**: one function call per frame per stage, and the C half-band. It now
  runs in 256-frame blocks with the kernel's EMAC half-band (`hb_down_emac`, which the kernel already checks at boot;
  each task's EMAC state is saved at a switch, `kernel/port/portasm.S`). Reads now end on a sector boundary, so a
  4 KB read is a single CMD18. In the emulator the kit loads in about 6 s, mostly the SD model.
- **The output clamps sat on a forward branch that was taken on the common path.** On the V2 a forward branch is
  predicted not taken. Written as one unsigned compare with `__builtin_expect`, `pl_post` costs 16 % less.
- **The log's peaks** went from four extra passes over each block to the mixing loops that already read the
  samples. They only exist in `LOG=1` builds (`DM_RTSTATS`). Render path: 17 % less.
- **The `LOG=1` state line was formatted on every UI loop** (`vsnprintf` + `put` + `strcmp`: about 7 % of the CPU).
  It is now formatted only when the state changes.
- **Per-voice gains** (level × velocity × pan) are cached in the voice and recomputed only when the UI changes a
  pad (`pl_pad_changed`). That takes about six divides out of each voice's block.
