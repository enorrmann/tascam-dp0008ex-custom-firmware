# JT-4000 on ColdFire: qemu tools

Need gcc-m68k-linux-gnu and qemu-user. Counts are instructions, not cycles:
qemu has no SDRAM wait states and no EMAC timing, and its EMAC results are
not the chip's (counts only).

| Tool | What |
|---|---|
| `run.sh <engine> <voices> <blocks> [preset [emac [chords [osc]]]]` | instructions per frame of the engine's render, per function (TRANCE's 7th arg: osc 0 super, 1 saw, 2 square: 8 voices 725 / 531 instructions per frame). `FOCUS=<fn> KEEP=1`: per address in that function, the binary kept. |
| `run.sh acid2 0 <blocks> [pattern]` | an xhost engine without a bench of its own (ACID, ACID2 ...): `xeng_bench.c` with `xhost`, `xdsp`, `xport`, its sequencer playing the pattern. ACID 519, ACID2 657 instructions per frame (pattern 1). `EMACSIM=1` prints the output's hash (to check that an optimisation changes nothing). |
| `EMACSIM=1 run.sh trance ... <preset> 0 [chords]` / `CF_NO_EMAC=1 run.sh ...` | no count: the output's hash, with the C code's EMAC forms (kernel `cfint.h`: TRANCE's `mulq30`, `mulq30r`, `mul_she`) on the kernel's EMAC model (`drum_machine/kernel/tools/emacsim`, the chip's arithmetic) or on their C models (both with the C filter; the 5th arg 0: the asm loops' C models). Equal hashes: the EMAC forms are exact. Run it after touching them. |
| `annotate.py`, `count.py` | the per-address listing and the counter `run.sh` uses. |
| `rt.c` | the bare runtime (no libc) the benches link with; echofield's and the kernel's checks use it too. |
