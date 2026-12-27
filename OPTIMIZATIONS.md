# Optimizations: what the chip measured — VERY IMPORTANT

**Read this before writing or porting anything that runs on the DP-008EX.**

This is a list of figures measured on the unit (MCF5249 at 139.87 MHz), and the kernel tools built on them. Each figure comes from `usbprobe` (`usbprobe/ref/EMUCAL_*.TXT`); none is a guess. A rule here that a port ignores costs it CPU on every block.

- `PORTING.md` holds the porting rules. Rules 1, 19 and 25 apply what is below.
- The emulator (`emu/`) is calibrated against these files: `emu/tools/chipcal.sh`, mean error ~4 %.

## 0. First of all: work done more often than it matters (the top waste, 2026-12-18)

**The rule.** Look for work that runs many times when running it fewer times would change nothing anyone hears or
sees, then do it only when its input changed, or at the rate it is needed. Check this before any instruction-level
work. It costs nothing to fix, and every port has it.

**What to look for:**
- **Timers that redo work with no change check:**
  - a redraw every N ms;
  - every LED resent;
  - a status line rebuilt;
  - a register polled when an interrupt or a flag would tell.
- **Work at a fixed rate higher than the result's:**
  - a screen value that moves 10 times a second, redrawn 60 times;
  - a meter whose bar moves a pixel, drawn every pass.
- **Work at the audio rate whose result only matters per block, or per second:**
  - counters;
  - statistics nobody reads in a release build.
- **A whole thing redone when one part changed:**
  - the whole screen for one value;
  - the whole LED set for one LED.

**How to fix it:**
- Keep the last state sent or drawn and compare before redoing.
- Set a dirty flag where the input changes.
- Quantize what is compared to what shows: the bar's pixels, not the peak's value.

**Found and fixed so far:**

| Where | What it did | Now |
|---|---|---|
| Kernel panel (2.1) | resent all LEDs every 64 passes | sends only on a change (`led_out`) |
| Kernel panel (2.0 → 2.1) | a task woken every 2 ms, with two switches each time | the tick calls `panel_tick` (§ scheduler) |
| Kernel `lcd_flush` (2.0) | sent the whole screen | sends only the chunks that changed |
| Kernel `stream.c` | statistics kept with nothing reading them | removed |
| PADLOOP, ECHOFIELD, SLOOP, JT-4000, drum machine UIs | redrew the screen every 100-500 ms with nothing changed (PADLOOP 120 ms) | redraw only on a key or a change of `live_sig()` (below) |
| Drum machine sample / FX screens | redrew every 150 ms / 1 s to follow the faders and the DSP | redraw when the slot's bytes or the DSP's state changed (`ui_sig_mem`) |
| Every engine and the kernel's audio path (2.1) | rendered, mixed, packed and sent silence at full cost | two layers of silence (§2g) |
| Kernel send interrupt (2.1) | 11,025 interrupts a second to send zeros to the DSP | masked once the ring holds only zeros (§2g) |
| PADLOOP disk task, drum machine stream task | woke every 2 ms with nothing streaming | sleep until a request kicks them (§2g) |
| Kernel `ctl_poll` (every port) | read the 25 pots 50 times a second | one read of `panel_fader_gen` when nothing moved |
| Kernel audio path with a dry render (2.2) | packed and sent a send of zeros while the dry sound played | `AUDIO_DRY`: the send not read, its interrupt parked (§2h) |
| PADLOOP engine (2.2) | a voice's fixed work (more than mixing 32 frames) four times a DMA block | once: the block is the DMA block, events at their frame (§2h) |
| PADLOOP buses (2.2) | three buses cleared, summed and peak-scanned with no bus effect on | the voices straight into the mix (§2h) |
| Kernel output pack after a port's post (2.2) | a second pass over the block the post's loop had just written | `AUDIO_PACKED`: the post writes the converter's words (§2h) |
| PADLOOP LEDs | 13 `led_set` calls every 30 ms | only when their packed modes or `panel_led_gen` changed |
| PADLOOP load meter | two divisions a render call | raw TIMER0 counts, converted once a 200 ms window |

**The cost of a redraw is the drawing, not the LCD.** `lcd_flush` already sends only the chunks that changed, so a
redraw with nothing changed still pays all its text formatting, fonts and lists into the frame buffer, plus the
32-chunk compare.

**The UI's pattern (k2.1, every port):**
- `live_sig()` hashes what the open screen shows that moves with no key: the load the title shows, the bar, the step
  playing, the voices, the record state. Each value is hashed as the screen shows it: the load is sampled twice a
  second, seconds as seconds.
- The main loop computes it at most every `DRAW_MS` and redraws only when a key set `dirty`, or when the signature
  changed. A live-only change redraws at most every `LIVE_MS`, the old forced rate, so nothing draws more often than
  before.
- A live meter on screen (PADLOOP and ECHOFIELD input) hashes the time: it stays live.
- Helpers: `uikit.h` `ui_sig`, `ui_sig_mem`.

**Measured (PADLOOP, emulator, 2026-12-18):**
- At rest, the LOG build: 12.1 % → 11.3 % of the CPU.
- Playing (`emu_play.sh`): 63.9 % → 63.7 %. When keys move, the screen redraws anyway.

**Candidates found, not fixed yet:**
- **`make_rows`** runs on every pass of the drum machine's sample screen (every 20 ms).
- **SLOOP and ECHOFIELD** still render silence (their `render_cb` returns 1 always): the kernel layer cannot skip
  their work.
- **The panel's scan** (`panel_tick`, 0.22 % at rest) and the tick (0.16 %) are now the largest items at rest.

