# LOOPER host tests

`make run` (from here, or `make host` in `looper/`): `core/engine.c`, `core/store.c` and `core/song.c` under ASan and UBSan,
the scenes in parallel (~20 s). `make run T=take V=1`: one scene, with its figures.

`test_lp.c` simulates the unit in frames: the render 512 frames ahead of what is heard, the input in pieces of 64 at most
from a player who hears the output (plus the converters' latency), a card with a time per 32 KB block. A take is compared
with what was played from the bar heard, the output with the files' samples: exact, not approximate.

| scene | what |
|---|---|
| `bars` | the bars a STOP keeps, bar lengths against the exact tempo |
| `take` | 16 takes: free and preset, count-ins, meters, STOP at every kind of moment; the file, then the output |
| `cycle` | eight tracks of different lengths, each from bar 1; STOP and PLAY five times at once |
| `chain`, `replace`, `stop2`, `longest` | back to back takes; over a loop, load, clear; STOP twice; nobody stops |
| `long`, `huge` | 128 and 256 bars; a 2 GB file, read over its end and recorded to its limit (its middle skipped) |
| `thresh` | the threshold: stopped, running, with loops, just before a bar 1, a cycle longer than the memory, STOP while it waits |
| `early` | a first hit 0 to 75 ms ahead of bar 1: all of it in the loop, the first time round and from PLAY; a sound with no start |
| `sample` | `core/sample.c`: the identity, reverse and cut exact; the resampler and the stretch against the tone asked for; 13 hits each once and in place at four ratios; the end meets the start |
| `tune` | the voice tuner: 40 sung notes heard and put right to a cent; scales; vibrato kept or taken away; a slide of three octaves with breath; noise bit by bit as it came; a take in its place |
| `card` | seven long loops from the card + a take, 400 ms stalls |
| `slow` | a card too slow (the take given up, the rest goes on), abort, a file made late |
| `click`, `tempo`, `view` | each beat on its frame, the accent, the modes; tempo moved while it runs; what the screen says |
| `mix`, `monitor`, `input`, `seam`, `block` | level / pan / send / insert; the monitor's lag; formats and gains; no step at the loop's end; block-size independence |
| `song` | SONG.BIN there and back, cut anywhere |
| `retempo`, `vary` | the tempo moved while loops play: always on the bar, no step, its own samples again at its own tempo; a take across six tempos |
| `swap` | a loop's other version taking its place, from memory and from the card, same and other tempo; given up |
| `insert` | a flat EQ on and off is not heard; every effect in its memory; echoes after STOP, then silence; the CPU's guard |
| `freeze` | five effects: frozen against live, and both changes against the turn before (under 1/50 of the level) |
| `random` | commands at any moment, six seeds, a card that stalls: memory, invariants, nothing stuck |
