/*
 * Program of the audio/effects DSP (a second ColdFire), taken from the
 * stock firmware DP008E22.101 (sections 0x708ac0 + 0x70ab00 and 0x700400).
 * The stock app sends them over UART1 (FUN_000092ec); in the stock RAM they
 * sit where the kernel now lives, so the kernel carries its own copy.
 */
        .section .rodata.dsp,"a"
        .balign 4
        .global dsp_part0, dsp_part0_end, dsp_part1, dsp_part1_end
dsp_part0:                              /* DSP 0x708ac0, 0x20d8 bytes */
        .incbin "kernel/blobs/dsp_708ac0.bin"
dsp_part0_end:
        .balign 4
dsp_part1:                              /* DSP 0x700400, 0x3870 bytes */
        .incbin "kernel/blobs/dsp_700400.bin"
dsp_part1_end:

/* Own DSP program (dsp/dsp_own.S): hardware audio pass-through only */
        .balign 4
        .global dsp_own, dsp_own_end
dsp_own:
        .incbin "kernel/blobs/dsp_own.bin"
dsp_own_end:

/* DSP probe (dsp/probe): sent at run time by the second-stage loader */
        .balign 4
        .global dsp_probe, dsp_probe_end
dsp_probe:
        .incbin "kernel/blobs/dsp_probe.bin"
dsp_probe_end:
