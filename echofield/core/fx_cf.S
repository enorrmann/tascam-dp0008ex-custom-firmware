/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the effects chain's per-sample loops and ef_post's,
 * MCF5249, in SRAM0.  core/fxk.h holds their C models (bit for bit the
 * same words: tools/bench/fx_check.sh) and the structures they read.
 * GCC kept most of these loops' values on the stack; here they stay in
 * registers, the products are 16 x 16 (muls.w / mulu.w) where the values
 * fit, and the constants that do not fit a register are on the stack.
 *
 * Each function: void f(struct fxk *p) (ef_fxk_post: struct fxkp *).
 * Saves d2-d7 / a2-a6.  d7 = 15 in every loop (the Q15 shift).
 */
#include "efrate.h"
        .section .sram.text,"ax"

        .include "fx_cf.inc"

/* ---- ef_fxk_in -------------------------------------------------------
 * d0 d3 temporaries, d2 gain, d4 d5 DC outputs (Q23), d6 tape write
 * offset, d7 15; a0 L, a1 R, a2 tape line, a3 gain step, a4 a5 DC
 * inputs, a6 the end of L; (sp) = p. */
        .macro  CHIN    src, x1, y
        move.l  \src,%d0
        move.l  %d0,%d3
        asr.l   %d7,%d3
        muls.w  %d2,%d3                         /* (x >> 15) g: |x| < 2^30, g <= 16384 */
        and.l   #0x7fff,%d0
        mulu.w  %d2,%d0
        lsr.l   %d7,%d0
        add.l   %d3,%d0
        add.l   %d0,%d0
        CLAMP   %d0, 131071
        move.l  %d0,%d3                         /* y = ((x - x1) << 8) + y - mq16(y, FXK_DC_IN) */
        sub.l   \x1,%d3
        asl.l   #8,%d3
        move.l  %d0,\x1
        add.l   \y,%d3
        move.l  \y,%d0
        swap    %d0
        muls.w  #FXK_DC_IN,%d0
        sub.l   %d0,%d3
        move.l  \y,%d0
        mulu.w  #FXK_DC_IN,%d0
        clr.w   %d0
        swap    %d0
        sub.l   %d0,%d3
        move.l  %d3,\y
        asr.l   #8,%d3
        .endm

        .section .sram.text.ef_fxk_in,"ax"          /* (k2.1) a section each: --gc-sections drops the unused */
        .global ef_fxk_in
        .type   ef_fxk_in, @function
