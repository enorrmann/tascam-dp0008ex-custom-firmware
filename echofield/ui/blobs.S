/* SPDX-License-Identifier: MIT
 * ECHOFIELD's DSP module (dspfx/echofx.c: echo, reverb, shimmer), added
 * with dspfx_add at boot (ui/app.c) */
        .section .rodata.efx,"a"
        .global efx_echofx, efx_echofx_end
        .balign 4
efx_echofx:
        .incbin "efx_echofx.bin"
efx_echofx_end:
