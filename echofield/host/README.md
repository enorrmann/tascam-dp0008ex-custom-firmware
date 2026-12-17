# ECHOFIELD port: PC tests

The integer engine (`core/`) and the DSP module (`dspfx/echofx.c`) built
natively, against the FM-1's float engine as the reference
(`../../../echofield-fm1/app/dsp/engine.c`; `make FM1=<dir>` to point
elsewhere). `make` builds everything; `make run` runs the comparisons.

| Tool | What |
|---|---|
| `test_ef <efs> <rate> <frames> <preset> <out.wav> <s> <scenario> [params.txt] [key=value ...]` | the port: engine + echofx through a model of the DSP runtime (div 2: pairs averaged, output interpolated one frame late, 16-bit link) and the kernel's mix + `audio_post` (`ef_post`). Writes the preset's parameters to `params.txt` for the reference. Scenarios: `play`, `keys`, `punch` (every punch FX in turn), `p<k>` (punch k held from 1 s). `key=value`: parameter overrides by `PI[].key`. |
| `ref_render <efs> <rate> <frames> <params.txt> <out.wav> <s> <scenario>` | the FM-1 engine with the same parameters and scenario. |
| `cmp.sh <efs> <rate> <frames> <preset> <s> <scenario> [key=value ...]` | both, then `wavstat.py` on both. |
| `allpresets.py [scenario] [s]` | every factory preset on its own sample, port vs reference: RMS, peak, side, spectral centroid; flags > 2 dB or > 0.35 octave apart. `REF_LP=10000`: the reference cut at 10 kHz, as the port at 22.05 kHz (the kernel's half-band). |
| `golden.py save\|cmp <dir> [s]` | every factory preset (play, keys, punch) rendered and kept (`save`), or rendered again and compared sample by sample (`cmp`, exit 1 if any differs): for engine changes that must not change the sound. Save the reference with the engine *before* the change: `TEST_EF=<binary>` renders with another build (the old `core/` built from a copy, as `test_ef`'s Makefile line does). |
| `wavstat.py a.wav ...` | RMS / peak / side level, centroid, DC, RMS per second. |
| `hrtest [space size damp shimmer dmix fb time ping]` | echofx against the FM-1's `half_rate` (extracted by the Makefile into `out/hr_ref.inc`), the same input, level per 0.5 s and the error. `HR_IN=file.f32` feeds a recorded send (float L R at 22 050 Hz), `NOCOMP=1` without the 17 ms latency compensation. |
| `blktest [seeds]` | echofx by blocks against its model (`echofx_ref.c`, the module a frame at a time in plain C): every block size 1 to 24, the dividers 2 to 4, random parameter changes, echoes shorter than a block. The same words, or the first frame that differs (exit 1). Run it after touching `echofx.c`; then `emu/out/dspbench -n 24` for the EMAC build. |
| `modtest <out.wav> <hz> [id=value ...]` | echofx alone on a sine burst (WAV at 22 050 Hz). |
| `intest [secs=6] [jit=0] [stall=0] [loss=0] [pre=0] [toggle=0] [ch=3] [seed=1]` | the input into the chain (`ef_in_mix`) under the kernel's timing (a pass every 2 ms: the input drained, then blocks of 64 frames rendered while fewer than 4 wait; the DMA takes a block every 64 frames or under-runs). Every output frame at full gain must be the ring's frame it was read from, word for word; prints the lag (ring part, 346 frames = 15.7 ms), its changes, when it sounds, the engine's worst slack / cuts / moves. `jit` passes late at random, `stall` the task held at 2 s (the output under-runs: the lag grows, then moves back), `loss` input frames lost at 3 s, `pre` silent until 1 s (`resamp+in` waiting: sounds at once), `toggle` off at 4 s, on at 4.5 s. Exit 1 on a mismatch. |
| `tapetest [hz=440] [amp=0.25] [secs=8] [out=file.wav] [key=value ...]` | the tape stage alone (engine.c's `fx_chain`, the filter bypassed) on a sine: its wow and flutter in cents (peak and RMS: the deviation smoothed over 60 ms, and what is left), the level against the input, the wear's dips. `key=value` as `test_ef` (`tape`, `tape_wow`, `tape_flutter`, `tape_age`, `tape_noise`, `mode`). Under TAPE 0.25 the dry is mixed in (a comb): the cents there are noisy. |

Environment switches of `test_ef` / `ref_render`: `EF_BYPASS=n` (bit 0
tape, 1 filter, 2 send effects: as the FM-1's `dbg_bypass`), `EF_AGC=1`
(the automatic gain every 0.25 s), `EF_WET=1` (wet and send energy every
0.1 s), `EF_DUMP=file.f32` (the send as float L R at 22 050 Hz),
`EF_PAR=1` (`test_ef`: every DSP parameter sent).

The port's TAPE is not the FM-1's (2026-12-16, `../README.md`): presets with TAPE come out
1-2 dB under the reference (the FM-1's tape was a gain) and `allpresets.py` flags some;
`EF_BYPASS=1` (the tape off on both) compares the rest.

Both engines' random choices differ, so their outputs are compared by
statistics, not sample by sample; `hrtest` is sample-level.

The ColdFire-only parts have their own checks in `../tools/bench/`:
`grain_check.sh` (grain_cf.S against its C model), `run.sh` (instruction
count per function in qemu), `annotate_ef.sh` (per instruction).
