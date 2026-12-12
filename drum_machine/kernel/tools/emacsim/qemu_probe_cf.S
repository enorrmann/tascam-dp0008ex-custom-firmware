/* raw EMAC instructions for qemu_probe.c: f(v, a, b) = v into ACC0, one op, read back */
        .text
        .macro  PROBE name, macsr, op
        .global \name
\name:  move.l  #\macsr,%macsr
        move.l  4(%sp),%d0
        move.l  %d0,%acc0
        move.l  8(%sp),%d0
        move.l  12(%sp),%d1
        \op
        movclr.l %acc0,%d0
        rts
        .endm
        PROBE   p_frac_mac, 0x20, "mac.l %d0,%d1,%acc0"
        PROBE   p_int_mac, 0, "mac.l %d0,%d1,%acc0"
        PROBE   p_int_msac, 0, "msac.l %d0,%d1,%acc0"
        PROBE   p_int_macw, 0, "mac.w %d0l,%d1l,%acc0"
        .global p_int_macld
p_int_macld:                                    /* v + a b, then the loaded word added */
        move.l  #0,%macsr
        move.l  %d2,-(%sp)
        move.l  8(%sp),%d0
        move.l  %d0,%acc0
        move.l  12(%sp),%d0
        move.l  16(%sp),%d1
        lea     20(%sp),%a0
        mac.l   %d0,%d1,(%a0)+,%d2,%acc0
        movclr.l %acc0,%d0
        add.l   %d2,%d0
        move.l  (%sp)+,%d2
        rts
