/*
 * FreeRTOS port for the MCF5249 - assembler part (see port.c / portmacro.h).
 * Derived from FreeRTOS-Kernel V11.3.3 portable/GCC/ColdFire_V2 (MIT).
 */
        .global ulPortSetIPL
        .global vPortStartFirstTask
        .global vPortYieldTrap
        .global vPortTickISR

/* (1.61) each routine in a section of its own (.text.NAME): the kernel's tools/rtsram.py moves the hot ones into
 * SRAM when the port has room. */

/* Context = critical nesting + d0-d7/a0-a6 on the current stack, then
 * (only when switching) the EMAC state below it: MACSR, ACC0-3, ACCext01,
 * ACCext23, MASK.  Before 1.x the EMAC was not saved: a task preempted in
 * the middle of a MAC sequence (freeze / resample render in the UI task,
 * by the audio task) got its accumulators cleared.  The accumulators are
 * read and written in signed integer mode (MACSR = 0): ACCx is then the
 * raw 32-bit register, the extension bytes come from ACCext. */
.macro EMAC_SAVE
        /* (1.61) through d0-d7 (all saved already) and one movem: 8 SDRAM writes of 18 cycles each were 8
         * separate stores; a movem bursts the 16-byte lines (OPTIMIZATIONS.md: 30 cycles 4 longs on a line).
         * The same layout: MACSR, ACC0-3, ACCext01, ACCext23, MASK. */
        move.l  %macsr,%d0
        move.l  #0,%macsr
        move.l  %acc0,%d1
        move.l  %acc1,%d2
        move.l  %acc2,%d3
        move.l  %acc3,%d4
        move.l  %accext01,%d5
        move.l  %accext23,%d6
        move.l  %mask,%d7
        lea     -32(%sp),%sp
        movem.l %d0-%d7,(%sp)
.endm

.macro EMAC_RESTORE
        movem.l (%sp),%d0-%d7
        lea     32(%sp),%sp
        move.l  #0,%macsr
        move.l  %d1,%acc0
        move.l  %d2,%acc1
        move.l  %d3,%acc2
        move.l  %d4,%acc3
        move.l  %d5,%accext01
        move.l  %d6,%accext23
        move.l  %d7,%mask
        move.l  %d0,%macsr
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
 * PORT_ISR name, handler, level: interrupt entry that may switch tasks on exit.
 * Only the outermost interrupt switches (ulPortInterruptNesting).
 *
 * (1.61) The handler runs on ulPortIsrStack (port.c: SRAM when the port has room, tools/rtsram.py), and only
 * d0-d1/a0-a1 are saved for it: a C function keeps the rest.  Before, the 64-byte context went on the interrupted
 * task's stack (the SDRAM, but for the audio task) on every tick, and the handler's frames after it: the tick cost
 * 1982 cycles on the unit with a SDRAM stack, 949 with an SRAM one (usbprobe RTBENCH.TXT).  The whole context is
 * saved, on the task's stack, only when the interrupt switches tasks; and only when it came on a task (IPL 0 in the
 * frame): one that came on a C interrupt handler (DMAC, level 2) leaves the switch to a later tick, so that the
 * handler is not left half done in the task switched out.  The outermost entry keeps the task's SP in
 * the stack's top slot (+496; the frame under it 16-aligned); the test and the swap run at IPL 5, so that no
 * other PORT_ISR comes between them (levels 6-7 do not use it).
 */
        .equ    PORT_ISR_SLOT, 496
.macro PORT_ISR name, handler, level
        .section .text.\name,"ax"
        .global \name
        .type   \name,@function
\name:
        move.w  #0x2500,%sr
        tst.l   ulPortInterruptNesting
        bne.s   1f
        move.l  %sp,ulPortIsrStack+PORT_ISR_SLOT
        lea     ulPortIsrStack+PORT_ISR_SLOT,%sp
1:      addq.l  #1,ulPortInterruptNesting
        move.w  #(0x2000 + (\level << 8)),%sr
        lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        jsr     \handler
        move.w  #0x2500,%sr
        subq.l  #1,ulPortInterruptNesting
        bne.s   7f                      /* nested: no switch */
        tst.l   ulPortYieldPending
        bne.s   8f                      /* (out of line: the common path falls through, V2 forward branches) */
7:      movem.l (%sp),%d0-%d1/%a0-%a1
        lea     16(%sp),%sp
        tst.l   ulPortInterruptNesting
        bne.s   9f                      /* nested: its frame is on this stack */
        move.l  (%sp),%sp               /* the task's stack */
9:      rte
8:      move.l  16(%sp),%a0             /* the slot: the task's SP, its exception frame on top */
        move.w  2(%a0),%d0              /* the SR it came with */
        andi.l  #0x0700,%d0
        bne.s   7b                      /* an interrupt (a C handler, level 1-2) was running: a later tick switches */
        movem.l (%sp),%d0-%d1/%a0-%a1
        move.l  16(%sp),%sp
        clr.l   ulPortYieldPending
        jmp     vPortYieldTrap          /* (1.61) the task's exception frame on top, as for a TRAP #14: one copy of
                                         * the switch (~110 bytes less) */
        .size   \name,.-\name
.endm

/* uint32_t ulPortSetIPL(uint32_t ipl): set the mask, return the old one. */
        .section .text.ulPortSetIPL,"ax"
        .type   ulPortSetIPL,@function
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

        .size   ulPortSetIPL,.-ulPortSetIPL

/* TRAP #14: task level yield. */
        .section .text.vPortYieldTrap,"ax"
        .type   vPortYieldTrap,@function
vPortYieldTrap:
        SAVE_REGS
        SWITCH_CONTEXT
        RESTORE_REGS_RTE
        .size   vPortYieldTrap,.-vPortYieldTrap

/* Tick: TIMER1, level 3 autovector. */
        PORT_ISR vPortTickISR, vPortTickHandler, 3     /* TICK_IRQ_LEVEL */

        .section .text.vPortStartFirstTask,"ax"
vPortStartFirstTask:
        move.w  #0x2700,%sr
        move.l  pxCurrentTCB,%a0
        move.l  (%a0),%sp
        EMAC_RESTORE
        RESTORE_REGS_RTE

        .end
