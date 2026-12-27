# LAUNCHER

The firmware that stays in the flash. The programs (each port: its kernel and its application) are files in the card's
`/APPS`: a new build is copied there and opened, with no update. The shared kernel's (`../drum_machine/kernel`, 2.4) smallest
application.

```sh
make image            # out/launcher.101: flash it once (LOG=1: /LAUNCHER.LOG on the card at each start of a program)
make -C ../looper app # out/looper.dpa: a program (every port has the target; LOG=1, LTO=1.. as for its image)
make emu              # the launcher with every ../*/out/*.dpa on the emulated unit, from the reset vector, ~1 min
```

**State (2026-12-26):** emulator only.

## Use

- Power on with no key: the list. Any key held: the TASCAM firmware, as with every image of ours (kboot).
- **Jog** or `|<<` `>>|` moves; **F4 OPEN** or **PLAY** opens. The cursor starts on the last program opened. The row under the
  list is the program's kernel and when it was built.
- **F3 AUTO** (`AUTO*` = on): at power on the last program opens by itself after 1.5 s; any key or the jog stays in the list.
- **F2 USB**: the card on the PC. Copy the `.dpa` to `/APPS`, eject, EXIT: the list is read again.
- **F1 MENU**: the system menu (update mode, restart into TASCAM, power off).
- Back from a program: its system menu, **Programs (SD)**. It saves first, as for the other exits. AUTO does not act then.
- `/APPS/LAUNCHER.CFG` holds the last program and AUTO.

A file is refused, with the reason on the screen, if it is not a program, was cut short, or its CRC is wrong (a bad copy).

## How it works

- **A program is a whole image**, not a client of a resident kernel: each port places the kernel's hot code and data in the
  96 KB of SRAM its own way (`rtsram.py`, `AUDIO_*`, LTO), and a kernel change needs no flashing either.
- **The file** (`../drum_machine/kernel/tools/mkapp.py`): a 512-byte header ("DPA1", the address, the size, the CRC-32, the
  kernel's version, the build's date), then the same `.bin` the `.101` carries. Up to 1.9 MB; the `.101`'s limit (its payload
  in the stock loader's 427 KB window) is not there.
- **Opening** (`app.c`, `../drum_machine/kernel/src/chain.c`): read into the pool by 32 KB, the CRC taken as it comes, the
  image's own header and reset vector looked at; the settings and the log written, the card left idle, no key down; then the
  interrupts, the DMA and the QSPI off, and a few instructions in SRAM0 copy it over the launcher at 0x600000, empty the
  cache and start it like a reset, as kboot does.
- **The launcher never touches the codec, the DSP or the audio links** (`SYS_NO_AUDIO`: no `audio_init`; the log not copied to
  the UART, which is the DSP's): the program finds them as the stock's start left them. `EMU_REGS=60041a` (`dp8`) lists
  the peripheral registers at a program's first instruction: against the same program in the flash only the timers, the
  SIM's masks, the LCD / key-row / LED lines, the ADC and the interrupt levels differ, all set again by the program.
- **Going back** is the soft reset the kernel already had for "Restart (TASCAM)" (`hw_reboot_stock`): the flash loader, the
  stock's early init, kboot. Two words at the SDRAM's top carry the reason (`kernel.h BOOT_BY`, `kboot/keyscan.c`): `LNCH` to
  kboot (start the flash's kernel whatever keys are down: the YES may still be), `BACK` to the launcher, `LDR1` to a program
  (its menu then has "Programs (SD)"; started from the flash it does not).

## Checked on the emulator (`tools/emu.py`)

Every program from the list to its screen with the card and the audio up; back and on to another; AUTO and its escape; a
flipped bit, a cut file, junk, an empty file and another version refused; update mode and the restart into TASCAM from a
program; no card; an empty card. A program of 330-470 KB opens in 0.3-0.45 s there (512-byte clusters: the slowest card).

**What only the unit can tell:** the second start with the real codec, DSP and card, and the way back with the audio running.
`/LAUNCHER.LOG` says how far the launcher got; the program's `/AUDIO.LOG` how it found the chip (`stock:` lines) and whether the
DSP answered.
