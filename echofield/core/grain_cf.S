/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: a grain's inner loop on the MCF5249, in SRAM0
 * (core/engine.c: grain_run_c is the C model, bit for bit; the host tests
 * and the PC build use it).  GCC kept half of the loop's values on the
 * stack (SDRAM on the unit): here all of them stay in registers.
 *
 * void ef_grain_none(struct grun *r), ef_grain_lp(r), ef_grain_hp(r)
 * r (core/engine.c, in SRAM): c, L, R, p, inc, gl, gr, dgl, dgr, m, z, ta;
 * for each of m output samples:
 *   j = p >> 16, f = (p >> 8) & 255                (p: Q16 inside the cached block)
 *   x = c[j] + (((c[j + 1] - c[j]) * f) >> 8)
 *   lp: z += ((x - z) * ta) >> 14, x = z    hp: the same, x -= z
 *   *L++ += (x * gl) >> 14, *R++ += (x * gr) >> 14
 *   gl += dgl, gr += dgr, p += inc                 (inc < 0: a reversed grain)
 * then r->p, r->z are written back.
 * d0 p, d1 inc, d2 gl, d3 gr, d4 d5 x, d6 m, d7 shifts / temp,
 * a0 c, a1 L, a2 R, a3 dgl, a4 dgr, a5 r, a6 z.
 */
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

        .macro  GRAIN   name, tone
        .global \name
        .type   \name, @function
\name:
        lea     -44(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        move.l  48(%sp),%a5
        move.l  G_C(%a5),%a0
        move.l  G_L(%a5),%a1
        move.l  G_R(%a5),%a2
        move.l  G_P(%a5),%d0
        move.l  G_INC(%a5),%d1
        move.l  G_GL(%a5),%d2
        move.l  G_GR(%a5),%d3
        move.l  G_DGL(%a5),%a3
        move.l  G_DGR(%a5),%a4
        move.l  G_M(%a5),%d6
        move.l  G_Z(%a5),%a6
1:      move.l  %d0,%d7                         /* j */
        clr.w   %d7
        swap    %d7
        move.w  (0,%a0,%d7.l*2),%d4
        ext.l   %d4
        move.w  (2,%a0,%d7.l*2),%d5
        ext.l   %d5
        sub.l   %d4,%d5
        move.l  %d0,%d7                         /* f */
        lsr.l   #8,%d7
        and.l   #255,%d7
        muls.l  %d7,%d5
        asr.l   #8,%d5
        add.l   %d4,%d5                         /* x */
        moveq   #14,%d7
        .if \tone
        move.l  %d5,%d4
        sub.l   %a6,%d4
        muls.l  G_TA(%a5),%d4
        asr.l   %d7,%d4
        add.l   %d4,%a6                         /* z */
        .if \tone == 1
        move.l  %a6,%d5
        .else
        sub.l   %a6,%d5
        .endif
        .endif
        move.l  %d5,%d4
        .if \tone == 2                          /* hp: x - z needs 17 bits */
        muls.l  %d2,%d4
        muls.l  %d3,%d5
        .else                                   /* x and z stay inside the samples' 16 bits, */
        muls.w  %d2,%d4                         /* gains 0 .. 31130: 16 x 16 */
        muls.w  %d3,%d5
        .endif
        asr.l   %d7,%d4
        asr.l   %d7,%d5
        add.l   %d4,(%a1)+
        add.l   %d5,(%a2)+
        add.l   %a3,%d2
        add.l   %a4,%d3
        add.l   %d1,%d0
        subq.l  #1,%d6
        bne.s   1b
        move.l  %d0,G_P(%a5)
        move.l  %a6,G_Z(%a5)
        movem.l (%sp),%d2-%d7/%a2-%a6
        lea     44(%sp),%sp
        rts
        .size   \name, . - \name
        .endm

        GRAIN   ef_grain_none, 0
        GRAIN   ef_grain_lp, 1
        GRAIN   ef_grain_hp, 2
