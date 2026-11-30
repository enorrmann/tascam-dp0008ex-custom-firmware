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
        .rept   25                      /*  2..26 */
        .long   exc_default
        .endr
        .long   vPortTickISR            /* 27 level 3 autovector: TIMER1 tick */
        .rept   18                      /* 28..45 */
        .long   exc_default
        .endr
        .long   vPortYieldTrap          /* 46 TRAP #14: FreeRTOS yield */
        .rept   209                     /* 47..255 */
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
        .global _start
_start:
        move.w  #0x2700,%sr
        lea     _stack_top,%sp
        move.l  #_vectors,%d0
        movec   %d0,%vbr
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
