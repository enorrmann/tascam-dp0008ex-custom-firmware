# emu: the DP-008EX on the PC

A cycle-timed emulator of the unit's CPU, the MCF5249 (ColdFire V2, ISA_A + hardware divide + EMAC). It is meant to
run the firmware we build (`sloop`, `jt4000`, `echofield`, `drum_machine`) and tell how many cycles it takes. It
gives no sound, CPU figure or screen the unit has not been checked against. Each figure below says whether it is
**exact** (proven equal to the chip or to an independent reference), **modelled** (the MCF5249 UM's rules, then
calibrated against the chip's CPU.LOG) or **unknown**.

It does not need the unit or the SD card. Nothing outside `emu/` is built or changed: the tools read the other
projects' build outputs (`../sloop/build/sl.elf`, `../sloop/build/gen/SAMPLES.BIN`, `*.101`).

## Status

| Stage | What | State |
|---|---|---|
| 1 | The CPU core with cycle timing; SLOOP's render from `sl.elf`; the cycles per block and per function, and their error against the chip | **done** (this file, `check.sh`) |
| 2 | The full system from a `.101`: kernel + application, the peripherals, the SD card as a FAT image, the LCD, the audio out, a key and fader script | **done** (`out/dp8`): `sloop`, `jt4000`, `echofield` and `drum_machine` boot to their UI; SLOOP loads its samples from the card and plays |
| 3 | The stock `DP008E22.101` up to its UI | **partial** (`dp8 -B`): the flash loader, the decompression and the stock early init run; it stops at its own "Device Error [1]" screen because the DSP does not answer |

## Build and run

```sh
make                        # out/slbench, out/cfrun, out/dp8 (gcc only)
./check.sh                  # every check below, ~2 min
```

### `out/slbench`: SLOOP's render on the emulated chip

```sh
out/slbench "SYN BRASS"                          # ../sloop/build/sl.elf (default -e), one part, 3 keys
out/slbench -n 1 -w 200 -b 200 -P 512 "WOOD BLOCK"   # the calibration's settings
out/slbench -f 20 "BRASS SECT"                   # the 20 costliest functions: cycles, instructions, CPI, fetch wait, SRAM / SDRAM
out/slbench -D 20 "PNO FREEZE"                   # every SDRAM data access: by function, and the 20 costliest sites (object read)
out/slbench -W out.wav "SYN BRASS" "WOOD BLOCK"  # parts 1 and 2: the render to a WAV (22 050 Hz, after sl_post)
out/slbench -l                                   # the sounds; the first line is the firmware's own boot check
```

It loads the ELF at its addresses. It calls `sl_init`, `sl_samples_set` (SAMPLES.BIN at 0x100000), `sl_select` and
`sl_sound_load` for each part, then `sl_key`. Each block is `sl_render(.., 32)` + `sl_post`, run as the audio task
runs them: SR 0x2000. The kernel's three audio interrupts come in at their rates and costs:
`audio_send_isr` at 11 025 Hz (level 6), and `audio_dma_out_isr` / `audio_dma_in_isr` at 344.5 Hz (levels 7 / 6).
Since kernel 1.60 the level-6 entries are 7 instructions (`ISR6_ENTRY`: onto the SRAM1 stack `isr6_stk`), and
their work shows as `send_irq` / `dma_in_irq` / `input_irq` in the profiles.
`-I 0` turns them off. `-P n` drops the I-cache every n blocks (the UI task's code evicts it on the unit). It prints
the CPU.LOG lines (`eng NAME cycles cN`, from `sl_eprof`) and the render's share of a block, worst case included.
`-f` adds each function's **fetch wait** (cycles a block its instructions waited for the I-cache: the cost of code in
the SDRAM) and where it ran (a copy in an engine arena counts as SRAM, under its function's name). `-D N` lists the
**SDRAM data accesses** of the measured blocks, by function (reads, writes, cycles) and by site (instruction ->
object, SAMPLES.BIN, or the 4 KB page): what hot code still reads from the SDRAM through pointers, which
`echofield/tools/sdram_refs.py` cannot see. GRAIN's decoded samples (`sl_pcm_build`) go at 0x400000.
Options: `slbench -h`. Debug: `EMU_TRACE=1` (each instruction), `EMU_BREAK=addr`, `EMU_WATCH=addr` (writes to a word).

### `out/dspbench`: the effects DSP

```sh
out/dspbench ../echofield/build/dsp/fxrt.elf ../echofield/build/dsp/efx_echofx.elf -f 5 -g   # load, functions, gaps
out/dspbench RT.elf ../drum_machine/kernel/blobs/fx_reverb.bin -d 1                          # a module's .bin, 44.1 kHz
out/dspbench RT.elf MODULE.elf -P 0.5:0=900 -P 0.5:5=3000                                    # parameters sent at 0.5 s
out/dspbench RT.elf MODULE.elf -n 24 -o out.raw                                              # the module alone, 24 frames a call
out/dspbench RT.elf MODULE.elf -n 24 -F 40                                                  # its 40 costliest instructions (address, function, cycles each)
```

It runs the DSP's real program: the effects runtime and a module, loaded over the UART as the kernel does. It prints
the load, the longest time without a look at the link, and the frames and UART bytes lost (exit 1 if any). Every
option is in the source's header. `-n` calls the module without the runtime, so two builds compare with `cmp` (through the runtime, parameters land when
their UART bytes are read: two builds whose `set_param()` takes a different time can differ by a block). `-x` feeds a
`FXH_MUX` module's third send, with or without `-n`.
`tools/dspcmp.py A B` compares two returns (`-o`) and finds the lag. **Modelled**, not exact: the core is `cf.c`'s at
118.5 MHz. The one check against the chip is the reverb at 22.05 kHz: 46 % here, 43 % on the unit.
The audio interrupt controller is modelled (INTERRUPTEN, INTPRI, INTBASE): the 1.59 runtime's "PDIR2 full" interrupt
runs as on the chip. `-S` models the TX FIFO by samples (L at the frame tick, R half a frame later), `-T` / `-L` its
depth and the full flag's lag. **Not modelled:** what the DSP's resident loader leaves on (its interrupt sources,
SPURVEC), and the chip's TX losing a frame written late: the 1.58 polled runtime lost ~2,800 frames a second on the unit
and none here (drum_machine/ARCHITECTURE.md §5.6). FX_STATS builds' reports are decoded (good / bad, the last one).

### `out/cfrun`: a static ColdFire ELF linked at 0x10000

`trap #0` gives Linux `write` (4) and `exit` (1). The difftests use it.

## Checks (`check.sh`)

1. **The integer ISA against qemu** (`tools/difftest/run.sh SEEDS CASES LEN`). `gen.py` writes random cases:
   ISA_A, hardware divide, every addressing mode, misaligned operands. qemu-m68k (`-cpu m5208`) and `cfrun` run
   them; `cmp.py` compares d0-d7, a0-a6, the CCR and a 512-byte buffer after each case. Result: **0 differences in
   20 000 cases** (10 seeds × 2 000). `bisect.sh SEED CASE` finds the first instruction where the two differ.
   qemu is wrong in three places, each checked against the CFPRM, so the cases avoid them:
   - `move.w %ccr,Dn` loses C and V (qemu's lazy flags); the dump reads the CCR through branches.
   - `divs.w` overflow: qemu sets N, the CFPRM clears it.
   - `divs.l` INT_MIN / -1: qemu-m68k crashes with a host SIGFPE.
2. **The EMAC against emacsim** (`tools/difftest/emac.sh SEEDS CASES LEN`). Random MAC / MSAC / MOVCLR / MOVE ACC
   cases, written with `drum_machine/kernel/dsplib/emac.inc`'s macros. One build runs on `cfrun`. The other is
   linked with `drum_machine/kernel/tools/emacsim/emac_sim.c`, the EMAC model already checked against the chip,
   and runs on qemu. Result: **0 differences in 1 500 cases**.
3. **The firmware's own boot check** (`slk_select`, the CPU.LOG's `slk:` line; in LOG=1 / CHECK=1 builds). Every EMAC loop of the port is run
   against its C model on the emulated chip. It says `emac, cfint ok` with the chip's scale-factor words
   (`sf 02000000 20000000 ffffffff 0010d439`). The probe's cycle counts:

   | probe (cycles × 10) | add | mac | mrd | m2rd | mul | div | srd | drd |
   |---|---|---|---|---|---|---|---|---|
   | chip | 11 | 12 | 52 | 62 | 42 | 370 | 22 | 256 |
   | emu | 11 | 11 | 52 | 61 | 41 | 371 | 21 | 258 |

4. **SLOOP's render, sample for sample** (`tools/native/cmp.sh`). `tools/native/slnative.c` builds
   `sloop/port/sloop.c` for the PC: the same sources, its C models in place of the EMAC loops. It drives it through
   the API exactly as slbench drives the firmware, and the two WAVs are compared. Result: **identical** for 12
   engines' sounds, VOICE (VOX PAD) and PHYS (CELLO BOW), 3 parts retriggered with the interrupts in, 8 keys, and
   GRAIN with three parts retriggered (its samples staged by `cf_lines` on the chip, `memcpy` on the PC). Both
   harnesses decode GRAIN's sets at start (`sl_pcm_build`) and give `sl_render` its `aux` buffer (kernel 1.58;
   slbench calls the 3-argument form when the ELF has no `audio_aux`, as `ref/sl.elf`). So the emulated chip runs the
   firmware's render bit-exact. This needs the ELF and the sources to be the same version; the script warns when
   a source is newer than the ELF. **2026-12-15: against `ref/sl.elf` (12-14) step 4 says DIFFERENT**, as it
   should: the chorus moved to the DSP since. Against the current build (`tools/native/cmp.sh
   ../sloop/build/sl.elf`) everything is identical. Refresh `ref/sl.elf` together with the calibration table,
   from the build whose CPU.LOG the chip gives (the GRAIN image of 12-15).
