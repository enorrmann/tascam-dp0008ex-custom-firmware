# emacsim: the MCF5249 EMAC under qemu

qemu-m68k (`-cpu cfv4e`) runs ColdFire code, but its EMAC does not follow
the manual. `qemu_probe.sh` shows the differences:

| Instruction | Manual / chip | qemu |
|---|---|---|
| fractional `mac.l` (MACSR 0x20) | product << 1: 0.5 × 0.5 = 0x20000000 | not shifted: 0x10000000 |
| `msac.l` | subtracts | adds |
| `mac.w` (signed integer) | sign-extends the words | zero-extends them |
| `mac.l` with load | product + load | faults (SIGSEGV) |

Only the integer `mac.l` is right. So EMAC loops cannot be checked in
qemu directly. This directory checks them anyway, with a model of the
manual's EMAC:

| File | What |
|---|---|
| `../../dsplib/emac.inc` | The EMAC instructions as assembler macros (`EM_MAC`, `EM_MSAC`, `EM_MACW`, `EM_MACLD`, `EM_TOACC(I)`, `EM_MOVCLR`, `EM_FROMACC`, `EM_MACSR(I)`, `EM_RDMACSR`). In a normal build each macro is the plain instruction. With `--defsym EMAC_SIM=1`, each one calls the model and keeps every register and the CCR. |
| `emac_sim.c` | The model (CFPRM Rev. 3, ch. 1.4 and 6). It covers signed integer and signed fractional modes with truncation and no saturation, `.l` and `.w`, the scale factor (`<<` and `>>`: the macros' `sl` and `sr`; in fractional mode `<<` does not shift, as the MCF5249 measured; `>>` and the integer-mode forms are not measured on the chip and count as unsupported), MAC with load, MOVE to / from ACC, MOVCLR and MACSR. Unsigned, rounding and saturation are not modelled: they count in `emac_sim_unsupported`, which every check must report. It uses no 64-bit C types, because the m68k libgcc is 68020 code. |
| `emacify.py in.S out.S` | Rewrites a `.S` that has raw EMAC instructions into the macros, for loops written before `emac.inc` existed. It also drops the `.s` size from branches, because the model's macros are long. |
| `selftest.sh` | Checks the model against the chip. dsplib's EMAC filters (`fltemac_cf.S`) give their C models' words on the unit (boot log `fltemac ... ok L0 S0 M0`). Rewritten by `emacify.py` and run on the model, they must give the same words (4000 cases each), and the probe 0.5 × 0.5 must read 0x20000000. Output: `ladder 0 mix 0 svf 0`. First it checks that the boot checks catch a wrong loop (the C models with one word changed): `wrong loops caught: ladder 300/300 mix 300/300 svf 500/500 ok`. |
| `qemu_probe.sh` | The table above, measured. |

## How a port uses it

1. Write the loop with `emac.inc`'s macros (`.include "emac.inc"`, with
   `-Wa,-I<kernel>/dsplib`). Branches that jump over a macro carry no
   size (`bne 1b`, not `bne.s`).
2. Write its C model, which is the PC build and the reference. Then a
   qemu check: the same random blocks through the model and through the
   loop, built with `-Wa,--defsym,EMAC_SIM=1` and linked with
   `emac_sim.c`, compared word for word, with `emac_sim_unsupported == 0`.
   Examples: `echofield/tools/bench/fx_check.sh` and `grain_check.sh`.
3. Check it once on the unit, in a `make CHECK=1` build: at boot against
   the same model, a mismatch stops the app (`kernel.h` `BOOTCHECK`;
   `echofield/core/fxk_check.c`, `ef_emac_check`). The model follows the
   manual, but the chip has the last word. Then the normal build uses it
   with no check and no fallback.

The model covers the manual's arithmetic, not its timing. Instruction
counts of a model build mean nothing; measure on the unit.

Known limits:
- `msac` and the `.w` forms follow the manual, but no chip-checked loop
  uses them yet.
- The MACSR flags (N, Z, V, EV) read as 0.