(The engine's silence, the stream polling and the disk task at rest, listed here before, are fixed: §2g.)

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

**An inline asm that writes its output before it reads its last input needs `&` (2026-12-23).** `cf_pack16(hi, lo)` is
`swap %0` + `move.w %1,%0` with `"+d"`: called with one value twice (a mono take), gcc gave both operands one register,
and the word's low half was the sign, not the sample. It is `"+&d"` now. No other port passed the same value twice. The
random check of the intrinsics could not see it (its operands are two variables); LOOPER's `tools/bench/engine_check.sh`
did, by comparing a whole scene of the engine on the emulated chip with the PC's build. `kernel/tools/cfint/check.sh`
has the case now.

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

## 2f. The build and the audio path's last cycles (k2.1, emulator, 2026-12-18; not on the chip yet)

**LTO, whole program (`padloop` `LTO=1`, test option).**
- **How it builds.** It first links the whole program with the plugin, so LTO sees what the assembly calls. It keeps
  that link's LTRANS assembly (`-save-temps=obj`) and assembles it into `lto.o`. Then the usual link runs:
  `rtsram.py` looks for the C items in `lto.o`, and `kcheck` checks the result.
- **`-r` is no good:** it keeps every global function, and the code grew 668 B.
- **What LTO needs from the code:**
  - `__attribute__((used))` on what only top-level asm calls (`dma_in_irq`, `send_irq`, `input_irq`, `send_sv`,
    `pf_isr`, `s_rd`, `s_wr`, `send_ring`);
  - `used, externally_visible` on `memcpy`, `memset`, `memmove` and `memcmp`, which gcc calls by itself;
  - absolute `-Wa,-I` paths do not matter, because the link runs from the port's folder.
- **Results:**

  | Measure | Without LTO | With LTO |
  |---|---|---|
  | SDRAM code | 212,688 B | 207,424 B (−5.3 KB) |
  | SRAM0 free | 44 B | 420 B |
  | Absolute calls in SDRAM code | 1,317 | 1,098 |
  | Play (`emu_play.sh`) | 62.7 % | 61.9 % |
  | At rest, LOG build | 11.3 % | 10.9 % |

  0 underruns. The static functions keep their names (one partition), so `rtsram.py` and `kcheck` work unchanged.
- **Why the SRAM calls do not shrink** (`kernel/tools/sramcalls.py`): all SRAM code is already one section per file. The near calls left are the
  scheduler's assembly sections calling each other, ~40-70 B a port.
- **A jump relaxer would not pay.** GNU ld has none for m68k, and gas relaxes only inside a section. Writing one means
  writing a linker, for ~50 B of SRAM.

**`fill_full` (the full-rate output, 44.1 kHz ports).**
- **What changed:**
  - `cfint.h` `cf_pack_dac`: one compare a channel against its own low word, and swap + `move.w` to join. Same bits
    (`tools/cfint/check.sh`).
  - The send and the return go in one pass, with the ring written by contiguous runs.
  - The return's multiply is `muls.w`: `ret_gain` is clamped under 32768.
- **Result:** at rest, 32.8 → 26.7 Mcycles in 8 s (~87 → ~75 cycles a frame), −0.55 % of the CPU.

**The send interrupt (11,025 a second).**
- **What changed:** the common case is assembly (`audio_send_isr`). It saves 5 registers into SRAM (`send_sv`), with
  no stack and no C call. It needs the 4 frames rendered and not across the ring's end. Anything else goes to the C
  path through `ISR6_ENTRY`, now in SDRAM.
- **Result:** 18.1 → 12.7 Mcycles in 8 s (~205 → ~144 cycles a call), −0.47 %.

**Both together:** PADLOOP at rest (release) 13.4 % → 12.3 %, playing 63.7 % → 62.7 %.

**Fixed on the way:**
- **`rt_cf.S` never got the C defines** (`ASFLAGS` lacked `-DDM_RTSTATS`), so LOG builds had no per-task time.
  CPU.LOG's `tk` was empty, and the stack overflow check did not run. Every Makefile now passes `ASDEFS`.
- **`kcheck` checks the three audio interrupts** as EMAC-free roots.

## 2g. Silence costs nothing, and the rest of the idle load (k2.1, emulator, 2026-12-18; not on the chip yet)

**PADLOOP at rest (release, emulator, 32-40 s): 12.3 % → 1.5 % of the CPU** (the `LOG=1` build: 2.7 %). Playing (`emu_play.sh`, 42-46 s):
28.2 % → 27.1 %. The audio is bit-identical (host tests at 22.05 and 44.1 kHz; the emulator's output the same, a few
frames earlier or a block earlier per hit: timing only), except where the CPU guard sheds a voice in another window.

| Step | At rest |
|---|---|
| Before (k2.1 with §2f) | 12.3 % |
| Two layers of silence (engine + kernel) | 4.4 % |
| The send interrupt parked | 3.2 % |
| The voice scan replaced by a flag; the beat clock and `ticks()` without divisions | 3.1 % |
| The stream / disk task asleep with nothing to read | 2.4 % |
| `fill_full`'s 14 SDRAM loads a call into SRAM (`rtsram.py`); `ctl_poll`'s no-change test | 1.9 % |
| `ticks()` without its two divisions; the beat clock only for a bus effect | 1.7 % |
| PADLOOP's LEDs and load meter | 1.5 % |

**Layer 1, the engine: say "silence", write nothing.**
- `audio_render_fn` returns int: 0 means silence, and neither `lr` nor `send` was written.
- `audio_post_fn(lr, frames, sound, ctx)` gets that flag. With `sound` 0, `lr` holds nothing: the post either returns
  0, or writes all of `lr` and returns 1.
- A render made of pieces (the drum machine's sub-blocks, JT-4000's voices and players) uses `dsplib/silence.h`:
  `snd_piece()` zeroes the silent pieces only once a piece with sound came, `snd_done()` says whether any did.
- **PADLOOP:** `render_block` returns 0 when no voice is on (`v_live`, kept by `voices()`; no scan of the 24 voices),
  the input is off, and the mix stayed under `PL_QUIET` (256) for `PL_QUIET_BLK` blocks (~23 ms: the bus effects'
  tails). Commands, the clock and the input's ring read still run every block. `pl_post` with silence: the looper,
  the click and mix recording still get a block of zeros; with none of them, only the skip-back's timeline moves
  (`skipback(n, 1)`, `cap16` zeroed once).
- **The drum machine, JT-4000:** their existing "no voice" paths return 0. SLOOP and ECHOFIELD return 1 (not done).

**Layer 2, the kernel (`audio.c`): no work for a silent block once the buffers hold zeros.**
- Zeros written to the send ring are counted (`s_zrun`), and so are zeros written to the output blocks (`o_zrun`).
  Once the ring holds only zeros (2,048 frames) and the output blocks too (8 × 128), a silent block writes nothing.
- **Half rate:** the half-band filter's history is fed zeros until it holds only zeros (`hb_z`), then the output
  block is zeroed once.
- **The rare silent cases become a block of zeros** and take the normal path: the latency impulse, and the DSP's
  return still sounding (`ret_any`, the effect's tail).
- **The tagged third send** (`send_mux`, SLOOP's effects, JT-4000's granular one) writes its silent pattern once:
  0, then `FX_MUX_TAG`.

**The send interrupt parked (IIS2 TX, 11,025 a second).**
- Once the ring holds only zeros, its interrupt is masked. The IIS transmitter on underrun repeats the last sample
  (UM, interrupt sources: "the action of the IIS transmitters on FIFO underrun is to repeat the last sample"), a
  zero, so the DSP hears the same silence.
- DMA0's interrupt keeps `s_rd` at the dry output's frame, so no resync is counted. The first block with sound
  (rendered 512 frames ahead) unmasks it, and the FIFO's underrun flag is cleared (no `audio_send_unov`).
- Not with the tagged third send (a tagged word must not repeat), and not while RTBENCH times the send
  (`audio_send_bench`).
- −1.1 % at rest.

**Code size: what the silence cost in SRAM, and where it came back.**
- **The ports' audio path grew** (PADLOOP: `fill_full` +280 B, `pl_post` +240 B, `render_block` +150 B) and JT-4000's
  SRAM0 overlay overflowed.
- **`AUDIO_FULL_ONLY`** (drum machine, JT-4000, usbprobe, PADLOOP's 44.1 build) drops the half-rate path: −1.6 KB of
  SRAM. `AUDIO_HALF_ONLY` now also covers ECHOFIELD and drops `fill()`'s rate test. `audio_start` panics on the other
  rate.
- **SDRAM for the rare code:** `send_zero` (the first 46 ms of a silence only).
- **Own sections:** `pull_sram_o2_swap` and `pf_poll` / `pf_wait`, so a port that does not call them drops them.

**Register pressure is CPU.**
- Two more locals live across PADLOOP's mix loops (`src`, `ti`) cost `render_block` +7 % while playing.
- Taking them out of the loops' span (the flag read again after the mix, `t0` moved by the input's time) brought it
  back.

**The mixer and samples in the kernel (2.1).**
- `mixspan` (the EMAC span mixers and their check), `rstab` (the resampler's table) and the prefetch DMA's double
  buffer (`prefetch.h`: `pf_start`, `pf_poll`, `pf_wait`, `pf_check_copy`) moved from the drum machine and PADLOOP
  into the kernel: `dsplib/` and `src/`.
- The ports keep only their engine's boot check.

**The stream tasks asleep.**
- PADLOOP's disk task and the drum machine's stream task woke every 2 ms to look at 8 empty slots.
- Now they sleep until a kick when no slot runs (`portMAX_DELAY`): the engine's stream request, `take_open`, and the
  end of a hold.
- While a slot runs they still poll every 2 ms.

**Divisions out of the per-block path.**
- `ticks()`: a block's `n · num` is under `CLK_DEN`, so one compare and a subtraction replace `r / CLK_DEN` and
  `r % CLK_DEN`. The same result.
- `beat_clock()` (four divisions): only when a bus effect runs. It uses the clock saved before `ticks()`.

**Measuring: two traps found.**
- **Assembly functions without `.type @function` were billed to the C function before them** by the emulator's
  profiler: PADLOOP's 4.1 % `pf_wait` while playing was `mix_span_*_u_emac`. All of `fltemac_cf.S`, `mixspan_cf.S`
  and `trance_cf.S` are typed now.
- **The emulator's playing output moves by a few frames** with any CPU change: a key lands in another block.
  Compare by windows, with the best shift (each window must match exactly).

## 2h. The render's contract, the block's size, the envelope at its frame (k2.2, emulator, 2026-12-19; not on the chip yet)

**PADLOOP playing (`emu_play.sh`, 42-46 s: pads, two streams, a hit every 60 ms): 26.8 % → 16.3 % of the CPU in the
release build, 32.4 % → 20.0 % with `LOG=1`.** Without the card's reads (4.8 %, a chip-calibrated busy poll, left
alone): 22.0 % → 11.5 %. At rest 1.5 % → 1.1 % (`LOG=1`: 2.7 % → 2.0 %). The import while pads play 9.1 s → 8.7 s,
the browser's preview read 1.65 s → 1.50 s (the audio leaves them the CPU).

| Step | Release | `LOG=1` |
|---|---|---|
| Before (k2.1 with §2f, §2g) | 26.8 % | 32.4 % |
| 1. `AUDIO_DRY`: a render with no send says so | 24.1 % | 29.3 % |
| 2. The engine's block 32 → 64 frames | 20.8 % | 25.7 % |
| 3. `AUDIO_PACKED`: the post's last loop writes the converter's words | 20.2 % | 25.2 % |
| 4. The voices straight into the mix when no bus effect is on | 18.3 % | 21.6 % |
| 5. `AUDIO_CHUNK=128`: one render call a DMA block, the engine's block 128 | 16.3 % | 19.9 % |
| 6. The envelope turns at its frame (what makes step 5 unheard) | 16.4 % | 20.0 % |
| 7. The render's block and the voices out of SRAM0 | 16.3 % | 20.0 % |

Host tests: 28 at 44.1 and 22.05 kHz, sanitizers clean. The `CHECK=1` image boots and plays on the emulated chip.
The other ports build with the 2.2 kernel; the drum machine's host tests pass.

**1. `AUDIO_DRY` (audio.h): the render wrote `lr`, its send is silent and not written.** A render that returned 1
with a send of zeros made the kernel pack 64 zero frames into the ring and kept the send interrupt running (11,025
a second) for nothing. With `AUDIO_DRY` the kernel does not read the send, the ring's zero run grows and the send
interrupt parks (§2g) while the dry sound plays. The return is still mixed while it holds anything: the pass is
skipped only when the send is parked and the return's block is all zeros (`audio_ret_quiet`, `rq` in the `snd` log
line: on the chip it tells whether the DSP gives true zeros). `dsplib/silence.h` `snd_piece` / `snd_done` keep the
send's state apart. PADLOOP returns it unless the insert or a send level is on; the drum machine when no pad sends.
Also fixed: `fill_half` with the mux and a silent render sent the stale send block again (k2.1).

**2 and 5. The block is the DMA block.** A voice's fixed work a block (its pad's fields, the envelope, the
prefetch's plan and DMA start, the span's bounds) is ~920 cycles: more than mixing its 32 frames. At 44.1 kHz it was
paid four times in a DMA block (128 frames). `AUDIO_CHUNK` (audio.h, a port's `-DAUDIO_CHUNK=128`; 64 by default)
is the render call's size; PADLOOP's `PL_BLK` is 128 at 44.1 kHz and 64 at 22.05 (2.9 ms both). Latency does not
change: the audio task renders a whole DMA block when it wakes, so a command was never heard sooner than that.
What a bigger block needs:
- **Events at their frame** (step 6, below), or it is heard.
- **The stage's window by the step**: a span reads `k × step` source frames, so `k ≤ STAGE_SPAN / step`
  (`voice_t.kmax`, also in `pf_plan`).
- **Effects with per-call smoothing keep their piece** (`bfx_run` runs in pieces of `PL_FXBLK` = 32 frames, the beat
  clock stepped per piece): the same output as before.
- **Products by the block's frames in unsigned** (`rel × m` reached 2^31).

**3. `AUDIO_PACKED` (audio.h): the post writes the output words.** `audio_post_fn` gets `out`, the DMA block's
place; a post that ends with a per-frame loop (master level, clip) writes `cf_pack_dac(l, r)` there and returns
`AUDIO_PACKED`: the kernel's own pass over `lr` (load, clip, pack, store: ~14 cycles a frame) is gone. With the
half-band (22.05 kHz) `out` is the filter's input. SLOOP and ECHOFIELD ignore `out` (they return 1 as before).

**4. No bus effect, no bus.** With both bus effects off and no bus muted, the voices and the input mix straight
into `lr` (`busp[]` points there): the three buses are not cleared, summed or peak-scanned.

**6. The envelope turns at its frame, whatever the block's size.** With 128 frames a cut voice (a retrigger, a mute
group) faded over the whole block from its first frame, up to 2.9 ms before the hit; a release or the hold's end
started a block late; an attack shorter than the block stretched over it. `voice_block` now renders the block in
pieces: up to the frame of the tick that cut or released it (`ev_at` → `kat`), up to the attack's end, up to the
release's start (`rel_at`); a fade stops at the frame it reaches zero. A voice that plays on has one piece (three
tests more): +0.1 % of the CPU. A tick reached with the block's last frame is played on the next block's first
(it was a frame early). HOLD under 100 % ends with the whole short fade (it was cut after one block: a click at 32
frames). **`make blkcheck` (padloop/host): the same scene at 128 and at 32 frames differs by 1 (16-bit steps), 94 dB
under the signal; before step 6, by 55801.** A block's size is a CPU setting only once this check passes.

