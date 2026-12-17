# The effects DSP's modules on the PC

Each module by blocks (k1.58, `FXH_BLOCK`) against its model, word for word.
The model is the module as it was, a frame a call, kept in `ref/` (the same
source, built with `fx_module` renamed `fx_module_ref`).

    make                    every module (blk_reverb, blk_delay, ... blk_sbgrains)
    make run                all of them, exit 1 at the first that differs
    ./blk_reverb 32         one module, 32 seeds

`blktest.c` forks a case per seed and rate (the runtime clears a module's
variables before `init()`), and checks:

- every block size 1..`FX_BLOCK / div`, every rate the module takes;
- random parameters (the list ends too), changed between blocks;
- a send of noise bursts, steady levels and silence; the R channel also as a
  steady control word (the keyed modules); the third send (`FXH_MUX`) on
  `host->aux`;
- the memory each takes from the pools (printed, the module's and the model's).

The host is `../fxsim.h`: the runtime's own `struct fx_host`, filled as `rt.c`
fills it (pools A and B, `io`, `aux`, `work`). Every PC test of a module in the
tree uses it; a field the runtime gains is given there once.

Built with ASan and UBSan. A UBSan line printed for both the module and its
model is in the source the model came from: fix it in both.

On the emulated DSP: `emu/out/dspbench build/dsp/fxrt.elf MODULE.elf -d 2 -n 24`
gives the module's cycles a frame alone; `-F 40` the costliest instructions;
without `-n`, the load in the runtime and the longest gap between two looks at
the link.
