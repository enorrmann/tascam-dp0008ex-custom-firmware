# SLOOP port: PC tests

The port's core (`../port/sloop.c`, SLOOP's `core/` at 22.05 kHz) and the
DSP module (`../dspfx/sloopfx.c`) built natively, against SLOOP's own host
render (`tests/hostsim.c` of `../../../sloop-fm1`, at 44.1 kHz; `make
FM1=<dir>` to point elsewhere). `make` builds `sltest` and `out/hostsim`;
`make run` compares them.

| Tool | What |
|---|---|
| `sltest ENGINE PRESET MONO out.wav` | the port: core + sloopfx through a model of the kernel's half-rate path (dry at half level, the 16-bit send link, the return at x 1, `sl_post`), hostsim's scenario (one part, C4 E4 G4 over 2 s). Environment: `SECS`, `CHORD=k`, `DRUMS=1`, `KIT=k`, `PRESET=1` (the preset's sends, ARP...), `SENDS=c,d,r`, `LEVEL=l`, `PSET=id:v,...`, `PDUMP=1`, `NOFX=1`, `BENCH=1`, `NPRESETS=1`. |
| `chotest [seconds]` | the chorus on the DSP (`dspfx/sloopfx.c`) against `cho_bus` as it ran on the main CPU before kernel 1.58, word for word, with random blocks of 1..24 frames and rate / depth changes. |
| `out/sltest44` | the same at 44.1 kHz with SLOOP's tables: sample-identical to hostsim. A difference between `sltest` and `out/sltest44` is the rate's, not the port's. |
| `out/hostsim` | SLOOP's hostsim (patched for `KIT=k`), tables from the same generators at 44.1 kHz (`out/refgen`). |
| `cmp.py [cases \| all]` | port vs SLOOP: RMS, side level, centroid below 9 kHz, RMS per 0.5 s; flags > 1.5 dB RMS, > 3 dB side, > 0.3 octave. Case: `engine:preset:mono[:ENV=v+ENV=v]`. Default: every engine at presets 0 and 4, chords, drums, the three sends. `all`: every preset of every engine as a chord with its sends. |
| `envcmp.py a.wav b.wav [ms]` | the two renders' level per step, side by side (any rates). |
| `bands.py a.wav b.wav` | level per octave band of both, and the difference (any rates). |
| `wavstat.py a.wav ...` | RMS / peak / side, centroid, DC, RMS per second. |
| `out/strt44`, `out/strt22` (`make benches`) | `strt.c`: the PHYS string alone at 44.1 / 22.05 kHz (`strt RATE HZ STRC BRIT DAMP ACC`, level per 0.1 s averaged over 40 bursts; `DUMP=1` writes the samples to stderr, `DBG=1` the loop's coefficients). |
| `out/revt` (`make benches`) | `revt.c`: sloopfx's reverb at 22.05 kHz against SLOOP's `fx_buses` reverb at 44.1 kHz on the same sine burst, mid and side per 0.1 s. |

Both engines' random choices (noise, PHYS bursts, grains) differ between
rates, so the renders are compared by statistics, not sample by sample.

## golden.py: every engine, before and after a change

    ./golden.py save     # before the change: 64 references in out/golden/
    ./golden.py check    # after it: "64 of 64 identical", or the scenarios that differ

It renders every engine (presets 0, 3 and 7, one chord with sends, one mono
part), the drums of four kits (sample and synthesised) and the sends, all
with `sltest`. It then compares them byte for byte. An optimisation of the
core (SRAM moves, the loops of `port/slk.h`) must leave every render
identical (PORTING.md rule 15). The PC runs the C models of the EMAC loops.
`tools/emac/check.sh` and the boot check prove the EMAC gives the same words.


## seqtest.c: the sequencer through a project file

    make seqcheck        # "seqcheck: same", or the two renders' hashes

`seqtest save F` enters steps on the three parts, drum steps and a lock
through the API. It takes the project to F, then plays the transport and
prints the render's hash and peak. `seqtest load F` starts empty, puts
the project from F back and plays: the hash must be the same, so the
steps, the micro, the locks and the fills went through the project
intact. A silent render (peak under 1000) fails too. Run it after a
change to where the tracks' sequencer data lives (`core/core.h`
`trk_sq`).
