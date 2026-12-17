# Optimizations: what the chip measured — VERY IMPORTANT

**Read this before writing or porting anything that runs on the DP-008EX.**

This is a list of figures measured on the unit (MCF5249 at 139.87 MHz), and the kernel tools built on them. Each figure comes from `usbprobe` (`usbprobe/ref/EMUCAL_*.TXT`); none is a guess. A rule here that a port ignores costs it CPU on every block.

- `PORTING.md` holds the porting rules. Rules 1, 19 and 25 apply what is below.
- The emulator (`emu/`) is calibrated against these files: `emu/tools/chipcal.sh`, mean error ~4 %.

## 1. Memory: what an access costs (cycles at 139.87 MHz)

| Access | Cycles | Notes |
|---|---|---|
| SRAM0 / SRAM1, any width | 1 | `movem` of 4 longs: 5.0 |
| SDRAM read, long | **24.2** | no data cache: every load goes to the bus |
| SDRAM read, word | 22.2 | |
| SDRAM write, long or word | 18.1 | the write buffer hides little |
| SDRAM `movem.l` read, 4 longs **on a 16-byte line** | **36.3** | a burst: ~9 a long |
| SDRAM `movem.l` read, 4 longs **across a line** | 91.9 | no burst at all: 4 single reads |
| SDRAM `movem.l` read, 12 longs from a line (3 lines) | 105.0 | |
| SDRAM `movem.l` read, 12 longs from 4 mod 16 | 160.6 | 2 whole lines burst, 4 longs single |
| SDRAM `movem.l` write, 4 longs on a line | **30.2** | writes burst too |
| SDRAM `movem.l` write, 4 longs across a line | 72.6 | |
| SDRAM to SDRAM copy, `move.l (An)+,(An)+` | 40.3 a long | |
| SDRAM to SDRAM copy, `movem` by lines | 66.3 per 4 longs | 16.6 a long: 2.4x faster |
| MBAR register read / MBAR2 write | 12 / 8 | |
| Instruction cache miss (a 16-byte line) | 34.5 | |
| `divu.l` | 35 | |
| `bsr` + `rts` | 46.4 | from SDRAM code |

**The rule that follows:** the SDRAM bursts **only whole 16-byte lines that one `movem.l` covers**, both reading and writing. Everything else is single accesses.

## 2. What to do with it

1. **Hot data in SRAM** (PORTING rules 1, 19). At 1 cycle against 24, nothing else comes close.
2. **When the data cannot live in SRAM** (samples, loops, delay lines), **bring a window into SRAM by lines**, work there, and put it back:
   - `cf_lines(dst, src, n16)` in `dsplib/cfint.h`: inline in the hot code, both ends 16-aligned. The C model is a byte copy, checked by `tools/cfint/check.sh`.
   - `memcpy`, for code that is not hot. Since kernel 1.57 it moves lines by `movem` once the source is on a line. 1 KB SDRAM to SDRAM: 35 µs with both ends on lines, 57 µs long-aligned off the line, ~80 µs long by long before.
   - `dma_copy()`: the DMA does it while the CPU works (§3). It is only a little faster than `memcpy` (21 against 29 µs/KB into SRAM1); its gain is the CPU left free.
3. **Align every SDRAM buffer that gets copied, cleared or walked to 16 bytes.**
   - **Static:** `KBSS16` (`kernel.h`). `kernel.ld`'s `SUBALIGN(4)` overrides `__attribute__((aligned(16)))`, so `aligned(16)` alone does **not** work in `.bss`. `KBSS16` puts the buffer in `.bss.a16`, placed first.
   - **Dynamic:** the pool (`pool_alloc`) and FreeRTOS's heap (`portBYTE_ALIGNMENT 16`) return 16-aligned blocks.
   - **Measured:** `lcd_fb` and `shadow` sat at 12 mod 16. `lcd_flush` with nothing changed cost 107 µs; aligned, 54 µs.
4. **Copies with both ends on a line are the fastest.** With only the source on a line, reads burst but writes do not.
5. **`memset` stores by `movem`:** 1 KB in 18 µs. **`memcmp`** compares longs: 1 KB in 118 µs, against ~290 µs byte by byte.
6. **Struct copies the compiler emits are `memcpy` calls**, so they got faster with nothing changed in the ports.
7. **REQUIRED: build with `-malign-int`.** Every port's `CFLAGS`, the kernel's and the DSP programs' (`DSPP_CFLAGS`)
   included, and every qemu check that builds the same code. Without it gcc puts `int`, `long` and pointers at 2 mod 4,
   and each such long access is split in two (§2b). A new port copies the flag; after a flag or struct change, run
   `kernel/tools/layoutdiff.py` (§2b).

## 2b. Misaligned operands (emulator, 2026-12-15: not on the chip yet)

The cost model is the UM's Table 3-9 (SRAM: +1-3 cycles; SDRAM: one bus access per piece, ~+18-38 cycles). No usbprobe figure
checks it yet. Measured with `EMU_MISALIGN` (`emu/README.md`), sloop / drum_machine / echofield playing:

- **The pool and the FreeRTOS heap: none.** Both give 16-aligned blocks. A second allocator would change nothing.
- **gcc's m68k ABI aligns `int`, `long` and pointers to 2 bytes** (`__alignof__(int) == 2`) unless `-malign-int`. Struct
  fields, globals and stack locals land at 2 mod 4. sloop's `mix_post` (audio, SRAM) read its locals at 2 mod 4:
  2.97 M of them in 6 s, 0.59 % of the CPU.
- **sloop built with `-malign-int`:** those go to 0. The CPU went 33.3 to 32.3 % (`mix_post` -6 %, `mix_part_run` -10 %),
  the 8 engines' renders sample-identical, the EMAC boot check ok.

**`-malign-int` is required (§2 rule 7). In place since 2026-12-15** in drum_machine, sloop, echofield, jt4000, usbprobe,
from_scratch and drumseq (`CFLAGS`, `DSPP_CFLAGS` / `DSPFX_CFLAGS`), and in the qemu checks and benches that build the
same code (`tools/bench/run.sh`, `*_check.sh`, `cfint/check.sh`, `halfband/check.sh`, `emacsim/*.sh`, `sloop/tools/*`,
`drum_machine/host` `make cf`). Every object of a build must use it, or none.

- **What changes:** `kernel/tools/layoutdiff.py OLD_BUILD NEW_BUILD` (two build directories made with `-g`: the
  linker drops the DWARF, so it reads the `.o`) lists every struct whose layout moved. With the flag: 30 of 145 structs
  in sloop, 28 / 93 drum_machine, 16 / 76 echofield, 29 / 105 jt4000. None of them is shared with assembly
  (`fx_cf.inc`, `grain_*.S`, `slk_emac.S`, `fltemac_cf.S`, `mixspan_cf.S`, `trance_cf.S` read structs made of longs) or with
  the DSP image (`fxapi.h`'s `fx_module` / `fx_param`: the same layout).
- **Files on the card: unchanged.** The structs saved raw keep their layout: echofield's session and presets,
  sloop's project (format 6) and arrangement, jt4000's `jt_global` / `jt_seq`; jt4000's FX snapshot is written byte by
  byte. sloop's project formats 1-3 (FM-1) moved, but this build never reads them from the card.
- **SRAM:** the structs grow a little (drum_machine `E` 13344 to 13952 bytes, sloop `.sram` 32456 to 32532 of 32768).
  Everything still links and sloop's overlay keeps the same 16 functions.
- **Checked:** `grain_check`, `fx_check`, sloop's `emac/check.sh`, `cfint`, `halfband`, the EMAC selftest: all equal to
  the C models. Output hashes the same with and without the flag (jt4000 TRANCE presets 1 and 5, ACID2, echofield presets
  0 and 3). sloop's 8 engines render sample-identical (slbench) and the boot check says `emac, cfint ok`.
  drum_machine's pad hits are sample-identical (each 8 frames later in that run: task timing). No fault and no underrun on
  `dp8` for any of the four. usbprobe's calibration: MAE 4.7 %, as before.
- **Gain on `dp8`** (busy CPU while playing): sloop 33.3 to 32.3 %, drum_machine 37.9 to 37.3 %, jt4000 53.0 to 52.9 %.
  Misaligned operands: sloop 0.68 to 0.08 % of the CPU, drum_machine 1.17 to 0.88 %. What is left is mostly the SDRAM
  stacks' `movem` (below).
- **Stacks in SDRAM:** a function's register save (`movem.l` in its prologue / epilogue) bursts only when SP is on a line,
  and SP's place moves with each build's frames. 0.7-1.3 % of the CPU (most of it `acc_mac`, the boot check's C model, since
  inlined: §2c; and `audio_send_isr` on sloop's idle stacks). Moving a stack by 4-12 bytes changes it by up to ~0.5 %. The audio task's
  stack is in SRAM, so the audio path is not affected.
- **Data that is misaligned by format** (24-bit / odd WAV chunks, `font5x7`, `lcd_fb` text): < 0.1 %.

## 2c. The EMAC loops: verified, in use, no fallback (2026-12-15)

**Every EMAC loop gives its C model's words on the unit, and every app uses them with no choice and no fallback:** the kernel's
filters (`fltemac`: ladder, mix, svf) and half-band (`hb_up_emac`), drum_machine's `mix_span*_emac` and voice prefetch,
echofield's `fx_emac.S` / `grain_emac.S`, sloop's `slk_emac.S` and cfint, jt4000's `tr_super_emac` / `tr_svf_vca_emac`.
On the chip the boot checks said 0 (e.g. `usbprobe/ref/KLOG*.TXT`: `fltemac probe 20000000 fallas ladder 0`, the line cut
there; `audio: half-band emac (check 0)`; sloop `slk: emac, cfint ok`; drum_machine `prefetch: ... -> ON`), and all the apps
run on them. So the normal builds no longer check nor choose at boot: the pointers are set to the EMAC forms at build time
(`fltemac.c`, `mixspan_sel.c`, `slk_select`, `echofield/core/engine.c` `EF_EMAC`, `trance.c`), the integer and C forms
stay only as the models and for the qemu benches.

- **A fault stops the app, visibly:** no silent switch to a slower form. A prefetch DMA error while playing calls
  `dm_fatal` (`dmio.h`: `panic` on the unit, `abort` on the PC).
- **`make CHECK=1`** (every app; sloop's `LOG=1` too) builds the boot checks back (`kernel.h` `BOOTCHECK`, `-DDM_BOOTCHECK`):
  each logs `check <what>: <n>` and a mismatch is a `KERNEL PANIC` (`check <what>: <n> bad`). Run it once on the unit after
  a change to a loop, to `emac.inc` or to the compiler flags, then go back to the normal build ("make clean" in between).
  Checked on `dp8`: the five CHECK=1 images boot with every check at 0, and a sabotaged one (`mixspan 1:1` + 7) stops on
  the panic screen. Since: `dsp emac` (1.58), `half-band` and `half-band down` (1.59) at 0 on `dp8` (ECHOFIELD,
  2026-12-16). Every check is ok: the normal builds leave them out. The flags in the CPU log and the `slk:` line are those of the CHECK build.
- The loops are checked on the PC side as before: qemu on the EMAC model (`emacsim/selftest.sh`, `halfband/check.sh`,
  `cfint/check.sh`, `sloop/tools/emac/check.sh`, `echofield/tools/bench/{fx,grain,boot}check.sh`, the benches' hashes).

The boot checks (CHECK=1) run each EMAC loop against its C model on random blocks (PORTING: EMAC always). Code and data in the
SDRAM make small helpers costly: a call is ~46 cycles plus its `movem`, a global read 24, a `divu.l` 35. Measured on
`dp8` (the checks' functions, from boot):

| | before | after |
|---|---|---|
| echofield (`fxk_check` + the filter checks) | 5.90 s | **0.89 s** |
| drum_machine, sloop, jt4000 (the filter checks, `fltemac.c`) | 0.75 s | **0.21 s** |

What did it:
- **The helpers inlined** (`always_inline`): `fltemac.c`'s `smul` / `acc_*` (the accumulator in registers, not an `acc_t`
  on the SDRAM stack: ~640 cycles a call before), the random generators, `rr`.
- **The generator loads and stores its state once** a call (xorshift32 on a local), not at each step.
- **No divide for a range:** `below(n)` / `ck_below(n)` take a mask and retry (< 2 tries on average), so the generator needs
  good low bits: xorshift32 (the LCG's low bits are not).
- **echofield's tape line** (2048 words) is filled once and kept, 64 random words refreshed a block. It is compared where
  `in` wrote each block, and whole every 32 blocks and at the end (a stray write stays until then).

The checks still catch a wrong loop: `kernel/tools/emacsim/selftest.sh` (the filter checks against the C models with one
word changed: 300/300, 300/300, 500/500) and `echofield/tools/bench/bootcheck.sh` (a fault in each stage, a stray tape
write included). On `dp8` each app still selects its EMAC loops.

## 2d. The effects DSP: by blocks, on the EMAC (kernel 1.58; on the chip with the 1.59 link, 2026-12-16)

The DSP is a ColdFire V2 with EMAC at 118.5 MHz, all its 128 KB at one cycle. `emu/out/dspbench` runs its real program
(runtime + module) with the link and the UART. Its check: the reverb gives 46 % where the unit measured 43 % (1.44). Load at 22.05 kHz:

| module | a frame at a time (1.57) | 1.58, the module as it was | **1.58, by blocks** |
|---|---|---|---|
| **echofx**, by stages, products in pairs on the EMAC | 64.1 % | — | **35.6 %** |
| **sloopfx** + the chorus (from the CPU, third send), by stages on the EMAC | 23.2 % (no chorus) | — | **20.8 %** |
| **reverb**, by stages (combs, allpasses), cut to the shortest comb | 46.7 % | 44.9 % | **39.2 %** |
| **revdly** (the delay a frame at a time inside the block) | 49.0 % | 48.7 % | **44.9 %** |
| **sbgrains** = revdly + SOUNDBOX's grains (third send) | — | 55.5 % | **55.3 %** |
| **gatevrb**, mulq on the EMAC under 2^15 | 27.4 % | 28.3 % | **21.3 %** |
| **spiral**, mulq / mul30 on the EMAC | 20.1 % | 18.6 % | **12.4 %** |
| **resonator**, each comb over the block | 19.7 % | 20.9 % | **17.2 %** |
| **granular** (feedback: a frame at a time in the block) | 18.0 % | 18.8 % | **14.6 %** |
| **delay** | 15.1 % | 16.7 % | **13.8 %** |
| **tapestop**, a straight path while it plays | 12.1 % | 13.8 % | **9.6 %** |

At 44.1 kHz (divider 1) the same modules: reverb 83.2 -> **68.7 %**, gatevrb 49.8 -> **35.7 %**, resonator 34.9 ->
**27.6 %**, granular 30.8 -> **22.2 %**, spiral 30.4 -> **18.2 %**, delay 26.9 -> **21.2 %**, tapestop 20.7 -> **12.2 %**.
Every one gives the same words as before (`dspbench -n`, the old build against the new; on the PC
`drum_machine/dsp/fx/host/`), the longest gap without a look at the link under 4700 cycles.

- **Most of it is the runtime's own cost a frame**, gone once the module takes a block: tapestop alone is 98 -> 67
  cycles a frame, in the runtime 20.7 -> 12.2 %. A module that already took a block (sbgrains) gains only what its code
  gains alone.
- **mulq (x g >> 15 for any x: two multiplies) is one EMAC product for |g| < 2^15** (`mulqe` = `cf_q15`, jtfx.h; the
  same words). gatevrb alone 1035 -> 756 cycles a frame, spiral 412 -> 244 (mul30: its two halves in one `cf_q31p`).
  Gains of 2^15 and past (a sine at its peak, a wet gain over 1) stay in C.
- **Not everything pays:** the reverb's comb (two products, each rounded towards zero, which the EMAC does not do) is
  at ~41 cycles a sample; the stages alone gave 1726 -> 1689. Two grains in step on the EMAC's two accumulators (the
  second product's wait hidden) cost more in selects than they saved (2552 -> 2735): back out.
- **A long part needs more looks:** at 44.1 kHz a 48-frame reverb part looks at the link after each comb (gap 6163 ->
  4222); cutting it in two parts of 24 instead cost 2 % (the per-comb setup twice).
- **Scratch is the runtime's** (`host->work`, `FX_WORK` words, fxapi 6): the reverb's block buffers came out of the
  pools, and resonator / revdly / sbgrains use it too.
- **On the chip (2026-12-15): the DSP's accumulators hold garbage at reset.** The first CHECK / LOG build said
  `dsp emac 3 bad`: the runtime's check used ACC0, ACC2 and ACC1 each once before any MOVCLR, and every `cfint.h` form takes
  its accumulator as 0. The main CPU never showed it (each task starts with its EMAC context at 0), nor the emulator (it
  starts them at 0). `cf_emac_clear()` (cfint.h) now clears the four in `rt_main` and `rt_recover`: the check says 0 on
  `dp8`. Before it, a module's first product on each accumulator could be wrong once (a reverb's feedback seeded with it).
- Found by the PC harness on the way: the delay read past its line when Time was under the Wow + Chorus depth (now
  clamped), and gatevrb's gate overflowed when Hold was shortened while open (its output reached 100 431).

- echofx alone: 3000 cycles a frame -> 1510 with 24-frame blocks. The same code with one frame a call: 4581. The
  stages only pay with a block.
- The block gives the registers back: each stage keeps its few values in registers, where the whole effect in one loop reloaded
  them every frame. The EMAC on its own, in the old loop, gave 3032 -> 2523.
- ~~The worst stretch without looking at the link counts as much as the load: three frames of FIFO slack.~~ Wrong on
  the chip (2026-12-16): the DSP's TX FIFO gives no slack to a frame written late. Polled between stages (max gap ~25 us),
  the runtime lost ~2,800 frames a second with a module running (the return's fritura), 0 in pass-through; 5 frames
  written ahead, 2 us between reads and looks every 23 us changed nothing. **The link is now an interrupt** ("PDIR2 full",
  level 6, rt.c `link_isr`): each frame in, its output frame out at once (`tu` ~0, clean on the unit). `host->io()` keeps
  only the UARTs (`FX_IO_CYCLES`). `set_param()` was the worst stretch (echofx 15 285 cycles, sloopfx's Freeze 88 617).
- **A chip's interrupts: silence the loader's first.** The DSP's resident loader leaves sources on; lowering the mask without
  masking IMR / INTPRI / the UARTs' UIMR and catching the spurious vectors hung the runtime (`dspfx runtime NO`). Same
  rule as the main CPU's `hw_early_init` (v0.41).
- The third send (`FXH_MUX`) costs the link nothing: at divider 2 the module gets one frame of each pair anyway, so the
  pair's second frame carries the aux value with a tag (`FX_MUX_TAG`). At half rate the kernel stops duplicating frames;
  at 44.1 kHz (JT-4000) it sends the pair's mean send, which is what the runtime used to average. Main CPU: SLOOP saves
  its chorus (`cho_bus`, 2 interpolated reads + 1 write a frame from SRAM), JT-4000 its 4 grains a frame.
- The grains cost 551 cycles a frame on the DSP (`dspbench -n`: revdly 2045, sbgrains 2596). revdly's code is 12.9 KB of
  the 14 KB slot: sbgrains fits only with the cores' cold code (parameter updates, init) at -Os (`FX_COLD`, fxlib.h). Same
  output word for word (`-n`); through the runtime two such builds can differ by a block, because `set_param()` takes
  a different time and the parameters land at another block.

## 2e. Finding what still reads the SDRAM (emulator, 2026-12-15)

`emu/out/slbench -D N` lists every SDRAM data access of the measured blocks by function and by site (instruction ->
object), pointer reads included (`sdram_refs.py` sees only absolute addresses). `-f N` adds each function's **fetch
wait**: the cycles its code waited for the I-cache, the cost of code in the SDRAM. Run both before optimizing.

- **SLOOP GRAIN** (CPU.LOG: one PNO FREEZE voice 110 000 cycles a block, every dropout of the log): 29 000 cycles a
  block of SDRAM reads, a byte of ADPCM and the zone's `n` and `off` (`SMP_ZONES`, through a pointer) for every
  decoded sample, plus ~45 instructions of decoding, at up to 16 source samples an output sample. The sets are now
  decoded once into the pool at boot (1.4 MB, ~0.3 s), and a grain stages its block's samples into SRAM by lines:
  PNO FREEZE 101 600 -> 29 300 cycles a voice-block (emulated), the same words (sloop/README.md).
- **PHYS and VOICE:** under 1 % of their cycles are SDRAM data. What is left of the SDRAM is code: PHYS SYMP's
  `px_string_run` / `px_symp_run` and the per-block code (`sl_render`, `events_block`, `phys_render`,
  `px_string_block`) wait 5 000-10 000 cycles a block on the I-cache (`-P 64`).
- **Still to do (2026-12-15):**
  1. The chip's CPU.LOG of the GRAIN image (`sloop/out/sloop.101`, LOG=1): GRAIN's `eng` figure (emulated 29 300
     PNO FREEZE, 14 700 HORN CLOUD; it was 110 000 / 119 000 on the chip), `ov`/`un` with GRAIN and PLAY. Then
     refresh `emu/ref/sl.elf` and the calibration table with that build.
  2. Code to SRAM: PHYS SYMP's `px_string_run` / `px_symp_run` (fetch wait 1 500 / 840 a block), and the
     per-block code `sl_render`, `events_block`, `phys_render`, `px_string_block`, `px_modal_block`,
     `px_modal_exciter`, `px_svf_coef` (1 000-2 000 each). It needs room: the kernel's `send_ring` (8 KB -> 2 KB).
  3. The arithmetic left, all in SRAM already: `px_modal_run` 26 000 cycles (CELLO BOW), `formant_render`
     17 000, `gr_run` 23 000 (PNO FREEZE: two `muls.l` a sample, the stage's tail fill).
  4. Fixed costs per block: `mix_part_run` ~8 900 and `mix_post` ~7 500 cycles with one part, the half-band
     4.6 %; log the source of the worst block in CPU.LOG.

## 3. DMA

| Channel | Owner |
|---|---|
| DMA0, DMA1 | audio (IIS out / in) |
| DMA2 | kernel `dma_copy` (`src/dmacopy.c`, since 1.57; it was the UART, which now goes by interrupt) |
| DMA3 | drum_machine's voice prefetch (`app/ui/prefetch.c`: line transfers, BWC 001, 2 x 2032 B in SRAM1's middle 4 KB `.sram1m`; always on; CHECK=1 builds render with and without it at boot and stop if the output differs, §2c) |

**The API:**
- `t = dma_copy(dst, src, n)` (or `dma_copy_ex(.., DMA_SHARE / DMA_FAST / DMA_CPU)`) queues a copy and returns a ticket. `dma_copy_done(t)` reports whether it is in place, and `dma_copy_wait(t)` waits for it. `dma_copy_sync` does both.
- A copy ends with an interrupt at level 2, which starts the next copy in the queue (16 entries). Copies over 0xFFF0 bytes go in pieces.

**What the DMA reaches:** the SDRAM and SRAM1, not SRAM0 and not the flash.
- Ends and length multiples of 16 use line transfers. Multiples of 4 use longs.
- Anything else, or a full queue, is copied by the CPU at once (ticket 0).

**Measured on the chip** (`usbprobe/ref/EMUCAL_k157_dma.TXT`, 1 KB, µs):

| Copy | DMA, longs | DMA, lines | CPU (`memcpy`, movem lines) |
|---|---|---|---|
| SDRAM to SRAM1 | 45 | **21** | 29 |
| SRAM1 to SDRAM | 38 | **18** | 20 |
| SDRAM to SDRAM | 75 | **30** | 35 |

- **Lines are twice as fast as longs** for the DMA too. Line transfers need the ends and the length on 16 bytes.
- **The DMA is only a little faster than the CPU.** Its gain is that the CPU does something else meanwhile.

**VERY IMPORTANT: BWC (DCR bits 27:25) decides who gets the bus.**
- **`BWC = 000`:** the DMA has priority over the core (UM 9.7.1.1). Every SDRAM access of the CPU (data, stack, instruction-cache misses) waits until the copy ends.
  - Chip: 1000 SDRAM loads took 404 µs alone and 1351 µs beside a line copy.
  - Queueing 102 KB of `dma_copy` took the caller 2.7 ms, as long as the copy itself.
  - A long copy at `BWC = 000` can starve the audio of any code that touches the SDRAM.
- **`BWC = 001..101`:** with MPARK park-on-core (this unit: 0x41), the core keeps priority and the DMA takes the bus when the core leaves it. Code running from SRAM on SRAM data leaves it all of it.
  - `dma_copy` and DMA3 use `BWC = 001`.
- **Chip, `BWC = 001`** (`usbprobe/ref/EMUCAL_k157_bwc.TXT`):
  - The DMA loses almost nothing: 1 KB of lines SDRAM to SRAM1 in 23 µs (21 at `000`), SDRAM to SDRAM in 32 (30).
  - **A CPU working in the SDRAM still loses about half its speed:** 1000 loads took 782 µs, against 404 alone and 1354 at `000`. Park-on-core gives the core the next turn, not the bus in the middle of a DMA burst.
  - **The caller is freed:** queueing 102 KB of `dma_copy` took 108 µs (2.7 ms at `000`).
  - The copies end later when the CPU keeps the bus busy (5.4 ms with a wait that polled the SDRAM; the wait now spins on `nop`).

**Three ways to copy, picked per call:** `dma_copy_ex(dst, src, n, mode)`; `dma_copy` is `DMA_SHARE`.

| Mode | What | When |
|---|---|---|
| `DMA_SHARE` | DMA, BWC 001: the core first | beside real work: the audio running, an engine in SRAM while the next window arrives |
| `DMA_FAST` | DMA, BWC 000: the DMA first, the fastest | nothing real-time touches the SDRAM meanwhile: loads at start-up, the audio stopped, project load; or a copy short enough that the CPU's wait does not matter |
| `DMA_CPU` | `memcpy` now (movem lines) | small copies, data needed at once, ends the DMA cannot reach (SRAM0, flash), CPU otherwise idle |

Chip (`usbprobe/ref/EMUCAL_k157_modes.TXT`, the system running):
- `DMA_FAST`: 96 KB SDRAM to SDRAM in 2168 µs (22.6 µs/KB).
- `DMA_SHARE`: 102 KB in 4770 µs, about half the bus left to the CPU.

**So: a DMA copy pays when the CPU works from SRAM meanwhile** (an engine rendering in SRAM while the next window arrives). Beside SDRAM-heavy CPU work, it is no better than `memcpy`.

- **Audio DMA0/1** move one sample at a time on a peripheral request, which is little bus.

**Not modelled in the emulator yet:** memory-to-memory transfers take no time there, and the bus is not shared. Model it from these figures: lines at ~46 / 39 / 66 cycles each (to SRAM1 / from SRAM1 / SDRAM to SDRAM), longs at ~25 / 21 / 41.

## 3b. Where the apps use it

- **echofield `grain_load`** (`core/engine.c`): a grain's 512-byte block from the SDRAM source by `cf_lines`. The pool's sources are 16-aligned. Estimate: ~1,300 cycles against ~3,100 a long at a time. The output is identical (qemu `EMACSIM=1 run.sh` hash).
- **drum_machine voice prefetch** (DMA3, above): back in the build since 1.57. Always on since 2026-12-15 (§2c); its boot test, now in CHECK=1 builds only, logs `prefetch: off X us on Y us`. **On the unit it chose ON.** 8 voices x 200 blocks rendered in 9352 µs, against 9969 µs without: 6.2 % less. The output is identical. The test copy: 2000 B in 54 µs (lines, BWC 001).

## 4. I/O: nothing waits on a bus (kernel 1.57)

| Device | How | Measured on the chip |
|---|---|---|
| LCD (QSPI CS1) | `lcd_flush` compares and queues 32 chunks; the QSPI interrupt (level 4) sends them | full frame: 118 µs of CPU, was 1960 µs polled. Nothing changed: 54 µs, was 649 µs. The wire time (1843 µs) runs in the background |
| LEDs (QSPI CS0) | `qspi_xfer`, polled: a word now and then | |
| DSP link (UART0) | 512-byte queue sent by TXRDY (level 5); `tx_done()` only where the bytes must be out | runtime 82 ms, was 88; reverb 198 ms, was 211 |
| SD | **polled**: the 5249's DMA has no request line for the flash-media interface (UM Tables 14-9..12) | 1 / 8 / 64 blocks: 340 / 881 / ~4400 µs |

Interrupt levels: 2 `dma_copy`, 3 tick, 4 QSPI, 5 UART, 6/7 audio. Autovectors go by level, so a new interrupt needs a free level.

## 5. Measuring: what went wrong once

- **With interrupts off, `cpu_us()` misses the tick.** It clamps rather than go back, so a span across a tick reads short or 0. Time interrupt-off code with TIMER0 (`TCN0`, free-running, 8.75 MHz, 16 bits: 7.4 ms), as `usbprobe/bench.c` `tcn_us()` does.
- **A best-of-N picks a wrong 0.** Check the figure against the emulator (`chipcal.sh`).
- **The compiler drops or merges a loop it can prove useless.** Use `volatile` loads and `noinline`.
- **Re-measure after a kernel change:** install `usbprobe/out/usbprobe.101`, take `/USBPROBE/EMUCAL.TXT`, then:
  - `usbprobe/tools/calcmp.py NEW OLD` against the previous chip file;
  - `emu/tools/chipcal.sh NEW -s 20` against the emulator.
- Keep the chip's file in `usbprobe/ref/`.
