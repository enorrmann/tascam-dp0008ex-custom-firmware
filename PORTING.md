# Porting to the DP-008EX: optimizing for this architecture

Every port in this repository (drum_machine, echofield, jt4000, ...) runs
on the same chip: an MCF5249, a ColdFire V2 at 139.87 MHz. A port is
optimized for this architecture when it follows the rules below; one
that only compiles is not. They come from measurements on the unit
(`drum_machine/ARCHITECTURE.md` §5).

> **VERY IMPORTANT: read [`OPTIMIZATIONS.md`](OPTIMIZATIONS.md) first.** It holds what the chip measured (usbprobe).
>
> - **No data cache:** a single SDRAM load costs 24 cycles, a store 18.
> - **The SDRAM bursts only whole 16-byte lines a `movem.l` covers:** 4 longs read in 36 cycles, stored in 30. Across a line it is 92 and 73.
>
> So:
> - hot data goes in SRAM;
> - other data is moved by lines: `cf_lines`, `memcpy`, `dma_copy`;
> - SDRAM buffers are 16-aligned: `KBSS16`, the pool, malloc. `aligned(16)` alone does not work in `.bss`;
> - everything is built with `-malign-int`, or gcc puts `int`, `long` and pointers at 2 mod 4 (OPTIMIZATIONS.md §2 rule 7);
> - nothing waits on a bus (rule 25).

## The machine

| | |
|---|---|
| CPU | ColdFire V2, ISA_A: no `mvs`/`mvz`/`ff1`/`rol`/`ror`, index scale 1/2/4, `move.l #imm,d16(An)` not allowed. |
| Budget | 64 frames at 44.1 kHz = 1,451 µs ≈ 203,000 cycles, ~3,170 cycles per stereo frame (~6,340 at 22.05 kHz), shared with the interrupts and the UI. |
| Caches | 8 KB instruction cache, **no data cache**. |
| Memory | SRAM0 (32 KB, 0xA0000000) and SRAM1 (64 KB, 0xA0010000) answer in one cycle, code and data alike. SDRAM sits on a 16-bit bus: 24 cycles a read, 18 a write; a `movem.l` covering a 16-byte line bursts it (36 read, 30 write, for 4 longs; `OPTIMIZATIONS.md` §1). The SRAM map, area by area: rule 19. |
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
   - the EMAC version checked once on the chip against the model, in a
     `make CHECK=1` build (`kernel.h` `BOOTCHECK`: a few hundred random
     blocks at boot, a mismatch is a panic). Then the normal build uses it
     with no check and no fallback: a fault must show, not hide behind a
     slower form (OPTIMIZATIONS.md §2c).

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
   bench (`loads` in `echofield/tools/bench/run.sh`). When the source is
   compressed (IMA ADPCM), decode it once at load into the pool and copy
   the block's span into SRAM by lines (`cf_lines`): a decode per sample
   from the SDRAM reads a byte and the zone's header each time
   (`sloop/core/eng_grain.c` `gr_stage`: GRAIN 101 600 -> 29 300 cycles).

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
    `hotdata.py` sees only the objects the code names. What it reads
    through a pointer (a zone table, a sample set, the pool) shows only on
    the emulated chip: `emu/out/slbench -D 20 "SOUND"` lists every SDRAM
    data access of the measured blocks, by function and by site
    (instruction -> object), and `-f` gives each function's fetch wait
    (its code in the SDRAM). Run both first, before any other idea: the
    SDRAM was GRAIN's whole problem (29 000 cycles a block of reads).