**7. SRAM0 is for code.** Data is as fast in SRAM1, code only fits in SRAM0 and SRAM1's top. PADLOOP's voices
(`V[]`, 2.8 KB) and buses (1.5 KB at 128 frames) went to SRAM1's top; the kernel's render block (`fill_buf`, 512 B
or 1 KB) goes to SRAM1's DMA area with `-DAUDIO_BUF_SRAM1` (PADLOOP, and SLOOP, whose SRAM0 was 92 B over with the
2.2 `fill`; not JT-4000: its engine overlay is there). PADLOOP: 1292 B of SRAM0 left for the scheduler
(`rtsram.py`: the vector table's copy stays in SRAM0). No CPU change measured.

**Not done, and why.**
- The app task's stack in SRAM: under 0.9 % of the average CPU, nothing for the audio (the UI has the lowest
  priority), and 4 KB of SRAM for cold code.
- I-cache colouring: PADLOOP's hot code is in SRAM already (nothing to gain on its bench).
- The DSP as the output stage, `in_blk` 4 → 2 KB, `silence` 512 → 16 B: they need the unit.
- The audio task woken by the ring's use (~0.16 %), the DMA handler in assembly (~0.1 %): too small.
- The card's read loop (4.8 % while streaming): its poll is calibrated on the chip; a change needs the unit.

