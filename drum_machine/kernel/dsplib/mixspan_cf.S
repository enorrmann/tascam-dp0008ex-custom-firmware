/*
 * EMAC voice loops for the MCF5249 (see mixspan.h for the contract and the
 * bit-exact C reference).
 *
 * mix_span_{mono,stereo}_emac: EMAC version (below).
 * mix_span_{mono,stereo}_mul:  same result with MULS.L only (integer core
 *                              arithmetic; also what qemu-m68k emulates
 *                              correctly, its EMAC model does not match the
 *                              CFPRM).  The kernel tests the EMAC version
 *                              against the C reference at boot and falls
 *                              back to this one if they differ.
 * Arguments of all four: (const int16_t *d, uint32_t p, uint32_t step,
 *   int32_t *mix, uint32_t m, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
 *
 * EMAC set to signed integer mode, no saturation (MACSR = 0; CFPRM Rev. 3
 * Table 1-5) for the duration of the call; the caller's MACSR is restored.
 * Only 16 x 16 products are used: in integer mode the accumulator holds
 * them exactly and MOVCLR returns ACC[31:0] (CFPRM ch. 6), so the result
 * does not depend on fractional-mode alignment details.
 * ACC0..ACC3 are used freely: nothing else in the firmware uses the
 * accumulators (GCC never emits MAC instructions).
 *
 * Per frame (f = Q15 fraction, gains Q31 = Q15 << 16):
 *   ACC0 = a << 15;  ACC0 -= a*f (msac.w);  ACC0 += b*f (mac.w)
 *   s = movclr ACC0 >> 15
 *   ACC1 += s * gl.upper (mac.w);  ACC2 += s * gr.upper
 *   mix[0] += movclr ACC1 >> 7;  mix[1] += movclr ACC2 >> 7
 * Both neighbouring samples are read with one long-word access (two word
 * accesses when it is not 4-byte aligned, MCF5249 UM Table 3-9).
 *
 * Runs from SRAM0 like the rest of the render path.
 */
        .section .sram.text,"ax"

        /* arguments after saving 10 registers (40 bytes) + return address */
        .set    A_D,    44
        .set    A_P,    48
        .set    A_STEP, 52
        .set    A_MIX,  56
        .set    A_M,    60
        .set    A_GL,   64
        .set    A_DGL,  68
        .set    A_GR,   72
        .set    A_DGR,  76

/* common entry: d0 = p, d1 = step, d2 = gl, d3 = gr, a0 = d, a1 = mix,
 * a2 = end of mix, a3 = dgl, a4 = dgr, a5 = caller's MACSR */
        .macro  ENTRY
        lea     -40(%sp),%sp
        movem.l %d2-%d7/%a2-%a5,(%sp)
        move.l  A_D(%sp),%a0
        move.l  A_P(%sp),%d0
        move.l  A_STEP(%sp),%d1
        move.l  A_MIX(%sp),%a1
        move.l  A_M(%sp),%d2
        lsl.l   #3,%d2                  /* 8 bytes per stereo frame */
        lea     (%a1,%d2.l),%a2
        move.l  A_GL(%sp),%d2
        move.l  A_DGL(%sp),%a3
        move.l  A_GR(%sp),%d3
        move.l  A_DGR(%sp),%a4
        move.l  %macsr,%d4
        move.l  %d4,%a5
        move.l  #0,%macsr               /* signed integer, no saturation */
        move.l  #0,%acc1
        move.l  #0,%acc2
        .endm

        .macro  EXIT
        move.l  %a5,%d4
        move.l  %d4,%macsr
        movem.l (%sp),%d2-%d7/%a2-%a5
        lea     40(%sp),%sp
        rts
        .endm

        .global mix_span_mono_emac
        .type   mix_span_mono_emac, @function             /* (the profiler and the tools: a function) */
mix_span_mono_emac:
        ENTRY
        cmpa.l  %a2,%a1
        beq.s   9f
1:      move.l  %d0,%d4                 /* frame index = p >> 16 */
        clr.w   %d4
        swap    %d4
        move.l  (%a0,%d4.l*2),%d5       /* d5 = a (upper) : b (lower) */
        move.l  %d0,%d6                 /* f = (p & 0xffff) >> 1 */
        lsr.l   #1,%d6
        andi.l  #0x7fff,%d6
        move.l  %d5,%d4                 /* a << 15 */
        clr.w   %d4
        asr.l   #1,%d4
        move.l  %d4,%acc0
        msac.w  %d5u,%d6l,%acc0         /* - a*f */
        mac.w   %d5l,%d6l,%acc0         /* + b*f */
        add.l   %a3,%d2                 /* gain ramps */
        add.l   %a4,%d3
        moveq   #15,%d6
        movclr.l %acc0,%d4
        asr.l   %d6,%d4                 /* s */
        mac.w   %d4l,%d2u,%acc1
        mac.w   %d4l,%d3u,%acc2
        add.l   %d1,%d0                 /* advance */
        movclr.l %acc1,%d5
        asr.l   #7,%d5
        add.l   %d5,(%a1)+
        movclr.l %acc2,%d5
        asr.l   #7,%d5
        add.l   %d5,(%a1)+
        cmpa.l  %a2,%a1
        bne.s   1b
