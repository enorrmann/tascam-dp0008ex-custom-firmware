/*
 * Kernel entry and exception vector table.
 *
 * The image is linked at KERNEL_BASE (0x00600000, 1 MB aligned as the
 * ColdFire VBR requires) and starts with the vector table, so it can be
 * started like a reset: SP = word 0, PC = word 1.  kboot copies the image
 * there and does exactly that.
 */
        .section .vectors,"ax"
        .global _vectors
_vectors:
        .long   _stack_top              /*  0 initial SP */
        .long   _start                  /*  1 initial PC */
        .rept   22                      /*  2..23 */
        .long   exc_default
        .endr
        .long   irq_spurious            /* 24 spurious interrupt: ignored */
        .rept   2                       /* 25..26 */
        .long   exc_default
        .endr
        .long   vPortTickISR            /* 27 level 3 autovector: TIMER1 tick */
        .rept   18                      /* 28..45 */
        .long   exc_default
        .endr
        .long   vPortYieldTrap          /* 46 TRAP #14: FreeRTOS yield */
        .rept   21                      /* 47..67 */
        .long   exc_default
        .endr
        .long   irq_ignore              /* 68 audio (level 7, still armed by the
                                           stock firmware on a late launch) */
        .rept   187                     /* 69..255 */
        .long   exc_default
        .endr

/* Image header right after the vectors (read by kboot / tools). */
        .section .header,"a"
        .global _kernel_header
_kernel_header:
        .ascii  "DPK1"                  /* magic */
        .long   _image_size             /* image size (kernel.ld) */
        .long   _start
        .long   0                       /* reserved */

        .section .text.start,"ax"
        .global irq_ignore
irq_ignore:
        rte

/* Spurious interrupt (a request withdrawn while being acknowledged, e.g.
 * the level-7 audio FIFO request racing with the FIFO writes): count it. */
        .global irq_spurious, spurious_count
irq_spurious:
        addq.l  #1,spurious_count
        rte
        .data
        .balign 4
spurious_count:
        .long   0
        .section .text.start,"ax"

        .global _start
_start:
        move.w  #0x2700,%sr
        lea     _stack_top,%sp
        move.l  #_vectors,%d0
        movec   %d0,%vbr
        /* copy the SRAM section (audio hot path) to RAMBAR0 */
        lea     _sram_load,%a0
        lea     _sram_start,%a1
        lea     _sram_end,%a2
4:      cmpa.l  %a2,%a1
        bcc.s   5f
        move.l  (%a0)+,(%a1)+
        bra.s   4b
5:
        /* and SRAM1's top (hot code and data, kernel.ld .sram1x) */
        lea     _sram1x_load,%a0
        lea     _sram1x_start,%a1
        lea     _sram1x_end,%a2
6:      cmpa.l  %a2,%a1
        bcc.s   7f
        move.l  (%a0)+,(%a1)+
        bra.s   6b
7:
        /* clear .bss */
        lea     _bss_start,%a0
        lea     _bss_end,%a1
1:      cmpa.l  %a1,%a0
        bcc.s   2f
        clr.l   (%a0)+
        bra.s   1b
2:      jsr     main
3:      bra.s   3b

/* Any unexpected exception: save d0-a6 below the frame, show it. */
        .text
        .global exc_default
exc_default:
        move.w  #0x2700,%sr
        lea     -60(%sp),%sp
        movem.l %d0-%fp,(%sp)
        move.l  %sp,-(%sp)
        jsr     panic_exception
4:      bra.s   4b

        .end
