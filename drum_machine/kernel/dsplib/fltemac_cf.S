/*
 * EMAC filter loops for the MCF5249 (see kernel/dsplib/fltemac.h for the
 * arithmetic and the C model they must match bit for bit).
 *
 * MACSR = 0x20 for the duration of each call (signed fractional,
 * truncation, no saturation; CFPRM Rev. 3 Table 1-5), the caller's MACSR
 * restored.  Accumulators: the context switch saves them (portasm.S), so a
 * task may be preempted in the middle of a MAC sequence.
 * MAC.L issues in one cycle, MULS.L takes 4 (MCF5249UM Table 3-13); a
 * MOVCLR right after a MAC waits for the EMAC pipeline.
 *
 * In SDRAM (.text): SRAM0 is full; the loops run from the I-cache.
 */
        .text

/* ---- ladder -------------------------------------------------------------
 * void flt_ladder_emac(int32_t *t, uint32_t m, int32_t *st,
 *                      const struct flt_lad *k, uint32_t *nz, int acid)
 * d0-d3 = s1..s4, d4-d7 temporaries, a0 = t, a1 = g, a2 = ax,
 * a3 = c4, a4 = c3, a5 = c2, a6 = c1; (sp) = noise state, 4(sp) = frames
 * left, 8(sp) = caller's MACSR.
 */
        .set    L_LOC,  12
        .set    L_FRM,  L_LOC + 44              /* + d2-d7/a2-a6 */
        .set    L_T,    L_FRM + 4
        .set    L_M,    L_FRM + 8
        .set    L_ST,   L_FRM + 12
        .set    L_K,    L_FRM + 16
        .set    L_NZ,   L_FRM + 20
        .set    L_ACID, L_FRM + 24

        .macro  STAGE   s
        sub.l   \s,%d4                          /* d = in - s */
        mac.l   %d4,%a1,%acc0                   /* d * G */
        movclr.l %acc0,%d5                      /* w */
        add.l   %d5,\s                          /* y = w + s */
        move.l  \s,%d4                          /* next stage's input */
        add.l   %d5,\s                          /* s = y + w */
        .endm

        .macro  LADDER  sh, acid
1:      move.l  (%a0),%d4                       /* x */
        mac.l   %d4,%a2,%acc0                   /* U = x ax + s1 c1 + .. + s4 c4 */
        mac.l   %d0,%a6,%acc0
        mac.l   %d1,%a5,%acc0
        mac.l   %d2,%a4,%acc0
        mac.l   %d3,%a3,%acc0
        move.l  (%sp),%d5                       /* noise: xorshift32 (while the EMAC works) */
        move.l  %d5,%d6
        moveq   #13,%d7
        lsl.l   %d7,%d6
        eor.l   %d6,%d5
        move.l  %d5,%d6
        moveq   #17,%d7
        lsr.l   %d7,%d6
        eor.l   %d6,%d5
        move.l  %d5,%d6
        lsl.l   #5,%d6
        eor.l   %d6,%d5
        move.l  %d5,(%sp)
        moveq   #21,%d7
        asr.l   %d7,%d5
        movclr.l %acc0,%d4
        lsl.l   #7,%d4
        add.l   %d5,%d4                         /* u */
        cmp.l   #(1 << (31 - \sh)),%d4
        bge.s   3f
        cmp.l   #-(1 << (31 - \sh)),%d4
        ble.s   4f
        lsl.l   #\sh,%d4                        /* w = u / L, Q31 */
        move.l  %d4,%acc1
        mac.l   %d4,%d4,%acc2                   /* w^2 */
        move.l  #-715827883,%d6                 /* -1/3 */
        mac.l   %d4,%d6,%acc3                   /* -w/3 */
        movclr.l %acc2,%d5
        movclr.l %acc3,%d6
        mac.l   %d5,%d6,%acc1                   /* w - w^3/3 */
        movclr.l %acc1,%d4
        asr.l   #\sh,%d4
        bra.s   5f
3:      move.l  #((2 << (31 - \sh)) / 3),%d4    /* clipped: +2L/3 */
        bra.s   5f
4:      move.l  #-((2 << (31 - \sh)) / 3),%d4
5:      STAGE   %d0
        STAGE   %d1
        STAGE   %d2
        .if \acid
        move.l  %d4,%d7                         /* acid: the output after 3 stages */
        .endif
        STAGE   %d3
        .if \acid
        move.l  %d7,%d4
        .endif
        asr.l   #6,%d4
        move.l  %d4,(%a0)
        addq.l  #8,%a0
        subq.l  #1,4(%sp)
        bne.w   1b
        .endm

        .global flt_ladder_emac
        .type   flt_ladder_emac, @function             /* (the profiler and the tools: a function) */