12. **No 64-bit arithmetic in the audio.** A core written for an ARM
    (`smull`) multiplies `(int64_t)a * b >> n` everywhere; on the ColdFire
    each one is a call to `__muldi3` (four 16x16 products and the carries:
    dozens of cycles). FM6's operators did one a sample: 17 % a voice. Find
    them in the disassembly (`grep __muldi3`, the callers per function) and
    put them on the EMAC: one product of up to 2^62 read back is exact
    (rule 2), so `s * g >> 15` is `(s << 16) x g` and `x * a >> 26` is
    `x x (a << 5)`. The integer form (qemu's reference) splits one operand in 15- or
    16-bit pieces (`sloop/port/slk_c.c`: `slk_mq15`, `slk_mq26`), exact for
    the ranges the core gives. Outside the per-sample loops (a block's
    coefficients, a limiter's gain) use the kernel's intrinsics
    (`drum_machine/kernel/dsplib/cfint.h`, rule 17) instead of the cast:
    the same bits, inline. VOICE's per-block formants still had five
    (`formant_render`): `cf_umulh` / `cf_umulsh` / `cf_esmulsh` took
    21 500 -> 19 200 cycles a voice-block, the same words.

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
    (`sloop/tools/emac/check.sh`) and the CHECK=1 boot check prove the EMAC
    gives the models' words.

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
    - `cf_esmulshz(a, b, s)` (C model `cf_smulshz`): `(a b) >> s` rounded
      towards zero, as C's `/ 2^s`. It uses one `mac.l` and one `muls.l`,
      instead of the four `muls.l` of `dsp_umulh` with the signs by hand.
      It needs fractional mode. Set it at the entry of the audio function
      (`cf_emac_frac` / `cf_emac_restore`), never per call, and keep the C
      form in the functions the UI also calls. Find them with
      `gcc -fcallgraph-info`.
      - echofield: `M16` and `smul` in `ef_render`'s control code. 138
        products; `compute_ctl` is 2.3 KB smaller.
      - jt4000 TRANCE: `mulq30`, `mulq30r` and `mul_she` in envelopes,
        glide, `svf_coefs` and `saw_incs`. `tr_render` and `tr_trk_note`
        set the mode. It is -4 % instructions, and the overlay is 1 KB
        smaller.
      - Check: `EMACSIM=1` against `CF_NO_EMAC=1` in their `tools/bench/run.sh`
        give the same output hash.
    - `cf_q31p(a, b, c, d, &y0, &y1)`: two independent Q31 products on
      ACC0 and ACC2. Use it to run two filters or two modes side by side, so
      each read does not wait on its own MAC. PHYS's modes use it.
    - The EMAC scale factor (`mac.l ..,<<,..`, emac.inc's `sl`) does not
      shift in fractional mode on the MCF5249: the result is the plain Q31
      product (boot probe `sf 02000000 20000000 ffffffff 0010d439`).
      emacsim models that. The other forms (`sr`, integer mode) are not
      measured yet: emacsim counts them as unsupported. `cf_q30` does
      without the scale factor.
    - `dsplib/cftime.h cf_time_probe`: times on the chip, at boot, what
      qemu counts as one instruction each (mac, a read right after its mac,
      a pair on two accumulators, muls.l, divu.l, SRAM and SDRAM loads), in
      tenths of a cycle. SLOOP logs it in the CPU.LOG header (`cyc/10`).
      Weigh instruction counts with it.
    - The boot check (CHECK=1) `cf_check_g(runs, g)` counts the mismatches by group
      (`CF_G_NAMES`: q31 q30 e64 dot dotn int). Log the groups, not only
      the total: SLOOP's `slk:` line and the CPU.LOG header show them.
    - `cf_clamp` and `cf_sat16`.

    The checks:
    - `kernel/tools/cfint/check.sh` checks every intrinsic in qemu: the
      products against gcc's 64-bit C, the EMAC ones on emacsim.
    - `cf_check(300)` runs at boot in CHECK=1 builds (and sloop's LOG=1). SLOOP logs it on the `slk:` line.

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
    | SRAM1 `0xA0018000`..`0xA001CFFF` | 20 KB | NOLOAD, not cleared | `.sram1hi.bss` | hot state, buffers; the kernel's send ring and (1.60) its level-6 interrupt stack, 160 B (`.sram1m` with `AUDIO_AUX_SRAM1M`) |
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
    The kernel takes only what the port leaves (1.61): every port links
    through `kernel/tools/rtsram.py`, which moves the scheduler's hot data
    and code into the room left after the port's own link, most valuable first,
    and leaves the rest in the SDRAM (`build/*.elf.rtsram.txt`). A port that
    grows takes the room back at its next build.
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

23. **What things cost on the chip, measured: weigh qemu's count with it.**
    qemu counts instructions. The boot probe (`dsplib/cftime.h`, SLOOP's
    CPU.LOG header `cyc/10`, 2026-12-12) timed them on the MCF5249, in core
    cycles per operation:

    | operation | cycles |
    | --- | --- |
    | `addq.l`, any 1-cycle ALU op | 1.2 |
    | `mac.l`, back to back | 1.2 |
    | `mac.l` then `movclr.l` of that accumulator (`cf_q31`) | 5.2 |
    | two `mac.l` on ACC0 / ACC2, then both reads (`cf_q31p`) | 6.2 a pair |
    | `muls.l` 32 x 32 | 4.2 |
    | `divu.l` 32 / 32 | 37 |
    | `move.l` from SRAM | 2.2 |
    | `move.l` from SDRAM (no data cache) | 25.6 |

    What follows from it:
    - A product read right away costs four times a MAC. Pair independent
      chains on two accumulators (`cf_q31p`, `cf_imulx2/3`, `cf_imac2x2`).
    - A division is worth 30 multiplies. Compute per block what does not
      change, and cache what does not change between blocks (PHYS's
      modes: `phys_dsp.c px_modes_cache_t`).
    - Data in SDRAM costs 10 times SRAM, per word (rule 1).
    - The EMAC scale factor does nothing in fractional mode (rule 17).

    **Where SLOOP stands (2026-12-12).** All of its hot data is in SRAM:
    the state, the arenas, the stack and the tables. Its hot code is not.
    SRAM holds the mix, the FX, the drums and FM6, and is full: 312, 208
    and 720 bytes free. Every other engine's per-sample loop (ANALOG,
    DIGITAL, PHASE, LOFI, SAMPLE, FORMANT, TRIO, DRAWBAR, GRAIN, PHYS,
    NOISE) runs from SDRAM through the 8 KB I-cache: rule 1 is not met for
    them. Rule 24 is the way out: the arena holds the code. Do not say
    "it is the memory" before the chip's numbers below show it.

    **Measure per engine, on the chip.** SLOOP's CPU.LOG prints a line
    section per second:

        | eng PHYS 689 c45210 phys blk1200 run38000 out2100 hit680 miss9

    - `eng NAME vb cN`: each engine that rendered. vb is the voice-blocks
      it rendered (689 a second is one voice), N the core cycles a
      voice-block (32 samples at 22.05 kHz). Its render and its per-part
      block are included; the part's mix and FX are not.
    - `phys blk run out hit miss`: PHYS by phase, in cycles a voice-block
      (blk: the per-block coefficients, run: the per-sample model, out: the
      level loop), and its modes' cache (a miss recomputes them).

    The counters are `port/plat.h sl_ep`, marked with `SLE_MARK`. To time a
    new phase, add an index and a mark. Divide by the bench's instructions
    per voice-block (`tools/bench/run.sh`, the engine's functions) to get
    cycles per instruction. About 1.5 is code and data in SRAM. Well above
    that means stalls or SDRAM: then read the table above.

    The bench's side, 2026-12-12: preset 0, one voice, no drums
    (`run.sh E 0 1 0 5 20 10`). Instructions a block, minus the idle
    11 899, minus the part's `mix_part_run` (~4 800 for every part that
    plays):

    | engine | instr / voice-block |
    | --- | --- |
    | ANALOG 0 | 4 306 |
    | DIGITAL 1 | 3 056 |
    | PHASE 2 | 3 129 |
    | LOFI 3 | 1 410 |
    | SAMPLE 4 | 3 015 |
    | FORMANT 5 | 10 997 |
    | TRIO 6 | 4 764 |
    | DRAWBAR 7 | 3 399 |
    | GRAIN 8 | 11 053 |
    | FM6 9 | 7 070 |
    | PHYS 10 (MODAL, modes cached) | 18 330 |
    | NOISE 11 | 4 933 |

    The part's own mix (`mix_part_run`: level, sends, pan) costs more than
    most engines' voice. It is in SRAM, and it is the next thing to
    measure.

    **Measured on the chip, 2026-12-12** (CPU.LOG `eng`, cycles per
    voice-block; a block's budget is 32 x 6 349 = 203 000):

    | engine, preset | code in | cycles / voice-block |
    | --- | --- | --- |
    | FM6 DRAWBARS / BRASS SECT | SRAM | ~16 000 |
    | FM6, same | SDRAM (swap test) | ~17 500 |
    | TRIO MIN STAB / POWER STAB | SDRAM | ~13 500 |
    | TRIO, same | SRAM (swap test) | ~10 500 |
    | ANALOG SYN BRASS | SDRAM | ~10 000 |
    | DIGITAL FM PLUCK | SDRAM | ~8 400 |
    | PHASE CZ BRASS | SDRAM | ~8 300 |
    | LOFI 1BIT BEEP | SDRAM | ~4 300 |
    | PHYS SITAR (SYMP) | SDRAM | ~41 500: blk 16 500, run 20 700, out 3 400 |
    | PHYS WOOD BLOCK (MODAL, modes cached: 99 % hits) | SDRAM | ~40 000: blk 5 800, run 30 200, out 2 800 |

    - **Code in SRAM is worth 10 to 25 % of an engine.** In the swap test
      (`Makefile HOT1`: TRIO's render in SRAM1's top, FM6's out), TRIO
      went from 13 500 to 10 500 and FM6 from 16 000 to 17 500. That is
      worth an engine code area in SRAM (the part's arena, past the
      engine's state).
    - **Code in SRAM still runs at ~2.2 cycles an instruction** (FM6,
      TRIO in SRAM against the bench). The rest is the arithmetic: MAC
      reads, multiplies, branches.
    - **PHYS's per-block part is the first target.** SYMP spends 40 % of
      its voice in `blk` (`px_string_block` + `px_symp_block`, not cached
      yet). MODAL's `run` (12 modes a sample, ~80 cycles a mode) is its
      own cost.

24. **Engine code into SRAM when chosen: copy it into the part's arena.**
    SRAM is full, but a part's engine arena (8.7 KB of SRAM1 per part,
    sized for PHYS SYMP) is mostly empty for most engines. SLOOP's
    `core/engines.c eng_code` copies the engine's per-sample function
    there, from the arena's end down, past its state. Calls then go to
    the copy. It does this the first time a part renders with that
    engine and function, and the copy stays until the arena changes
    owner (`eng_arena_of`) or PHYS changes layout (`eng_code_reset`).
    The cost is one copy, ~25 cycles a word from SDRAM.
    - It needs no linker overlay. gcc's ColdFire code is position
      independent inside a function: relative branches, PC-relative switch
      tables. Calls out of it go to absolute addresses, which stay valid.
      `sloop/tools/ovl.py` checks every copied function at the build (no
      absolute reference into its own body) and gives its size to the
      final link (`--defsym=ovl_sz_<fn>=...`, a weak symbol the core
      reads; 0 means unknown and runs the SDRAM function). After the link
      it checks that the sizes still hold.
    - To add a function, give `ENG_CODE(t, eng, fn, used)` (used: the
      bytes of state at the arena's start) and `OVL_DECL(fn)`. The bench
      and the PC run the functions where they are (sizes 0), with the same
      arena claims.
    - Where it applies (2026-12-12): ANALOG (the wave's loop), DIGITAL,
      PHASE, LOFI, SAMPLE, FORMANT, TRIO, DRAWBAR, NOISE, and PHYS MODAL
      and MEMB (`px_modal_run`, past three modal slots of ~0.5 KB: a third
      PHYS layout), GRAIN's grain loop (`gr_run`, 1 KB in the 7 KB its
      state leaves; 2026-12-14). Not for PHYS STRNG and SYMP, whose state
      fills the arena, nor FM6, which is in SRAM1's top already.
    - Measured on the chip (2026-12-14, CPU.LOG): it pays where the
      engine's per-block code passed the I-cache: TRIO 13 500 -> 11 800,
      PHASE 8 300 -> 7 250 cycles a voice-block. ANALOG, DIGITAL, LOFI and
      PHYS MODAL's modes did not move: their loop fit the I-cache already,
      the arithmetic is the cost. A part whose
      engine claims the arena only for code now wipes the state another
      engine left there (it started over at the next claim anyway).
    - Caches of per-block coefficients go with it (rule 23). PHYS MODAL
      keeps its modes (`px_modes_cache_t`). STRNG and SYMP keep the
      string's delay, filter and tuning (`px_string_t ck / cv`: 44 bytes,
      what fit in SRAM1). A held note then runs almost none of the
      per-block code, which is cold, SDRAM and I-cache misses all of it.
    - Where SRAM has room, the per-block code goes there directly. This
      is the same rule without the copy (2026-12-12):
      - echofield: `ef_render`, `udivs`, `divq` (`EF_WARM`, at -Os) and
        the kernel's `fltemac_cf.o` (its `.text` renamed `.sram.text` in
        the Makefile) are in SRAM0, which has 1.7 KB left.
      - jt4000 TRANCE: `svf_coefs` and `mul_sh` are `WARM`, in its SRAM0
        code overlay, which has 120 bytes left.
      - jt4000 JT: `env_step`, `blep_edges`, `blamp_corners` and
        `jt_engine_render` are `JT_FAST_CODE`. Its overlay is 7.7 KB of
        17.

25. **VERY IMPORTANT. No CPU waits on a bus, and SDRAM moves by lines (k1.57, `OPTIMIZATIONS.md`).** The kernel's I/O is interrupt-driven.

    **The LCD.**
    - `lcd_flush` compares the frame buffer with what was queued, in 32 chunks of 32 bytes. It uses `movem` bursts: the SDRAM gives 9 cycles a long that way, against 24 for single loads.
    - It copies the chunks that changed and returns at once. The QSPI interrupt (level 4) sends them: a command when the column pointer is not already there, then 16 data words.
    - `lcd_wait` waits until everything is on the glass. `lcd_raw_flush` is the polled path, for panic, power-off and the jump to the stock firmware, and it stops the engine.
    - On the emulated chip: a flush with nothing changed went from 649 µs to 54 µs. A full frame went from 1960 µs of polling to 129 µs of CPU plus 40 interrupts.

    **LED words.** They stay polled (`qspi_xfer`). A run of the LCD engine in flight ends first, and the engine resumes after.

    **The DSP link** (UART at MBAR + 0x1C0). Commands go to a 512-byte queue sent by the TXRDY interrupt (level 5). The UART's DMA would reach only SRAM1. `tx_done()` is called only where the bytes must be out (module load, rate).

    **gfx.**
    - `gfx_fill`, `gfx_invert` and `gfx_hline` work a byte per column and page, with a mask, not a call per pixel.
    - New: `gfx_vline`, and `gfx_blit(x, y, w, h, bits, GFX_COPY/OR/XOR)` for sprites at any y.
    - Text at any y goes through `gfx_blit`.

    **Still polled.** The SD data (FLASHMEDIADATA1): the 5249's DMA has no request line for it (UM Table 14-9..12). The loop is CPU-bound at ~75 cycles a word, 7.5 MB/s.

    **Big SDRAM buffers that get copied or walked go on a 16-byte line: `KBSS16`, or the pool or malloc.** Both ends of a copy on a line is the fastest case.

    **`KBSS16` (`kernel.h`).** A `movem` burst stops at the line. `lcd_fb` and `shadow` were at 12 mod 16, because `kernel.ld`'s `SUBALIGN(4)` overrides `aligned(16)`; `.bss.a16` is placed before it (a section `.bss.a16.<name>` for a buffer `--gc-sections` may drop). On the chip:
    - `movem_sdram_mis`: a `movem` of 4 longs across a line costs 91.9 cycles, against 36.3 on a line. It does not burst at all.
    - `lcd_flush` with nothing changed: 107 µs before, 54 µs aligned. A full frame: 193 µs before, 118 µs aligned.

    **The libc copies by lines.** `memcpy` brings the source onto a line, then moves 16 bytes per `movem`. Source and destination with different alignment go by words when they share parity.
    - Long by long, 1 KB takes about 80 µs.
    - **Measured on the chip** (`usbprobe/ref/EMUCAL_k157_libc.TXT`):
      - A `movem` bursts every whole line it covers, both ways: 4 longs read in 36.3 cycles and stored in 30.2, against 91.9 and 72.6 across a line (`movem_sdram_12m4` confirms it).
      - 1 KB `memcpy` with both ends on a line: 35 µs. Long-aligned but off the line: 57 µs. A 1 KB `memset`: 18 µs.
      - The emulator models this.
    - `memset` stores by `movem` and `memcmp` compares longs. `libc_bad` in usbprobe checks all three against byte loops.
    - The task heap (`kernel/rtos/heap.c`) and the pool give 16-aligned blocks.

    **DMA copies:** `dma_copy` / `dma_copy_wait` (`src/dmacopy.c`, DMA2, interrupt at level 2, BWC 001). `dma_copy_ex(.., DMA_FAST)` (BWC 000) is faster, but the DMA then has priority and the CPU's SDRAM accesses wait out the whole copy (chip: 3.3x slower): only with nothing real-time on the SDRAM. `DMA_CPU` is `memcpy`. The table in `OPTIMIZATIONS.md` §3 says which to use. They reach SDRAM and SRAM1 and use line transfers when 16-aligned. In the hot code, `cf_lines` (`cfint.h`) copies inline by lines. `OPTIMIZATIONS.md` §2-3 says which to use.

    New polled waits must not go in. Draw at any rate and call `lcd_flush`. For animations, `lcd_wait()` before drawing the next frame gives tear-free frames.

26. **Voices on the CPU, send effects on the DSP, always.** There is one
    stereo link to the effects DSP (44.1 kHz), so the voices stay on the
    CPU and every send effect (reverb, delay, chorus...) is a module of the
    DSP (`drum_machine/dsp/fx/fxapi.h`). A port that runs one on the CPU
    is wrong. Inserts on the dry signal (a tape stage, a filter, a
    shifter on the voices' mix) are the engine's and stay on the CPU.
    A send that needs its own input (SLOOP's chorus, SOUNDBOX's grains)
    takes the link's third send (k1.58 `FXH_MUX`): the render writes one
    value a frame into `audio_aux[]`, the module reads `host->aux`.

27. **A DSP module works by blocks (k1.58).** The DSP is the same core
    (EMAC, no divide) at 118.5 MHz with all its memory at one cycle, so
    rules 2, 3, 17 and 20 hold there too.
    - Set `FXH_BLOCK`. `process()` gets up to `FX_BLOCK / min_div` frames.
      Run each stage over the block with its state in locals. A feedback
      loop shorter than the block cuts the block (echofx's echo at a few ms).
    - Call `host->io()` between stages, at most `FX_IO_CYCLES` apart, in
      `set_param()` and in long loops too. `dspbench` prints the longest gap.
      Since 1.59 it drains the UARTs only: the audio link is the runtime's
      interrupt, so a module never touches the link's timing.
    - Scratch for a block's stages is `host->work` (`FX_WORK` words, the
      runtime's, nothing kept in it between calls), not the pools.
    - The old version stays as the model. Compare word by word, at every
      block size, on the PC (`drum_machine/dsp/fx/host/`,
      `echofield/host/blktest.c`) and on the emulated core
      (`emu/out/dspbench -n`; `-F N` lists the costliest instructions).
    - A PC test of a module gets its host from `drum_machine/dsp/fx/fxsim.h`,
      the runtime's stand-in: the same `struct fx_host`, filled as `rt.c`
      fills it. No test fills it on its own; a field the runtime gains goes
      into `fxsim.h` once.

28. **Samples the drum machine's way (`OPTIMIZATIONS.md` §6).** Import copies the file into the project at once (a
    background task, `.part` + rename) and converts it to the engine's rate there (windowed sinc), not at every
    load. Files are preallocated contiguous (`f_expand`) and moved in 32 KB requests at cluster-aligned offsets. A
    sample in memory is a 16-aligned pool block, and the window a voice reads goes into SRAM by lines, rounded down
    and up to a line (DMA3 prefetch, overlapped with the voice before). A sample longer than memory allows streams
    (a head in the pool, a ring filled by a disk task), and a take goes to the card through a ring as it is
    recorded: memory never limits a sample's length (PADLOOP, `OPTIMIZATIONS.md` §6d). Read the drum machine's code before writing
    a sampler.
29. **Tasks on the kernel's own scheduler (k2.0, `drum_machine/ARCHITECTURE.md` §5.6).** The FreeRTOS names work
    (`xTaskCreate`, `vTaskDelayUntil`, notifications, queues, semaphores, mutexes), with these rules:
    - **At most 16 tasks**, the kernel's included (audio, panel, the app's). A task's priority (0-7) becomes a bit;
      tasks of one priority do not share the CPU by turns (no time slicing): a task runs until it blocks.
    - **`RT_NOMAC`** OR'ed into the priority of a task that never uses the EMAC: the switch then never saves or loads
      the EMAC for it. Only for tasks that call nothing EMAC; `kcheck.py` checks the panel.
    - **Never block inside `vTaskSuspendAll`.** The task switches out anyway, and while the lock is held no task is
      preempted: the others run by turns until the first one resumes and unlocks (FreeRTOS asserts on it; this
      kernel does not check). A task that runs with the mask raised is not preempted by the tick until it lowers
      it: keep such sections short.
    - **A task's stack still holds its calls and its interrupts' frames**, not its context (the TCB has it): size
      stacks from `stk` in the CPU log. Its TCB comes from `rt_tpool` (4, SRAM when room) before the heap.
    - **Hand the SRAM to the kernel by leaving it:** `rtsram.py` puts the scheduler in what the port's link leaves,
      in the order of `ITEMS`; `build/*.elf.rtsram.txt` says where each part went.

30. **The input: when it was played, and its level (LOOPER, 2026-12-23).** To put a take on the beat the player heard,
    number the input's frames with the output frame being heard: `frames rendered - audio_queued() - input frames so far`,
    averaged (`looper/core/engine.c` `lp_input`). That count misses 16 frames on their way through the FIFOs and the task
    (emulator: `dp8 -I`) and the codec's filters (~40 out + in, an estimate).
    The input's level: the 20-bit sample is in bits 29:10 of PDIR1's word, bit 30 a second copy of the sign (the manual's
    Table 17-26). The kernel took bits 30:15 until 2026-12-23, 6 dB low in every port; a take on the unit clipped flat at
    16,384 and settled it. A port built after that date has its input twice as loud.
31. **The disk task and the keys (LOOPER, 2026-12-23).** The card's driver polls and the disk task runs above the UI: file
    work that is no block (a file that grows, a scan of the FAT) holds the keys as long as it lasts (a mute 100 ms late on
    the emulator; steps of 201 ms on the user's card). Sleep 2 ms every ~6 in it (`breathe`, `looper/ui/disk.c`).
32. **A recorded loop's first hit (LOOPER, 2026-12-23).** Players are 10-60 ms ahead of the click: a take cut at bar 1 loses
    the attack. Keep ~90 ms from before bar 1, put them at the loop's end when a sound begins in them, and start PLAY that
    much earlier (`looper/core/engine.c` `before`, `pre_roll`).

## Where to look

| What | Where |
|---|---|
| A DSP module by stages on the EMAC, its model and test | `echofield/dspfx/echofx.c`, `echofield/host/echofx_ref.c`, `echofield/host/blktest.c` |
| The DSP's load, gaps, lost frames and bytes | `emu/out/dspbench` (`emu/README.md`) |
| EMAC filter loops, chip-checked (CHECK=1) | `drum_machine/kernel/dsplib/fltemac*`, `kernel/src/dsplib_init.c` |
| EMAC macros + their qemu model | `drum_machine/kernel/dsplib/emac.inc`, `drum_machine/kernel/tools/emacsim/` |
| A complete port done this way | `echofield/core/fxk.h` (models), `fx_cf.S` / `fx_emac.S`, `grain_cf.S` / `grain_emac.S`, `fxk_check.c` (CHECK=1 boot check), `tools/bench/` |
| The rate in one place, the shared cache, the worst-block guard | `echofield/core/efrate.h`, `echofield/core/engine.c` (`render_grains`), `echofield/ui/app.c` (`cpu_guard`) |
| The sample editor in a port: reader, preview ring, what is made | `looper/ui/wave.c`, `looper/core/engine.c` (`preview_ring`), `looper/ui/import.c` (`do_render`), `kernel/include/seditui.h` |
| Measurements, clocks, memory map | `drum_machine/ARCHITECTURE.md` §5 |
| The CPU log by section, with what was playing | `sloop/ui/cpulog.c` (`make image LOG=1`, `/CPU.LOG`) |
| Hot data of a large core moved to SRAM by tool | `sloop/tools/hotdata.py`, `sloop/Makefile` (`sl0.elf`, `hot.txt`) |
| 64-bit products on the EMAC, models, boot check | `sloop/port/slk.h`, `slk_c.c`, `slk_emac.S`, `slk_check.c`, `sloop/tools/emac/check.sh` |
| Every engine compared before / after | `sloop/host/golden.py` |
| C intrinsics: 64-bit products, the EMAC's Q31, their checks | `drum_machine/kernel/dsplib/cfint.h`, `drum_machine/kernel/tools/cfint/check.sh` |
| Instructions per function and code run per block, in qemu | `sloop/tools/bench/run.sh` |
| The half-rate stage's FIR on the EMAC, its model and checks | `drum_machine/kernel/dsplib/halfband.h`, `kernel/tools/halfband/check.sh` |
| The kernel's audio profile, the profiling clock | `drum_machine/kernel/src/audio.c` (`audio_prof`), `kernel/include/kernel.h` (`prof_t`) |
| The SRAM areas, loaded and NOLOAD; the hot / cold split | `drum_machine/kernel/kernel.ld`, `kernel/include/board.h`, `sloop/core/core.h` (`trk_sq`), `sloop/Makefile` (`HOT0`, `HOT1`), `jt4000/tools/mkld.py` (`COLD`) |
