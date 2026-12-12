# tools/emac: SLOOP's EMAC loops against their models

`port/slk.h` holds the per-sample loops of SLOOP's core rewritten for the
MCF5249 (PORTING.md rules 2, 3, 12, 13):

| Loop | What | Was |
|---|---|---|
| `op`, `op0`, `fb` | an FM6 operator over a block, with / without a modulator, with feedback | `fm6_core.c` `fm6_op_run` / `fm6_op_fb` (`__muldi3` a sample) |
| `vout` | an FM6 voice into its part (DC blocker, level ramp) | `eng_fm6.c` `fm6_render` (`__muldi3` a sample) |
| `smp` | a SAMPLE voice: IMA ADPCM, interpolation, BITS, DRIVE, tone, level | `eng_sample.c` `sample_render` |

Each has three forms that must give the same words:

- the model (`port/slk_c.c`, `slk_*_model`): the core's own C, 64-bit
  products included. The PC build (`host/`) runs it.
- the integer form (`slk_*_int`): the same from 32-bit pieces. It is the
  fallback.
- the EMAC form (`port/slk_emac.S`): signed fractional MAC, in SRAM0.

`check.sh` runs the random blocks of `port/slk_check.c` through the integer
forms natively and through the EMAC forms on the EMAC model
(`drum_machine/kernel/tools/emacsim`, because qemu's own EMAC is wrong). It
prints:

    slk_c.c integer = model, 5000 runs (op, op0, fb, vout, smp)
    slk_emac.S (EMAC model) = model, 2000 runs (op, op0, fb, vout, smp)

At boot, `slk_select` (from `sl_init`) runs the same check on the chip. It
uses the EMAC forms only if all 300 runs agree, and otherwise the integer
forms. The result goes to the kernel log (`slk: emac (op 0 ...)`) and to the
first line of `/SLOOP/CPU.LOG` (`loops emac`).

Needs `build/gen/felucca_tables.h` (`make`), `m68k-linux-gnu-gcc` and
`qemu-m68k`.