flt_ladder_emac:
        lea     -L_FRM(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,L_LOC(%sp)
        move.l  %macsr,%d0
        move.l  %d0,8(%sp)
        move.l  #0x20,%macsr                    /* signed fractional, truncate */
        move.l  L_M(%sp),%d0
        tst.l   %d0
        beq.w   9f
        move.l  %d0,4(%sp)
        move.l  L_NZ(%sp),%a1
        move.l  (%a1),(%sp)
        move.l  L_ST(%sp),%a1
        movem.l (%a1),%d0-%d3
        move.l  L_K(%sp),%a1
        move.l  (%a1),%a2                       /* ax */
        move.l  4(%a1),%a6                      /* c1 */
        move.l  8(%a1),%a5                      /* c2 */
        move.l  12(%a1),%a4                     /* c3 */
        move.l  16(%a1),%a3                     /* c4 */
        move.l  20(%a1),%a1                     /* g */
        move.l  L_T(%sp),%a0
        move.l  #0,%acc0
        move.l  #0,%acc1
        move.l  #0,%acc2
        move.l  #0,%acc3
        tst.l   L_ACID(%sp)
        bne.w   2f
        LADDER  3, 0
        bra.w   8f
2:      LADDER  4, 1
8:      move.l  L_ST(%sp),%a1
        movem.l %d0-%d3,(%a1)
        move.l  L_NZ(%sp),%a1
        move.l  (%sp),(%a1)
9:      move.l  8(%sp),%d0
        move.l  %d0,%macsr
        movem.l L_LOC(%sp),%d2-%d7/%a2-%a6
        lea     L_FRM(%sp),%sp
        rts

/* ---- filtered channel(s) into the mix -----------------------------------
 * void flt_mix_emac(const int32_t *t, int32_t *mix, uint32_t m, int stereo,
 *                   int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
 * a0 = t, a1 = mix, d0 = frames, d2 = gl, d3 = dgl, d4 = gr, d5 = dgr
 */
        .set    M_FRM,  4 + 24                  /* MACSR + d2-d7 */
        .set    M_T,    M_FRM + 4
        .set    M_MIX,  M_FRM + 8
        .set    M_M,    M_FRM + 12
        .set    M_ST,   M_FRM + 16
        .set    M_GL,   M_FRM + 20
        .set    M_DGL,  M_FRM + 24
        .set    M_GR,   M_FRM + 28
        .set    M_DGR,  M_FRM + 32

        .macro  FMIX    stereo
1:      move.l  (%a0),%d6
        lsl.l   #2,%d6
        .if \stereo
        move.l  4(%a0),%d7
        lsl.l   #2,%d7
        .else
        move.l  %d6,%d7
        .endif
        add.l   %d3,%d2
        add.l   %d5,%d4
        mac.l   %d6,%d2,%acc0
        mac.l   %d7,%d4,%acc1
        addq.l  #8,%a0
        movclr.l %acc0,%d6
        add.l   %d6,(%a1)+
        movclr.l %acc1,%d7
        add.l   %d7,(%a1)+
        subq.l  #1,%d0
        bne.s   1b
        .endm

        .global flt_mix_emac
        .type   flt_mix_emac, @function             /* (the profiler and the tools: a function) */
flt_mix_emac:
        lea     -M_FRM(%sp),%sp
        movem.l %d2-%d7,4(%sp)
        move.l  %macsr,%d0
        move.l  %d0,(%sp)
        move.l  #0x20,%macsr
        move.l  #0,%acc0
        move.l  #0,%acc1
        move.l  M_T(%sp),%a0
        move.l  M_MIX(%sp),%a1
        move.l  M_GL(%sp),%d2
        move.l  M_DGL(%sp),%d3
        move.l  M_GR(%sp),%d4
        move.l  M_DGR(%sp),%d5
        move.l  M_M(%sp),%d0
        beq.s   9f
        tst.l   M_ST(%sp)
        bne.s   2f
        FMIX    0
        bra.s   9f
2:      FMIX    1
9:      move.l  (%sp),%d0
        move.l  %d0,%macsr
        movem.l 4(%sp),%d2-%d7
        lea     M_FRM(%sp),%sp
        rts

/* ---- SVF ----------------------------------------------------------------
 * void flt_svf_emac(int32_t *t, uint32_t m, int32_t *st,
 *                   const struct flt_svf *k, int type)
 * d0 = s1, d1 = s2, d2 = x, d3 = hp, d4 = bp, d5-d7 temporaries,
 * a0 = t, a1 = ax, a2 = a1, a3 = a2, a4 = g4, a5 = ob;
 * (sp) = frames left, 4(sp) = caller's MACSR.  One loop per type.
 */
        .set    S_LOC,  8
        .set    S_FRM,  S_LOC + 40              /* + d2-d7/a2-a5 */
        .set    S_T,    S_FRM + 4
        .set    S_M,    S_FRM + 8
        .set    S_ST,   S_FRM + 12
        .set    S_K,    S_FRM + 16
        .set    S_TY,   S_FRM + 20

        .macro  SVF     type
1:      move.l  (%a0),%d2
        lsl.l   #2,%d2                          /* x */
        mac.l   %d2,%a1,%acc0
        mac.l   %d0,%a2,%acc0
        mac.l   %d1,%a3,%acc0
        movclr.l %acc0,%d3
        lsl.l   #2,%d3                          /* hp */
        mac.l   %d3,%a4,%acc0
        movclr.l %acc0,%d5
        lsl.l   #2,%d5
        addq.l  #2,%d5                          /* w (+ 2: the floor's mean bias) */
        move.l  %d5,%d4
        add.l   %d0,%d4                         /* bp = w + s1 */
        move.l  %d4,%d0
        add.l   %d5,%d0                         /* s1 = w + bp */
        mac.l   %d4,%a4,%acc0                   /* bp g4 */
        .if \type == 4                          /* scream: s1 clipped, L = 2^26 */
        cmp.l   #(1 << 26),%d0
        bge.s   3f
        cmp.l   #-(1 << 26),%d0
        ble.s   4f
        move.l  %d0,%d7
        lsl.l   #5,%d7
        move.l  %d7,%acc1
        mac.l   %d7,%d7,%acc2
        move.l  #-715827883,%d6
        mac.l   %d7,%d6,%acc3
        movclr.l %acc2,%d5
        movclr.l %acc3,%d6
        mac.l   %d5,%d6,%acc1
        movclr.l %acc1,%d0
        asr.l   #5,%d0
        bra.s   5f
3:      move.l  #((2 << 26) / 3),%d0
        bra.s   5f
4:      move.l  #-((2 << 26) / 3),%d0
5:
        .endif
        movclr.l %acc0,%d5
        lsl.l   #2,%d5
        addq.l  #2,%d5                          /* w */
        move.l  %d5,%d6
        add.l   %d1,%d6                         /* lp = w + s2 */
        move.l  %d6,%d1
        add.l   %d5,%d1                         /* s2 = w + lp */
        .if \type == 2                          /* hpf */
        asr.l   #4,%d3
        move.l  %d3,(%a0)
        .elseif \type == 1                      /* bpf: k bp */
        mac.l   %d4,%a5,%acc0
        movclr.l %acc0,%d6
        move.l  %d6,(%a0)
        .elseif \type == 3                      /* peak: x + 3k bp */
        mac.l   %d4,%a5,%acc0
        asr.l   #4,%d2
        movclr.l %acc0,%d6
        add.l   %d2,%d6
        move.l  %d6,(%a0)
        .else                                   /* lpf, scream */
        asr.l   #4,%d6
        move.l  %d6,(%a0)
        .endif
        addq.l  #8,%a0
        subq.l  #1,(%sp)
        bne.w   1b
        bra.w   8f
        .endm

        .global flt_svf_emac
        .type   flt_svf_emac, @function             /* (the profiler and the tools: a function) */
flt_svf_emac:
        lea     -S_FRM(%sp),%sp
        movem.l %d2-%d7/%a2-%a5,S_LOC(%sp)
        move.l  %macsr,%d0
        move.l  %d0,4(%sp)
        move.l  #0x20,%macsr
        move.l  S_M(%sp),%d0
        beq.w   9f
        move.l  %d0,(%sp)
        move.l  S_ST(%sp),%a1
        movem.l (%a1),%d0-%d1
        move.l  S_K(%sp),%a5
        move.l  (%a5),%a1                       /* ax */
        move.l  4(%a5),%a2                      /* a1 */
        move.l  8(%a5),%a3                      /* a2 */
        move.l  12(%a5),%a4                     /* g4 */
        move.l  16(%a5),%a5                     /* ob */
        move.l  S_T(%sp),%a0
        move.l  #0,%acc0
        move.l  #0,%acc1
        move.l  #0,%acc2
        move.l  #0,%acc3
        move.l  S_TY(%sp),%d2
        beq.w   10f
        subq.l  #1,%d2
        beq.w   11f
        subq.l  #1,%d2
        beq.w   12f
        subq.l  #1,%d2
        beq.w   13f
        SVF     4
10:     SVF     0
11:     SVF     1
12:     SVF     2
13:     SVF     3
8:      move.l  S_ST(%sp),%a1
        movem.l %d0-%d1,(%a1)
9:      move.l  4(%sp),%d0
        move.l  %d0,%macsr
        movem.l S_LOC(%sp),%d2-%d7/%a2-%a5
        lea     S_FRM(%sp),%sp
        rts

/* uint32_t flt_emac_probe(void): 0.5 x 0.5 in fractional mode, read back
 * (0x20000000 if the product is a Q31 x Q31 one, as fltemac.h assumes) */
        .global flt_emac_probe
        .type   flt_emac_probe, @function             /* (the profiler and the tools: a function) */
flt_emac_probe:
        move.l  %macsr,%d1
        move.l  #0x20,%macsr
        move.l  #0,%acc0
        move.l  #0x40000000,%d0
        mac.l   %d0,%d0,%acc0
        movclr.l %acc0,%d0
        move.l  %d1,%macsr
        rts
