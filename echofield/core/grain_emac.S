/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: a grain's inner loop on the EMAC (MCF5249, SRAM0):
 * the same words as grain_cf.S and its C model (grain_run_c, engine.c),
 * the products on the EMAC in signed fractional mode (MACSR 0x20, no
 * rounding, no saturation; dsplib/emac.inc), so the Q shifts are free:
 *   x  = c[j] + ((c[j+1] - c[j]) f >> 8):  ACC = c[j]; += (b - a) x (f << 23)
 *   lp / hp: z += ((x - z) ta) >> 14:      ACC = z;    += 2 (x - z) x (ta << 16)
 *   L += (x gl) >> 14:                     2 x x (gl << 16)   (gl, gr in 0 .. 31130)
 * One product read back from an accumulator loaded with v is exactly
 * v + floor(a b / 2^31) (dsplib/fltemac.h), so each line is the model's.
 * Checked under qemu with the EMAC model (tools/bench/grain_check.sh) and
 * on the unit at boot against the C model (ui/emac_sel.c), with
 * grain_cf.S as the fallback.
 *
 * void ef_grain_none_e(struct grun *r), ef_grain_lp_e(r), ef_grain_hp_e(r)
 * d0 p, d1 inc, d2 gl << 16, d3 gr << 16, d4 d7 temporaries, d5 x, d6 m,
 * a0 c, a1 L, a2 R, a3 dgl << 16, a4 dgr << 16, a5 z, a6 ta << 16.
 * Stack: 0 r, 4 the caller's MACSR, 8 saved registers.
 * ACC0 the interpolation, ACC1 ACC2 left / right, ACC3 the one-pole.
 */
        .include "emac.inc"
        .section .sram.text,"ax"

        .set    G_C,    0
        .set    G_L,    4
        .set    G_R,    8
        .set    G_P,    12
        .set    G_INC,  16
        .set    G_GL,   20
        .set    G_GR,   24
        .set    G_DGL,  28
        .set    G_DGR,  32
        .set    G_M,    36
        .set    G_Z,    40
        .set    G_TA,   44

/* r = r << 16 (|r| < 32768) */
        .macro  SHL16   r
        swap    \r
        clr.w   \r
        .endm

        .macro  GRAINE  name, tone
        .global \name
        .type   \name, @function
\name:
        lea     -52(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,8(%sp)
        move.l  56(%sp),%a5
        move.l  %a5,(%sp)
        EM_RDMACSR %d0
        move.l  %d0,4(%sp)
        EM_MACSRI 0x20
        EM_TOACCI 0, 1
        EM_TOACCI 0, 2
        move.l  G_C(%a5),%a0
        move.l  G_L(%a5),%a1
        move.l  G_R(%a5),%a2
        move.l  G_P(%a5),%d0
        move.l  G_INC(%a5),%d1
        move.l  G_GL(%a5),%d2
        SHL16   %d2
        move.l  G_GR(%a5),%d3
        SHL16   %d3
        move.l  G_DGL(%a5),%d7
        SHL16   %d7
        move.l  %d7,%a3
        move.l  G_DGR(%a5),%d7
        SHL16   %d7
        move.l  %d7,%a4
        move.l  G_TA(%a5),%d7
        SHL16   %d7
        move.l  %d7,%a6
        move.l  G_M(%a5),%d6
        move.l  G_Z(%a5),%a5
1:      move.l  %d0,%d7                         /* j */
        clr.w   %d7
        swap    %d7
        move.w  (0,%a0,%d7.l*2),%d4
        ext.l   %d4                             /* a */
        move.w  (2,%a0,%d7.l*2),%d5
        ext.l   %d5
        sub.l   %d4,%d5                         /* b - a */
        EM_TOACC %d4, 0
        move.l  %d0,%d7                         /* f << 23 */
        and.l   #0xff00,%d7
        swap    %d7
        lsr.l   #1,%d7
        EM_MAC  %d5, %d7, 0
        add.l   %d1,%d0                         /* p += inc, while the EMAC works */
        EM_MOVCLR 0, %d5                        /* x */
        .if \tone
        move.l  %a5,%d4                         /* z */
        EM_TOACC %d4, 3
        move.l  %d5,%d7
        sub.l   %d4,%d7
        add.l   %d7,%d7                         /* 2 (x - z) */
        EM_MAC  %d7, %a6, 3
        EM_MOVCLR 3, %d4                        /* z */
        move.l  %d4,%a5
        .if \tone == 1
        move.l  %d4,%d5
        .else
        sub.l   %d4,%d5
        .endif
        .endif
        add.l   %d5,%d5                         /* 2 x */
        EM_MAC  %d5, %d2, 1
        EM_MAC  %d5, %d3, 2
        add.l   %a3,%d2
        add.l   %a4,%d3
        EM_MOVCLR 1, %d4
        add.l   %d4,(%a1)+
        EM_MOVCLR 2, %d4
        add.l   %d4,(%a2)+
        subq.l  #1,%d6
        bne     1b
        move.l  (%sp),%a0
        move.l  %d0,G_P(%a0)
        move.l  %a5,G_Z(%a0)
        move.l  4(%sp),%d0
        EM_MACSR %d0
        movem.l 8(%sp),%d2-%d7/%a2-%a6
        lea     52(%sp),%sp
        rts
        .size   \name, . - \name
        .endm

        GRAINE  ef_grain_none_e, 0
        GRAINE  ef_grain_lp_e, 1
        GRAINE  ef_grain_hp_e, 2
