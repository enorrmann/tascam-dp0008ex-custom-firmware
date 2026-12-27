# LOOPER bench tools

| tool | what |
|---|---|
| `engine_check.sh` | One scene with everything that multiplies (`engine_check.c`: gains, formats, takes, seams, streaming, pans, sends, insert, monitor, click, master, the tempo moving, a swap, four inserts) built for the PC (the C models) and for the ColdFire (the EMAC, on `emu/out/cfrun`): a hash of every word of output, send and file must be the same. ~15 s. It found `cf_pack16(x, x)` wrong on the chip (OPTIMIZATIONS.md §2c). |
| `sample_check.sh [OLD.c]` | `core/sample.c` (rates, tapes, stretches of the same noise) on the emulated chip against the PC's build: a hash of every word made. With a file, that `sample.c` must give the same too. ~5 s. |
| `emu_rec.py [SCENE ...]` | The image on the emulated unit (`emu/out/dp8 -I`): it records from a WAV at the codec's input. The files it leaves on the card are compared with that WAV from the beat heard, and the audio out with the files, sample by sample. No scene: all of them at the same time, ~2 min and 2 GB of files; a scene that passes removes its own. |
| `spy_read.py SNDnn.WAV` | What a LOG=1 build records of its first 30 s (`ui/spy.c`: the input, the output as it goes to the codec, the DSP's return): level and clicks of each, a second a line |

`emu_rec.py` scenes: `rec` (count-in, STOP, a chained take, UN/REDO), `eight` (seven loops from the card + a take), `song` (mute,
pan, STOP, clear, the song saved), `tempo` (the tempo moved while a repitch and a stretch loop play: the tape, the version made and swapped in), `freeze` (an insert on, frozen, freed: nothing
heard when it changes), `both` (stretched and frozen in one file), `usb` (USB mode and back, power off), `over` (a take over a loop, dropped, then
whole), `thr` (the threshold: the sound starts the take), `early` (a first hit 60 ms ahead of bar 1, whole from PLAY and from the card), `sample` (a 48 kHz, 24-bit beat into a track while another plays: its hits in time, made again a fifth up, UN/REDO), `fit` (the browser's preview; the song takes a sample's tempo), `wave` (a WAV with silence first and too much at its end through the sample editor: AUTO, heard, its seam, made), `short` (one that ends early: silence where it was missing), `reset` (its values put back by UN/REDO, one and all; the markers held at the sample's ends), `hands` (the editor's keys and knobs at any moment, heard, while another loop plays from the card; `SEED=n` another hand), `busy` (7 s of 48 kHz, 24 bits imported while a track records), `defrag` (a loop in pieces made one run while it plays), `tuner` (a voice off the note recorded on it, seven loops playing), `long` (128 bars, 4.5 MB), `frag` (a card whose free space is in pieces of 300 KB: two takes across them), `full` (a card with
700 KB left), `codec` (the input's codec goes wrong while it runs: written again, then reset, the UI awake meanwhile), `collapse` (both channels at the rails while a loop plays: the loop goes on), `nocard`.

Options: `--spy` leaves that recorder on (the scenes put a `/NOSPY` file on the card, which turns it off); `--img X.101 --elf X.elf` another build; `--keep DIR` (default `./emu_out`) where each scene leaves `out.wav`, `sd.img` and
the LCD's captures; `--prof` the CPU per function (twice as slow; with `EMU_SDRAM=N` in the environment, the SDRAM's
accesses too).

Limits: the DSP is not emulated (no wet sound). The input arrives at half level on purpose (`filtered()`): that is what the
kernel's `IN_PACK` gives with the word of the manual's Table 17-26 (PORTING.md rule 30).
