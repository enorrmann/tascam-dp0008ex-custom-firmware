# ECHOFIELD on ColdFire: qemu tools

Need gcc-m68k-linux-gnu and qemu-user; they reuse `jt4000/tools/bench`'s
runtime (`rt.c`) and counter (`count.py`).

| Tool | What |
|---|---|
| `run.sh <grains cap> <blocks> [preset [mode]]` | instructions per output frame of `ef_render` + `ef_post` (a block: 64 output frames, the engine's 32 at 22.05 kHz; 400 blocks of build-up, then counted), per function, and the grains' block copies from the SDRAM (`loads`: ~25 us each on the unit, invisible to qemu). `FOCUS=<fn> KEEP=1`: per address in that function, the binary kept. |
| `annotate_ef.sh <function> [cap] [preset]` | that function's disassembly with the count of each instruction per frame. |
| `grain_check.sh` | `core/grain_cf.S` (integer) and `core/grain_emac.S` (EMAC, run on the EMAC model `drum_machine/kernel/tools/emacsim`) against their C model (`grain_run_c` in `core/fxk.h`): 20 000 random runs of every kind, compared word for word. Run it after touching any of them. |
| `fx_check.sh` | `core/fx_cf.S` and `core/fx_emac.S` (the effects chain's stages and `ef_post`'s loop, integer and EMAC on the EMAC model) against their C models in `core/fxk.h`: 4000 random blocks of each, inside the ranges the engine gives them, outputs and states compared word for word. Run it after touching any of them. The unit repeats it at boot for the EMAC loops (`core/fxk_check.c`). |
| `PROF=<file> run.sh ...` | every function that ran, its disassembly with each instruction's count per frame, hottest function first (`prof.py`). Read it with `LC_ALL=C` tools (a comma locale breaks awk's numbers). |
| `../sdram_refs.py build/ef.elf [fn ...]` | the data the SRAM0 code (or the functions named) reaches by absolute address in the SDRAM: each such access waits ~25 cycles. Pointers are not seen. |

The qemu log streams through a pipe (it is several GB): `run.sh` needs no
disk space for it.

Instructions, not cycles: qemu has no SDRAM wait states and no EMAC
timing. `run.sh` counts the integer loops (qemu cannot run the EMAC ones):
the EMAC's gain shows only on the unit (CPU % on the screen). On the unit, what is in SDRAM costs ~25 cycles a read (the
sources, the stack): the hot code and data are in SRAM (`EF_HOT`,
`EF_FASTD`, `EF_S1`, `EF_S1H` in `core/engine.c`).
