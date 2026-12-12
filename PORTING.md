# Porting to the DP-008EX: optimizing for this architecture

Every port in this repository (drum_machine, echofield, jt4000, ...) runs
on the same chip: an MCF5249, a ColdFire V2 at 139.87 MHz. A port is
optimized for this architecture when it follows the rules below; one
that only compiles is not. They come from measurements on the unit
(`drum_machine/ARCHITECTURE.md` §5).

## The machine

| | |
|---|---|
| CPU | ColdFire V2, ISA_A: no `mvs`/`mvz`/`ff1`/`rol`/`ror`, index scale 1/2/4, `move.l #imm,d16(An)` not allowed. |
| Budget | 64 frames at 44.1 kHz = 1,451 µs ≈ 203,000 cycles, ~3,170 cycles per stereo frame (~6,340 at 22.05 kHz), shared with the interrupts and the UI. |
| Caches | 8 KB instruction cache, **no data cache**. |
| Memory | SRAM0 (32 KB, 0xA0000000) and SRAM1 (64 KB, 0xA0010000) answer in one cycle, code and data alike. SDRAM sits on a 16-bit bus: ~25 cycles per read. The SRAM map, area by area: rule 19. |
| Multiplier | **EMAC**: 4 accumulators of 48 bits. MAC issues in 1 cycle; `muls.w` / `muls.l` take 4. |

## The rules

1. **Hot code and data in SRAM.** The per-sample code goes in `.sram.text`.
   Its state, tables and buffers go in SRAM0 or SRAM1, never SDRAM.
   Instruction counts from qemu do not see the memory: engines that
   benched at ~500 instr/frame still dropped out until their data moved to
   SRAM. Use `echofield/tools/sdram_refs.py` to find what hot code still
   reads from SDRAM.

2. **Multiplies go on the EMAC.** Inner-loop multiplies are not written
   with `muls`. Use `mac.l` / `mac.w` (and `msac`, MAC with load). Use
   signed fractional mode (MACSR 0x20, truncation, no saturation): a
   product read back is `floor(a·b / 2^31)`, so with the operands scaled
   to make 2^31 the shift you want, the Q15 / Q14 / Q12 shifts cost
   nothing. Exact identities, all used in `echofield/core/fx_emac.S` and
   `grain_emac.S`:
   - `floor(x·g / 2^15)`, g 0..32768: `(2x) × (g << 15)`
   - `floor(x·g / 2^12)`, |x| ≤ 2^16: `(x << 14) × (g << 5)`
   - `v + floor(d·g / 2^15)`: `move.l v,%accN`, then `(2d) × (g << 15)`
   - `a + ((b − a)·f >> 8)`, f 0..255: `ACC = a`, then `(b − a) × (f << 23)`

   A single product per read-back is exact. Two products summed in one
   accumulator are not the sum of two floors. Put independent products
   (left / right) in different accumulators before reading any back, so
   the EMAC's latency is hidden. A MOVCLR right after its MAC waits for
   it. Save and restore the caller's MACSR. The kernel saves the EMAC on
   every task switch, and `muls` does not depend on MACSR.
   Where the EMAC computes the full product, make the C model compute the
   same. A 32-bit `(x·g) >> 15` that can overflow becomes `fxk_mq15`;
   otherwise the model wraps where the EMAC does not.

