/*
 * FreeRTOS port for the MCF5249 - assembler part (see port.c / portmacro.h).
 * Derived from FreeRTOS-Kernel V11.3.3 portable/GCC/ColdFire_V2 (MIT).
 */
        .global ulPortSetIPL
        .global vPortStartFirstTask
        .global vPortYieldTrap
        .global vPortTickISR

        .text

/* Context = critical nesting + d0-d7/a0-a6 on the current stack, then
 * (only when switching) the EMAC state below it: MACSR, ACC0-3, ACCext01,
 * ACCext23, MASK.  Before 1.x the EMAC was not saved: a task preempted in
 * the middle of a MAC sequence (freeze / resample render in the UI task,
 * by the audio task) got its accumulators cleared.  The accumulators are
 * read and written in signed integer mode (MACSR = 0): ACCx is then the
 * raw 32-bit register, the extension bytes come from ACCext. */
.macro EMAC_SAVE
        lea     -32(%sp),%sp
        move.l  %macsr,%d0
        move.l  %d0,(%sp)
        move.l  #0,%macsr
        move.l  %acc0,%d0
        move.l  %d0,4(%sp)
        move.l  %acc1,%d0
        move.l  %d0,8(%sp)
        move.l  %acc2,%d0
        move.l  %d0,12(%sp)
        move.l  %acc3,%d0
        move.l  %d0,16(%sp)
        move.l  %accext01,%d0
        move.l  %d0,20(%sp)
        move.l  %accext23,%d0
        move.l  %d0,24(%sp)
        move.l  %mask,%d0
        move.l  %d0,28(%sp)
.endm

.macro EMAC_RESTORE
        move.l  #0,%macsr
        move.l  4(%sp),%d0
        move.l  %d0,%acc0
        move.l  8(%sp),%d0
        move.l  %d0,%acc1
        move.l  12(%sp),%d0
        move.l  %d0,%acc2
        move.l  16(%sp),%d0
        move.l  %d0,%acc3
        move.l  20(%sp),%d0
        move.l  %d0,%accext01
        move.l  24(%sp),%d0
        move.l  %d0,%accext23
        move.l  28(%sp),%d0
        move.l  %d0,%mask
        move.l  (%sp),%d0
        move.l  %d0,%macsr
        lea     32(%sp),%sp
.endm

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
        /* 1.45: levels 6-7 stay open (audio DMA, effect send: they never call
         * FreeRTOS); a switch with run-time stats took long enough to make
         * the send interrupt (level 6) miss its one-frame window ~40 x/s */
        move.w  #0x2500,%sr
        EMAC_SAVE
        move.l  pxCurrentTCB,%a0
        move.l  %sp,(%a0)
        jsr     vTaskSwitchContext
        move.l  pxCurrentTCB,%a0
        move.l  (%a0),%sp
        EMAC_RESTORE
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
        bne.w   9f
        tst.l   ulPortYieldPending
        beq.w   9f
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
        EMAC_RESTORE
        RESTORE_REGS_RTE

        .end