**Measuring: a trap found.** The emulator's SD model lost a packet's last word when an interrupt came between the
driver's last two reads of `DATA1` (the next packet started over it), and the driver waited its 300 ms. It happened
1-2 times in a 46 s run, in some builds only (the layout decides where the interrupt lands): step 5's release run
read 23.0 % instead of 16.3 %, all of it in `pull_sram_o2_swap` (10.8 % instead of 4.0 %), with the same commands
on the card. Fixed in `emu/src/sdcard.c` (the next packet waits for the word). `EMU_PCHIST=function` (a function's
cycles by instruction) and `EMU_SDTRACE=1` (the commands with their times; a read given up dumps the controller)
found it: emu/README.md. The output's peak also moves with the keys' timing alone (12123-14704 for one image with
the keys 10-30 ms later): compare the sound on the host (`blkcheck`), not by the emulator's peak.

**The input's path (LOOPER, emulator, 2026-12-23; not on the chip yet).** A port whose input always runs pays it all the
time. `-DAUDIO_INPUT_SRAM1` (44.1 kHz): the kernel's `input_drain` unpacks the ring straight into a block in SRAM1 (512 B
of `.sram1hi`), no pass through `in_pk`: `audio_task` 3.6 % -> 1.6 % of the CPU. The application's side with its filter
states and peaks in locals through the loop, and the mono formats in a pass of their own: 4.7 % -> 3.1 %. Seven loops
from the card and a take coming in: 43.9 % -> 38.5 % in all.

## 2i. What is left around the scheduler (k2.3, emulator, 2026-12-26; not on the chip yet)

The scheduler itself is done: 0.38 % of the CPU on the unit (RTBENCH k2.1: tick 62 cycles, wake-up 718, switch 383).
What was left to gain is in the interrupts beside it. LOOPER `LOG=1`, seven loops from the card and a take coming in
(`emu_rec.py eight --prof`): **48.8 % -> 47.4 %**, every sample of the takes and the output the same.

| Step | Before | After |
|---|---|---|
| `audio_input_isr` in assembly, as the send's (k2.1): no C call, no stack, one look at the flag; the 3 frames across the ring's end go to the C one | 3.34 % (317 cycles, 14,700 a second) | 2.17 % (206) |
| `input_drain` reads the ring by lines (`cf_lines`, 9 cycles a frame against 25), `AUDIO_INPUT_SRAM1` ports only | 1.68 % (`audio_task`) | 1.32 % |

- Of the 206 cycles, 77 are the seven reads of the audio registers (11 each) and ~48 the ring's stores and the frame's
  pop in the SDRAM: the floor for a FIFO read by the CPU (PDIR1 has no DMA to spare, ARCHITECTURE.md 5.7).
- **The line copy gained nothing at first (95 cycles a `movem`, not 36):** the ring had `aligned(16)` in `.bss`, which
  `kernel.ld` ignores. `EMU_PCHIST=audio_task` showed it; the section `.bss.a16.<name>` cures it (`KBSS16`, but dropped by
  `--gc-sections` when nobody uses it).
- **Names used from top-level assembly must be unique in the whole program.** `in_ring` / `in_w` were also PADLOOP's:
  LTO renames one of the two and the link fails. The kernel's are `ain_*` now.

Tried, not kept:
- The audio task every 3 ms instead of 2 (a block is 2.9 ms): 0.07 % of the CPU at rest (PADLOOP, 1.53 -> 1.46 %), for
  1 ms less of margin before an underrun and a later monitor.
- `STOP` in the idle loop: on this chip it stops none of the clocks (UM 9.6), and the CPU logs lose their count of free
  passes (`rt_idle_n`).

## 3. DMA