3. **Assembly with a C model.** Each hot loop has a C model, which is the
   PC build and the reference. Then:
   - the integer ColdFire version, checked against the model in qemu;
   - the EMAC version, written with `drum_machine/kernel/dsplib/emac.inc`
     and checked against the model in qemu with the EMAC model
     (`drum_machine/kernel/tools/emacsim`; qemu's own EMAC is wrong);
   - at boot, the EMAC version checked again on the chip against the
     model (a few hundred random blocks) and used only if exact, with the
     integer version as the fallback. The boot log line gives each
     stage's failures (`emac fallas ...`).

4. **Keep values in registers.** GCC keeps half of a loop's values on the
   stack. In assembly they stay in d0-d7 / a0-a6, and constants that do
   not fit go on the (SRAM) stack.

5. **Prove the sound did not change.** Compare a renderer's output sample
   by sample before and after (e.g. `echofield/host/golden.py`), and check
   against the reference engine.

6. **Run the engine at 22.05 kHz when it does not need the top octave.**
   `audio_start(22050, ...)` (kernel 1.55): the kernel renders half the
   frames per block and brings them back to 44.1 kHz with a 31-tap
   half-band FIR (flat to 8.6 kHz, -1.4 dB at 10 kHz). That halves the
   per-sample work. It was ECHOFIELD's biggest gain: dropouts in every
   preset at 44.1 kHz, clean at 22.05 with the same grains. Write every
   constant that depends on the rate from one value (`echofield/core/efrate.h`:
   `EF_SR_HZ`, and the asm's coefficients `FXK_*` beside it, used by the C
   models too), so the PC build can still run at 44.1 kHz
   (`make -B SR=44100` in `echofield/host`) and be compared with it. Compare
   with the reference low-passed at 10 kHz (`REF_LP=10000 ./allpresets.py`).

7. **Few SDRAM copies.** A copy from SDRAM into an SRAM cache costs ~25
   cycles a word, and qemu does not see it. Share the caches: before
   copying a block, look for it in the other voices' caches
   (`render_grains` in `echofield/core/engine.c`). Count the copies in the
   bench (`loads` in `echofield/tools/bench/run.sh`).

8. **Measure the worst block, not the mean.** A dropout is one late block.
   A 200 ms mean of 80 % hides blocks over 100 %. Time the render + post of
   each block, show the window's worst on screen with the kernel's
   underrun count (`audio_underruns`), and let the voice guard act on the
   worst block (`cpu_guard` in `echofield/ui/app.c`: shed over 90 % worst
   or 75 % mean, two after a dropout, restore under 75 % / 60 %). Keep
   ~10 % free for the interrupts and the kernel's half-band.

9. **Tools go in the repo** with a README: benches, checks, models
   (`echofield/tools/bench`, `jt4000/tools/bench`,
   `drum_machine/kernel/tools/emacsim`).

10. **Measure on the unit, by section, with the context in the log.** A
    single "CPU %" says where you are, not where the time goes. Put a timer
    read (`cpu_us()`) at each boundary of the render (sequencer, each part,
    drums, buses, post, output) and write one line a second to the card
    (`sloop/ui/cpulog.c`, `make image LOG=1`). Measure the whole CPU too, not
    only the render: a task at the lowest priority counts while it runs,
    calibrated at boot before the audio starts; the difference with the
    render is the kernel, the DSP link and the LCD. Write a `#` line whenever
    what plays changes (engines, sounds, play / stop, page), so the user does
    not have to note what was playing when. SLOOP's first log: 22 % at rest
    was all fixed cost per block (nothing sounding), FM6 cost 17 % a voice,
    one 808 drum voice 8 %.

11. **Find the SDRAM data by tool, not by hand.** A large C core (SLOOP)
    has hundreds of statics and tables the audio reads once a block or more:
    `song`, filter states, `IMA_STEP`, `SVF_G`... `sloop/tools/hotdata.py`
    follows the calls from the render's roots (and the function pointers in
    the tables they read: `ENGINES` -> each engine's methods), lists the
    objects it reaches in SDRAM, and the Makefile moves them to SRAM0 with
    `objcopy --rename-section` on the core's object. It links twice (the
    first time without the move, to find them), so the list is never stale.
    Leave out what only runs on an event (a note-on, a key, a load). To
    make room, move scratch buffers that are written before they are read
    (the mix accumulators, a part's scratch, the chorus line) to SRAM1: it
    is as fast, but NOLOAD, so zero them in the init.

12. **No 64-bit arithmetic in the audio.** A core written for an ARM
    (`smull`) multiplies `(int64_t)a * b >> n` everywhere; on the ColdFire
    each one is a call to `__muldi3` (four 16x16 products and the carries:
    dozens of cycles). FM6's operators did one a sample: 17 % a voice. Find
    them in the disassembly (`grep __muldi3`, the callers per function) and
    put them on the EMAC: one product of up to 2^62 read back is exact
    (rule 2), so `s * g >> 15` is `(s << 16) x g` and `x * a >> 26` is
    `x x (a << 5)`. The integer fallback splits one operand in 15- or
    16-bit pieces (`sloop/port/slk_c.c`: `slk_mq15`, `slk_mq26`), exact for
    the ranges the core gives. Outside the per-sample loops (a block's
    coefficients, a limiter's gain) use the kernel's intrinsics
    (`drum_machine/kernel/dsplib/cfint.h`, rule 17) instead of the cast:
    the same bits, inline.

13. **Keep the original's wrap where it has one.** The model is the
    original code, 32-bit products included. Where the original can
    overflow (SAMPLE's interpolation at a one-shot's end extrapolates past
    16 bits), the EMAC's exact product gives other words. Do not "fix" the
    model: give that rare path the original's arithmetic (`muls.l`,
    `sloop/port/slk_emac.S` `.Lslow`), and keep the random check over the
    edges that reach it (a zone's end, steps up to 8 samples).

14. **Read a struct in SDRAM once, before the loop.** A pointer to a
    table entry in SDRAM (a drum sound `d->t2`, a sample zone `z->le`) read
    inside the loop is one SDRAM read each sample: the compiler cannot
    hoist it, the stores through the other pointers may alias it. Copy the
    fields to locals (or to the loop's argument struct, on the stack in
    SRAM) first (`sloop/core/drum_synth.c` `ds_render`, `eng_sample.c`).

15. **Prove it on the PC over every engine.** Before a change to the core,
    render references of every engine, kit, preset, chord and send
    (`sloop/host/golden.py save`); after it, `golden.py check` must find
    every render identical. The PC runs the models, the qemu check
    (`sloop/tools/emac/check.sh`) and the boot check prove the EMAC gives
    the models' words.

16. **The UI is in the budget.** A full redraw is ~5 ms (text into the
    SDRAM frame buffer, then the changed pages to the LCD). Redraw at most
    every 60 ms, and not for an event that changes nothing on screen (a pad
    that plays a note): SLOOP's UI took 5-13 % of the CPU while playing.

17. **Write the arithmetic with the kernel's intrinsics.**
    `drum_machine/kernel/dsplib/cfint.h` is header-only. It holds what
    every port needs, each with its C model:
    - 64-bit products without `__muldi3`: `cf_umulsh(a, b, s)` is
      `(uint32_t)(((uint64_t)a * b) >> s)`, plus `cf_smulsh`, `cf_usmulsh`,
      `cf_umulh`, `cf_smulh` and `cf_sge` (compares two products).
    - `cf_mulq15`, which cannot overflow.
    - The EMAC's Q31 product in C: `cf_q31`, `cf_q31x2`, `cf_q15` and
      `cf_q30` (the scale factor `<<`, for Q28/Q30 coefficients), inside
      `cf_emac_frac()` .. `cf_emac_restore()`.
    - The exact 64-bit products on the EMAC, in the same section:
      `cf_esmul64`, `cf_esmulsh(a, b, s)` and `cf_esmulh`. They take
      `mul.l` for the low word and the EMAC for floor(a b / 2^31): about
      5 instructions instead of ~25 (`cf_smulsh`) or ~110 (`__muldi3`).
      An engine full of `(int64_t)a * b >> s` runs its whole render in one
      fractional section and maps its product helper to `cf_esmulsh`. PHYS
      did this: 496k to 105k instructions a block, bit-exact.
    - Exact 64-bit sums of products on the EMAC:
      - `cf_esdot2` and `cf_esdot3` compute `(a b + c d [+ e f] + k) >> s`
        with one accumulator and one read. The products' low words, from
        `mul.l`, give back the bits the EMAC drops. FORMANT's resonators use
        this: 122k to 50k a block.
      - `cf_esdot_begin`, `cf_esdot_mac` and `cf_esdot_end` do the same for
        up to 127 terms on ACC1, so they mix with `cf_q31` and friends on
        ACC0. PHYS's sum of modes uses them.
      - `cf_smac64`, `cf_add64` and `cf_sh64` build the same sums in C.
    - 32-bit filters in integer mode, inside `cf_emac_int()` ..
      `cf_emac_restore()`. `cf_imac2s(a, x, b, y, c, &y0, &y1)` computes the
      SVF's two sums (`a x + b y`, `b x + c y`) with four MAC on two
      accumulators. `cf_imac2x2` is the general form. SLOOP's
      `dsp.c tsvf_lp_i` uses it, in the track filter, the DJ filter,
      ANALOG, TRIO, NOISE and the drums.
      `cf_imulx2` and `cf_imulx3` multiply one signal by two or three gains
      (pan, sends), each product on its own accumulator. SLOOP's
      `mix_part_run` uses them.
    - `cf_udiv64(hi, lo, d, &r)`: a 64 / 32 division with a 32-bit quotient,
      inline, with two `divu.l`. It avoids the call to `__udivmoddi4` and
      its 64-bit arguments on the stack. PHYS's per-block coefficients use
      it (`px_div64`), and so does SLOOP's `lib64.c`.
    - The boot check `cf_check_g(runs, g)` counts the mismatches by group
      (`CF_G_NAMES`: q31 q30 e64 dot dotn int). Log the groups, not only
      the total: SLOOP's `slk:` line and the CPU.LOG header show them.
    - `cf_clamp` and `cf_sat16`.

    The checks:
    - `kernel/tools/cfint/check.sh` checks every intrinsic in qemu: the
      products against gcc's 64-bit C, the EMAC ones on emacsim.
    - `cf_check(300)` runs at boot. SLOOP logs it on the `slk:` line.

    Do not wrap `cf_q31` around a single product: `muls.l` costs about
    the same. The EMAC pays where products accumulate (rule 2).
    `cf_q31x2` follows the chip, so it can come out 1 below the exact
    floor of the sum.
    In C files, `-Wa,-I<kernel>/dsplib`.
    In assembly, `emac.inc`'s MAC macros take an optional scale factor:
    `EM_MAC ry, rx, n, sl` is `mac.l ry,rx,<<,%accN` (`sr`: `>>`). The
    emacsim models it.
    A 64-bit division by a 32-bit divisor (`x / d` with a `uint64_t` x)
    calls `__udivmoddi4`. SLOOP's `port/lib64.c` does it with two `divu.l`
    (`divlu`); `sloop/tools/lib64/check.sh` checks it.

18. **The code a block runs must fit the 8 KB I-cache.** Code runs from
    SDRAM through the I-cache. When a block's code is larger than the
    cache, the cache refills every block at ~25 cycles a line, whatever
    the instruction count says. Measure it in qemu: `sloop/tools/bench/run.sh`
    prints `code run: N bytes`, broken down by function. SLOOP runs about
    7.7 KB idle and 16 KB with FM6 and drums. `-Os` saves little of that.
    What helps:
    - Put the hottest loops in `.sram.text`.
    - Keep the per-block path short: one function per stage, no
      inlining of cold paths into hot ones.

19. **Only hot code and data in SRAM0 and SRAM1, and use all of them.**
    The two banks hold 96 KB, all of it usable. A firmware on this kernel
    has these areas (`drum_machine/kernel/kernel.ld`, macros in
    `kernel/include/board.h`):

    | Area | Size | Kind | Macro (kernel) | For |
    |---|---|---|---|---|
    | SRAM0 `0xA0000000` | 32 KB | loaded, copied at boot | `SRAM_CODE`, `SRAM_DATA` | hot code, hot initialised data, the audio stack |
    | SRAM1 `0xA0010000`..`0xA0016FFF` | 28 KB | NOLOAD, not cleared | `SRAM1_BSS` | DMA buffers (only SRAM1 is reachable by DMA), then hot state |
    | SRAM1 `0xA0017000`..`0xA0017FEF` | 4 KB | NOLOAD, not cleared | `SRAM1M_BSS` | hot state (under the reset stack: free while we run) |
    | SRAM1 `0xA0018000`..`0xA001CFFF` | 20 KB | NOLOAD, not cleared | `.sram1hi.bss` | hot state, buffers |
    | SRAM1 `0xA001D000`..`0xA001FFFF` | 12 KB | loaded, copied at boot | `SRAM1_CODE`, `SRAM1_DATA` | hot code (the stock SD driver's place: unused by us) |

    The rule for each kind:
    - **Hot** is what the audio reads every block or every sample: the
      render's code, the voices, the filters' and effects' state, the
      tables the loops index, the mix buses.
    - **Not hot** goes to the SDRAM:
      - what is read at a sequencer step, a note-on or an edit (patterns,
        locks, presets, names);
      - the UI's code (drawing, keys, load / save, start / stop).
    - A struct that mixes the two is split. SLOOP's tracks keep their
      voices and parameters in SRAM0 and the pattern, the locks and the
      fills in the SDRAM (`trk_sq[]`, `TSQ(t)`: 4 KB of SRAM0 freed;
      `sloop/host/seqtest.c` checks it).
    - The NOLOAD areas are not cleared: the owner zeroes them at init.

    How each port places it:
    - SLOOP moves whole functions by name (`sloop/Makefile` `HOT0`,
      `HOT1`), chosen from `tools/bench/run.sh` and the CPU log. Its data
      goes by tool (`tools/hotdata.py`, rule 11).
    - The drum machine runs its engine code from SRAM1's top
      (`DM_FAST1_CODE`).
    - JT-4000 keeps its engines' UI functions out of its SRAM0 code
      overlay (`jt4000/tools/mkld.py` `COLD`).

    `build/*.map` shows the room left in each area; the linker stops on an
    overflow.
    A port that runs only at 22.05 kHz adds `-DAUDIO_HALF_ONLY` to its
    CFLAGS: the kernel's full-rate path (`fill_full`) then stays in the
    SDRAM, ~700 B of SRAM0 for the port (kernel 1.56).

20. **Keep the state in locals through a loop; split a loop that spills.**
    A loop that reads and writes its state through a pointer (`s->ph`,
    `s->f1`) does a load and a store a sample: `out[]` may alias the
    struct for the compiler. Copy the state to locals before the loop and
    back after it (SLOOP's `ds_render`). A loop with more live values than
    registers spills a dozen of them to the stack each sample: run it
    stage by stage over the block through a small buffer, each stage with
    few values (SLOOP's `analog_body`, the same arithmetic in the same
    order). A per-block constant that picks the code (a waveform, a filter
    type) goes out of the loop: one copy of the loop per value. A ramp
    `a0 + r * i` is a running sum. The golden check proves each step.

21. **Measure the kernel's share too.** The audio task's own work, the
    half-rate stage and the audio interrupts are counted in test and
    CPU-log builds (`audio_prof()`, kernel 1.56) with the profiling clock
    `prof_t()` (TIMER0 at 8.75 MHz: one bus read, no divide). SLOOP's CPU
    log prints them as `k`, `hb` and `irq`. `cpu_us()` no longer divides.

22. **A task can run late; time hardware in real time.** A periodic task
    (`vTaskDelayUntil`) that runs late catches up with passes back to back.
    A settling time counted in passes then shrinks to nothing. Under SLOOP
    (scheduler suspended by its UI, a busy CPU) the panel read the analog
    mux right after switching it. Parameters then moved with nobody
    touching them (kernel 1.56 fix: `ROW_SETTLE_US`, ARCHITECTURE.md
    §5.0.0). A port that suspends the scheduler or loads the CPU more than
    the others is where this shows first.

## Where to look

| What | Where |
|---|---|
| EMAC filter loops, chip-checked at boot | `drum_machine/kernel/dsplib/fltemac*`, `kernel/src/dsplib_init.c` |
| EMAC macros + their qemu model | `drum_machine/kernel/dsplib/emac.inc`, `drum_machine/kernel/tools/emacsim/` |
| A complete port done this way | `echofield/core/fxk.h` (models), `fx_cf.S` / `fx_emac.S`, `grain_cf.S` / `grain_emac.S`, `fxk_check.c` (boot check), `tools/bench/` |
| The rate in one place, the shared cache, the worst-block guard | `echofield/core/efrate.h`, `echofield/core/engine.c` (`render_grains`), `echofield/ui/app.c` (`cpu_guard`) |
| Measurements, clocks, memory map | `drum_machine/ARCHITECTURE.md` §5 |
| The CPU log by section, with what was playing | `sloop/ui/cpulog.c` (`make image LOG=1`, `/SLOOP/CPU.LOG`) |
| Hot data of a large core moved to SRAM by tool | `sloop/tools/hotdata.py`, `sloop/Makefile` (`sl0.elf`, `hot.txt`) |
| 64-bit products on the EMAC, models, boot check | `sloop/port/slk.h`, `slk_c.c`, `slk_emac.S`, `slk_check.c`, `sloop/tools/emac/check.sh` |
| Every engine compared before / after | `sloop/host/golden.py` |
| C intrinsics: 64-bit products, the EMAC's Q31, their checks | `drum_machine/kernel/dsplib/cfint.h`, `drum_machine/kernel/tools/cfint/check.sh` |
| Instructions per function and code run per block, in qemu | `sloop/tools/bench/run.sh` |
| The half-rate stage's FIR on the EMAC, its model and checks | `drum_machine/kernel/dsplib/halfband.h`, `kernel/tools/halfband/check.sh` |
| The kernel's audio profile, the profiling clock | `drum_machine/kernel/src/audio.c` (`audio_prof`), `kernel/include/kernel.h` (`prof_t`) |
| The SRAM areas, loaded and NOLOAD; the hot / cold split | `drum_machine/kernel/kernel.ld`, `kernel/include/board.h`, `sloop/core/core.h` (`trk_sq`), `sloop/Makefile` (`HOT0`, `HOT1`), `jt4000/tools/mkld.py` (`COLD`) |
