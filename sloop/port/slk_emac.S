/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: port/slk.h's loops on the EMAC (MCF5249, SRAM0), signed fractional mode (MACSR 0x20, no
 * rounding, no saturation: drum_machine/kernel/dsplib/emac.inc).  One product read back from an accumulator loaded
 * with v is exactly v + floor(a b / 2^31) (PORTING.md rule 2), so each line is the model's (port/slk_c.c):
 *   sine:  s = s0 + ((s1 - s0) f >> 14)      ACC0 = s0;  += ((s1 - s0) << 16) x (f << 1)
 *   op:    y = s g >> 15                     ACC1:  (s << 16) x g
 *   vout:  y = x a >> 26                     ACC0:  x x (a << 5)
 * The interpolated s is read back before its product: the model floors it first.
 * Checked under qemu on the EMAC model (tools/emac/check.sh) and on the chip at boot (port/slk_check.c, slk_select),
 * with port/slk_c.c's integer forms as the fallback.
 *
 * Stack: 0 the saved registers (40 bytes), 40 the caller's MACSR; the argument at 52.
 */
        .include "emac.inc"
        .section .sram.text,"ax"

        .set    K_OUT,  0
        .set    K_IN,   4
        .set    K_SINE, 8
        .set    K_PH,   12
        .set    K_FREQ, 16
        .set    K_G,    20
        .set    K_DG,   24
        .set    K_Y0,   28
        .set    K_Y,    32
        .set    K_SH,   36
        .set    K_ADD,  40

        .set    V_OUT,  0
        .set    V_BUS,  4
        .set    V_DC,   8
        .set    V_A,    12
        .set    V_DA,   16

/* r = r << 16 (r in -32768 .. 32767) */
        .macro  SHL16   r
        swap    \r
        clr.w   \r
        .endm

        .macro  ENTER
        lea     -48(%sp),%sp
        movem.l %d2-%d7/%a2-%a5,(%sp)
        EM_RDMACSR %d0
        move.l  %d0,40(%sp)
        EM_MACSRI 0x20
        move.l  52(%sp),%a5
        .endm

        .macro  LEAVE
        move.l  40(%sp),%d0
        EM_MACSR %d0
        movem.l (%sp),%d2-%d7/%a2-%a5
        lea     48(%sp),%sp
        rts
        .endm

/* d5 = the phase: d6 = s (sine, Q15) from a2's table; d5, a3, a4 clobbered; shifts by d7 (14) when \sh14 is 1,
 * else by two immediates */
        .macro  SINE    reg14
        move.l  %d5,%d6
        .ifc    \reg14,1
        lsr.l   %d7,%d6
        .else
        lsr.l   #8,%d6
        lsr.l   #6,%d6
        .endif
        andi.l  #1023,%d6
        movea.w (0,%a2,%d6.l*2),%a3             /* s0 */
        movea.w (2,%a2,%d6.l*2),%a4             /* s1 */
        EM_TOACC %a3, 0
        andi.l  #0x3FFF,%d5
        add.l   %d5,%d5                         /* f << 1 */
        move.l  %a4,%d6
        sub.l   %a3,%d6
        SHL16   %d6                             /* (s1 - s0) << 16 */
        EM_MAC  %d6, %d5, 0
        .endm

/* void slk_op_e(slk_op_t *k): out[i] (+)= sin(phase + in[i]) g >> 15; slk_op0_e: without in.
 * a0 out, a1 in, a2 sine, d0 phase, d1 freq, d2 g, d3 dg, d4 count, d7 14.  Two loops: k->add 1 adds, 0 stores */
        .macro  OPLOOP  hasin, store
1:
        .ifc    \hasin,1
        move.l  (%a1)+,%d5
        add.l   %d0,%d5
        .else
        move.l  %d0,%d5
        .endif
        SINE    1
        add.l   %d3,%d2                         /* g += dg */
        add.l   %d1,%d0                         /* phase += freq */
        EM_MOVCLR 0, %d6                        /* s */
        SHL16   %d6
        EM_MAC  %d6, %d2, 1
        EM_MOVCLR 1, %d6
        .ifc    \store,1
        move.l  %d6,(%a0)+
        .else
        add.l   %d6,(%a0)+
        .endif
        subq.l  #1,%d4
        bne     1b
        .endm

        .macro  OPE     name, hasin
        .global \name
        .type   \name, @function
\name:
        ENTER
        move.l  K_OUT(%a5),%a0
        move.l  K_IN(%a5),%a1
        move.l  K_SINE(%a5),%a2
        move.l  K_PH(%a5),%d0
        move.l  K_FREQ(%a5),%d1
        move.l  K_G(%a5),%d2
        move.l  K_DG(%a5),%d3
        moveq   #32,%d4
        moveq   #14,%d7
        tst.l   K_ADD(%a5)
        beq     2f
        OPLOOP  \hasin, 0
        LEAVE
2:      OPLOOP  \hasin, 1
        LEAVE
        .size   \name, .-\name
        .endm

        OPE     slk_op_e, 1
        OPE     slk_op0_e, 0

/* void slk_fb_e(slk_op_t *k): the operator with feedback: s = (y0 + y) >> sh, y0 = y, y = sin(phase + s) g >> 15,
 * out[i] += y.  a0 out, a1 y0, a2 sine, d0 phase, d1 freq, d2 g, d3 dg, d4 count, d7 sh, a5 y (k on the stack) */
        .global slk_fb_e
        .type   slk_fb_e, @function
slk_fb_e:
        ENTER
        move.l  K_OUT(%a5),%a0
        move.l  K_Y0(%a5),%a1
        move.l  K_SINE(%a5),%a2
        move.l  K_PH(%a5),%d0
        move.l  K_FREQ(%a5),%d1
        move.l  K_G(%a5),%d2
        move.l  K_DG(%a5),%d3
        move.l  K_SH(%a5),%d7
        move.l  K_Y(%a5),%a5
        .macro  FBLOOP  store
1:      move.l  %a1,%d5
        add.l   %a5,%d5
        asr.l   %d7,%d5                         /* s */
        add.l   %d0,%d5
        SINE    0
        add.l   %d3,%d2
        add.l   %d1,%d0
        move.l  %a5,%a1                         /* y0 = y */
        EM_MOVCLR 0, %d6
        SHL16   %d6
        EM_MAC  %d6, %d2, 1
        EM_MOVCLR 1, %d6
        move.l  %d6,%a5                         /* y */
        .ifc    \store,1
        move.l  %d6,(%a0)+
        .else
        add.l   %d6,(%a0)+
        .endif
        subq.l  #1,%d4
        bne     1b
        .endm
        moveq   #32,%d4
        move.l  52(%sp),%a4
        tst.l   K_ADD(%a4)
        beq     2f
        FBLOOP  0
        bra     3f
2:      FBLOOP  1
3:
        move.l  52(%sp),%a0
        move.l  %a1,K_Y0(%a0)
        move.l  %a5,K_Y(%a0)
        LEAVE
        .size   slk_fb_e, .-slk_fb_e

/* void slk_vout_e(slk_vo_t *k): x = bus[i] - dc, dc += x >> 10, a += da, out[i] += x a >> 26.
 * a0 out, a1 bus, d0 dc, d1 a, d2 da, d4 count */
        .global slk_vout_e
        .type   slk_vout_e, @function
slk_vout_e:
        ENTER
        move.l  V_OUT(%a5),%a0
        move.l  V_BUS(%a5),%a1
        move.l  V_DC(%a5),%d0
        move.l  V_A(%a5),%d1
        move.l  V_DA(%a5),%d2
        moveq   #32,%d4
1:      move.l  (%a1)+,%d5
        sub.l   %d0,%d5                         /* x */
        move.l  %d5,%d6
        asr.l   #8,%d6
        asr.l   #2,%d6
        add.l   %d6,%d0                         /* dc += x >> 10 */
        add.l   %d2,%d1                         /* a += da */
        move.l  %d1,%d6
        asl.l   #5,%d6
        EM_MAC  %d5, %d6, 0
        EM_MOVCLR 0, %d6
        add.l   %d6,(%a0)+
        subq.l  #1,%d4
        bne     1b
        move.l  %d0,V_DC(%a5)
        LEAVE
        .size   slk_vout_e, .-slk_vout_e

/* void slk_smp_e(slk_smp_t *k): a SAMPLE voice (port/slk_c.c slk_smp_model).
 * d0 frac, d1 pos, d2 pred, d3 idx, d4 s2, d5 s3, d6 d7 a4 a5 temporaries, a0 out, a1 data, a2 IMA_STEP,
 * a3 IMA_IDX, a6 k.  The interpolation's product with muls.l: the model's is 32-bit and may wrap (at a one-shot's
 * end); the tone, the drive, the softclip and the level on the EMAC (ACC0 .. ACC2).
 * Stack: 0 the saved registers (44), 44 MACSR, 48 x = damp i, 52 the samples left; the argument at 64. */
        .set    S_OUT,  0
        .set    S_DATA, 4
        .set    S_STEPS, 8
        .set    S_IDXT, 12
        .set    S_TANH, 16
        .set    S_POS,  20
        .set    S_FRAC, 24
        .set    S_STEPQ, 28
        .set    S_PRED, 32
        .set    S_IDX,  36
        .set    S_S2,   40
        .set    S_S3,   44
        .set    S_LPZ,  48
        .set    S_ZN,   52
        .set    S_LE,   56
        .set    S_LS,   60
        .set    S_LOOP, 64
        .set    S_ZPRED, 68
        .set    S_ZIDX, 72
        .set    S_SH,   76
        .set    S_DRV,  80
        .set    S_LP,   84
        .set    S_AMP0, 88
        .set    S_DAMP, 92
        .set    S_N,    96
        .set    S_END,  100

        .global slk_smp_e
        .type   slk_smp_e, @function
slk_smp_e:
        lea     -60(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        EM_RDMACSR %d0
        move.l  %d0,44(%sp)
        EM_MACSRI 0x20
        move.l  64(%sp),%a6
        clr.l   48(%sp)
        move.l  S_N(%a6),%d0
        beq     9f
        move.l  %d0,52(%sp)
        move.l  S_OUT(%a6),%a0
        move.l  S_DATA(%a6),%a1
        move.l  S_STEPS(%a6),%a2
        move.l  S_IDXT(%a6),%a3
        move.l  S_FRAC(%a6),%d0
        move.l  S_POS(%a6),%d1
        move.l  S_PRED(%a6),%d2
        move.l  S_IDX(%a6),%d3
        move.l  S_S2(%a6),%d4
        move.l  S_S3(%a6),%d5
.Lsample:
        add.l   S_STEPQ(%a6),%d0                /* frac += stepq */
.Ldec:
        cmpi.l  #0x10000,%d0
        bcs     .Linterp
        subi.l  #0x10000,%d0
        move.l  %d5,%d4                         /* s2 = s3 */
        cmp.l   S_ZN(%a6),%d1
        bcc     .Lend                           /* pos >= n: a one-shot's end */
        /* the next ADPCM sample */
        move.l  %d1,%d6
        lsr.l   #1,%d6
        moveq   #0,%d7
        move.b  (0,%a1,%d6.l),%d7
        btst    #0,%d1
        beq     1f
        lsr.l   #4,%d7
1:      andi.l  #15,%d7                         /* code */
        move.l  %d3,%d6
        moveq   #88,%d6
        cmp.l   %d3,%d6
        bcs     2f                              /* idx > 88 (unsigned): 88 */
        move.l  %d3,%d6
2:      move.w  (0,%a2,%d6.l*2),%d6
        ext.l   %d6                             /* step */
        move.l  %d6,%a5
        btst    #2,%d7
        bne     3f
        suba.l  %a5,%a5                         /* vd = code & 4 ? step : 0 */
3:      lsr.l   #1,%d6
        btst    #1,%d7
        beq     4f
        adda.l  %d6,%a5                         /* + step >> 1 */
4:      lsr.l   #1,%d6
        btst    #0,%d7
        beq     5f
        adda.l  %d6,%a5                         /* + step >> 2 */
5:      lsr.l   #1,%d6
        adda.l  %d6,%a5                         /* + step >> 3 */
        move.l  %a5,%d6
        btst    #3,%d7
        beq     6f
        neg.l   %d6
6:      add.l   %d6,%d2                         /* pred, clamped */
        cmpi.l  #32767,%d2
        ble     7f
        move.l  #32767,%d2
7:      cmpi.l  #-32768,%d2
        bge     8f
        move.l  #-32768,%d2
8:      andi.l  #7,%d7
        move.b  (0,%a3,%d7.l),%d6
        extb.l  %d6
        add.l   %d6,%d3                         /* idx, clamped 0 .. 88 */
        bge     1f
        moveq   #0,%d3
1:      moveq   #88,%d6
        cmp.l   %d6,%d3
        ble     2f
        move.l  %d6,%d3
2:      addq.l  #1,%d1                          /* pos++, and the loop */
        tst.l   S_LOOP(%a6)
        beq     3f
        cmp.l   S_LE(%a6),%d1
        bls     3f
        move.l  S_LS(%a6),%d1
        move.l  S_ZPRED(%a6),%d2
        move.l  S_ZIDX(%a6),%d3
3:      move.l  %d2,%d5                         /* s3 */
        bra     .Ldec
.Lend:  moveq   #1,%d6
        move.l  %d6,S_END(%a6)
        moveq   #0,%d5
.Linterp:
        move.l  %d5,%d6                         /* s = s2 + ((s3 - s2) (frac >> 1) >> 15) */
        sub.l   %d4,%d6
        move.l  %d0,%d7
        lsr.l   #1,%d7
        muls.l  %d7,%d6
        asr.l   #8,%d6
        asr.l   #7,%d6
        add.l   %d4,%d6
        move.l  S_SH(%a6),%d7                   /* BITS */
        beq     1f
        asr.l   %d7,%d6
        asl.l   %d7,%d6
1:      tst.l   S_END(%a6)
        bne     .Lslow
        move.l  S_DRV(%a6),%d7                  /* DRIVE: softclip(s + ((s >> 2) drv >> 11)) */
        beq     2f
        EM_TOACC %d6, 0
        asr.l   #2,%d6
        SHL16   %d6
        asl.l   #4,%d7
        EM_MAC  %d6, %d7, 0
        EM_MOVCLR 0, %d6                        /* x */
        move.l  %d6,%a5
        move.l  %d6,%d7
        bpl     3f
        neg.l   %d7                             /* a = |x| */
3:      move.l  S_TANH(%a6),%a4
        move.l  %d7,%d6
        lsr.l   #8,%d6                          /* i */
        cmpi.l  #256,%d6
        blt     4f
        move.w  512(%a4),%d6
        ext.l   %d6
        bra     5f
4:      lea     (0,%a4,%d6.l*2),%a4
        andi.l  #255,%d7
        lsl.l   #7,%d7                          /* (a & 255) << 7 */
        move.w  (%a4)+,%d6
        ext.l   %d6
        EM_TOACC %d6, 0
        movea.w (%a4),%a4
        suba.l  %d6,%a4
        move.l  %a4,%d6
        SHL16   %d6                             /* (T[i + 1] - T[i]) << 16 */
        EM_MAC  %d6, %d7, 0
        EM_MOVCLR 0, %d6                        /* y */
5:      move.l  %a5,%d7
        bpl     2f
        neg.l   %d6
2:      move.l  S_LPZ(%a6),%d7                  /* lpz += (s - lpz) lp >> 15 */
        EM_TOACC %d7, 1
        sub.l   %d7,%d6
        asl.l   #8,%d6
        asl.l   #7,%d6
        move.l  S_LP(%a6),%d7
        add.l   %d7,%d7
        EM_MAC  %d6, %d7, 1
        EM_MOVCLR 1, %d6
        move.l  %d6,S_LPZ(%a6)
        move.l  48(%sp),%d7                     /* amp = amp0 + x / 32 (towards 0), x += damp */
        move.l  %d7,%a4
        adda.l  S_DAMP(%a6),%a4
        move.l  %a4,48(%sp)
        tst.l   %d7
        bpl     6f
        addi.l  #31,%d7
6:      asr.l   #5,%d7
        add.l   S_AMP0(%a6),%d7
        SHL16   %d6
        EM_MAC  %d6, %d7, 2                     /* lpz amp >> 15 */
        EM_MOVCLR 2, %d6
        move.l  #(24000 << 16),%d7
        EM_MAC  %d6, %d7, 2                     /* x VOICE_FS >> 15 */
        EM_MOVCLR 2, %d6
        add.l   %d6,%d6
        add.l   %d6,(%a0)+
        tst.l   S_END(%a6)
        bne     8f
        subq.l  #1,52(%sp)
        bne     .Lsample
8:      move.l  %d0,S_FRAC(%a6)
        move.l  %d1,S_POS(%a6)
        move.l  %d2,S_PRED(%a6)
        move.l  %d3,S_IDX(%a6)
        move.l  %d4,S_S2(%a6)
        move.l  %d5,S_S3(%a6)
9:      move.l  44(%sp),%d0
        EM_MACSR %d0
        movem.l (%sp),%d2-%d7/%a2-%a6
        lea     60(%sp),%sp
        rts
/* the last sample of a one-shot: s may be extrapolated past the 16 bits (frac >= 1 when it ended), and the
 * model's 32-bit products may wrap: the same products here with muls.l (d6 = s) */
.Lslow: move.l  S_DRV(%a6),%d7
        beq     2f
        move.l  %d6,%a5
        asr.l   #2,%d6
        muls.l  %d7,%d6
        asr.l   #8,%d6
        asr.l   #3,%d6
        add.l   %a5,%d6                         /* x */
        move.l  %d6,%a5
        move.l  %d6,%d7
        bpl     3f
        neg.l   %d7
3:      move.l  S_TANH(%a6),%a4
        move.l  %d7,%d6
        lsr.l   #8,%d6
        cmpi.l  #256,%d6
        blt     4f
        move.w  512(%a4),%d6
        ext.l   %d6
        bra     5f
4:      lea     (0,%a4,%d6.l*2),%a4
        andi.l  #255,%d7
        move.w  (%a4)+,%d6
        ext.l   %d6
        movea.w (%a4),%a4
        suba.l  %d6,%a4
        move.l  %d6,-(%sp)
        move.l  %a4,%d6
        muls.l  %d7,%d6
        asr.l   #8,%d6
        add.l   (%sp)+,%d6
5:      move.l  %a5,%d7
        bpl     2f
        neg.l   %d6
2:      move.l  S_LPZ(%a6),%d7
        sub.l   %d7,%d6
        muls.l  S_LP(%a6),%d6
        asr.l   #8,%d6
        asr.l   #7,%d6
        add.l   %d7,%d6
        move.l  %d6,S_LPZ(%a6)                  /* lpz */
        move.l  48(%sp),%d7
        tst.l   %d7
        bpl     6f
        addi.l  #31,%d7
6:      asr.l   #5,%d7
        add.l   S_AMP0(%a6),%d7
        muls.l  %d7,%d6
        asr.l   #8,%d6
        asr.l   #7,%d6
        move.l  #24000,%d7
        muls.l  %d7,%d6
        asr.l   #8,%d6
        asr.l   #7,%d6
        add.l   %d6,%d6
        add.l   %d6,(%a0)+
        bra     8b
        .size   slk_smp_e, .-slk_smp_e

        .section .sram.data,"aw"
        .global slk_emac
        .type   slk_emac, @object
slk_emac:
        .long   slk_op_e, slk_op0_e, slk_fb_e, slk_vout_e, slk_smp_e
        .size   slk_emac, .-slk_emac