| Channel | Owner |
|---|---|
| DMA0, DMA1 | audio (IIS out / in) |
| DMA2 | kernel `dma_copy` (`src/dmacopy.c`, since 1.57; it was the UART, which now goes by interrupt) |
| DMA3 | the voice prefetch of drum_machine (`app/ui/prefetch.c`: line transfers, BWC 001, 2 x 2032 B in SRAM1's middle 4 KB `.sram1m`; always on; CHECK=1 builds render with and without it at boot and stop if the output differs, §2c) and of PADLOOP (`padloop/ui/prefetch.c`, the same) |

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
- **PADLOOP voice prefetch** (DMA3, the drum machine's, 2026-12-17): the next voice's window, in memory, in a
  head or in a stream's ring, line-rounded into `.sram1m` while the current voice mixes. On `dp8` every planned copy
  was used (`pf` = `hit` in CPU.LOG); the unit's figure is to come.
- **drum_machine voice prefetch** (DMA3, above): back in the build since 1.57. Always on since 2026-12-15 (§2c); its boot test, now in CHECK=1 builds only, logs `prefetch: off X us on Y us`. **On the unit it chose ON.** 8 voices x 200 blocks rendered in 9352 µs, against 9969 µs without: 6.2 % less. The output is identical. The test copy: 2000 B in 54 µs (lines, BWC 001).

## 4. I/O: nothing waits on a bus (kernel 1.57)

| Device | How | Measured on the chip |
|---|---|---|
| LCD (QSPI CS1) | `lcd_flush` compares and queues 32 chunks; the QSPI interrupt (level 4) sends them | full frame: 118 µs of CPU, was 1960 µs polled. Nothing changed: 54 µs, was 649 µs. The wire time (1843 µs) runs in the background |
| LEDs (QSPI CS0) | `qspi_xfer`, polled: a word now and then | |
| DSP link (UART0) | 512-byte queue sent by TXRDY (level 5); `tx_done()` only where the bytes must be out | runtime 82 ms, was 88; reverb 198 ms, was 211 |
| SD | **polled**: the 5249's DMA has no request line for the flash-media interface (UM Tables 14-9..12) | 1 / 8 / 64 blocks: 340 / 881 / ~4400 µs |

Interrupt levels: 2 `dma_copy`, 3 tick, 4 QSPI, 5 UART, 6/7 audio. Autovectors go by level, so a new interrupt needs a free level.

**A take of any length: the file grows, the free clusters looked for apart (LOOPER `ui/disk.c`, emulator, 2026-12-23).**
FatFs finds a free cluster by reading the FAT one sector a command, and does not return until it has one. On a 140 MB card with
its free space in pieces, one step took 749 ms and a loop playing from the card ran dry; the time grows with the card.
LOOPER reads 32 KB of the FAT in one command (8192 clusters: 256 MB of a card with 32 KB clusters), leaves `last_clst` just
before the first free one, and lets `f_lseek` stretch the file from there, 1 MB a step between the loops' reads. The worst
step: 65 ms. Two traps: the sector in `fs->win` may be newer than the card's (copy it over, under `ff_mutex_take`), and
FatFs moves `last_clst` back when the cluster after a file's last is free (`steer`). An `f_sync` a step: after a power
cut the file still owns all it took.

**`f_expand` on a card nearly full reads the whole FAT to say no** (one sector a command: seconds on a 32 GB card, the
caller's priority held). Ask `f_getfree` first: with FSINFO on it is a number in memory. LOOPER, seven sizes tried in a
row: 2,629 SD commands -> 234 (emulator, 2026-12-23).

## 5. Measuring: what went wrong once

- **With interrupts off, `cpu_us()` misses the tick.** It clamps rather than go back, so a span across a tick reads short or 0. Time interrupt-off code with TIMER0 (`TCN0`, free-running, 8.75 MHz, 16 bits: 7.4 ms), as `usbprobe/bench.c` `tcn_us()` does.
- **A best-of-N picks a wrong 0.** Check the figure against the emulator (`chipcal.sh`).
- **The compiler drops or merges a loop it can prove useless.** Use `volatile` loads and `noinline`.
- **A profile line that grows with no reason** (a card read loop at 10.8 % instead of 4 %): look inside it with the emulator's `EMU_PCHIST`, and at the card with `EMU_SDTRACE` (§2h: the SD model lost a word).
- **Re-measure after a kernel change:** install `usbprobe/out/usbprobe.101`, take `/USBPROBE/EMUCAL.TXT`, then:
  - `usbprobe/tools/calcmp.py NEW OLD` against the previous chip file;
  - `emu/tools/chipcal.sh NEW -s 20` against the emulator.
- Keep the chip's file in `usbprobe/ref/`.

## 6. Samples: import, files, memory, playback (drum_machine's way, written down 2026-12-17)

Nothing here said how to handle samples, so PADLOOP's first version did it differently from the drum machine. This
is the drum machine's design (`drum_machine/app/core/wavconv.c`, `smplib.c`, `files.c`, `sstream.c`,
`app/ui/bgcopy.c`, `prefetch.c`, `io_fatfs.c`; ARCHITECTURE.md §7.2-7.3, §8.4, §10.8). Every new port that plays
samples follows it.

**The card's figures it rests on (chip, ARCHITECTURE.md §7.3.1, kernel 1.02 on; §4 above):**

| | |
|---|---|
| FatFs `f_read`, 32 KB requests at cluster-aligned file offsets | **4.14 MB/s** (97-98 % of raw) |
| raw read, 64 KB requests | 3.9-4.2 MB/s (5.3 with audio and panel paused) |
| `f_write`, 32 KB / 8 KB requests | **2.05-2.1** / 1.69 MB/s |
| 1 / 8 / 64 blocks | 340 / 881 / ~4400 µs |

FatFs never reads across a cluster in one call (`ff.c`, "Clip at cluster boundary"): on these cards a request gets at
most 32 KB. A request that starts or ends inside a sector goes through FatFs's sector buffer.

### 6a. Import: once, into the project, at the engine's format

1. **Picking a sample loads it from where it is at once.** The kit takes its final name in the project's `SAMPLES/`
   folder right away. A background task, priority 1, below the UI (`bgcopy.c`), copies the file there afterwards.
   `bg_wait()` runs before USB mode, power off and project operations. The project owns a copy from the first
   moment, and a half-written file never has the real name.
2. **The rate is converted at import, not at every load.** A WAV not at the engine's rate is resampled once, when it
   is imported. The resampler (`wavconv.c`) is a windowed sinc: 32 zero crossings a side, Kaiser β 7.86 (~80 dB),
   cutoff 0.92 of the lower Nyquist, the kernel stretched when the rate goes down. It is integer only, keeps 24-bit
   values as two 12-bit halves against a Q15 table, and steps by an exact rational (no drift). Loop points are scaled
   to the new rate.
   - The inner loop's data lives in SRAM1 (`kt` table + input windows, `DM_SRAM1_BSS`, shared through `dm_lock`).
   - Its code stays in SDRAM and runs from the I-cache: it is not real time.
3. **Bits and channels:** 16-bit output gets TPDF dither, and exact digital silence stays 0. At most two channels are
   kept. A file that needs nothing is copied byte for byte (`dm_copy_into`).
   - **The file's bytes by lines** (LOOPER `ui/import.c`, emulator, 2026-12-23): reading 24-bit samples byte by byte from
     the SDRAM buffer, with a call a sample, was 26 % of the CPU, more than the sinc. 256 bytes at a time by `cf_lines`
     into SRAM and one inlined loop a format: 1.8 s of 48 kHz, 24 bits imported in 0.84 s instead of 1.5 s.
   - **The sinc's loop is one call for many frames** (`dsplib/rsdot.h` `rs_frames`, k2.4, LOOPER). On the unit
     (2026-12-26) a loop of 176,400 frames made from 244,718 (a tape at 1.39 : 1, 96 taps) took 7.4 s of all the CPU left
     over (63 %): about 3,700 cycles a frame. The emulator said where: each frame copied its row of the phase table to
     SRAM (12 lines, ~500 cycles), then read it again, and its two calls saved registers and kept their counters on the
     task's stack in the SDRAM (~900). Now the row is read where it is, a `movem.l` a line, beside `mac.w` with a load
     (`EM_MACWLD`), the state in SRAM1 and one register save for each run of frames: 2,140 → 875 cycles a frame, of
     which ~450 are the row's bursts. The peak's scan reads into SRAM1 instead of the pool.
     The whole job, emulator: **4.97 s → 3.06 s** (the loop) **→ 2.56 s** (the scan), the same words out (`looper/tools/bench/sample_check.sh`). Not yet
     read on the unit. PADLOOP's `ui/wav.c` still has the old loop.
4. **The file is written whole-cluster:**
   - `dmf_expand` (FatFs `f_expand`) preallocates one contiguous run.
   - Every write is exactly 32 KB at a file offset that is a multiple of 32 KB. The header goes through the same
     buffer, so the first write includes it.
   - The file is written to `name.part`, then renamed.
   - `dm_reimport` rewrites a file that is in more than one run (`dm_fragments`).
5. **Resample / freeze** (§10.8) renders in the UI task on a spare voice of the same engine, which the audio task can
   preempt. The result is written the same way (`fz_save`: `.part`, `dmf_expand`). It becomes a new plain 16-bit WAV
   in `SAMPLES/`, assigned to a new slot.

### 6b. In memory

1. **A sample is a pool block** (`pool_alloc`, 16-aligned): int16 at the engine's rate, 1-2 channels interleaved,
   reference-counted by path (`smplib.c`). It loads in 8 KB reads plus `wav_convert`, whose 16-bit path makes no call
   per value. Since the import already converted the file, a load is only a read and a byte-order swap.
2. **Long samples: a head plus a stream** (`sstream.h`).
   - The head ends on a 32 KB boundary of the file (`SS_RB`), so every stream read is one whole cluster at a cluster
     boundary. The bytes of the frame cut there are kept (`hcarry`).
   - The file gets a fast-seek map (`dmf_fastseek`, CLMT), so a seek reads nothing.
   - Stream reads go through `dmf_read_le16` -> `sd_read_le16`: the SD receive loop swaps the int16 bytes into CPU
     order straight into the ring, with no FatFs buffer and no conversion pass.
   - The ring repeats its first 256 frames after its end (`SS_GUARD`), so a span is always contiguous.
3. **Replacing a sample under the engine:** set `loaded = 0` first (the engine skips the sample), kill its voices,
   swap the data, then set `loaded` back.

### 6c. Playback

1. **The fast loop reads span + 2 frames** (the interpolation's next frame), and only when all of them are in
   contiguous memory. Otherwise a frame-by-frame path takes over.
2. **Prefetch (§3b, chip: 6.2 % less render, output identical):**
   - DMA3 copies the next voice's window into SRAM1 (`.sram1m`, 2 × 2032 B) while the CPU mixes the current voice.
     The source start is rounded down to a 16-byte line and the end up (`PF_SLACK`); the view pointer adds the offset
     back. BWC 1.
   - Each voice's own SDRAM reads (`voice_targets`) are done before its copy starts.
   - A DMA error stops the app (`dm_fatal`): there is no fallback.
   - Reverse voices and spans that straddle the head and the ring are not prefetched.

### 6d. Where the ports stand

| | drum_machine | PADLOOP (2026-12-17) |
|---|---|---|
| copy into the project | at once, background task, `.part` + rename | at once: import in a background task (`ui/bgimp.c`, priority 1), takes / skip-back / loops / edits as they are made; every sample is a file `Pnn/S####.WAV`, a save writes `PROJECT.BIN` only |
| engine rate | 44.1 kHz | 44.1 kHz (2026-12-18), as the drum machine; `make SR=22050`: the half rate (half the CPU a voice, samples cut at ~10 kHz, its own card folder). Emulator, 16 voices stealing: 50 % / 37 % of the CPU; the unit's figures to come |
| rate conversion | at import, windowed sinc (~80 dB) | at import, the same sinc (`rstab.c`'s kernel, stretched going down), alone: −70 to −87 dB |
| file writes | `f_expand`, 32 KB cluster-aligned | the same (`ui/wout.c`) |
| file reads | 32 KB (stream: cluster-aligned) | 32 KB at cluster-aligned offsets, `sd_read_le16` straight into place through a fast-seek map (`ui/sfile.c`); a fragmented file is read a run at a time, not rewritten |
| long samples | head (to a 32 KB boundary) + stream | over 1 MB (or the pool short): a head of the region's first 170 ms in play order (reverse, loop, ping-pong too), then a 64 KB ring a voice, 8 streams, the disk task (priority 5) |
| recording | in RAM | a take through a 64 K-frame ring to the card as it is recorded (up to 240 s) |
| window into SRAM | DMA3 prefetch, overlapped, line-rounded | the same (`ui/prefetch.c`); CHECK=1 compares the output with and without it |
| interpolation's next frame | bounds check, else the slow path | `PL_PADF` zero frames after the data; a stream's ring has a 512-frame guard |

**What PADLOOP added to the list (emulator, 2026-12-17; the unit's CPU.LOG to come):**

- **The kernel's half-band is not an import decimator.** Flat to 8.6 kHz for the output stage, it lets a 14 kHz tone
  from 48 kHz through at −36 dB. Halving before the sinc saved cycles and let aliases in: the sinc runs alone.
- **The import's hot loop goes in SRAM even though it is not real time.** From the SDRAM (CPI 7.9) the kit's
  conversion took longer than the 24 s run; with the loop's code in SRAM1's code area (`.sram1.text`), its window,
  phase row and buffers in SRAM1, the row copied by `cf_lines` only when the phase changes and the dot product on the
  EMAC 8 taps a turn (`rs_dot` CPI 1.9), it finished in time. Rows of the phase table are 16-aligned, padded to 8 taps.
- **A stream needs the span's limit apart from the sample's edge.** A voice span that stops at the head's end or the
  ring's fill level must not take the end-of-sample path; a slot reused must clear the last stream's end flag.
- **A streamed voice's last frame before an end, wrap or turn interpolates toward the next frame in play order**, not
  toward the sample's next frame: the same frames as in memory elsewhere, ±1 LSB backwards (host `t_stream`).
- **Static SDRAM buffers that the card fills are `KBSS16`**: `aligned(16)` alone is not kept in `.bss` (§2 rule 3).

**PADLOOP at 44.1 kHz, the whole list applied (emulator, 2026-12-18; `dp8` `EMU_SDRAM=N`, the unit's CPU.LOG to
come).** `emu_play.sh` at 16 voices: 52.9 % -> 47.1 % of the CPU busy, the engine's own SDRAM data from 4.8 % /
14.6 % / 27.6 % of `render_block` / `voice_block` / `pf_plan` to 0.2 %.

- **Small globals hide in the SDRAM.** `EMU_SDRAM` found the engine's counters (`st`), flags (`paused`, `pad_gen`,
  `play_mask`, `blk_n`), the command and event queue indices, the take / skip-back / looper state and the input's
  peaks and DC blocker in the SDRAM: a few words each, read or written every block or every voice-block. All in
  SRAM0 now (`PL_FAST`, ~300 B); the queues' entries (read once an event) stay in the SDRAM.
- **The kernel's tables are in the SDRAM:** `dsp_sin_tab` (2 KB) was read twice a sample by the tremolo, the ring
  modulator and the metronome. PADLOOP copies it into SRAM1 at start (`pl_sintab`, `core/plmath.h`: `pl_sin`).
- **Every per-sample product on the EMAC, the same words** (`core/plmath.h`, `cf_q15` / `cf_q31` / `cf_q31p`):
  `dsp_sin`'s and `dsp_softclip`'s products (`pl_sin`, `pl_softclip`), the looper's play level and overdub (two
  products a sample on two accumulators), the input's gain (recomputed only while it fades), the drive gains (an
  integer gain as one fractional product: `pl_mulsh`, the input clamped where the clip saturates anyway), the
  slicer's smoothing and the tremolo. `cf_q15`'s gain must be under 2^15: the slicer's "smooth 0" (2^15) is a jump.
- **The SDRAM by lines at any offset** (`sd_put`, `sd_view` / `sd_back` in `core/engine.c`): a span off the
  16-byte grid goes through an SRAM stage, its edge lines read first and written back with the rest (a reader of the
  same buffer, the disk task, sees the same words). The takes went by longs (from the mix) and by single 16-bit
  stores (from the input, in the audio task): now the input's frames gather in SRAM (`tk16`) and go out once a call,
  counted (`rc.n`) only after they are in the ring.
- **The audio callbacks in SRAM, timed by `prof_t`:** `render_cb` / `post_cb` called `cpu_us` (SDRAM code that masks
  the interrupts) four times a block for the load figure; TIMER0's count is one bus read.
- **The kernel's level-6 interrupts on their own SRAM stack (kernel 1.60, all ports).** The send interrupt
  saved and restored its 8 registers on whatever task's stack it interrupted. Those stacks are in the FreeRTOS heap
  and the idle task's, in the SDRAM. Now `ISR6_ENTRY` (audio.c) moves to a 160-byte stack in SRAM1. The send, the
  input and DMA1 use it. Only the CPU's 8-byte frame stays on the task's stack.
  - PADLOOP, `LOG=1`: the send went from 3.69 % of the CPU to 2.53 % (entry 0.53 + handler 2.00); the whole CPU
    from 47.1 % to 46.2 %.
  - PADLOOP release: 1.86 % (0.54 + 1.32); its handler touches no SDRAM.
  - What is left in the SDRAM: the frame, which `rte` reads back (0.28 %), and, in `LOG=1` builds only, the
    CPU-log counters `pf_isr` / `pf_isr_n` (0.42 %).
  - The same interrupt alone (usbprobe `RTBENCH.TXT`, emulator), interrupting a task with its stack in the SDRAM:
    604 cycles with the 1.59 entry, 329 with 1.60's. On a stack in SRAM1 the two are the same (246 / 248).
  - The kernel at rest goes from 14.7 % to 12.6 % of the CPU.
  - **On the unit** (usbprobe `ref/RTBENCH_k160.TXT`, 2026-12-18):
    - **The send:** 600 → 336 cycles, 2.0 % of the CPU at 44.1 kHz.
    - **The input:** while it is on (14,715 interrupts a second), 761 → 377 cycles, ~4 % of the CPU. No overruns,
      and 56 of the 160 bytes used.
    - **On a stack already in SRAM1:** the 1.60 entry costs ~16 cycles more (239 → 255).
    - **The kernel at rest:** 15.9 % → 13.8 % of the CPU.
- **FreeRTOS's costs on the unit (same file, cycles):**
  - **Task switch:** 1,633 with the stacks and TCBs in the SDRAM and the I-cache warm, 3,017 with it emptied; in
    SRAM1, 609 and 1,875.
  - **Tick:** 1,982 when it interrupts a task whose stack is in the SDRAM, 949 in SRAM1.
  - **Critical section:** 495 (849 cold) through `vPortEnterCritical` / `ulPortSetIPL` in the SDRAM, against 14
    inline.
  - In PADLOOP (emulator, release) FreeRTOS takes ~9 % of the CPU, its code waiting on the SDRAM (CPI 12-20).
- **FreeRTOS made for this chip, then into the SRAM left free (kernel 1.61, all ports;
  `drum_machine/ARCHITECTURE.md` §3).** First smaller and with less to do, then placed:
  - **Less work a call:**
    - critical sections inline: a `move.w` to SR;
    - the tick on its own stack, 4 registers saved, not 15;
    - the EMAC's context in one `movem`;
    - the top ready priority from a bitmap: 3 compares, no FF1 on the V2;
    - `configDP8_LEAN`: delay-until, delay and notify-take in one critical section, without the suspend-all /
      resume-all pair.
  - **Less code and data:**
    - `configASSERT` as `trap #15`: 1.7 KB of FreeRTOS's code;
    - the tick's switch through the yield trap's copy: the tick's entry went from 240 to 124 B;
    - the release builds drop the trace facility and time slicing, and task names are 8 bytes: a TCB went from 88
      to 76 B.
  - **Then SRAM, only what is left:** `kernel/tools/rtsram.py` runs the port's link once, then moves the hot set
    into the room the port leaves, most valuable first. The rest stays in the SDRAM. Each build writes the result to
    `build/*.elf.rtsram.txt`. What fits:

    | Port | Moved to SRAM | What stays in the SDRAM |
    |---|---|---|
    | PADLOOP, drum machine, usbprobe | everything (~10 KB) | nothing |
    | JT-4000, ECHOFIELD | ~9.3 KB | the vector table's copy (SRAM0 full) |
    | SLOOP | 1.8 KB | the tick and delay code (~1 KB), the stacks |

  - **usbprobe `RTBENCH.TXT`, emulator (cycles), 1.60 → 1.61:**

    | Figure | 1.60 | 1.61 |
    |---|---|---|
    | Tick, interrupting a task whose stack is in the SDRAM | 1,824 | 314 |
    | Tick, interrupting a task whose stack is in SRAM1 | 868 | 241 |
    | Switch, warm, SDRAM stacks | 1,641 | 1,082 |
    | Switch, warm, SRAM1 stacks | 615 | 266 |
    | Switch, cold, SDRAM stacks | 2,172 | 1,090 |
    | Switch, cold, SRAM1 stacks | 1,245 | 274 |
    | Critical section | 492 | 14 |
    | Kernel at rest | 12.6 % | 7.7 % |
    | Level-6 entry, SDRAM | 329 | 290 (the vector read from SRAM0) |
    | Level-6 entry, SRAM | 248 | 229 |

    The tick's stack used 124 of its 512 bytes.
  - **Whole ports, emulator:**
    - **PADLOOP** release (`emu_play.sh`): 38.9 % → 32.2 % of the CPU. Data in the SDRAM went from 6.1 % to 4.9 % of
      the CPU. 0 underruns.
    - **SLOOP** demo: 29.6 % (1.59) → 25.6 %. 0 underruns.
  - **What was left, and kernel 2.0 took it (next item):** the contexts saved on the tasks' stacks in the SDRAM,
    the hot set too big for SLOOP, the stack sizes (from the chip: 100 B of the tick's used).
- **Our own scheduler, `rt` (kernel 2.0, all ports; `drum_machine/ARCHITECTURE.md` §5.6, `PORTING.md` rule 29).**
  FreeRTOS is gone: `kernel/rtos/` keeps its API's names (`FreeRTOS.h`, `task.h`, `queue.h`, `semphr.h` are wrappers),
  so no port changed a line for it.
  - **Built on what the chip measured:**
    - **16 tasks, one bit each**, bit 0 the top priority. The top task is `x & -x` and a 16-entry table found by a
      de Bruijn hash (`mulu.w`; the V2 has no FF1). No lists: ready, sleeping and waiting are bitmaps.
    - **The tick wakes nobody most of the time.** `rt_until` counts down to the next timeout: a tick is 4 registers
      saved, the jog's quadrature (moved there from the panel's hook), a `subq` and `rte`.
    - **No idle task:** `rt_idle` is a loop on the kernel's stack (`rt_kstack`, 256 B; the chip used 100).
    - **The context in the TCB, not on the stack** (`RT_CTX`, `RT_EMAC`). The chip (2.0 in C, contexts on the
      stack) put it at ~1,400 cycles of a switch: `sw_sd` 1,819 against `sw_sr` 405. The stack keeps only the 8-byte
      frame. A yield (`TRAP #14`) saves d2-d7/a2-a6: d0-d1/a0-a1 were the caller's to lose.
    - **TCBs in SRAM:** `rt_tpool` (4) serves the tasks created on the heap before the heap does; the kernel's own
      (`audio_tcb`, `panel_tcb`, `app_tcb`) are static.
    - **The EMAC switched lazily:** only when another task that uses it runs (`rt_mac`); `RT_NOMAC` tasks (the
      panel) never cost it. `kcheck.py` proves the panel and the handlers reach no EMAC instruction.
    - **Calls mask at IPL 4** with a `move.w` to SR, the caller's SR kept in d1.
    - **No time slicing, no asserts, no trace.** Mutexes inherit priority by proxy (`rt_pick`: the owner runs in the
      waiter's place).
  - **The hot path in assembly** (`kernel/rtos/rt_cf.S`), the rest in C (`rt.c`: creation, queues, waits with a
    timeout, the heap). Three sections, so that `rtsram.py` fits them into SRAM's gaps one by one:

    | Section | Bytes | What |
    |---|---|---|
    | `rt_core` | 464 | the tick, the jog, the wake-ups |
    | `rt_switch` | 346 | the switch, the EMAC's switch, `vTaskDelayUntil` |
    | `rt_api` | 402 | notifications, `vTaskDelay`, the semaphores' and mutexes' fast paths, `xTaskResumeAll` |
    | `rt.c` | 2,250 | the rest, in C |
    | `heap.c` | 430 | the heap |

    The whole scheduler is 3.9 KB of code, against FreeRTOS 1.61's 13.1 KB. A TCB is 136 B (contexts included).
  - **`DM_NOLOG` builds compile `klog` to nothing** (an inline that `0 &&` drops): no call, no argument, no stack.
    `uptime_ms` and `scheduler_running` are inline reads (~6.5 % of PADLOOP's CPU went to the calls, in the SD
    polling loops).
  - **usbprobe `RTBENCH.TXT` (cycles; from the chip `ref/RTBENCH_k20c.TXT`, the C version, and
    `ref/RTBENCH_k20.TXT`, the asm one, 2026-12-18; `ref/RTBENCH_k20_emu.TXT`):**

    | Figure | FreeRTOS 1.60, chip | 2.0 in C, chip | 2.0 asm, chip | 2.0 asm, emulator |
    |---|---|---|---|---|
    | Tick, a task's stack in the SDRAM | 1,982 | 218 | 178 | 176 |
    | Tick, the stack in SRAM1 | 949 | 147 | 109 | 94 |
    | Switch (half a ping-pong), SDRAM | 1,633 | 1,819 | 737 | 698 |
    | Switch, SDRAM, I-cache emptied | 3,017 | 1,990 | 946 | 702 |
    | Switch, SRAM1 | 609 | 405 | 379 | 362 |
    | Yield to itself: warm / I-cache emptied | — | 660 / 1,179 | 259 / 778 | 246 / 254 |
    | A task woken each tick: SDRAM / SRAM1 | — | 2,512 / 1,294 | 934 / 707 | 844 / 637 |
    | Notify give + take | — | 445 | 237 | 244 |
    | Suspend all + resume all | — | 305 | 131 | 129 |
    | Critical section | 495 | 10 | 10 | 14 |
    | The scheduler's CPU, periodic load: SRAM / SDRAM tasks | — | 1.07 / 1.94 % | 0.63 / 0.79 % | 0.58 / 0.72 % |
    | Kernel at rest (audio, panel, tick) | 13.8 % | 8.7 % | 8.5 % | 7.0 % |
    | Kernel stack used | 512 B | 100 of 384 B | 72 of 256 B | 72 B |

    - **Contexts in the TCB:** a switch between tasks with their stacks in the SDRAM went from 1,819 to 737 cycles on
      the chip, a wake-up from 2,512 to 934, a yield from 660 to 259. The scheduler's own CPU at 1,000 ticks and
      1,000 wake-ups a second fell from 1.94 % to 0.79 %.
    - **The emulator gives the chip's warm figures within 1-16 %.** It misses the cold ones (the I-cache's refills
      from the SDRAM).
    - **What is left cold is not the scheduler.** With the I-cache emptied, the yield costs ~520 cycles more in both
      versions (C 1,179 − 660, asm 778 − 259): the refill of the bench's own loop in the SDRAM. The scheduler is in
      SRAM, which needs no refill.
    - **The kernel at rest barely moves (8.7 → 8.5 %):** it is the audio task and its interrupts, not the
      scheduler.
  - **Whole ports, emulator:**
    - **PADLOOP** release (`emu_play.sh`, 1-46 s): 66.4 % (1.61) → 65.0 % (2.0 in C) → 64.3-65.3 % (asm; the
      spread is when the import's `pull_sram_o2_swap` falls in the window). 0 underruns. `LOG=1`: stacks k100
      pan180 aud688 app2192 B.
    - **SLOOP** demo: 25.6 % (1.61) → 23.1 %. 0 underruns. Its free SRAM takes the tick (`rt_core` in SRAM1x, 464
      of 536 B); the switch and the calls stay in the SDRAM.
  - **Placement per port** (`build/*.elf.rtsram.txt`): everything in SRAM in PADLOOP, drum machine, usbprobe,
    JT-4000 and ECHOFIELD (5.1 KB with the TCBs, the kernel's stack and the panel's stack); SLOOP 2.0 KB.
  - **Kernel 2.1 on the unit** (usbprobe `ref/RTBENCH_k21.TXT`, 2026-12-18):

    | Figure | 2.0 asm | 2.1 |
    |---|---|---|
    | Kernel at rest | 8.5 % | 6.9 % |
    | Tick, the stack in SRAM1 | 109 | 62 |
    | Tick, stack in the SDRAM | 178 | 177 |
    | Scheduler's CPU, periodic load | 0.63 % (1,000 wake-ups) | 0.38 % (500) |
    | Kernel stack used | 72 of 256 B | 116 of 384 B |
    | Switch, SRAM1 | 379 | 383 |
    | A level-6 interrupt over a task: SRAM / SDRAM stack | 228 / 316 | 265 / 351 |

    - **The "SDRAM" switch, yield and wake-up figures are a bench change, not a slowdown:** 2.1's usbprobe has
      `RT_POOL=0`, so its "sd" tasks are really in the SDRAM (2.0 had every TCB in SRAM). `sw_sr` did not move.
    - **The level-6 figures were the bench's:** the audio task is masked during the windows, the send ring ran dry
      and every interrupt took the C path. `audio_send_bench` keeps the ring full now, and the send unparked (§2g).
      Emulator, with LTO (usbprobe's default since then): 163 / 224 cycles, ~66 under 2.0.
    - **The emulator misreads 2.1's tick on an SRAM1 stack:** 107 cycles against the chip's 62 (it was 94 against
      109 on 2.0). The other figures are within 10 %.
