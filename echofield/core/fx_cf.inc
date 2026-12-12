/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: what fx_cf.S (integer) and fx_emac.S (EMAC) share:
 * the offsets of core/fxk.h's structures and the integer macros.
 */
        .set    FK_L,     0
        .set    FK_R,     4
        .set    FK_M,     8
        .set    FK_GG,    12
        .set    FK_DGG,   16
        .set    FK_DCX0,  20
        .set    FK_DCX1,  24
        .set    FK_DCY0,  28
        .set    FK_DCY1,  32
        .set    FK_TB,    36
        .set    FK_TW,    40
        .set    FK_RP,    44
        .set    FK_AGV,   48
        .set    FK_SAT12, 52
        .set    FK_SATN,  56
        .set    FK_TONEA, 60
        .set    FK_MIXW,  64
        .set    FK_LPZ0,  68
        .set    FK_LPZ1,  72
        .set    FK_HISS,  76
        .set    FK_HZ0,   80
        .set    FK_HZ1,   84
        .set    FK_HRNG,  88
        .set    FK_T,     92
        .set    FK_LR,    96
        .set    FK_SEND,  100
        .set    FK_DRV12, 104
        .set    FK_DRVN,  108
        .set    FK_DRY,   112
        .set    FK_WIDTH, 116
        .set    FK_MASTER, 120

        .set    FP_LR,    0
        .set    FP_N,     4
        .set    FP_AGC,   8
        .set    FP_AGT,   12
        .set    FP_SUMSQ, 16
        .set    FP_DX0,   20
        .set    FP_DX1,   24
        .set    FP_DY0,   28
        .set    FP_DY1,   32
        .set    FP_LIM,   36
        .set    FP_PK,    40
        .set    FP_LIMG,  44
        .set    FP_GAIN,  48

        .set    TMASK8,   0x1ff8                /* FXK_TAPE_MASK8 (1024 frames) */

/* x = clamp(x, -k, k) */
        .macro  CLAMP   x, k
        cmp.l   #\k,\x
        ble.s   91f
        move.l  #\k,\x
        bra.s   92f
91:     cmp.l   #-\k,\x
        bge.s   92f
        move.l  #-\k,\x
92:
        .endm

/* x = fxk_tanh(x); t a temporary; c4855: where 4855 is (a long) */
        .macro  TANH    x, t, c4855
        cmp.l   #49152,\x
        blt.s   93f
        move.l  #32768,\x
        bra.s   95f
93:     cmp.l   #-49152,\x
        bgt.s   94f
        move.l  #-32768,\x
        bra.s   95f
94:     move.l  \x,\t
        asr.l   #1,\t
        muls.w  \t,\t                           /* (x/2)^2: |x/2| < 24576 */
        asr.l   #8,\t
        asr.l   #5,\t                           /* x2 */
        muls.l  \c4855,\t
        asr.l   %d7,\t
        muls.l  \x,\t
        asr.l   %d7,\t
        sub.l   \t,\x
95:
        .endm

/* x = fxk_mq15(x, g) for any x, g 0..32768 in a data register; t a temporary */
        .macro  MQ15    x, g, t
        move.l  \x,\t
        asr.l   %d7,\t
        muls.l  \g,\t
        and.l   #0x7fff,\x
        mulu.w  \g,\x
        lsr.l   %d7,\x
        add.l   \t,\x
        .endm