ef_fxk_in:
        lea     -48(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,4(%sp)
        move.l  52(%sp),%a0
        move.l  %a0,(%sp)
        move.l  FK_TB(%a0),%a2
        move.l  FK_TW(%a0),%d6
        move.l  FK_GG(%a0),%d2
        move.l  FK_DGG(%a0),%a3
        move.l  FK_DCX0(%a0),%a4
        move.l  FK_DCX1(%a0),%a5
        move.l  FK_DCY0(%a0),%d4
        move.l  FK_DCY1(%a0),%d5
        move.l  FK_M(%a0),%d0
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
        lea     (%a0,%d0.l*4),%a6
        moveq   #15,%d7
1:      CHIN    (%a0), %a4, %d4
        move.l  %d3,(%a0)+
        move.l  %d3,(%a2,%d6.l)
        CHIN    (%a1), %a5, %d5
        move.l  %d3,(%a1)+
        move.l  %d3,4(%a2,%d6.l)
        add.l   %a3,%d2
        addq.l  #8,%d6
        and.l   #TMASK8,%d6
        cmpa.l  %a6,%a0
        bne.w   1b
        move.l  (%sp),%a0
        move.l  %d2,FK_GG(%a0)
        move.l  %d6,FK_TW(%a0)
        move.l  %a4,FK_DCX0(%a0)
        move.l  %a5,FK_DCX1(%a0)
        move.l  %d4,FK_DCY0(%a0)
        move.l  %d5,FK_DCY1(%a0)
        movem.l 4(%sp),%d2-%d7/%a2-%a6
        lea     48(%sp),%sp
        rts
        .size   ef_fxk_in, . - ef_fxk_in

/* ---- ef_fxk_tape -----------------------------------------------------
 * d0 d2 the two frames' offsets, d1 fraction, d3-d5 temporaries, d6 wear
 * gain (0: none), d7 15; a0 L, a1 R, a2 tape line, a3 wear gains (or 0),
 * a4 end of L, a5 read positions, a6 left tone state.
 * Stack: 0 p, 4 sat12, 8 satn14, 12 tone_a, 16 mixw, 20 right tone
 * state, 24 4855. */
        .set    TP_LOC,   28

        .macro  TAPECH  off, dst, lpz
        move.l  \off(%a2,%d0.l),%d3
        move.l  \off(%a2,%d2.l),%d4
        sub.l   %d3,%d4
        muls.l  %d1,%d4
        asr.l   #8,%d4
        add.l   %d3,%d4                         /* tl */
        CLAMP   %d4, 65536
        muls.l  4(%sp),%d4
        asr.l   #8,%d4
        asr.l   #4,%d4
        TANH    %d4, %d3, 24(%sp)
        muls.l  8(%sp),%d4
        moveq   #14,%d3
        asr.l   %d3,%d4
        sub.l   \lpz,%d4                        /* tone: lpz += mq15(tl - lpz, a) */
        move.l  12(%sp),%d5
        MQ15    %d4, %d5, %d3
        add.l   %d4,\lpz
        move.l  \lpz,%d4
        tst.l   %d6
        beq.s   96f
        MQ15    %d4, %d6, %d3                   /* wear */
96:     move.l  (\dst),%d3                      /* x += mq15(tl - x, mixw) */
        sub.l   %d3,%d4
        move.l  %d4,%d5
        asr.l   %d7,%d5
        muls.l  16(%sp),%d5
        and.l   #0x7fff,%d4
        mulu.w  18(%sp),%d4
        lsr.l   %d7,%d4
        add.l   %d5,%d4
        add.l   %d3,%d4
        move.l  %d4,(\dst)+
        .endm

        .section .sram.text.ef_fxk_tape,"ax"          /* (k2.1) a section each: --gc-sections drops the unused */
        .global ef_fxk_tape
        .type   ef_fxk_tape, @function
ef_fxk_tape:
        lea     -(TP_LOC + 44)(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,TP_LOC(%sp)
        move.l  TP_LOC + 48(%sp),%a0
        move.l  %a0,(%sp)
        move.l  FK_SAT12(%a0),4(%sp)
        move.l  FK_SATN(%a0),8(%sp)
        move.l  FK_TONEA(%a0),12(%sp)
        move.l  FK_MIXW(%a0),16(%sp)
        move.l  FK_LPZ1(%a0),20(%sp)
        move.l  #4855,%d0
        move.l  %d0,24(%sp)
        move.l  FK_LPZ0(%a0),%a6
        move.l  FK_TB(%a0),%a2
        move.l  FK_AGV(%a0),%a3
        move.l  FK_RP(%a0),%a5
        move.l  FK_M(%a0),%d0
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
        lea     (%a0,%d0.l*4),%a4
        moveq   #15,%d7
        moveq   #0,%d6
1:      move.l  %a3,%d0
        beq.s   2f
        move.l  (%a3)+,%d6
2:      move.l  (%a5)+,%d0                      /* rp */
        moveq   #0,%d1
        move.b  %d0,%d1                         /* fraction */
        lsr.l   #5,%d0
        and.l   #TMASK8,%d0
        move.l  %d0,%d2
        addq.l  #8,%d2
        and.l   #TMASK8,%d2
        TAPECH  0, %a0, %a6
        TAPECH  4, %a1, 20(%sp)
        cmpa.l  %a4,%a0
        bne.w   1b
        move.l  (%sp),%a0
        move.l  %a6,FK_LPZ0(%a0)
        move.l  20(%sp),FK_LPZ1(%a0)
        movem.l TP_LOC(%sp),%d2-%d7/%a2-%a6
        lea     TP_LOC + 44(%sp),%sp
        rts
        .size   ef_fxk_tape, . - ef_fxk_tape

/* ---- ef_fxk_hiss -----------------------------------------------------
 * d0 temporary, d1 FXK_HISS_A, d2 d3 the one-poles, d4 noise, d5 LCG factor,
 * d6 level, d7 15; a0 L, a1 R, a4 end of L. */
        .macro  HISSCH  hz, dst
        muls.l  %d5,%d4
        add.l   #1013904223,%d4
        move.l  %d4,%d0
        swap    %d0
        ext.l   %d0
        sub.l   \hz,%d0
        muls.l  %d1,%d0
        asr.l   %d7,%d0
        add.l   %d0,\hz
        move.l  \hz,%d0
        muls.l  %d6,%d0
        asr.l   %d7,%d0
        add.l   %d0,(\dst)+
        .endm

        .section .sram.text.ef_fxk_hiss,"ax"          /* (k2.1) a section each: --gc-sections drops the unused */
        .global ef_fxk_hiss
        .type   ef_fxk_hiss, @function
ef_fxk_hiss:
        lea     -48(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,4(%sp)
        move.l  52(%sp),%a0
        move.l  %a0,(%sp)
        move.l  FK_HZ0(%a0),%d2
        move.l  FK_HZ1(%a0),%d3
        move.l  FK_HRNG(%a0),%d4
        move.l  FK_HISS(%a0),%d6
        move.l  #1664525,%d5
        move.l  #FXK_HISS_A,%d1
        move.l  FK_M(%a0),%d0
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
        lea     (%a0,%d0.l*4),%a4
        moveq   #15,%d7
1:      HISSCH  %d2, %a0
        HISSCH  %d3, %a1
        cmpa.l  %a4,%a0
        bne.s   1b
        move.l  (%sp),%a0
        move.l  %d2,FK_HZ0(%a0)
        move.l  %d3,FK_HZ1(%a0)
        move.l  %d4,FK_HRNG(%a0)
        movem.l 4(%sp),%d2-%d7/%a2-%a6
        lea     48(%sp),%sp
        rts
        .size   ef_fxk_hiss, . - ef_fxk_hiss

/* ---- ef_fxk_t: t = clamp(bus, +-49152) * 256, L R interleaved ---- */
        .section .sram.text.ef_fxk_t,"ax"          /* (k2.1) a section each: --gc-sections drops the unused */
        .global ef_fxk_t
        .type   ef_fxk_t, @function
ef_fxk_t:
        move.l  4(%sp),%a0
        move.l  %a2,-(%sp)
        move.l  FK_T(%a0),%a2
        move.l  FK_M(%a0),%d1
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
1:      move.l  (%a0)+,%d0
        CLAMP   %d0, 49152
        asl.l   #8,%d0
        move.l  %d0,(%a2)+
        move.l  (%a1)+,%d0
        CLAMP   %d0, 49152
        asl.l   #8,%d0
        move.l  %d0,(%a2)+
        subq.l  #1,%d1
        bne.s   1b
        move.l  (%sp)+,%a2
        rts
        .size   ef_fxk_t, . - ef_fxk_t

/* ---- ef_fxk_out ------------------------------------------------------
 * d0 d1 d6 temporaries, d2 drive12, d3 drive norm, d4 master, d5 dry,
 * d7 15; a0 t, a1 lr, a2 send, a3 left, a4 end of t.
 * Stack: 0 width, 4 4855. */
        .set    OU_LOC,   8

        .macro  DRVCH
        move.l  (%a0)+,%d0
        asr.l   #6,%d0
        CLAMP   %d0, 65536
        muls.l  %d2,%d0                         /* |x| 65536 x drive12 28672 < 2^31 */
        asr.l   #8,%d0
        asr.l   #4,%d0
        TANH    %d0, %d1, 4(%sp)
        muls.l  %d3,%d0                         /* 32768 x 32768 */
        asr.l   %d7,%d0
        CLAMP   %d0, 65535
        move.l  %d0,%d1                         /* send */
        muls.l  %d4,%d1
        asr.l   %d7,%d1
        CLAMP   %d1, 32767
        asl.l   #8,%d1
        move.l  %d1,(%a2)+
        muls.l  %d5,%d0                         /* dry: 65535 x 32768 */
        asr.l   %d7,%d0
        .endm

        .section .sram.text.ef_fxk_out,"ax"          /* (k2.1) a section each: --gc-sections drops the unused */
        .global ef_fxk_out
        .type   ef_fxk_out, @function
ef_fxk_out:
        lea     -(OU_LOC + 44)(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,OU_LOC(%sp)
        move.l  OU_LOC + 48(%sp),%a0
        move.l  FK_WIDTH(%a0),(%sp)
        move.l  #4855,%d0
        move.l  %d0,4(%sp)
        move.l  FK_DRV12(%a0),%d2
        move.l  FK_DRVN(%a0),%d3
        move.l  FK_MASTER(%a0),%d4
        move.l  FK_DRY(%a0),%d5
        move.l  FK_LR(%a0),%a1
        move.l  FK_SEND(%a0),%a2
        move.l  FK_M(%a0),%d0
        lsl.l   #3,%d0
        move.l  FK_T(%a0),%a0
        lea     (%a0,%d0.l),%a4
        moveq   #15,%d7
1:      DRVCH
        move.l  %d0,%a3                         /* l */
        DRVCH                                   /* d0 = r */
        move.l  %a3,%d1                         /* sd = mq15((l - r) >> 1, width) << 1 */
        sub.l   %d0,%d1
        asr.l   #1,%d1
        muls.l  (%sp),%d1
        asr.l   %d7,%d1
        add.l   %d1,%d1
        add.l   %a3,%d0                         /* m = (l + r) >> 1 */
        asr.l   #1,%d0
        move.l  %d0,%d6
        add.l   %d1,%d6                         /* m + sd */
        sub.l   %d1,%d0                         /* m - sd */
        MQ15    %d6, %d4, %d1
        moveq   #9,%d1
        asl.l   %d1,%d6
        move.l  %d6,(%a1)+
        MQ15    %d0, %d4, %d6
        moveq   #9,%d1
        asl.l   %d1,%d0
        move.l  %d0,(%a1)+
        cmpa.l  %a4,%a0
        bne.w   1b
        movem.l OU_LOC(%sp),%d2-%d7/%a2-%a6
        lea     OU_LOC + 44(%sp),%sp
        rts
        .size   ef_fxk_out, . - ef_fxk_out

/* ---- ef_fxk_post -----------------------------------------------------
 * d0 d1 left / right, d2 agc, d3-d5 temporaries, d6 limiter gain, d7 15;
 * a0 lr, a1 temporary, a3 a5 DC outputs (Q23), a4 end of lr, a6 peak.
 * Stack: 0 p, 4 agt, 8 sumsq, 12 dx0, 16 dx1, 20 gain, 24 limiting,
 * 28 4855. */
        .set    PO_LOC,   32

        .macro  PDC     x, x1, y
        move.l  \x,%d3
        sub.l   \x1,%d3
        asl.l   #8,%d3
        move.l  \x,\x1
        add.l   \y,%d3
        move.l  \y,%d4
        swap    %d4
        muls.w  #FXK_DC_OUT,%d4
        sub.l   %d4,%d3
        move.l  \y,%d4
        mulu.w  #FXK_DC_OUT,%d4
        clr.w   %d4
        swap    %d4
        sub.l   %d4,%d3
        move.l  %d3,\y
        asr.l   #8,%d3
        move.l  %d3,\x
        .endm

/* lim applied (d3 = lim >> 9), soft clip, clamp, peak, level, out */
        .macro  POUT    x
        MQ15    \x, %d3, %d4
        move.l  \x,%d4
        bge.s   81f
        neg.l   %d4
81:     cmp.l   #29491,%d4
        ble.s   83f
        sub.l   #29491,%d4                      /* k = 29491 + tanh(min((|x| - 29491) 10, 49152)) 3277 >> 15 */
        move.l  %d4,%d5
        asl.l   #2,%d5
        add.l   %d4,%d5
        add.l   %d5,%d5
        cmp.l   #49152,%d5
        ble.s   82f
        move.l  #49152,%d5
82:     TANH    %d5, %d4, 28(%sp)
        mulu.w  #3277,%d5
        lsr.l   %d7,%d5
        add.l   #29491,%d5
        tst.l   \x
        bgt.s   84f
        neg.l   %d5
84:     move.l  %d5,\x
83:     CLAMP   \x, 32767
        move.l  \x,%d4
        bge.s   85f
        neg.l   %d4
85:     cmpa.l  %d4,%a6
        bge.s   86f
        move.l  %d4,%a6
86:     muls.l  20(%sp),\x
        asr.l   %d7,\x
        asl.l   #8,\x
        move.l  \x,(%a0)+
        .endm

        .section .sram.text.ef_fxk_post,"ax"          /* (k2.1) a section each: --gc-sections drops the unused */
        .global ef_fxk_post
        .type   ef_fxk_post, @function
ef_fxk_post:
        lea     -(PO_LOC + 44)(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,PO_LOC(%sp)
        move.l  PO_LOC + 48(%sp),%a0
        move.l  %a0,(%sp)
        move.l  FP_AGT(%a0),4(%sp)
        clr.l   8(%sp)
        move.l  FP_DX0(%a0),12(%sp)
        move.l  FP_DX1(%a0),16(%sp)
        move.l  FP_GAIN(%a0),20(%sp)
        move.l  FP_LIMG(%a0),24(%sp)
        move.l  #4855,%d0
        move.l  %d0,28(%sp)
        move.l  FP_AGC(%a0),%d2
        move.l  FP_DY0(%a0),%a3
        move.l  FP_DY1(%a0),%a5
        move.l  FP_LIM(%a0),%d6
        move.l  FP_PK(%a0),%a6
        move.l  FP_N(%a0),%d0
        lsl.l   #3,%d0
        move.l  FP_LR(%a0),%a0
        lea     (%a0,%d0.l),%a4
        moveq   #15,%d7
1:      move.l  4(%sp),%d3                      /* agc += (agt - agc) >> FXK_AGC_SH */
        sub.l   %d2,%d3
        asr.l   #FXK_AGC_SH,%d3
        add.l   %d3,%d2
        move.l  (%a0),%d0
        add.l   #128,%d0
        asr.l   #8,%d0
        move.l  4(%a0),%d1
        add.l   #128,%d1
        asr.l   #8,%d1
        move.l  %d0,%d3                         /* the measure: (a^2 + b^2) >> 4 */
        asr.l   #3,%d3
        CLAMP   %d3, 8191
        muls.w  %d3,%d3
        move.l  %d3,%a1
        move.l  %d1,%d3
        asr.l   #3,%d3
        CLAMP   %d3, 8191
        muls.w  %d3,%d3
        add.l   %a1,%d3
        lsr.l   #4,%d3
        add.l   %d3,8(%sp)
        move.l  %d2,%d3                         /* the gain: (x agc >> 8) >> 12 */
        asr.l   #8,%d3
        CLAMP   %d0, 65535
        muls.l  %d3,%d0
        asr.l   #8,%d0
        asr.l   #4,%d0
        CLAMP   %d1, 65535
        muls.l  %d3,%d1
        asr.l   #8,%d1
        asr.l   #4,%d1
        PDC     %d0, 12(%sp), %a3
        PDC     %d1, 16(%sp), %a5
        move.l  %d0,%d4                         /* limiter: pk = max |x| */
        bge.s   2f
        neg.l   %d4
2:      move.l  %d1,%d5
        bge.s   3f
        neg.l   %d5
3:      cmp.l   %d5,%d4
        bge.s   4f
        move.l  %d5,%d4
4:      cmp.l   #29164,%d4
        ble.s   5f
        move.l  #(29164 << 15),%d5
        divu.l  %d4,%d5
        moveq   #9,%d3
        lsl.l   %d3,%d5
        bra.s   6f
5:      move.l  #(1 << 24),%d5
6:      cmp.l   %d6,%d5
        bge.s   7f
        move.l  %d5,%d6
        bra.s   8f
7:      move.l  #(1 << 24),%d5                  /* lim += ((1 << 24) - lim) FXK_LIM_REL >> 16 */
        sub.l   %d6,%d5
        move.l  %d5,%d3
        asl.l   #2,%d3
        add.l   %d5,%d3
#if FXK_LIM_X4
        asl.l   #2,%d3                          /* x 20 */
#else
        add.l   %d3,%d3                         /* x 10 */
#endif
        clr.w   %d3
        swap    %d3
        add.l   %d3,%d6
8:      cmp.l   #((1 << 24) - (1 << 14)),%d6
        bge.s   9f
        moveq   #1,%d3
        move.l  %d3,24(%sp)
9:      move.l  %d6,%d3
        moveq   #9,%d4
        asr.l   %d4,%d3                         /* lim >> 9 */
        POUT    %d0
        POUT    %d1
        cmpa.l  %a4,%a0
        bne.w   1b
        move.l  (%sp),%a0
        move.l  %d2,FP_AGC(%a0)
        move.l  8(%sp),%d0
        add.l   %d0,FP_SUMSQ(%a0)
        move.l  12(%sp),FP_DX0(%a0)
        move.l  16(%sp),FP_DX1(%a0)
        move.l  %a3,FP_DY0(%a0)
        move.l  %a5,FP_DY1(%a0)
        move.l  %d6,FP_LIM(%a0)
        move.l  %a6,FP_PK(%a0)
        move.l  24(%sp),FP_LIMG(%a0)
        movem.l PO_LOC(%sp),%d2-%d7/%a2-%a6
        lea     PO_LOC + 44(%sp),%sp
        rts
        .size   ef_fxk_post, . - ef_fxk_post
