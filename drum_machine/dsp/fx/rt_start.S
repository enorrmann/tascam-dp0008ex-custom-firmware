/*
 * DSP effects runtime: entry and exception catcher.  Any exception (a
 * module that faults, an illegal instruction...) notes the frame, puts the
 * stack back and continues in rt_recover() with no module running.
 */
        .section .text.start,"ax"
        .global _start
_start:
        move.w  #0x2700,%sr
        lea     0x70e000,%sp            /* stack 0x70D000..0x70E000 */
        move.l  #0x700000,%d0           /* VBR: 1 MB aligned, SRAM0 */
        movec   %d0,%vbr
        lea     0x700000,%a0
        lea     exc_catch,%a1
        moveq   #2,%d0                  /* vectors 2..255 (rt_main sets 24 and the link's) */
1:      move.l  %a1,(%a0,%d0.l*4)
        addq.l  #1,%d0
        cmpi.l  #256,%d0
        bne.s   1b
        jsr     rt_main
2:      bra.s   2b

        .global spur_isr
spur_isr:                               /* a spurious interrupt: nothing to do */
        rte

        .global exc_catch, exc_fmt, exc_pc
exc_catch:
        move.l  (%sp),%d0               /* format / vector / SR */
        move.l  %d0,exc_fmt
        move.l  4(%sp),%d0
        move.l  %d0,exc_pc
        move.w  #0x2700,%sr
        lea     0x70e000,%sp
        jmp     rt_recover

        .bss
        .balign 4
exc_fmt:    .space 4
exc_pc:     .space 4
