# SLOOP in qemu: where the render's instructions go

Needs gcc-m68k-linux-gnu, qemu-user, and `make` once (build/gen). It uses
`jt4000/tools/bench/rt.c`.

| Tool | What |
|---|---|
| `run.sh ENGINE PRESET VOICES DRUMS KIT [WARM BLOCKS [RETRIG]]` | The core (`port/sloop.c`, `-O2` as on the unit) renders a scenario (`sl_bench.c`). ENGINE -1 means no part plays. VOICES notes are held on part 1, and DRUMS 1 plays a kick / snare / hat pattern on KIT. After WARM blocks (default 200), it counts BLOCKS blocks (default 100) of 32 samples at 22.05 kHz. It prints the instructions per block, then **code run**: the bytes of code those blocks executed, in 16-byte I-cache lines, by function (PORTING.md rule 18: past 8 KB the I-cache refills every block). Then the **worst block** (each block is marked apart) with its functions: a dropout is one late block (PORTING.md rule 8). RETRIG n lets the notes go every n blocks and plays them again the next: the note-on's cost in the worst block. After that come the instructions by function. `FOCUS=<fn>` shows that function's hottest addresses, `KEEP=1` keeps the binary for objdump, and `OPT=-Os` builds the core that way. |
| `count.py` | The counter `run.sh` pipes the qemu log through. |

These are instructions, not cycles. qemu has no SDRAM wait states, no
I-cache and no EMAC: the `slk` loops run their integer forms here. The unit
has the last word (`make image LOG=1`, `/SLOOP/CPU.LOG`).

Examples:
- idle: `run.sh -1 0 0 0 5`
- FM6 (engine 9), 3 notes and drums: `run.sh 9 0 3 1 5`

## Instructions are not cycles

The bench runs the EMAC on the kernel's model (`emacsim`, `EMAC_SIM`).
qemu's own EMAC is wrong (PORTING.md rule 17), so EMAC code measured
before 2026-12-12 has wrong numbers. `count.py` counts each simulated EMAC
operation as one instruction.

An instruction count is not a cycle count. On the chip a MAC read right
away costs 5.2 cycles, `divu.l` 37 and an SDRAM load 25.6 (PORTING.md
rule 23, the boot probe `cyc/10`). Set the bench's instructions per
voice-block against the CPU.LOG `eng NAME vb cN` cycles per voice-block.
The ratio says how much the count misses.
