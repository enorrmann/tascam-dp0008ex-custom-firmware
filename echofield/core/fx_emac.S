/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the effects chain's per-sample loops and ef_post's
 * on the EMAC (MCF5249, SRAM0): the same words as fx_cf.S and their C
 * models (core/fxk.h), the products on the EMAC in signed fractional mode
 * (MACSR 0x20, no rounding, no saturation; dsplib/emac.inc).
 *
 * One product read back from an accumulator loaded with v (0 after
 * MOVCLR) is exactly v + floor(a b / 2^31) (dsplib/fltemac.h), so with the
 * operands scaled to make 2^31 the model's shift, each line is the model's:
 *   floor(x g / 2^15), g 0 .. 32768:   (2 x) x (g << 15)
 *   floor(x g / 2^12), g < 2^26:       (x << 14) x (g << 5)    (|x| <= 2^16)
 *   floor(y c / 2^16):                 y x (c << 15)
 *   v + floor(d g / 2^15):             ACC = v; += (2 d) x (g << 15)
 * Products that do not depend on each other go to different accumulators
 * (left / right) before any is read back, so the EMAC's latency is hidden.
 * The hiss's noise (an LCG: a product modulo 2^32) stays on muls.l, which
 * MACSR does not change (the interrupts' C code relies on that too).
 *
 * Checked under qemu with the EMAC model (tools/bench/fx_check.sh) and on
 * the unit at boot against the C models (ui/emac_sel.c), fx_cf.S being
 * the fallback.  Each function: void f(struct fxk *p) (ef_fxk_post_e:
 * struct fxkp *); saves d2-d7 / a2-a6 and the caller's MACSR; d7 = 15.
 * Branches over EM_ macros carry no size: the EMAC model's are long.
 */
        .include "emac.inc"
#include "efrate.h"
        .section .sram.text,"ax"

        .include "fx_cf.inc"

/* x = fxk_tanh(x) on the EMAC; t u temporaries, accumulator n, c4855:
 * where 4855 << 16 is.  (x >> 1)^2 >> 13 = (h << 9)^2 / 2^31;
 * (x2 4855) >> 15 = x2 (4855 << 16) / 2^31; (t x) >> 15 = (2 t)(x << 15) / 2^31 */
        .macro  TANHE   x, t, u, n, c4855
        cmp.l   #49152,\x
        blt     93f
        move.l  #32768,\x
        bra     95f
93:     cmp.l   #-49152,\x
        bgt     94f
        move.l  #-32768,\x
        bra     95f
94:     move.l  \x,\t
        asr.l   #1,\t
        asl.l   #8,\t
        add.l   \t,\t
        EM_MAC  \t, \t, \n
        move.l  \c4855,\u
        EM_MOVCLR \n, \t
        EM_MAC  \t, \u, \n
        move.l  \x,\u
        asl.l   %d7,\u
        EM_MOVCLR \n, \t
        add.l   \t,\t
        EM_MAC  \t, \u, \n
        EM_MOVCLR \n, \t
        sub.l   \t,\x
95:
        .endm

/* MACSR: the caller's into off(%sp), then fractional; ACC0-3 cleared */
        .macro  EMIN    off
        EM_RDMACSR %d0
        move.l  %d0,\off(%sp)
        EM_MACSRI 0x20
        EM_TOACCI 0, 0
        EM_TOACCI 0, 1
        EM_TOACCI 0, 2
        EM_TOACCI 0, 3
        .endm

        .macro  EMOUT   off
        move.l  \off(%sp),%d0
        EM_MACSR %d0
        .endm

/* ---- ef_fxk_in_e -----------------------------------------------------
 * d0 d1 left / right, d2 gain << 16, d3 temporary, d4 d5 DC outputs
 * (Q23), d6 tape write offset, d7 FXK_DC_IN << 15; a0 L, a1 R, a2 tape line,
 * a3 gain step << 16, a4 a5 DC inputs, a6 the end of L.
 * Stack: 0 p, 4 MACSR. */
        .macro  DCE     x, x1, y, n
        move.l  \x,%d3                          /* y = ((x - x1) << 8) + y - mq16(y, FXK_DC_IN) */
        sub.l   \x1,%d3
        asl.l   #8,%d3
        move.l  \x,\x1
        add.l   \y,%d3
        EM_MOVCLR \n, \x
        sub.l   \x,%d3
        move.l  %d3,\y
        asr.l   #8,%d3
        .endm

        .global ef_fxk_in_e
        .type   ef_fxk_in_e, @function
ef_fxk_in_e:
        lea     -52(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,8(%sp)
        move.l  56(%sp),%a0
        move.l  %a0,(%sp)
        EMIN    4
        move.l  (%sp),%a0
        move.l  FK_TB(%a0),%a2
        move.l  FK_TW(%a0),%d6
        move.l  FK_GG(%a0),%d2
        swap    %d2
        clr.w   %d2
        move.l  FK_DGG(%a0),%d0
        swap    %d0
        clr.w   %d0
        move.l  %d0,%a3
        move.l  FK_DCX0(%a0),%a4
        move.l  FK_DCX1(%a0),%a5
        move.l  FK_DCY0(%a0),%d4
        move.l  FK_DCY1(%a0),%d5
        move.l  FK_M(%a0),%d0
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
        lea     (%a0,%d0.l*4),%a6
        move.l  #(FXK_DC_IN << 15),%d7
1:      move.l  (%a0),%d0
        move.l  (%a1),%d1
        EM_MAC  %d0, %d2, 0                     /* mq15(x, g) */
        EM_MAC  %d1, %d2, 1
        EM_MAC  %d4, %d7, 2                     /* mq16(y, FXK_DC_IN) */
        EM_MAC  %d5, %d7, 3
        add.l   %a3,%d2
        EM_MOVCLR 0, %d0
        add.l   %d0,%d0
        CLAMP   %d0, 131071
        EM_MOVCLR 1, %d1
        add.l   %d1,%d1
        CLAMP   %d1, 131071
        DCE     %d0, %a4, %d4, 2
        move.l  %d3,(%a0)+
        move.l  %d3,(%a2,%d6.l)
        DCE     %d1, %a5, %d5, 3
        move.l  %d3,(%a1)+
        move.l  %d3,4(%a2,%d6.l)
        addq.l  #8,%d6
        and.l   #TMASK8,%d6
        cmpa.l  %a6,%a0
        bne     1b
        move.l  (%sp),%a0
        swap    %d2
        ext.l   %d2
        move.l  %d2,FK_GG(%a0)
        move.l  %d6,FK_TW(%a0)
        move.l  %a4,FK_DCX0(%a0)
        move.l  %a5,FK_DCX1(%a0)
        move.l  %d4,FK_DCY0(%a0)
        move.l  %d5,FK_DCY1(%a0)
        EMOUT   4
        movem.l 8(%sp),%d2-%d7/%a2-%a6
        lea     52(%sp),%sp
        rts
        .size   ef_fxk_in_e, . - ef_fxk_in_e

/* ---- ef_fxk_tape_e ---------------------------------------------------
 * Both channels together: d0 d1 left / right, d2 d3 their temporaries,
 * d4 constants, d5 the fraction << 23, d6 offsets, d7 15; a0 L, a1 R,
 * a2 tape line, a3 wear gains (or 0), a4 end of L, a5 read positions.
 * Stack: 0 p, 4 sat12 << 5, 8 satn14 << 16, 12 tone_a << 15,
 * 16 mixw << 15, 20 24 the tone states, 28 4855 << 16, 32 MACSR. */
        .set    TE_LOC,   36

        .global ef_fxk_tape_e
        .type   ef_fxk_tape_e, @function
ef_fxk_tape_e:
        lea     -(TE_LOC + 44)(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,TE_LOC(%sp)
        move.l  TE_LOC + 48(%sp),%a0
        move.l  %a0,(%sp)
        EMIN    32
        move.l  (%sp),%a0
        moveq   #15,%d7
        move.l  FK_SAT12(%a0),%d0
        asl.l   #5,%d0
        move.l  %d0,4(%sp)
        move.l  FK_SATN(%a0),%d0
        swap    %d0
        clr.w   %d0
        move.l  %d0,8(%sp)
        move.l  FK_TONEA(%a0),%d0
        asl.l   %d7,%d0
        move.l  %d0,12(%sp)
        move.l  FK_MIXW(%a0),%d0
        asl.l   %d7,%d0
        move.l  %d0,16(%sp)
        move.l  FK_LPZ0(%a0),20(%sp)
        move.l  FK_LPZ1(%a0),24(%sp)
        move.l  #(4855 << 16),%d0
        move.l  %d0,28(%sp)
        move.l  FK_TB(%a0),%a2
        move.l  FK_AGV(%a0),%a3
        move.l  FK_RP(%a0),%a5
        move.l  FK_M(%a0),%d0
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
        lea     (%a0,%d0.l*4),%a4
1:      move.l  (%a5)+,%d6                      /* rp */
        moveq   #0,%d5
        move.b  %d6,%d5
        swap    %d5
        lsl.l   #7,%d5                          /* fraction << 23 */
        lsr.l   #5,%d6
        and.l   #TMASK8,%d6
        move.l  (%a2,%d6.l),%d0                 /* a */
        move.l  4(%a2,%d6.l),%d1
        addq.l  #8,%d6
        and.l   #TMASK8,%d6
        move.l  (%a2,%d6.l),%d2                 /* b */
        move.l  4(%a2,%d6.l),%d3
        sub.l   %d0,%d2
        sub.l   %d1,%d3
        EM_TOACC %d0, 0                         /* tl = a + ((b - a) f >> 8) */
        EM_MAC  %d2, %d5, 0
        EM_TOACC %d1, 1
        EM_MAC  %d3, %d5, 1
        move.l  4(%sp),%d4
        EM_MOVCLR 0, %d0
        CLAMP   %d0, 65536
        EM_MOVCLR 1, %d1
        CLAMP   %d1, 65536
        asl.l   #8,%d0                          /* (tl sat12) >> 12 */
        asl.l   #6,%d0
        asl.l   #8,%d1
        asl.l   #6,%d1
        EM_MAC  %d0, %d4, 0
        EM_MAC  %d1, %d4, 1
        EM_MOVCLR 0, %d0
        EM_MOVCLR 1, %d1
        TANHE   %d0, %d2, %d4, 0, 28(%sp)
        TANHE   %d1, %d3, %d4, 1, 28(%sp)
        move.l  8(%sp),%d4                      /* (th satn14) >> 14 */
        add.l   %d0,%d0
        add.l   %d1,%d1
        EM_MAC  %d0, %d4, 0
        EM_MAC  %d1, %d4, 1
        move.l  20(%sp),%d2                     /* lpz += ((tl - lpz) tone_a) >> 15 */
        move.l  24(%sp),%d3
        move.l  12(%sp),%d4
        EM_MOVCLR 0, %d0
        sub.l   %d2,%d0
        add.l   %d0,%d0
        EM_TOACC %d2, 0
        EM_MAC  %d0, %d4, 0
        EM_MOVCLR 1, %d1
        sub.l   %d3,%d1
        add.l   %d1,%d1
        EM_TOACC %d3, 1
        EM_MAC  %d1, %d4, 1
        EM_MOVCLR 0, %d0
        move.l  %d0,20(%sp)
        EM_MOVCLR 1, %d1
        move.l  %d1,24(%sp)
        move.l  %a3,%d4
        beq     2f
        move.l  (%a3)+,%d4                      /* wear: mq15(tl, agv) */
        asl.l   %d7,%d4
        add.l   %d0,%d0
        add.l   %d1,%d1
        EM_MAC  %d0, %d4, 0
        EM_MAC  %d1, %d4, 1
        EM_MOVCLR 0, %d0
        EM_MOVCLR 1, %d1
2:      move.l  16(%sp),%d4                     /* x += mq15(tl - x, mixw) */
        move.l  (%a0),%d2
        move.l  (%a1),%d3
        sub.l   %d2,%d0
        add.l   %d0,%d0
        EM_TOACC %d2, 0
        EM_MAC  %d0, %d4, 0
        sub.l   %d3,%d1
        add.l   %d1,%d1
        EM_TOACC %d3, 1
        EM_MAC  %d1, %d4, 1
        EM_MOVCLR 0, %d0
        move.l  %d0,(%a0)+
        EM_MOVCLR 1, %d1
        move.l  %d1,(%a1)+
        cmpa.l  %a4,%a0
        bne     1b
        move.l  (%sp),%a0
        move.l  20(%sp),FK_LPZ0(%a0)
        move.l  24(%sp),FK_LPZ1(%a0)
        EMOUT   32
        movem.l TE_LOC(%sp),%d2-%d7/%a2-%a6
        lea     TE_LOC + 44(%sp),%sp
        rts
        .size   ef_fxk_tape_e, . - ef_fxk_tape_e

/* ---- ef_fxk_hiss_e ---------------------------------------------------
 * d0 d1 temporaries, d2 d3 the one-poles, d4 noise, d5 LCG factor,
 * d6 FXK_HISS_A << 15, d7 level << 15; a0 L, a1 R, a4 end of L.
 * Stack: 0 p, 4 MACSR. */
        .macro  HISSE   hz, dst
        muls.l  %d5,%d4                         /* the LCG (MACSR does not change muls) */
        add.l   #1013904223,%d4
        move.l  %d4,%d0
        swap    %d0
        ext.l   %d0
        sub.l   \hz,%d0                         /* hz += ((n - hz) FXK_HISS_A) >> 15 */
        add.l   %d0,%d0
        EM_TOACC \hz, 0
        EM_MAC  %d0, %d6, 0
        move.l  (\dst),%d1
        EM_TOACC %d1, 1
        EM_MOVCLR 0, \hz
        move.l  \hz,%d0                         /* x += (hz hiss) >> 15 */
        add.l   %d0,%d0
        EM_MAC  %d0, %d7, 1
        EM_MOVCLR 1, %d1
        move.l  %d1,(\dst)+
        .endm

        .global ef_fxk_hiss_e
        .type   ef_fxk_hiss_e, @function
ef_fxk_hiss_e:
        lea     -52(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,8(%sp)
        move.l  56(%sp),%a0
        move.l  %a0,(%sp)
        EMIN    4
        move.l  (%sp),%a0
        move.l  FK_HZ0(%a0),%d2
        move.l  FK_HZ1(%a0),%d3
        move.l  FK_HRNG(%a0),%d4
        move.l  FK_HISS(%a0),%d7
        moveq   #15,%d0
        asl.l   %d0,%d7
        move.l  #1664525,%d5
        move.l  #(FXK_HISS_A << 15),%d6
        move.l  FK_M(%a0),%d0
        move.l  FK_R(%a0),%a1
        move.l  FK_L(%a0),%a0
        lea     (%a0,%d0.l*4),%a4
1:      HISSE   %d2, %a0
        HISSE   %d3, %a1
        cmpa.l  %a4,%a0
        bne     1b
        move.l  (%sp),%a0
        move.l  %d2,FK_HZ0(%a0)
        move.l  %d3,FK_HZ1(%a0)
        move.l  %d4,FK_HRNG(%a0)
        EMOUT   4
        movem.l 8(%sp),%d2-%d7/%a2-%a6
        lea     52(%sp),%sp
        rts
        .size   ef_fxk_hiss_e, . - ef_fxk_hiss_e

/* ---- ef_fxk_out_e ----------------------------------------------------
 * d0 d1 d6 temporaries, d2 drive12 << 5, d3 drive norm << 15,
 * d4 master << 15, d5 dry << 15, d7 15; a0 t, a1 lr, a2 send, a3 left,
 * a4 end of t.  Stack: 0 width << 15, 4 4855 << 16, 8 MACSR. */
        .set    OE_LOC,   12

        .macro  DRVE
        move.l  (%a0)+,%d0
        asr.l   #6,%d0
        CLAMP   %d0, 65536
        asl.l   #8,%d0                          /* (x drive12) >> 12 */
        asl.l   #6,%d0
        EM_MAC  %d0, %d2, 0
        EM_MOVCLR 0, %d0
        TANHE   %d0, %d1, %d6, 0, 4(%sp)
        add.l   %d0,%d0                         /* mq15(, drive norm) */
        EM_MAC  %d0, %d3, 0
        EM_MOVCLR 0, %d0
        CLAMP   %d0, 65535
        add.l   %d0,%d0
        EM_MAC  %d0, %d4, 1                     /* send: mq15(x, master) */
        EM_MAC  %d0, %d5, 2                     /* dry: mq15(x, dry) */
        EM_MOVCLR 1, %d1
        CLAMP   %d1, 32767
        asl.l   #8,%d1
        move.l  %d1,(%a2)+
        EM_MOVCLR 2, %d0
        .endm

        .global ef_fxk_out_e
        .type   ef_fxk_out_e, @function
ef_fxk_out_e:
        lea     -(OE_LOC + 44)(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,OE_LOC(%sp)
        EMIN    8
        move.l  OE_LOC + 48(%sp),%a0
        moveq   #15,%d7
        move.l  FK_WIDTH(%a0),%d0
        asl.l   %d7,%d0
        move.l  %d0,(%sp)
        move.l  #(4855 << 16),%d0
        move.l  %d0,4(%sp)
        move.l  FK_DRV12(%a0),%d2
        asl.l   #5,%d2
        move.l  FK_DRVN(%a0),%d3
        asl.l   %d7,%d3
        move.l  FK_MASTER(%a0),%d4
        asl.l   %d7,%d4
        move.l  FK_DRY(%a0),%d5
        asl.l   %d7,%d5
        move.l  FK_LR(%a0),%a1
        move.l  FK_SEND(%a0),%a2
        move.l  FK_M(%a0),%d0
        lsl.l   #3,%d0
        move.l  FK_T(%a0),%a0
        lea     (%a0,%d0.l),%a4
1:      DRVE
        move.l  %d0,%a3                         /* l */
        DRVE                                    /* d0 = r */
        move.l  %a3,%d1                         /* sd = mq15((l - r) >> 1, width) << 1 */
        sub.l   %d0,%d1
        asr.l   #1,%d1
        add.l   %d1,%d1
        move.l  (%sp),%d6
        EM_MAC  %d1, %d6, 0
        add.l   %a3,%d0                         /* m = (l + r) >> 1 */
        asr.l   #1,%d0
        EM_MOVCLR 0, %d1
        add.l   %d1,%d1
        move.l  %d0,%d6
        add.l   %d1,%d6                         /* m + sd */
        sub.l   %d1,%d0                         /* m - sd */
        add.l   %d6,%d6
        add.l   %d0,%d0
        EM_MAC  %d6, %d4, 1
        EM_MAC  %d0, %d4, 2
        moveq   #9,%d1
        EM_MOVCLR 1, %d6
        asl.l   %d1,%d6
        move.l  %d6,(%a1)+
        EM_MOVCLR 2, %d0
        asl.l   %d1,%d0
        move.l  %d0,(%a1)+
        cmpa.l  %a4,%a0
        bne     1b
        EMOUT   8
        movem.l OE_LOC(%sp),%d2-%d7/%a2-%a6
        lea     OE_LOC + 44(%sp),%sp
        rts
        .size   ef_fxk_out_e, . - ef_fxk_out_e

/* ---- ef_fxk_post_e ---------------------------------------------------
 * d0 d1 left / right, d2 agc, d3-d5 temporaries, d6 limiter gain, d7 15;
 * a0 lr, a3 a5 DC outputs (Q23), a4 end of lr, a6 peak.
 * Stack: 0 p, 4 agt, 8 sumsq, 12 dx0, 16 dx1, 20 gain << 15,
 * 24 limiting, 28 4855, 32 47 << 15, 36 MACSR. */
        .set    PE_LOC,   40

        .macro  PDCE    x, x1, y, n
        move.l  \x,%d3
        sub.l   \x1,%d3
        asl.l   #8,%d3
        move.l  \x,\x1
        add.l   \y,%d3
        EM_MOVCLR \n, %d4
        sub.l   %d4,%d3
        move.l  %d3,\y
        asr.l   #8,%d3
        move.l  %d3,\x
        .endm

/* lim applied (d3 = (lim >> 9) << 15), soft clip, clamp, peak, level, out */
        .macro  POUTE   x, n
        add.l   \x,\x
        EM_MAC  \x, %d3, \n
        EM_MOVCLR \n, \x
        move.l  \x,%d4
        bge     81f
        neg.l   %d4
81:     cmp.l   #29491,%d4
        ble     83f
        sub.l   #29491,%d4                      /* k = 29491 + tanh(min((|x| - 29491) 10, 49152)) 3277 >> 15 */
        move.l  %d4,%d5
        asl.l   #2,%d5
        add.l   %d4,%d5
        add.l   %d5,%d5
        cmp.l   #49152,%d5
        ble     82f
        move.l  #49152,%d5
82:     TANH    %d5, %d4, 28(%sp)
        mulu.w  #3277,%d5
        lsr.l   %d7,%d5
        add.l   #29491,%d5
        tst.l   \x
        bgt     84f
        neg.l   %d5
84:     move.l  %d5,\x
83:     CLAMP   \x, 32767
        move.l  \x,%d4
        bge     85f
        neg.l   %d4
85:     cmpa.l  %d4,%a6
        bge     86f
        move.l  %d4,%a6
86:     add.l   \x,\x                           /* (x gain) >> 15 */
        move.l  20(%sp),%d4
        EM_MAC  \x, %d4, \n
        EM_MOVCLR \n, \x
        asl.l   #8,\x
        move.l  \x,(%a0)+
        .endm

        .global ef_fxk_post_e
        .type   ef_fxk_post_e, @function
ef_fxk_post_e:
        lea     -(PE_LOC + 44)(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,PE_LOC(%sp)
        EMIN    36
        move.l  PE_LOC + 48(%sp),%a0
        move.l  %a0,(%sp)
        moveq   #15,%d7
        move.l  FP_AGT(%a0),4(%sp)
        clr.l   8(%sp)
        move.l  FP_DX0(%a0),12(%sp)
        move.l  FP_DX1(%a0),16(%sp)
        move.l  FP_GAIN(%a0),%d0
        asl.l   %d7,%d0
        move.l  %d0,20(%sp)
        move.l  FP_LIMG(%a0),24(%sp)
        move.l  #4855,%d0
        move.l  %d0,28(%sp)
        move.l  #(FXK_DC_OUT << 15),%d0
        move.l  %d0,32(%sp)
        move.l  FP_AGC(%a0),%d2
        move.l  FP_DY0(%a0),%a3
        move.l  FP_DY1(%a0),%a5
        move.l  FP_LIM(%a0),%d6
        move.l  FP_PK(%a0),%a6
        move.l  FP_N(%a0),%d0
        lsl.l   #3,%d0
        move.l  FP_LR(%a0),%a0
        lea     (%a0,%d0.l),%a4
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
        move.l  %d0,%d3                         /* the measure: (a^2 + b^2) >> 4 = (a << 16)(a << 11) ... / 2^31 */
        asr.l   #3,%d3
        CLAMP   %d3, 8191
        move.l  %d3,%d5
        swap    %d5
        clr.w   %d5
        asl.l   #8,%d3
        asl.l   #3,%d3
        EM_MAC  %d5, %d3, 2
        move.l  %d1,%d3
        asr.l   #3,%d3
        CLAMP   %d3, 8191
        move.l  %d3,%d5
        swap    %d5
        clr.w   %d5
        asl.l   #8,%d3
        asl.l   #3,%d3
        EM_MAC  %d5, %d3, 2
        move.l  %d2,%d3                         /* the gain: (x agc >> 8) >> 12 = (x << 15)((agc >> 8) << 4) / 2^31 */
        asr.l   #8,%d3
        asl.l   #4,%d3
        CLAMP   %d0, 65535
        asl.l   %d7,%d0
        EM_MAC  %d0, %d3, 0
        CLAMP   %d1, 65535
        asl.l   %d7,%d1
        EM_MAC  %d1, %d3, 1
        move.l  32(%sp),%d5                     /* mq16(dy, 47) */
        EM_MAC  %a3, %d5, 3
        EM_MOVCLR 2, %d4
        add.l   %d4,8(%sp)
        EM_MAC  %a5, %d5, 2
        EM_MOVCLR 0, %d0
        EM_MOVCLR 1, %d1
        PDCE    %d0, 12(%sp), %a3, 3
        PDCE    %d1, 16(%sp), %a5, 2
        move.l  %d0,%d4                         /* limiter: pk = max |x| */
        bge     2f
        neg.l   %d4
2:      move.l  %d1,%d5
        bge     3f
        neg.l   %d5
3:      cmp.l   %d5,%d4
        bge     4f
        move.l  %d5,%d4
4:      cmp.l   #29164,%d4
        ble     5f
        move.l  #(29164 << 15),%d5
        divu.l  %d4,%d5
        moveq   #9,%d3
        lsl.l   %d3,%d5
        bra     6f
5:      move.l  #(1 << 24),%d5
6:      cmp.l   %d6,%d5
        bge     7f
        move.l  %d5,%d6
        bra     8f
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
        bge     9f
        moveq   #1,%d3
        move.l  %d3,24(%sp)
9:      move.l  %d6,%d3
        moveq   #9,%d4
        asr.l   %d4,%d3                         /* (lim >> 9) << 15 */
        asl.l   %d7,%d3
        POUTE   %d0, 0
        POUTE   %d1, 1
        cmpa.l  %a4,%a0
        bne     1b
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
        EMOUT   36
        movem.l PE_LOC(%sp),%d2-%d7/%a2-%a6
        lea     PE_LOC + 44(%sp),%sp
        rts
        .size   ef_fxk_post_e, . - ef_fxk_post_e
