# halfband: the half-rate stage's FIR, checked in qemu

`dsplib/halfband.h` is the kernel's 22.05 → 44.1 kHz half-band (audio.c
`fill_half`). It has three forms:

- `hb_up_c`: the C model.
- `hb_up_emac`: both channels at once with MAC.W on the packed 16-bit
  halves (kernel 1.56).
- The kernel 1.55 code, kept in `check.c` as the reference.

and (1.59) the way down, 44.1 → 22.05 kHz for the codec's input
(audio.c `audio_input_*`): `hb_down_c`, `hb_down_emac`, against a plain
31-tap FIR in `check.c`.

```
./check.sh
```

The output has four lines. All must say `differ 0`:

- `hb_up_c` against kernel 1.55: word for word over 20000 random blocks,
  with full-scale mixes and saturation.
- `hb_up_emac` against `hb_up_c` on `tools/emacsim`, the manual's EMAC.
  qemu's own EMAC is wrong; see `tools/emacsim/README.md`.
- `hb_down_c` against the plain FIR, and `hb_down_emac` against
  `hb_down_c`, the same way.

On the unit the half-band is `hb_up_emac`, always (the chip gave
`audio: half-band emac (check 0)`). A `make CHECK=1` build runs
`hb_check(300)` and `hb_down_check(300)` in `audio_init` and logs
`check half-band: N` / `check half-band down: N`; not 0 stops the app.

Run it after touching `halfband.h`. Needs gcc-m68k-linux-gnu and
qemu-user.