9:      EXIT

        .global mix_span_stereo_emac
        .type   mix_span_stereo_emac, @function             /* (the profiler and the tools: a function) */
mix_span_stereo_emac:
        ENTRY
        cmpa.l  %a2,%a1
        beq.s   9f
1:      move.l  %d0,%d4                 /* frame index = p >> 16 */
        clr.w   %d4
        swap    %d4
        move.l  4(%a0,%d4.l*4),%d7      /* d7 = bL : bR (next frame) */
        move.l  (%a0,%d4.l*4),%d5       /* d5 = aL : aR */
        move.l  %d0,%d6                 /* f */
        lsr.l   #1,%d6
        andi.l  #0x7fff,%d6
        move.l  %d5,%d4                 /* left: aL << 15 */
        clr.w   %d4
        asr.l   #1,%d4
        move.l  %d4,%acc0
        msac.w  %d5u,%d6l,%acc0
        mac.w   %d7u,%d6l,%acc0
        move.l  %d5,%d4                 /* right: aR << 15 */
        swap    %d4
        clr.w   %d4
        asr.l   #1,%d4
        move.l  %d4,%acc3
        msac.w  %d5l,%d6l,%acc3
        mac.w   %d7l,%d6l,%acc3
        add.l   %a3,%d2
        add.l   %a4,%d3
        moveq   #15,%d6
        movclr.l %acc0,%d4
        asr.l   %d6,%d4                 /* sL */
        mac.w   %d4l,%d2u,%acc1
        movclr.l %acc3,%d4
        asr.l   %d6,%d4                 /* sR */
        mac.w   %d4l,%d3u,%acc2
        add.l   %d1,%d0
        movclr.l %acc1,%d5
        asr.l   #7,%d5
        add.l   %d5,(%a1)+
        movclr.l %acc2,%d5
        asr.l   #7,%d5
        add.l   %d5,(%a1)+
        cmpa.l  %a2,%a1
        bne.s   1b
9:      EXIT

/* ---- EMAC, native rate (step = 1.0, fraction 0) -----------------------
 * The interpolation gives the sample itself (f = 0), so each frame is one
 * load and the two gains.  Same result as the general loops for that case.
 * Returns p + m * 0x10000. */
        .global mix_span_mono_u_emac
        .type   mix_span_mono_u_emac, @function             /* (the profiler and the tools: a function) */
mix_span_mono_u_emac:
        ENTRY
        move.l  %d0,%d4
        clr.w   %d4
        swap    %d4
        lea     (%a0,%d4.l*2),%a0       /* first sample */
        cmpa.l  %a2,%a1
        beq.s   9f
1:      move.w  (%a0)+,%d5
        add.l   %a3,%d2
        add.l   %a4,%d3
        mac.w   %d5l,%d2u,%acc1
        mac.w   %d5l,%d3u,%acc2
        movclr.l %acc1,%d4
        asr.l   #7,%d4
        add.l   %d4,(%a1)+
        movclr.l %acc2,%d4
        asr.l   #7,%d4
        add.l   %d4,(%a1)+
        cmpa.l  %a2,%a1
        bne.s   1b
9:      move.l  A_M(%sp),%d4
        swap    %d4
        clr.w   %d4
        add.l   %d4,%d0
        EXIT

        .global mix_span_stereo_u_emac
        .type   mix_span_stereo_u_emac, @function             /* (the profiler and the tools: a function) */
mix_span_stereo_u_emac:
        ENTRY
        move.l  %d0,%d4
        clr.w   %d4
        swap    %d4
        lea     (%a0,%d4.l*4),%a0
        cmpa.l  %a2,%a1
        beq.s   9f
1:      move.l  (%a0)+,%d5              /* L : R */
        add.l   %a3,%d2
        add.l   %a4,%d3
        mac.w   %d5u,%d2u,%acc1
        mac.w   %d5l,%d3u,%acc2
        movclr.l %acc1,%d4
        asr.l   #7,%d4
        add.l   %d4,(%a1)+
        movclr.l %acc2,%d4
        asr.l   #7,%d4
        add.l   %d4,(%a1)+
        cmpa.l  %a2,%a1
        bne.s   1b
