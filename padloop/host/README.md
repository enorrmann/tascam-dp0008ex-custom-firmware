# PADLOOP host tests

The engine (`core/`), the stream reader (`core/strm.c`), the sequencer editing (`core/seq.c`), the sample tools
(`core/smp.c`), the WAV import / reads / writes (`ui/wav.c`, `ui/wout.c`, through a stdio FatFs with `f_expand`,
`f_truncate` and `f_rename` in `shim/`, and `shim/sfile_host.c` for the cluster reads), all compiled on the PC with
ASan + UBSan. The EMAC loops are replaced
by their C models; those models are held to the EMAC code by `tools/bench/span_check.sh` on the emulated chip and by
the `CHECK=1` boot check on the unit.

```sh
make run            # every test, the engine at 44.1 kHz (`make host` from padloop/ runs both rates)
./test_pl seq       # one test
make -B SR=22050    # the engine at 22.05 kHz (PL_SR_HZ: every rate constant follows it)
make blkcheck       # the block's size is not heard: the "blk" scene at PL_BLK and at 32 frames, compared (blkcmp.py)
```

`make blkcheck` (kernel 2.2, when the block went from 32 to 128 frames at 44.1 kHz) builds a second test program with
`-DPL_BLK=32u`, renders the `blk` scene with both (a pattern off the blocks' edges, a looping pad off its pitch, a
reversed gate pad with attack and release let go, a roll; once with every bus straight into the mix, once with both
buses' effects) and `blkcmp.py out 32` gives the most a sample differs: 1 at 44.1 kHz and 3 at 22.05 (16-bit steps:
the gain ramps' rounding), over 93 dB under the signal. It fails over 8. Before the envelope turned at its frame
(`voice_block`) the same scene differed by 55801: a cut voice's fade stretched over the block, a tick on the block's
last frame played a frame early.

The tests run at 44.1 kHz (the default build) and at 22.05 kHz (`SR=22050`):

| test | checks |
|---|---|
| blk | the scene `make blkcheck` compares at two block sizes (here: it renders and something plays) |
| packed | `pl_post` writing the converter's words (`AUDIO_PACKED`, k2.2): each word is `cf_pack_dac` of the 24-bit output, at two master levels (one clipping) |
| voice | a pad at its own pitch: the output is the sample × the gain, word for word (staging, the 1:1 loop), mono and stereo |
| reverse | the sample backwards, word for word, including a region inside the sample |
| pitch | +12 semitones takes every second frame; speed 50 % lasts twice as long |
| loop | forward from the loop point; forward-and-back turns at both ends (each end frame played twice); a press stops it |
| gate | a gate pad stops when released; a one-shot ignores a second press |
| mgroup | a hit in a mute group stops the other pad in the group |
| seq | a pattern's hits land on the frames the tempo gives, exactly, over two loops; a queued pattern starts at the end; stop |
| roll | ROLL 1/16 hits once at once, then on every 1/16 of the clock's grid, and stops when released |
| record | pattern recording: a live hit comes back (`pl_rec_get`) with its tick |
| looper | a free loop of the mix plays back exactly what it captured; overdub, undo, redo |
| skipback | the last frames of the mix come back word for word |
| resample | REC from the mix: the take equals the output before the master |
| take | a take into a small ring (4096 frames) drained every 8 blocks, as the disk task does: both channels word for word; a stalled drain counts the lost frames |
| stream | a streamed pad (11 cases: mono / stereo, forward, reverse, loop, ping-pong, a region inside the file, with and without a head, the ring wrapping) plays what the same pad in memory plays: equal frames, except the seam frames the stream interpolates toward the next frame in play order and ±1 LSB backwards (rounding); prints the reader's stats |
| input | EXT SOURCE: the input is heard after its measured lag, at its level |
| mfx | every effect, on a sine with noise, at its defaults, its lowest, its highest and random settings, with uncleared memory: the output stays bounded, and at the defaults it is heard; Filter+Drive's low pass at its lowest cuts a 5 kHz sine by > 24 dB |
| seqedit | quantize (GRID by strength, SHUFFLE 16 / 8, wrap), insert order, count, erase, double, finding the open note |
| smp | equal chop, tempo guess, normalize (−0.3 dBFS), attack chop on six clicks |
| wav | `wav_import` at 8–96 kHz, 8/16/24/32-bit and float, mono and stereo: the exact frame count, pitch (zero crossings), level, R = −L kept, the `PL_PADF` zero frames after a whole read; copies and the two-piece write (skip-back) read back word for word |
| loopodd | a loop whose length is not a block multiple (the wrap mid-block; the SDRAM by lines): the capture, the playback × play level, an overdub (feedback, rec level) and its undo, word for word |
| intake | REC from the input, stereo and mono, in calls of odd sizes (the ring wrapping off the 16-byte lines): the DC-blocked frames word for word, the take's end at its length; REC from the mix in mono: (L + R) / 2 |
| preview | the browser's preview: `wav_rate_cents` against 1200 log2 (< 1 cent, 4–192 kHz); `wav_preview` at 8–192 kHz, 8/16/24/32-bit and float, mono and stereo (the frame count, the 1 MB cut, 192 kHz kept 1 frame in 2, level, R = −L, the zero frames, `ready` called once with the final count); then the engine as it is, a pad with pitch + fine from the rate: it must sound 441 Hz |
| sinc | the import's sinc from 32 / 44.1 / 48 / 96 kHz: passband within ±0.5 dB, an alias rejected by more than 60 dB (22.05 kHz only) |
| rsdot | `rs_dot`'s C model against a 64-bit reference on random rows |
| span | the reverse-step check passes on the C model itself |
| demo | a beat (four pads, a two-bar pattern, a roll, BUS 1 Filter+Drive sweep, BUS 2 Lo-fi) → `out/demo.wav`, for listening |

`out/` also gets the generated test WAVs. `make clean` removes it.
