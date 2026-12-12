/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP's DSP module (dspfx/sloopfx.c: the delay and the FDN reverb), added with dspfx_add at boot (ui/app.c) */
        .section .rodata.efx,"a"
        .global efx_sloopfx, efx_sloopfx_end
        .balign 4
efx_sloopfx:
        .incbin "efx_sloopfx.bin"
efx_sloopfx_end:
