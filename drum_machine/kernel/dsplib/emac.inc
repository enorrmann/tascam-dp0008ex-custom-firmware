/* SPDX-License-Identifier: MIT
 * EMAC instructions for the MCF5249, as assembler macros: every port's
 * per-sample multiplies go on the EMAC (PORTING.md).  On the unit (and in
 * the PC-less image build) each macro is the plain instruction.  Assembled
 * with --defsym EMAC_SIM=1, each one calls kernel/tools/emacsim/emac_sim.c,
 * a model of the CFPRM (Rev. 3) semantics, so the loops can be checked
 * word for word under qemu-m68k: qemu's own EMAC does not follow the
 * manual (MSAC adds, MAC.W zero-extends, fractional products are not
 * shifted, MAC with load faults: tools/emacsim/qemu_probe.sh).
 *
 *   EM_MAC     ry, rx, n[, sf]   mac.l   ry,rx,%accN
 *   EM_MSAC    ry, rx, n[, sf]   msac.l  ry,rx,%accN
 *   EM_MACW    ry, hy, rx, hx, n[, sf]  mac.w ry(hy: l/u),rx(hx),%accN  (word halves)
 *   EM_MACWLD  ry, hy, rx, hx, an, rw, n   mac.w ry(hy),rx(hx),(an)+,rw,%accN  (k2.4)
 *   EM_MACLD   ry, rx, mode, an, rw, n[, disp[, sf]]
 *                                mac.l   ry,rx,<ea>,rw,%accN: the product
 *                                with ry / rx before the load; <ea> by mode:
 *                                ind (an), inc (an)+, dec -(an), d16 disp(an)
 *   EM_TOACC   ry, n             move.l  ry,%accN
 *   EM_TOACCI  imm, n            move.l  #imm,%accN
 *   EM_MOVCLR  n, rx             movclr.l %accN,rx
 *   EM_FROMACC n, rx             move.l  %accN,rx
 *   EM_MACSR   ry / EM_MACSRI imm / EM_RDMACSR rx   MACSR load / store
 *
 * sf (kernel 1.56): the scale factor, the product shifted before it is added:
 * sl = << 1, sr = >> 1, empty = none.  The model takes sl in fractional mode
 * as floor(a b / 2^30); the MCF5249 disagrees (CPU.LOG "cfint BAD q30"):
 * until the chip's rule is known, use no scale factor in fractional mode
 * (cfint.h cf_q30 does without it; cf_q30sf is the probe).
 * Operands: data and address registers %d0-%d7 / %a0-%a6 (not %sp).
 * In the simulated form a macro keeps every register and the CCR, as the
 * instruction does (EMAC operations do not touch the CCR).
 */
        .macro  EM_RIDX sym, r
        .set    \sym, -1
        .ifc    \r,%d0
        .set    \sym, 0
        .endif
        .ifc    \r,%d1
        .set    \sym, 1
        .endif
        .ifc    \r,%d2
        .set    \sym, 2
        .endif
        .ifc    \r,%d3
        .set    \sym, 3
        .endif
        .ifc    \r,%d4
        .set    \sym, 4
        .endif
        .ifc    \r,%d5
        .set    \sym, 5
        .endif
        .ifc    \r,%d6
        .set    \sym, 6
        .endif
        .ifc    \r,%d7
        .set    \sym, 7
        .endif
        .ifc    \r,%a0
        .set    \sym, 8
        .endif
        .ifc    \r,%a1
        .set    \sym, 9
        .endif
        .ifc    \r,%a2
        .set    \sym, 10
        .endif
        .ifc    \r,%a3
        .set    \sym, 11
        .endif
        .ifc    \r,%a4
        .set    \sym, 12
        .endif
        .ifc    \r,%a5
        .set    \sym, 13
        .endif
        .ifc    \r,%a6
        .set    \sym, 14
        .endif
        .if     \sym < 0
        .error  "emac.inc: a register %d0-%d7 / %a0-%a6 expected"
        .endif
        .endm

/* ('|' starts a comment in m68k gas: the fields are added)
 * the simulated instruction: op, its fields, an extra word (immediate or
 * displacement); emac_sim_op(desc, extra, regs[15] = d0..a6) */
        .set    EMS_MAC,    1
        .set    EMS_MSAC,   2
        .set    EMS_TOACC,  3
        .set    EMS_TOACCI, 4
        .set    EMS_MOVCLR, 5
        .set    EMS_FROMACC, 6
        .set    EMS_MACSR,  7
        .set    EMS_MACSRI, 8
        .set    EMS_RDMACSR, 9
        .set    EMS_MACW,   10

/* the scale factor's code for the model: 0 none, 1 << 1, 2 >> 1 */
        .macro  EM_SFX sym, sf
        .set    \sym, 0
        .ifc    \sf,sl
        .set    \sym, 1
        .endif
        .ifc    \sf,sr
        .set    \sym, 2
        .endif
        .endm

        .macro  EM_CALL op, n=0, ry=0, rx=0, rw=0, md=0, an=0, hy=0, hx=0, extra=0, sf=0
        lea     -64(%sp),%sp
        movem.l %d0-%d7/%a0-%a6,(%sp)
        move.w  %ccr,%d0
        move.l  %d0,60(%sp)
        pea     (%sp)
        move.l  #(\extra),-(%sp)
        move.l  #((\op)+((\n)<<4)+((\ry)<<8)+((\rx)<<12)+((\rw)<<16)+((\md)<<20)+((\an)<<24)+((\hy)<<28)+((\hx)<<29)+((\sf)<<30)),-(%sp)
        jsr     emac_sim_op
        lea     12(%sp),%sp
        move.l  60(%sp),%d0
        move.w  %d0,%ccr
        movem.l (%sp),%d0-%d7/%a0-%a6
        lea     64(%sp),%sp
        .endm

        .macro  EM_MAC ry, rx, n, sf=
        .ifdef  EMAC_SIM
        EM_RIDX emy, \ry
        EM_RIDX emx, \rx
        EM_SFX  emsf, \sf
        EM_CALL EMS_MAC, \n, emy, emx, sf=emsf
        .else
        .ifc    \sf,sl
        mac.l   \ry,\rx,<<,%acc\n
        .else
        .ifc    \sf,sr
        mac.l   \ry,\rx,>>,%acc\n
        .else
        mac.l   \ry,\rx,%acc\n
        .endif
        .endif
        .endif
        .endm

        .macro  EM_MSAC ry, rx, n, sf=
        .ifdef  EMAC_SIM
        EM_RIDX emy, \ry
        EM_RIDX emx, \rx
        EM_SFX  emsf, \sf
        EM_CALL EMS_MSAC, \n, emy, emx, sf=emsf
        .else
        .ifc    \sf,sl
        msac.l  \ry,\rx,<<,%acc\n
        .else
        .ifc    \sf,sr
        msac.l  \ry,\rx,>>,%acc\n
        .else
        msac.l  \ry,\rx,%acc\n
        .endif
        .endif
        .endif
        .endm

/* hy / hx: l (bits 15..0) or u (31..16) */
        .macro  EM_MACW ry, hy, rx, hx, n, sf=
        .ifdef  EMAC_SIM
        EM_RIDX emy, \ry
        EM_RIDX emx, \rx
        .ifc    \hy,u
        .set    emhy, 1
        .else
        .set    emhy, 0
        .endif
        .ifc    \hx,u
        .set    emhx, 1
        .else
        .set    emhx, 0
        .endif
        EM_SFX  emsf, \sf
        EM_CALL EMS_MACW, \n, emy, emx, 0, 0, 0, emhy, emhx, sf=emsf
        .else
        .ifc    \sf,sl
        mac.w   \ry\hy,\rx\hx,<<,%acc\n
        .else
        .ifc    \sf,sr
        mac.w   \ry\hy,\rx\hx,>>,%acc\n
        .else
        mac.w   \ry\hy,\rx\hx,%acc\n
        .endif
        .endif
        .endif
        .endm

/* the word halves' product, and the next long loaded beside it (rw: not ry nor rx) */
        .macro  EM_MACWLD ry, hy, rx, hx, an, rw, n
        .ifdef  EMAC_SIM
        EM_MACW \ry, \hy, \rx, \hx, \n
        movem.l (\an),\rw                       /* (as the instruction, no CCR) */
        lea     4(\an),\an
        .else
        mac.w   \ry\hy,\rx\hx,(\an)+,\rw,%acc\n
        .endif
        .endm

        .macro  EM_MACLD ry, rx, mode, an, rw, n, disp=0, sf=
        .ifdef  EMAC_SIM
        EM_RIDX emy, \ry
        EM_RIDX emx, \rx
        EM_RIDX emw, \rw
        EM_RIDX ema, \an
        .ifc    \mode,ind
        .set    emm, 0
        .endif
        .ifc    \mode,inc
        .set    emm, 1
        .endif
        .ifc    \mode,dec
        .set    emm, 2
        .endif
        .ifc    \mode,d16
        .set    emm, 3
        .endif
        EM_SFX  emsf, \sf
        EM_CALL EMS_MAC, \n, emy, emx, emw, 1+emm, ema, 0, 0, \disp, emsf
        .else
        .ifc    \sf,sl
        EM_MACLD_ \ry, \rx, \mode, \an, \rw, \n, \disp, <<,
        .else
        .ifc    \sf,sr
        EM_MACLD_ \ry, \rx, \mode, \an, \rw, \n, \disp, >>,
        .else
        EM_MACLD_ \ry, \rx, \mode, \an, \rw, \n, \disp
        .endif
        .endif
        .endif
        .endm

/* (the instruction; sh: "<<," / ">>," or empty) */
        .macro  EM_MACLD_ ry, rx, mode, an, rw, n, disp, sh:vararg
        .ifc    \mode,ind
        mac.l   \ry,\rx,\sh(\an),\rw,%acc\n
        .endif
        .ifc    \mode,inc
        mac.l   \ry,\rx,\sh(\an)+,\rw,%acc\n
        .endif
        .ifc    \mode,dec
        mac.l   \ry,\rx,\sh-(\an),\rw,%acc\n
        .endif
        .ifc    \mode,d16
        mac.l   \ry,\rx,\sh\disp(\an),\rw,%acc\n
        .endif
        .endm

        .macro  EM_TOACC ry, n
        .ifdef  EMAC_SIM
        EM_RIDX emy, \ry
        EM_CALL EMS_TOACC, \n, emy
        .else
        move.l  \ry,%acc\n
        .endif
        .endm

        .macro  EM_TOACCI imm, n
        .ifdef  EMAC_SIM
        EM_CALL EMS_TOACCI, \n, extra=\imm
        .else
        move.l  #\imm,%acc\n
        .endif
        .endm

        .macro  EM_MOVCLR n, rx
        .ifdef  EMAC_SIM
        EM_RIDX emx, \rx
        EM_CALL EMS_MOVCLR, \n, 0, emx
        .else
        movclr.l %acc\n,\rx
        .endif
        .endm

        .macro  EM_FROMACC n, rx
        .ifdef  EMAC_SIM
        EM_RIDX emx, \rx
        EM_CALL EMS_FROMACC, \n, 0, emx
        .else
        move.l  %acc\n,\rx
        .endif
        .endm

        .macro  EM_MACSR ry
        .ifdef  EMAC_SIM
        EM_RIDX emy, \ry
        EM_CALL EMS_MACSR, 0, emy
        .else
        move.l  \ry,%macsr
        .endif
        .endm

        .macro  EM_MACSRI imm
        .ifdef  EMAC_SIM
        EM_CALL EMS_MACSRI, extra=\imm
        .else
        move.l  #\imm,%macsr
        .endif
        .endm

        .macro  EM_RDMACSR rx
        .ifdef  EMAC_SIM
        EM_RIDX emx, \rx
        EM_CALL EMS_RDMACSR, 0, 0, emx
        .else
        move.l  %macsr,\rx
        .endif
        .endm
