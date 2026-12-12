# halfband: the half-rate stage's FIR, checked in qemu

`dsplib/halfband.h` is the kernel's 22.05 → 44.1 kHz half-band (audio.c
`fill_half`). It has three forms:

- `hb_up_c`: the C model.
- `hb_up_emac`: both channels at once with MAC.W on the packed 16-bit
  halves (kernel 1.56).
- The kernel 1.55 code, kept in `check.c` as the reference.

```
./check.sh
```

The output has two lines. Both must say `differ 0`:

- `hb_up_c` against kernel 1.55: word for word over 20000 random blocks,
  with full-scale mixes and saturation.
- `hb_up_emac` against `hb_up_c` on `tools/emacsim`, the manual's EMAC.
  qemu's own EMAC is wrong; see `tools/emacsim/README.md`.

On the unit, `audio_init` runs `hb_check(300)` and logs
`audio: half-band emac|C (check N)`. It keeps the C model if the check is
not 0. `audio_hb_mode()` reports which form runs; SLOOP's CPU log prints it
in its header.

Run it after touching `halfband.h`. Needs gcc-m68k-linux-gnu and
qemu-user.