9:      move.l  A_M(%sp),%d4
        swap    %d4
        clr.w   %d4
        add.l   %d4,%d0
        EXIT

/* ---- MULS.L versions (no EMAC state) ---------------------------------
 * s = a + ((b - a) * f >> 15)  (= ((a << 15) - a*f + b*f) >> 15)
 * out = s * (g >> 16) >> 7;  (b - a) * f fits: 65535 * 32767 < 2^31 */
        .macro  ENTRY_MUL
        lea     -44(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        move.l  A_D+4(%sp),%a0
        move.l  A_P+4(%sp),%d0
        move.l  A_STEP+4(%sp),%d1
        move.l  A_MIX+4(%sp),%a1
        move.l  A_M+4(%sp),%d2
        lsl.l   #3,%d2
        lea     (%a1,%d2.l),%a2
        move.l  A_GL+4(%sp),%d2
        move.l  A_DGL+4(%sp),%a3
        move.l  A_GR+4(%sp),%d3
        move.l  A_DGR+4(%sp),%a4
        .endm

        .macro  EXIT_MUL
        movem.l (%sp),%d2-%d7/%a2-%a6
        lea     44(%sp),%sp
        rts
        .endm

        .global mix_span_mono_mul
        .type   mix_span_mono_mul, @function             /* (the profiler and the tools: a function) */
mix_span_mono_mul:
        ENTRY_MUL
        cmpa.l  %a2,%a1
        beq.s   9f
1:      move.l  %d0,%d4
        clr.w   %d4
        swap    %d4
        move.l  (%a0,%d4.l*2),%d5       /* a : b */
        move.l  %d0,%d6
        lsr.l   #1,%d6
        andi.l  #0x7fff,%d6             /* f */
        move.l  %d5,%d4
        swap    %d4
        ext.l   %d4                     /* a */
        move.l  %d5,%d7
        ext.l   %d7                     /* b */
        sub.l   %d4,%d7
        muls.l  %d6,%d7
        asr.l   #8,%d7
        asr.l   #7,%d7
        add.l   %d4,%d7                 /* s */
        add.l   %a3,%d2
        add.l   %a4,%d3
        move.l  %d2,%d4
        swap    %d4
        ext.l   %d4                     /* gl >> 16 */
        muls.l  %d7,%d4
        asr.l   #7,%d4
        add.l   %d4,(%a1)+
        move.l  %d3,%d4
        swap    %d4
        ext.l   %d4
        muls.l  %d7,%d4
        asr.l   #7,%d4
        add.l   %d4,(%a1)+
        add.l   %d1,%d0
        cmpa.l  %a2,%a1
        bne.s   1b
9:      EXIT_MUL

        .global mix_span_stereo_mul
        .type   mix_span_stereo_mul, @function             /* (the profiler and the tools: a function) */
mix_span_stereo_mul:
        ENTRY_MUL
        cmpa.l  %a2,%a1
        beq.s   9f
1:      move.l  %d0,%d4
        clr.w   %d4
        swap    %d4
        move.l  4(%a0,%d4.l*4),%d7      /* bL : bR */
        move.l  (%a0,%d4.l*4),%d5       /* aL : aR */
        move.l  %d0,%d6
        lsr.l   #1,%d6
        andi.l  #0x7fff,%d6             /* f */
        move.l  %d5,%d4                 /* left */
        swap    %d4
        ext.l   %d4
        move.l  %d4,%a5                 /* aL */
        move.l  %d7,%d4
        swap    %d4
        ext.l   %d4
        sub.l   %a5,%d4
        muls.l  %d6,%d4
        asr.l   #8,%d4
        asr.l   #7,%d4
        add.l   %a5,%d4
        move.l  %d4,%a6                 /* sL */
        move.l  %d5,%d4                 /* right */
        ext.l   %d4
        move.l  %d4,%a5                 /* aR */
        move.l  %d7,%d4
        ext.l   %d4
        sub.l   %a5,%d4
        muls.l  %d6,%d4
        asr.l   #8,%d4
        asr.l   #7,%d4
        add.l   %a5,%d4                 /* sR */
        add.l   %a3,%d2
        add.l   %a4,%d3
        move.l  %d3,%d6
        swap    %d6
        ext.l   %d6
        muls.l  %d6,%d4
        asr.l   #7,%d4                  /* right out */
        move.l  %d2,%d6
        swap    %d6
        ext.l   %d6
        move.l  %a6,%d5
        muls.l  %d6,%d5
        asr.l   #7,%d5                  /* left out */
        add.l   %d5,(%a1)+
        add.l   %d4,(%a1)+
        add.l   %d1,%d0
        cmpa.l  %a2,%a1
        bne.s   1b
9:      EXIT_MUL
