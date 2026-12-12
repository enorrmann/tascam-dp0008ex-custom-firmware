# stockemu: the stock JT-4000 firmware as a sound reference

Runs Behringer's stock image (decrypted, `../../engines/stock/decrypted/`) on a
Cortex-M4 emulator (Unicorn) and records what it sends to the DAC (12 bit,
32 kHz, before the analog filter) and to the filter's two PWM control lines.
This is the reference the port in `../../core` is checked against.

| File | |
|---|---|
| `emu.py`, `cli.py` | the SDK's board model (HelgeSverre/jt4000-sdk `tools/`, MIT) |
| `stock.py` | stock-firmware harness: HAL delay / tick / I2C EEPROM hooked, SysTick, TIM3, TIM7 and DMA interrupts, RNG, I2C and SPI status, OLED on hardware SPI, snapshot / restore, `call()` into firmware functions (note, CC, preset load) |
| `ref.py` | boots once, then for each preset: select, note on 48, off after 1 s, 2 s total; writes `pNN.dac` (u16 per sample) and `pNN.pwm.json` (sample index, 0 cutoff / 1 resonance, compare value) |
| `Jt*.java`, `names-v115.tsv` | the SDK's Ghidra scripts and 1.1.5 names (decompile: see below) |

    pip install unicorn            # 2.x
    python3 -I ref.py ../../engines/stock/decrypted/JT-4000_INTFLASH_CRY_V115.bin bank.bin out [0,7,...]

`bank.bin` = the 2048 preset bytes (`../../engines/stock/FACTORY.SYX` bytes 8..2055).
About 10 s per capture; run several in parallel.

Function addresses in `stock.py` are for 1.1.5. Main-loop timing is a model
(2000 instructions per 100 us, the chip runs 17000), so events the main loop
handles (knob smoothing, note queue) can shift by a few samples; the audio
interrupt itself runs exactly.

Decompile (Ghidra 11.x):

    analyzeHeadless <proj> jt -import v115.bin -loader BinaryLoader -loader-baseAddr 0x08008000 \
      -processor ARM:LE:32:Cortex -cspec default -scriptPath . -preScript JtSetup.java \
      -postScript JtApplyNames.java names-v115.tsv -postScript JtExport.java <outdir>
