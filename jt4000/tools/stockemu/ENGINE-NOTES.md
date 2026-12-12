# Stock engine map (1.1.5), work in progress

Found with Ghidra + the emulator. Addresses are 1.1.5.

## Audio path
- DAC1 ch1, 12 bit right-aligned (`DHR12R1`), DMA1 ch1 circular over a 128 x u16 ring
  at `0x20000674`, TIM6 at 32 kHz. Silence = 2040.
- DMA half / complete callbacks (`0x08008a40` / `0x08008a90`) jump to the block render
  **`0x08017690`** with r0 = 64 or 0 (which half of the ring to fill), 64 samples per call.
- Render, per block: LFO1 / LFO2 phase (tables or S&H), envelope / control smoothing,
  voices (`FUN_08012d40` for each of 4 voice structs whose flag +8 == 1), mix
  (`FUN_0800fd80`), then per sample: clip to +-1, `(x + 1) * k` to 12 bit, `FUN_0800eab0`.
- Supersaw / band-limited steps: `FUN_0800fff4` (BLEP table, 14 taps, stride 0x80).
- Filter control (analog filter): cutoff `FUN_08010dd0` -> TIM8 CCR3 = v * 699 / 1000;
  resonance `FUN_08010e0c` -> TIM4 CCR1 = (1000 - v) * 699 / 1000. Both once per block
  (every 2 ms), cutoff from knob + env + LFO, smoothed.
- Calls libm (`0x08017cd0`, `0x08018314`, `0x08018648`... float/double pow/exp).

## Notes and voices
- `midi_handle_note(status, note, vel)` `0x0800eb3c`: chords / arp / queue.
  Voice start `FUN_08010a0c(voice, note, slot, vel)`, release `FUN_08013554(note, 0)`.
- Note events also go through a 20-entry queue handled in the main loop
  (`main` = `FUN_080165fc`).
- `main` builds a 257-entry exponential table at boot (loop before `FUN_080133c4`).

## Clocks
- TIM3 every 100 us (MIDI clock / timing counters), TIM7 arp / sequencer step clock
  (period from BPM), SysTick 1 ms (HAL tick + EEPROM write delay).

## Settings
- Defaults when EEPROM `0x7F40` lacks the `AA BB` signature: `FUN_08010e34`
  (then the factory presets are written: 33 EEPROM page writes at first boot).