5. **Cycles against the chip** (`tools/calibrate.sh [elf]`): the table below.
6. **The full system** (`tools/smoke.sh [IMAGE.101] [SDROOT]`). `sloop.101` boots on `out/dp8` with a card made from
   `sloop/out/sdroot`. The kernel log must reach `app start` and `slk: emac, cfint ok`, and FatFs must mount the
   card. There must be no fault, a written LCD, silence before three keys and sound after them.

## Accuracy against the chip (cycles a voice-block)

The chip's figures are PORTING.md's CPU.LOG measurements (2026-12-12 / 12-14). The emulator's are
`tools/calibrate.sh` on `ref/sl.elf`, a copy of `sloop/build/sl.elf` from 2026-12-14 18:02. Settings: one voice
(C4), 200 warm blocks then 200 measured, the interrupts in, `-P 512`.

| engine (sound) | chip | emu | error |
|---|---|---|---|
| TRIO (MIN STAB) | 11 800 | 11 451 | −3.0 % |
| ANALOG (SYN BRASS) | 10 000 | 9 180 | −8.2 % |
| DIGITAL (FM PLUCK) | 8 400 | 8 241 | −1.9 % |
| PHASE (CZ BRASS) | 7 250 | 7 962 | +9.8 % |
| LOFI (1BIT BEEP) | 4 300 | 4 463 | +3.8 % |
| SAMPLE (HORN STAB) | 10 500 | 9 653 | −8.1 % |
| FM6 (BRASS SECT) | 16 000 | 16 190 | +1.2 % |
| PHYS (WOOD BLOCK) | 40 000 | 37 223 | −6.9 % |

**Mean absolute error: 5.4 %.** Each figure is within ±10 %. Read them with these limits:

- **The chip's figures are not from one build.** PHYS's 40 000 was measured on an image older than `ref/sl.elf`.
  Since then PHYS MODAL runs all its modes on the EMAC, so part of PHYS's −6.9 % is a real speedup, not a model
  error. Calibrate PHYS only against a CPU.LOG of the same build. The others mix measurements of 12-12 and 12-14,
  with their voice counts. The model was not tuned per engine to hide this.
- **The chip measures on a running unit.** The UI task, the SD reads and the DSP link compete there; slbench has
  only the audio interrupts and the I-cache eviction (`-P`) for them.
- **A one-to-one check** needs a CPU.LOG from the unit, taken with the same `sl.elf`, for the same sound.

How the accuracy came: the UM's tables alone gave 6-22 % low. The fetch pipeline model (below) brought most
engines within 10 %. The interrupts added 2-3 %, the I-cache eviction 1-4 %.

## Calibration against the chip (`tools/chipcal.sh`)

`../usbprobe` (README there) runs ~60 micro-benchmarks on the unit at boot and writes `/USBPROBE/EMUCAL.TXT`.
The same image runs here:

```
tools/chipcal.sh ../usbprobe/ref/EMUCAL.TXT -s 20
tools/chipcal.sh RTBENCH.TXT          # the kernel's costs (/RTBENCH.TXT, kernel 1.60): 30 s, no -s
```

`../usbprobe/ref/RTBENCH_k160.TXT` (the unit, 2026-12-18) against this emulator: the warm figures (interrupts, task
switches, critical sections) agree within 3 %. Two gaps are left to tune:
- **The I-cache emptied.** A task switch takes 3,017 cycles on the unit, 2,172 here, so the code fetch from the
  SDRAM on a miss is ~30 % short.
- **DMA0's block.** The probe loses 1,294 cycles on the unit, 453 here: the DMA channels' share of the bus.

That runs `usbprobe.101` on `dp8`, takes its EMUCAL.TXT off the card image and compares it figure by figure with the
chip's (`../usbprobe/tools/calcmp.py`), marking what is off by more than 5 %. The reference is
`usbprobe/ref/EMUCAL.TXT` (the unit, 2026-12-14). What it changed here, from the first run (MAE 44 % to 3.7 %):

**Timer bug.** A free-running timer moved its zero at the reference event, so TCN went back once a turn.
`tcn0_per_ms` read 10029 instead of 8718, and `prof_t` intervals spanning that point were wrong.

**SD bugs.**
- A CPU slower than the card lost the rest of the block. Multi-block reads timed out with -51, and 35 MHz dropped to 17.5.
- Fix: the controller now holds the SD clock while DATA1 and the shifter are full. The chip reads 64 blocks in 4378 µs, CPU-bound at ~75 cycles a word.
- Card timings: `rd_us` 290, `gap_us` 18.

**EMAC bug.** ACCEXT01/23 were not modelled, and a MACSR mode change did not keep the accumulators' bits.
- This broke the port's EMAC context save. A task preempted mid-MAC came back with its extension bytes lost.
- SLOOP's boot check (`slk`) failed or passed depending on timing.

**Timings changed:**
- `sdram_rd_l` 22.2 and `sdram_rd_w` 19.2 (were 23.6 and 21.6), `sdram_wr` 18.0
- `movem.l` from the SDRAM is a burst: `sdram_burst` 3.0 a longword after the first. `movem_sdram` is 36.3 for 4 longs, against 99.5 before.
- `io_rd` 9.0, `io_wr` 5.0, `div_l` 35
- `ic_hit` 1.5 a longword: 4-byte instructions run 1.5 cycles apiece, 6-byte ones 2

**Still off:**
- `boot_ms`: the DSP is absent, and the kernel waits for it.
- `sd_read_64` is about 10 % faster here.
- `nop` 3.0 against 3.5, `bne_nt` 1.5 against 2, `rmw_sram`.

## What is exact, modelled, unknown

**Exact** (proven equal to the chip or to an independent reference):
- Results of the integer ISA (qemu, 20 000 random cases).
- EMAC results in the modes the firmware uses: fractional and integer, signed, no saturation, MAC/MSAC with or
  without load, MOVCLR, MOVE ACC, MASK. Checked against emacsim (1 500 cases), against the chip's own boot check,
  and against the chip's scale-factor words.
