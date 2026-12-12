/*
 * Program of the audio/effects DSP (a second ColdFire), taken from the
 * stock firmware DP008E22.101 (sections 0x708ac0 + 0x70ab00 and 0x700400).
 * The stock app sends them over UART1 (FUN_000092ec); in the stock RAM they
 * sit where the kernel now lives, so the kernel carries its own copy.
 *
 * Each blob in its own section: --gc-sections drops the ones nothing
 * uses (the stock program: dsp_start() is not called since dsp_own; the
 * probe: only the DSP probe test screen, SYS_TEST_MENU).
 */
        .section .rodata.dsp.part0,"a"
        .balign 4
        .global dsp_part0, dsp_part0_end, dsp_part1, dsp_part1_end
dsp_part0:                              /* DSP 0x708ac0, 0x20d8 bytes */
        .incbin "kernel/blobs/dsp_708ac0.bin"
dsp_part0_end:
        .section .rodata.dsp.part1,"a"
        .balign 4
dsp_part1:                              /* DSP 0x700400, 0x3870 bytes */
        .incbin "kernel/blobs/dsp_700400.bin"
dsp_part1_end:

/* Own DSP program (dsp/dsp_own.S): hardware audio pass-through only */
        .section .rodata.dsp.own,"a"
        .balign 4
        .global dsp_own, dsp_own_end
dsp_own:
        .incbin "kernel/blobs/dsp_own.bin"
dsp_own_end:

/* DSP probe (dsp/probe): sent at run time by the second-stage loader */
        .section .rodata.dsp.probe,"a"
        .balign 4
        .global dsp_probe, dsp_probe_end
dsp_probe:
        .incbin "kernel/blobs/dsp_probe.bin"
dsp_probe_end:

/* DSP effects (kernel 1.44, dsp/fx): runtime, sent to dsp_own's loader at
 * DSP 0x70B000; effect modules, sent to the runtime (FX_SLOT) */
        .section .rodata.dsp.fx,"a"
        .balign 4
        .global dsp_fxrt, dsp_fxrt_end, fx_reverb, fx_reverb_end, fx_delay, fx_delay_end
        .global fx_revdly, fx_revdly_end, fx_granular, fx_granular_end
        .global fx_resonator, fx_resonator_end, fx_tapestop, fx_tapestop_end
dsp_fxrt:
        .incbin "build/dsp/dsp_fxrt.bin"         /* built per test / normal (Makefile) */
dsp_fxrt_end:
        .balign 4
fx_reverb:
        .incbin "kernel/blobs/fx_reverb.bin"
fx_reverb_end:
        .balign 4
fx_delay:
        .incbin "kernel/blobs/fx_delay.bin"
fx_delay_end:
        .balign 4
fx_revdly:
        .incbin "kernel/blobs/fx_revdly.bin"
fx_revdly_end:
        .balign 4
fx_granular:
        .incbin "kernel/blobs/fx_granular.bin"
fx_granular_end:
        .balign 4
fx_resonator:
        .incbin "kernel/blobs/fx_resonator.bin"
fx_resonator_end:
        .balign 4
fx_tapestop:
        .incbin "kernel/blobs/fx_tapestop.bin"
fx_tapestop_end:
