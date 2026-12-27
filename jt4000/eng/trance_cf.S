/*
 * TRANCE's hot loops on the MCF5249 EMAC (eng/trance.c: tr_super_c and
 * tr_svf_vca_c are the C models, bit for bit; tr_init checks these against
 * them on the chip and keeps the C ones if they differ).
 *
 * MACSR = 0x20 for the duration of each call (signed fractional,
 * truncation, no saturation), the caller's restored: a single product read
 * back with MOVCLR is floor(a * b / 2^31); a sum of products is
 * floor(sum of floor(a * b / 2^23) / 2^8) (kernel/dsplib/fltemac.h).
 *
 * In TRANCE's SRAM0 overlay (.ovl.text: tools/mkld.py, CODE_HOT).
 */
        .section .ovl.text,"ax"

/* ---- supersaw ----------------------------------------------------------
 * void tr_super_emac(int32_t *t, uint32_t n, uint32_t *ph, const uint32_t *inc,
 *                    int32_t bc, int32_t bs, int add)
 * The 7 naive saws of a voice, with their gains, into t[0], t[2], ...
 * (add: added to t, a paraphonic voice's chord notes; else t =):
 *   t = floor((q0 bc + q1 bs + ... + q6 bs) / 2^31), q = ph ^ 2^31 (the saw
 *   as a signed phase), then ph += inc; bc, bs = the centre / side gains
 *   (Q15) << 5, so t = the saws in Q20 x gain.
 * d1-d7 = q0..q6, a1 = inc, a2 = bc, a3 = bs, a0 = t, d0 = the sum;
 * (sp) = frames left, 4(sp) = the caller's MACSR.
 */
        .set    P_LOC,  8
        .set    P_FRM,  P_LOC + 44              /* + d2-d7/a2-a6 */
        .set    P_T,    P_FRM + 4
        .set    P_N,    P_FRM + 8
        .set    P_PH,   P_FRM + 12
        .set    P_INC,  P_FRM + 16
        .set    P_BC,   P_FRM + 20
        .set    P_BS,   P_FRM + 24
        .set    P_ADD,  P_FRM + 28

        .macro  SUPER   add
1:      mac.l   %d1,%a2,%acc0
        mac.l   %d2,%a3,%acc0
        mac.l   %d3,%a3,%acc0
        mac.l   %d4,%a3,%acc0
        mac.l   %d5,%a3,%acc0
        mac.l   %d6,%a3,%acc0
        mac.l   %d7,%a3,%acc0
        add.l   (%a1),%d1                       /* while the EMAC works */
        add.l   4(%a1),%d2
        add.l   8(%a1),%d3
        add.l   12(%a1),%d4
        add.l   16(%a1),%d5
        add.l   20(%a1),%d6
        add.l   24(%a1),%d7
        movclr.l %acc0,%d0
        .if \add
        add.l   %d0,(%a0)
        .else
        move.l  %d0,(%a0)
        .endif
        addq.l  #8,%a0
        subq.l  #1,(%sp)
        bne.s   1b
        .endm

        .global tr_super_emac
        .type   tr_super_emac, @function             /* (the profiler and the tools: a function) */
tr_super_emac:
        lea     -P_FRM(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,P_LOC(%sp)
        move.l  %macsr,%d0
        move.l  %d0,4(%sp)
        move.l  #0x20,%macsr
        move.l  P_N(%sp),%d0
        beq.w   9f
        move.l  %d0,(%sp)
        move.l  P_T(%sp),%a0
        move.l  P_INC(%sp),%a1
        move.l  P_BC(%sp),%a2
        move.l  P_BS(%sp),%a3
        move.l  P_PH(%sp),%a4
        movem.l (%a4),%d1-%d7
        move.l  #0x80000000,%d0
        eor.l   %d0,%d1
        eor.l   %d0,%d2
        eor.l   %d0,%d3
        eor.l   %d0,%d4
        eor.l   %d0,%d5
        eor.l   %d0,%d6
        eor.l   %d0,%d7
        move.l  #0,%acc0
        tst.l   P_ADD(%sp)
        bne.s   2f
        SUPER   0
        bra.s   3f
2:      SUPER   1
3:
        move.l  #0x80000000,%d0
        eor.l   %d0,%d1
        eor.l   %d0,%d2
        eor.l   %d0,%d3
        eor.l   %d0,%d4
        eor.l   %d0,%d5
        eor.l   %d0,%d6
        eor.l   %d0,%d7
        movem.l %d1-%d7,(%a4)
9:      move.l  4(%sp),%d0
        move.l  %d0,%macsr
        movem.l P_LOC(%sp),%d2-%d7/%a2-%a6
        lea     P_FRM(%sp),%sp
        rts

/* ---- SVF low-pass + VCA -------------------------------------------------
 * void tr_svf_vca_emac(const int32_t *t, int32_t *mx, uint32_t n, int32_t *st,
 *                      const struct flt_svf *k, int32_t g, int32_t dg,
 *                      uint32_t left, const int32_t *edg)
 * The kernel's flt_svf_emac (low-pass) and the VCA in one pass: for each
 * frame of t[0], t[2], ... (not written back)
 *   lp = the SVF's (kernel/dsplib/fltemac.h), y = (lp >> 4) << 2
 *   when left = 0 the next envelope step: dg = *edg++, left = ESTEP (8);
 *   g += dg, left--;  mx += floor(y (2 g) / 2^31)       (g Q30)
 * d0 = s1, d1 = s2, d2 = x, d3 = hp, d4 = bp, d5 d6 temporaries, d7 = 2 g,
 * a0 = t, a1 = ax, a2 = a1, a3 = a2, a4 = g4, a5 = mx, a6 = edg;
 * (sp) = 2 dg, 4(sp) = this run's frames, 8(sp) = the caller's MACSR,
 * 12(sp) = frames left, 16(sp) = left in the step.
 */
        .set    F_LOC,  20
        .set    F_FRM,  F_LOC + 44              /* + d2-d7/a2-a6 */
        .set    F_T,    F_FRM + 4
        .set    F_MX,   F_FRM + 8
        .set    F_N,    F_FRM + 12
        .set    F_ST,   F_FRM + 16
        .set    F_K,    F_FRM + 20
        .set    F_G,    F_FRM + 24
        .set    F_DG,   F_FRM + 28
        .set    F_LEFT, F_FRM + 32
        .set    F_EDG,  F_FRM + 36

        .global tr_svf_vca_emac
        .type   tr_svf_vca_emac, @function             /* (the profiler and the tools: a function) */
tr_svf_vca_emac:
        lea     -F_FRM(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,F_LOC(%sp)
        move.l  %macsr,%d0
        move.l  %d0,8(%sp)
        move.l  #0x20,%macsr
        move.l  F_N(%sp),%d0
        beq.w   9f
        move.l  %d0,12(%sp)
        move.l  F_LEFT(%sp),16(%sp)
        move.l  F_DG(%sp),%d0
        add.l   %d0,%d0
        move.l  %d0,(%sp)
        move.l  F_G(%sp),%d7
        add.l   %d7,%d7
        move.l  F_K(%sp),%a5
        move.l  (%a5),%a1                       /* ax */
        move.l  4(%a5),%a2                      /* a1 */
        move.l  8(%a5),%a3                      /* a2 */
        move.l  12(%a5),%a4                     /* g4 */
        move.l  F_ST(%sp),%a5
        movem.l (%a5),%d0-%d1
        move.l  F_T(%sp),%a0
        move.l  F_MX(%sp),%a5
        move.l  F_EDG(%sp),%a6
        move.l  #0,%acc0
2:      move.l  16(%sp),%d5                     /* a step starts: its increment */
        bne.s   3f
        move.l  (%a6)+,%d6
        add.l   %d6,%d6
        move.l  %d6,(%sp)
        moveq   #8,%d5
3:      move.l  %d5,16(%sp)
        move.l  12(%sp),%d6                     /* this run: min(left, frames left) */
        cmp.l   %d6,%d5
        bls.s   4f
        move.l  %d6,%d5
4:      move.l  %d5,4(%sp)
        sub.l   %d5,12(%sp)
        sub.l   %d5,16(%sp)
5:      move.l  (%a0),%d2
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
        movclr.l %acc0,%d5
        lsl.l   #2,%d5
        addq.l  #2,%d5                          /* w */
        move.l  %d5,%d6
        add.l   %d1,%d6                         /* lp = w + s2 */
        move.l  %d6,%d1
        add.l   %d5,%d1                         /* s2 = w + lp */
        asr.l   #4,%d6
        lsl.l   #2,%d6                          /* y */
        add.l   (%sp),%d7                       /* g += dg */
        mac.l   %d6,%d7,%acc0
        addq.l  #8,%a0
        movclr.l %acc0,%d5
        add.l   %d5,(%a5)+
        subq.l  #1,4(%sp)
        bne.s   5b
        tst.l   12(%sp)
        bne.s   2b
        move.l  F_ST(%sp),%a5
        movem.l %d0-%d1,(%a5)
9:      move.l  8(%sp),%d0
        move.l  %d0,%macsr
        movem.l F_LOC(%sp),%d2-%d7/%a2-%a6
        lea     F_FRM(%sp),%sp
        rts