- SLOOP's render output: sample-identical to the native build.
- Divide flags as the CFPRM gives them: overflow clears N, Z and C, sets V, and leaves the destination alone, also
  for `divs.l` INT_MIN / −1.

**Modelled** (the MCF5249 UM's rules; the defaults below are calibrated, and all are `-T name=value`, in tenths of
a cycle):
- Instruction times: UM §3.6-3.10, plus Table 3-9's penalties for misaligned operands.
- The memory system:
  - SDRAM reads 23.6 (long) / 21.6 (word), and they wait while the SDRAM is busy.
  - Writes are buffered (CACR DBWE): the SDRAM is busy 16 after one.
  - SRAM is single-cycle. MBAR / MBAR2 peripherals read 6, write 4.
  - Consecutive stores stall 2 (§3.6.1). `mul.l` takes 4, `div.l` 37, `div.w` 20: the chip's boot probe.
- The EMAC pipeline: a MAC's result is readable 4 after it issues, so MOVCLR waits; MSAC.L costs 3.
- **The fetch pipeline** (`ifp=1`):
  - The IFP fetches a longword a cycle from the I-cache or SRAM into a 3-longword buffer (`ib`), in the cycles the
    operand accesses leave the local bus free (`kbus`).
  - After a branch, the target's first longword is free when it hits.
  - An I-cache miss costs 24 for the critical longword, then 4 for each next one, in the UM §5.3.5 order (`ic_miss`,
    `ic_burst`).
  - The I-cache: 512 direct-mapped lines of 16 bytes. SRAM code bypasses it.
- Interrupt entry: 12 cycles plus the frame's writes.

**Unknown, so not modelled:**
- The data cache: the MCF5249 has none, which is why the firmware puts engine data in SRAM.
- DMA cycle stealing on the CPU's bus.
- SDRAM refresh and page misses: these are averaged into the SDRAM figures.
- EMAC scale factors other than fractional `<<`. Fractional `>>` (sar 24), integer `<<` / `>>` and the `.w`
  forms follow the manual, but the chip has not confirmed them; each use is counted in `cf_emac_sf_unmeasured`.
- EMAC saturation, rounding and unsigned modes: counted in `cpu.emac_bad`, and none of our firmware uses them.

## Full system: `out/dp8` (stage 2)

```sh
python3 tools/mkfat.py sd.img ../sloop/out/sdroot          # a 64 MB FAT32 card with the project's files
                                                            # (--size MB, --spc N: sectors a cluster)
                                                            # (a file NAME.HOL: a hole, its clusters left free)
out/dp8 -s 12 -d sd.img -i scripts/sloop_demo.txt -W out.wav -L lcd.png ../sloop/out/sloop.101
out/dp8 -s 8 -t ../jt4000/out/jt4000.101                    # no card; the LCD as text at the end
out/dp8 -s 9 -d sd.img -e ../sloop/build/sl.elf -f 15 -p 6 -K ../sloop/out/sloop.101   # CPU load from 6 s on
python3 tools/mkfat.py --ls sd.img                          # the card after a run with -w (written back)
```

It boots the image as the unit does:
- **The image.** `src/fw101.c` reads the update file: the header, the byte substitution and sum32
  (FIRMWARE_FORMAT.md). It puts the flash image at 0xFFE00000 and does the flash loader's section table (raw copies
  and LZSS), so the stock app is in RAM.
- **The boot.** It then calls kboot's hook at 0x3314c as the stock app_entry calls it (mode 0). kboot's own code
  runs from there: it scans the keys, checks the payload's sum, inflates it to 0x600000 (LZ4 in sloop's kboot), sets
  the CACR, and starts the kernel like a reset. `-B` starts from the reset vector instead and runs the stock flash
  loader and early init too (stage 3).

Outputs:
- **The kernel's log**, UART0's lines, to stdout or `-k FILE`. The DSP's program goes over the same port; its
  binary is dropped. Release builds (`DM_NOLOG`) log nothing.
- **The LCD**, as the ST7565 shows it (its RAM, start line, ADC / COM direction, inverse, on/off): `-L` writes a PNG
  at the end, `-t` prints text, and `lcd FILE.png` / `lcd text` in the script capture it at a time.
- **The audio out**, IIS1 to the codec, 44 100 Hz stereo: `-W`. The frames are what the DMA put in PDOR3, silent
  while GPIO7 (the mute) is set; the summary gives the underruns.
- **The codec's input**: `-I IN.WAV` (44 100 Hz, 16-bit: its frame n comes in while the output's frame n goes out) or
  `-I cable[:N]` (the output, N frames later). The summary counts the frames nobody read: all those before the
  application starts its input. `looper/tools/bench/emu_rec.py` records with it.
- **The CPU**, with the ELF (`-e`): the time per function and the load (100 % minus the idle loop, `rt_idle` in
  kernel 2.0 or FreeRTOS's `prvIdleTask` before, and SLOOP's `spin_task`) from `-p SECS` on. Each function also gets `fetchw%` (the share of its cycles its instructions waited
  for the I-cache: code in the SDRAM), `sdram%` (its data in the SDRAM, with `EMU_SDRAM`) and where its code is
  (SRAM / SDRAM). Faults (exceptions 2-15) are reported with their PC. `EMU_RING=1` prints the last
  PCs at a fault, or when the CPU leaves the kernel for the stock firmware (below 0x600000 after having run at
  0x600000-0x800000: kboot's "no kernel started"), and stops there. `EMU_WATCH=addr` reports writes to a word.
- **Misaligned operands**, `EMU_MISALIGN=N` (with `-e`, from `-p SECS` on): every word / long operand not on its
  size (UM Table 3-9: split into pieces) and every SDRAM `movem.l` of 4+ longs that loses line bursts because of
  where it starts (OPTIMIZATIONS.md §1). By kind and zone: SRAM, the running task's stack (`rt_cur`, kernel 2.0;
  `pxCurrentTCB` before), the task heap (`ucHeap`), the pool, the static data (the object's name). The extra cycles are the model's. Then
  what each task's stack `movem.l` would lose with the stack moved by 0 / 4 / 8 / 12 bytes (frames move with each
  build), and the top N sites (function+offset, address, object, count, kilocycles).
- **SDRAM data**, `EMU_SDRAM=N` (with `-e` and `-f`, from `-p SECS` on): `slbench -D` for a whole system. Every data
  access to the SDRAM (not instruction fetches) with the cycles it cost the core: the share of the CPU, then by
  function (reads and writes a second, where the code is) and the top N sites (instruction -> object: the static
  object's name, or the 4 KB page). Hot code in SRAM that still reads or writes the SDRAM shows here first
  (PADLOOP 2026-12-18: the engine's counters and flags, the kernel's sine table).
- **One function by instruction**, `EMU_PCHIST=function` (with `-e` and `-f`, from `-p SECS` on): the 24 instructions
  of that function that take most of the CPU (offset, share, times run, cycles each). For a profile line that grew
  with no reason: it tells a loop that ran more times from one that waits (2026-12-19: `pull_sram_o2_swap` at 10.8 %
  instead of 4 % was its poll of FLASHMEDIAINT run 1.85 M times instead of 0.53 M: a 300 ms timeout, below).
- **When a line of the kernel's log came**, `EMU_KTIME=1`: `@seconds` of the emulated time after each line. The kernel's own
  stamp starts later (the stock's start and kboot come first): the script's times and `-p` / `-s` are the emulator's.
- **How a program finds the chip**, `EMU_REGS=60041a` (the PC, hex; that is every image's `_start`): MBAR's and MBAR2's registers
  each time the PC gets there, and when: `../launcher`'s start of a program against kboot's. (2026-12-26: GPIO_OUT bit 5 low
  resets the DSP's model too, so a soft reset can load it again.)
- **A card that stops now and then**, `EMU_SDSTALL=MS,N`: busy MS ms after every Nth multi-block write, as real cards are.
- **The SD by command**, `EMU_SDTRACE=1`: every command with its argument, the card's state and the time. A data read
  the driver gave up (CMD12 more than 200 ms after its CMD18: its 300 ms timeout) dumps the controller's state and the
  last 512 register writes, packet starts / ends and first / last data reads with their PCs. This found the model
  losing a packet's last word when an interrupt came between the driver's last two reads of DATA1 (the next packet
  started over it; fixed 2026-12-19: the next packet waits for the word to be read, as the controller holds the
  clock). Before the fix 1-2 reads of a 46 s PADLOOP run took 300 ms more, by chance of the build's layout: release
  figures moved by up to 7 points of CPU. A profile that shows `pull_sram_o2_swap` far over `read_data` is this.

The script (`-i`, one event a line; `scripts/sloop_demo.txt`):

| line | what |
|---|---|
| `6.0 key REC1 down` / `up` | a key of the matrix: F1-F4 MENU TUNER METRO HISTORY RECMODE PHANTOM INPUT ASSIGN REVERB EQ HOME IO STOP PLAY REC REW FFWD REPEAT UNREDO REC1-REC8 |
| `6.0 press PLAY [ms]` | down, then up after ms (default 100) |
| `7.5 jog 2` / `jog -1` | detents of the jog wheel: a quadrature signal, 3 ms a state |
| `5.0 pot 0x04 100` | a fader or knob (the id of `drum_machine/kernel/src/panel.c` `adcmap`) to 0..127; all start at 64 |
| `5.0 power down` / `up`, `foot down` / `up` | the POWER key, the foot switch |
| `8.0 lcd shot.png` / `lcd text` | the LCD now |
| `9.0 mark text` / `9.0 quit` | a note on stderr / the end |
| `9.0 codec 51=30,52=0` | the codec's registers go wrong (hex); `EMU_CODEC=51=30` from the start, and prints every write to it |

The peripherals (`src/sys.c`, `src/sdcard.c`):

| part | modelled | not modelled |
|---|---|---|
| interrupts | the SIM's ICR / IMR / IPR, autovectors or the module's vector; the secondary controller (INTPRI, INTBASE, audio and GPIO sources); level 7 edge-triggered | the external IRQ pins, spurious requests |
| timers 0, 1 | TMR / TRR / TCN / TER at the bus clock and prescaler, restart, reference interrupt | capture, the output pin |
| UARTs | TX at the baud rate (holding + shift register), status, interrupts; UART0's text to the log | receive (nothing sends) |
| DMA 0-3 | SAR / DAR / BCR / DCR / DSR, peripheral requests through DMAROUTE / DMACONFIG, cycle steal, line transfers, the done interrupt | the cycles the DMA takes from the CPU's bus |
| audio | 44 100 frames a second; PDOR3 (DMA0) to IIS1 to the codec, PDOR1 (the effect send) to IIS2, IIS3 into PDIR2 (DMA1); (2026-12-23) the codec's input, IIS1 into PDIR1 (`-I`: a WAV, or the output through a "cable"): the 6-frame FIFO, its "full" interrupt, the overrun, the word of Table 17-26; FIFO empty / full flags, under / overrun flags, the FIFO resets | the codec's own settings, EBU |
| QSPI | the queue (TX, RX, command RAM), chip selects, the transfer time from QMR / QDLYR, SPIF | — |
| LCD | ST7565 commands and RAM, A0 = GPIO30, /RES = GPIO31 | contrast, booster |
| panel | the key matrix (3 row lines, 4 active-low columns), the jog's quadrature, the power key, the foot switch; the A/D through the analog mux (ADCONFIG channel, GPIO1 bit 19, the rows) | the A/D's conversion time |
| I2C, IIC2 | START / STOP, a byte done at once, every byte acknowledged, reads 0xFF | real devices behind them |
| SD | the flash media interface's CMD and data shifters, their edge and level flags, at the SD clock; an SDHC card: CMD0/2/3/6/7/8/9/12/13/16/17/18/24/25/55, ACMD6/13/23/41/51, R1/R2/R3/R6/R7, CRC status, busy | CRC errors; card timings are figures (`-S rd_us=100 wr_us=250 wrm_us=60 stop_us=10`) |
| the DSP | **not emulated.** It is a second ColdFire that gets its program over UART0. By default it is absent: the kernel waits ~1.7 s for it at boot and goes on with "dsp NO -> dma", the return is silence, and there are no wet effects. `-D` answers its handshakes (for the stock boot, and for our own DSP program: its heartbeat and a CHECK=1 build's EMAC answer, always 0). The DSP's program itself runs on `out/dspbench` | everything |

Timing: everything runs at the CPU's time (140 MHz) with the core's cycle model of stage 1. The I-cache follows
CACR. Speed: ~25 MIPS, 0.7-1.2× real time on this PC.

What it showed: **the core decoded `move.b -(A7)` as on the 68000** (A7 moved by 2). The CFPRM says A7 is like any
other register, and gcc pushes a byte argument as `move.b` + `subq.l #3,%sp`. SLOOP's FatFs crashed on it. It is
fixed, and the difftest now covers bytes through A7 (qemu agrees). Stage 1's figures did not change.

## Stage 3: the stock firmware (`dp8 -B ../DP008E22.101`)

From the reset vector, the stock flash loader sets up the chip and decompresses the app into RAM. The app's early
init then runs: the codec and the DSP over I2C / IIC2, and its own LCD driver. It reaches the stock firmware's
screen **"Device Error [1]"**: `FUN_0000a59c` sends the DSP its boot loader over IIC2, then waits for the DSP's
"accepted" edge (GPIO_INT_STAT bit 4) and does not get it.

With `-D` (the DSP's handshakes answered: bit 4 after the IIC2 boot, bit 12 / bit 1 after UART0's packets), it gets
past that screen. It is then still in the codec set-up (`FUN_0000e5e4`'s register writes and its 13 M-count delay
loops) at 10 s and at 20 s, with the LCD off, and one write lands beyond SRAM1 (0xA00281F4, from pc 0x2c51c). Not
found yet: a device the stock code polls and the model answers wrongly, or the DSP's real answers (the stub sends
nothing back on the UART). The way on: profile the stock run per function (`FUN_` addresses from
`decompiled/DP008E22_app.c`), or run the DSP as a second ColdFire on this core.

## Files

| file | what |
|---|---|
| `src/cf.c`, `src/cf.h` | the CPU core: decode, execute, cycle model, I-cache, IFP, EMAC, exceptions, interrupts |
| `src/elf.c`, `src/elf.h` | ELF32 big-endian loader, symbols |
| `src/slbench.c` | stage 1's SLOOP harness |
| `src/cfrun.c` | runs a static ColdFire test program (the difftests) |
| `src/fw101.c`, `src/unscramble.h` | the `.101` file: unscramble, sections, kboot payload |
| `src/dp8.c` | the full system: boot, run loop, script, outputs, profile |
| `src/sys.c`, `src/sys.h` | the peripherals, the LCD (PNG / text), the panel |
| `src/sdcard.c`, `src/sdcard.h` | the flash media interface and the SD card |
| `tools/mkfat.py` | a FAT32 card image from a directory (`--ls`, `--get` to read one back) |
| `tools/smoke.sh` | the full system's check: SLOOP boots, mounts the card, sounds after three keys |
| `scripts/sloop_demo.txt` | an example script |
| `tools/difftest/` | `run.sh`, `gen.py`, `cmp.py`, `bisect.sh`: the integer ISA against qemu; `emac.sh`, `emacgen.py`: the EMAC against emacsim |
| `tools/native/` | `slnative.c`, `cmp.sh`: SLOOP's render against its native build |
| `tools/calibrate.sh` | the cycle table against the chip |
| `ref/sl.elf` | the SLOOP build the accuracy table was taken on |
| `check.sh` | all the checks |

Requirements: gcc. The difftests also need `m68k-linux-gnu-gcc` (binutils included) and `qemu-m68k`.
