/*
 * FreeRTOS port for the MCF5249 - assembler part (see port.c / portmacro.h).
 * Derived from FreeRTOS-Kernel V11.3.3 portable/GCC/ColdFire_V2 (MIT).
 */
        .global ulPortSetIPL
        .global vPortStartFirstTask
        .global vPortYieldTrap
        .global vPortTickISR

        .text

/* Context = critical nesting + d0-d7/a0-a6 on the current stack.  */
.macro SAVE_REGS
        lea     -64(%sp),%sp
        movem.l %d0-%fp,4(%sp)
        move.l  ulCriticalNesting,(%sp)
.endm

.macro RESTORE_REGS_RTE
        move.l  (%sp),ulCriticalNesting
        movem.l 4(%sp),%d0-%fp
        lea     64(%sp),%sp
        rte
.endm

.macro SWITCH_CONTEXT
        move.w  #0x2700,%sr
        move.l  pxCurrentTCB,%a0
        move.l  %sp,(%a0)
        jsr     vTaskSwitchContext
        move.l  pxCurrentTCB,%a0
        move.l  (%a0),%sp
.endm

/*
 * PORT_ISR name, handler: interrupt entry that may switch tasks on exit.
 * Only the outermost interrupt switches (ulPortInterruptNesting).
 */
.macro PORT_ISR name, handler
        .global \name
\name:
        SAVE_REGS
        addq.l  #1,ulPortInterruptNesting
        jsr     \handler
        subq.l  #1,ulPortInterruptNesting
        bne.s   9f
        tst.l   ulPortYieldPending
        beq.s   9f
        clr.l   ulPortYieldPending
        SWITCH_CONTEXT
9:
        RESTORE_REGS_RTE
.endm

/* uint32_t ulPortSetIPL(uint32_t ipl): set the mask, return the old one. */
ulPortSetIPL:
        move.l  %d2,-(%sp)
        move.w  %sr,%d1
        move.l  %d1,%d0
        lsr.l   #8,%d0
        andi.l  #7,%d0
        move.l  8(%sp),%d2
        andi.l  #7,%d2
        lsl.l   #8,%d2
        andi.l  #0xf8ff,%d1
        or.l    %d2,%d1
        move.w  %d1,%sr
        move.l  (%sp)+,%d2
        rts

/* TRAP #14: task level yield. */
vPortYieldTrap:
        SAVE_REGS
        SWITCH_CONTEXT
        RESTORE_REGS_RTE

/* Tick: TIMER1, level 3 autovector. */
        PORT_ISR vPortTickISR, vPortTickHandler

vPortStartFirstTask:
        move.w  #0x2700,%sr
        move.l  pxCurrentTCB,%a0
        move.l  (%a0),%sp
        RESTORE_REGS_RTE

        .end
