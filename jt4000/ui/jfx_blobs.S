/* The engines' own DSP effect modules (dspfx/), registered with dspfx_add
 * at boot (xeng_ui.c): GATEHOUSE's gated reverb, ZAPBOX / OVERRIDE's spiral,
 * SOUNDBOX's reverb + delay + grains */
        .section .rodata.jfx,"a"
        .global jfx_gatevrb, jfx_gatevrb_end, jfx_spiral, jfx_spiral_end, jfx_sbgrains, jfx_sbgrains_end
        .balign 4
jfx_gatevrb:
        .incbin "jfx_gatevrb.bin"
jfx_gatevrb_end:
        .balign 4
jfx_spiral:
        .incbin "jfx_spiral.bin"
jfx_spiral_end:
        .balign 4
jfx_sbgrains:
        .incbin "jfx_sbgrains.bin"
jfx_sbgrains_end:
