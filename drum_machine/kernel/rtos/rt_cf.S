/* SPDX-License-Identifier: MIT
 * rt: the scheduler's hot half in assembly (rtos.h; rt.c has the rest).  Four sections, each moved to SRAM whole by
 * tools/rtsram.py when the port leaves room, in this order (three pieces fit SRAM's gaps better than one):
 *   .text.rt_core    every tick: the jog, the panel's call, the timeouts, the wake-ups;
 *   .text.rt_switch  every switch (the EMAC's too), the delays;
 *   .text.rt_api     the other calls a task makes often: the semaphores' fast paths, xTaskResumeAll, and the
 *                    routines the C half calls;
 *   .text.rt_notify  the notifications (2.1: apart, a port that uses none drops them).
 * Calls between them are jsr/jmp: they may land 10 MB apart.
 *
 * A task's context is in its control block (RT_CTX, RT_EMAC: SRAM when the block is), not on its stack: the stack
 * keeps only the 8-byte exception frame (RT_SP points at it).  The SDRAM costs ~18 cycles a long written and ~24 read:
 * 15 registers out and in on an SDRAM stack were ~1,400 cycles of a switch (RTBENCH on the unit, kernel 2.0 in C).
 * A task that gave the CPU up (TRAP #14) saved d2-d7/a2-a6 only: its d0-d1/a0-a1 were the caller's to lose.
 * (2.1) The stack's bounds are checked in the RT_STATS builds only (rt.c rt_account, at every switch).
 *
 * The calls mask at IPL 4 (the tick is 3) and give the caller's SR back (in d1; on the stack only around a switch).
 * Internal routines: tcb_of (d0 = a bit -> a0 = its task; d0 lost), want (Z clear: another task should run; d0 a0
 * lost), unwait (a0; d0 a1 lost), block / sleep (a0, d0 = timeout; d0 a1 lost), rt_check (d1 kept; d0 = 1 if it
 * switched).
 */
#define RT_MTX    4
#define RT_BIT    8
#define RT_WAKE   12
#define RT_NOTIFY 16
#define RT_WQ     20
#define RT_FLAGS  24                            /* bit 0 RT_F_WN, bit 1 RT_F_SUSP, bit 2 RT_F_MAC */
#define RT_CTX    28                            /* d0-d7 a0-a6 */
#define RT_EMAC   88                            /* MACSR ACC0-3 ACCEXT01 ACCEXT23 MASK */
#define KSTACK    384                           /* RT_KSTACK (rt.c checks all of these) */
#define PANEL_T   2                             /* PANEL_MS: the panel's scan every 2 ticks (panel.c checks it) */
#define TER1_A    0x40000191                    /* MBAR + 0x191, TIMER1's event register (8 bits) */
#define TER_REF   2
#define GPIO_RD   0x80000000                    /* MBAR2: GPIO_READ (the jog: A bit 31, B bit 23) */

        .global rt_tick, rt_trap, rt_go, rt_idle, rt_check, rt_unwait, rt_sleep_on
        .global rt_delay_until, rt_delay, rt_notify_take, rt_notify_give
        .global rt_sem_take, rt_sem_give, rt_unlock_all

        .section .text.rt_core,"ax"
rt_core:                                        /* (the section's name for tools/rtsram.py) */

/* The tick: TIMER1, level 3 autovector (start.S, vector 27).  Off the task's stack onto rt_kstack, 4 scratch
 * registers saved, the jog, the panel's scan every PANEL_T ticks (panel.c panel_tick), and rt_until's count: a tick
 * that wakes nobody ends there.  When it reaches 0 the sleeping tasks (rt_sleep) are looked at: the due ones woken,
 * rt_until to the next; a task the panel woke (its event) brings it to 0 too.  A switch it calls for is made at once,
 * unless the tick came on an interrupt handler (DMAC, level 2): left to the next tick, so that the handler does not
 * wait, half done, in a task switched out. */
        .type   rt_tick,@function
rt_tick:
        move.l  %sp,rt_isp                      /* the SP it came on: a task's, or rt_kstack under the idle loop */
        tst.l   rt_cur
        jeq     1f
        lea     rt_kstack+KSTACK,%sp
1:      lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        move.l  #TER1_A,%a0
        move.b  #TER_REF,(%a0)                  /* the reference event acknowledged */
        addq.l  #1,rt_ticks
        jbsr    jog
        subq.l  #1,rt_pdiv
        jne     2f
        moveq   #PANEL_T,%d0
        move.l  %d0,rt_pdiv
        tst.b   panel_on                        /* off (panel_suspend): not even the call (its prologue saves 11
                                                 * registers before it could look) */
        jeq     2f
        jsr     panel_tick                      /* (C: d0-d1/a0-a1 are saved above) */
        tst.l   %d0
        jeq     2f
        moveq   #1,%d0                          /* it woke a task: the switch's look below */
        move.l  %d0,rt_until
2:      subq.l  #1,rt_until
        jeq     4f                              /* a timeout due */
3:      movem.l (%sp),%d0-%d1/%a0-%a1
        move.l  rt_isp,%sp
        rte
4:      lea     -12(%sp),%sp
        movem.l %d2-%d4,(%sp)
        move.l  rt_ticks,%d2                    /* now */
        move.l  rt_sleep,%d3                    /* the sleeping tasks left to look at */
        move.l  #0x7FFFFFFF,%d4                 /* the next timeout */
5:      move.l  %d3,%d0
        jeq     7f
        neg.l   %d0
        and.l   %d3,%d0                         /* the lowest bit */
        eor.l   %d0,%d3
        jbsr    tcb_of
        move.l  RT_WAKE(%a0),%d0
        sub.l   %d2,%d0
        jgt     6f
        jbsr    unwait                          /* due */
        jra     5b
6:      cmp.l   %d4,%d0
        jcc     5b
        move.l  %d0,%d4
        jra     5b
7:      move.l  %d4,rt_until
        movem.l (%sp),%d2-%d4
        lea     12(%sp),%sp
        jbsr    want
        jeq     3b
        move.l  rt_isp,%a0                      /* the frame the tick came with */
        move.w  2(%a0),%d0                      /* the SR it interrupted */
        andi.l  #0x0700,%d0
        jne     9f                              /* an interrupt handler: the next tick looks again */
        move.l  rt_cur,%d0
        jne     8f
        jmp     rt_dispatch                     /* the idle loop itself: rt_kstack dropped */
8:      move.l  %d0,%a1                         /* the task's context into its control block */
        movem.l %d2-%d7,RT_CTX+8(%a1)
        movem.l %a2-%a6,RT_CTX+40(%a1)
        movem.l (%sp),%d0-%d1/%a0               /* its scratch registers, from rt_kstack */
        movem.l %d0-%d1,RT_CTX(%a1)
        move.l  %a0,RT_CTX+32(%a1)
        move.l  12(%sp),RT_CTX+36(%a1)
        move.l  %a1,%a0
        move.l  rt_isp,%sp
        jmp     rt_saved
9:      moveq   #1,%d0
        move.l  %d0,rt_until
        jra     3b
        .size   rt_tick,.-rt_tick

/* the jog's quadrature, every tick (panel.c reads panel_jog_cnt; panel_jog_st = {A, its candidate, the edges}, A as
 * 0 / -1).  A's new level counts when the next sample has it too; one detent = two edges of A the same way (measured:
 * one click moved lists by two).  The edges: +-1 after one, a turn the other way starts again from its first. */
jog:    move.l  GPIO_RD,%d0
        lea     panel_jog_st,%a0
        smi     %d1
        extb.l  %d1                             /* A: 0 / -1 */
        cmp.l   (%a0),%d1
        jeq     9f
        cmp.l   4(%a0),%d1
        jeq     1f
        move.l  %d1,4(%a0)                      /* a new level: the candidate */
9:      rts
1:      move.l  %d1,(%a0)                       /* A changed: back (-1) when A == B, on (+1) when not */
        move.l  %d0,%d1
        lsl.l   #8,%d1                          /* B to bit 31 */
        eor.l   %d0,%d1
        spl     %d1
        extb.l  %d1                             /* A == B: -1, else 0 */
        add.l   %d1,%d1
        addq.l  #1,%d1                          /* the step: -1 / +1 */
        move.l  8(%a0),%d0
        add.l   %d1,%d0
        jne     2f
        move.l  %d1,%d0                         /* it turned: the first edge the other way */
2:      btst    #0,%d0
        jne     3f
        add.l   %d1,panel_jog_cnt               /* +-2: a detent */
        moveq   #0,%d0
3:      move.l  %d0,8(%a0)
        rts

/* d0 = one bit of rt_ready -> a0 = its task: the de Bruijn hash (rtos.h RT_HASH), x4 */
tcb_of: mulu.w  #0x0F65,%d0
        lsr.l   #8,%d0
        lsr.l   #2,%d0
        andi.l  #60,%d0
        lea     rt_tcb,%a0
        move.l  (%a0,%d0.l),%a0
        rts

/* should another task run?  Z clear: yes (not while locked: rt_unlock_all looks then; a task waiting for a mutex:
 * the dispatch picks).  d0 a0 lost */
want:   tst.l   rt_lock
        jne     8f
        move.l  rt_ready,%d0
        jeq     9f
        neg.l   %d0
        and.l   rt_ready,%d0
        jbsr    tcb_of
        tst.l   RT_MTX(%a0)
        jne     9f
        cmp.l   rt_cur,%a0
        jeq     9f
        rts                                     /* (Z clear) */
8:      moveq   #0,%d0                          /* Z set: no */
9:      rts

/* a0's wait is over: off rt_sleep and what it waited on, back in rt_ready unless suspended */
unwait: move.l  RT_BIT(%a0),%d0
        not.l   %d0
        and.l   %d0,rt_sleep
        tst.l   RT_WQ(%a0)
        jeq     1f
        move.l  RT_WQ(%a0),%a1
        and.l   %d0,(%a1)
        clr.l   RT_WQ(%a0)
1:      clr.l   RT_MTX(%a0)
        bclr    #0,RT_FLAGS(%a0)
        btst    #1,RT_FLAGS(%a0)
        jne     2f
        not.l   %d0
        or.l    %d0,rt_ready
2:      rts

/* ------------------------------------------------------------------------------------------------------------ */
        .section .text.rt_switch,"ax"
rt_switch:                                      /* (the section's name for tools/rtsram.py) */

/* block: a0 off rt_ready, then sleep: d0 ticks on rt_sleep (portMAX_DELAY: none), rt_until brought down to it */
block:  move.l  %d0,%a1
        move.l  RT_BIT(%a0),%d0
        not.l   %d0
        and.l   %d0,rt_ready
        move.l  %a1,%d0
sleep:  addq.l  #1,%d0
        jeq     9f                              /* portMAX_DELAY */
        subq.l  #1,%d0
        jpl     1f
        move.l  #0x7FFFFFFF,%d0
1:      cmp.l   rt_until,%d0
        jcc     2f
        move.l  %d0,rt_until
2:      add.l   rt_ticks,%d0
        move.l  %d0,RT_WAKE(%a0)
        move.l  RT_BIT(%a0),%d0
        or.l    %d0,rt_sleep
9:      rts

/* TRAP #14 (rt_yield): the running task gives the CPU up, at the mask it had (rte gives it back) */
        .type   rt_trap,@function
rt_trap:
        move.w  #0x2300,%sr
        move.l  rt_cur,%a0
        movem.l %d2-%d7,RT_CTX+8(%a0)
        movem.l %a2-%a6,RT_CTX+40(%a0)
rt_saved:                                       /* a0: the task, its context saved, SP on its frame */
        move.l  %sp,(%a0)                       /* RT_SP */
rt_dispatch:                                    /* IPL 3; no register holds anything */
        move.l  rt_ready,%d0
        jeq     rt_none
        neg.l   %d0
        and.l   rt_ready,%d0                    /* the lowest bit: the top priority */
        jsr     tcb_of
        tst.l   RT_MTX(%a0)
        jne     rt_proxy                        /* it waits for a mutex */
rt_run:                                         /* a0: the task to run */
#if defined(DM_TEST) || defined(DM_RTSTATS)
        move.l  %a0,-(%sp)
        jsr     rt_account                      /* (RT_STATS) the time to the task leaving, its stack's bounds */
        move.l  (%sp)+,%a0
#endif
        move.l  %a0,rt_cur
        btst    #2,RT_FLAGS(%a0)
        jeq     rt_load                         /* RT_NOMAC */
        cmp.l   rt_mac,%a0
        jne     rt_macsw                        /* the EMAC holds another task's registers */
rt_load:
        move.l  (%a0),%sp
        movem.l RT_CTX(%a0),%d0-%d7
        movem.l RT_CTX+36(%a0),%a1-%a6
        move.l  RT_CTX+32(%a0),%a0
        rte
rt_proxy:                                       /* the mutex's owner runs in its place, or the next bit */
        jsr     rt_pick
        move.l  %d0,%a0
        tst.l   %d0
        jne     rt_run
rt_none:                                        /* nothing to run */
#if defined(DM_TEST) || defined(DM_RTSTATS)
        jsr     rt_account
#endif
        clr.l   rt_cur
        lea     rt_kstack+KSTACK,%sp
        move.w  #0x2000,%sr
        .size   rt_trap,.-rt_trap
/* the idle loop: no task, no stack of its own (interrupts on rt_kstack); the tick leaves it when a task wakes.  Its
 * passes are the CPU logs' free spins (rt_idle_n: no spinning task) */
        .type   rt_idle,@function
rt_idle:
1:      addq.l  #1,rt_idle_n
        jra     1b
        .size   rt_idle,.-rt_idle

/* the EMAC to the task in a0: the registers into the last user's block, its own in */
rt_macsw:
        move.l  rt_mac,%d1
        move.l  %a0,rt_mac
        tst.l   %d1
        jeq     1f
        move.l  %d1,%a1
        move.l  %macsr,%d0
        move.l  #0,%macsr                       /* integer mode: the accumulators read raw */
        move.l  %acc0,%d1
        move.l  %acc1,%d2
        move.l  %acc2,%d3
        move.l  %acc3,%d4
        move.l  %accext01,%d5
        move.l  %accext23,%d6
        move.l  %mask,%d7
        movem.l %d0-%d7,RT_EMAC(%a1)
1:      movem.l RT_EMAC(%a0),%d0-%d7
        move.l  #0,%macsr
        move.l  %d1,%acc0
        move.l  %d2,%acc1
        move.l  %d3,%acc2
        move.l  %d4,%acc3
        move.l  %d5,%accext01
        move.l  %d6,%accext23
        move.l  %d7,%mask
        move.l  %d0,%macsr
        jra     rt_load

/* int32_t rt_delay_until(uint32_t *prev, uint32_t inc): FreeRTOS's xTaskDelayUntil (*prev += inc; a wait when that
 * is still ahead: the signed difference, the tick count may wrap).  void rt_delay(uint32_t ticks): the same wait
 * from now; 0 = a yield; before the start, nothing. */
        .type   rt_delay_until,@function
rt_delay_until:
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        move.l  4(%sp),%a1
        move.l  (%a1),%d0
        add.l   8(%sp),%d0
        move.l  %d0,(%a1)
        sub.l   rt_ticks,%d0
        jgt     1f
        move.w  %d1,%sr                         /* already due: no wait */
        moveq   #0,%d0
        rts
        .type   rt_delay,@function
rt_delay:
        move.l  rt_cur,%d0
        jeq     9f
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        move.l  4(%sp),%d0
        jeq     2f
1:      move.l  rt_cur,%a0
        jbsr    block
2:      move.l  %d1,-(%sp)
        trap    #14
        move.l  (%sp)+,%d1
        move.w  %d1,%sr
        moveq   #1,%d0
9:      rts
        .size   rt_delay_until,.-rt_delay_until

/* ------------------------------------------------------------------------------------------------------------ */
        .section .text.rt_api,"ax"
rt_api:                                         /* (the section's name for tools/rtsram.py) */

/* the C half's: rt_unwait(t), rt_sleep_on(t, timeout) (the timeout only: a mutex's waiter keeps its bit) */
        .type   rt_unwait,@function
rt_unwait:
        move.l  4(%sp),%a0
        jmp     unwait
        .size   rt_unwait,.-rt_unwait
        .type   rt_sleep_on,@function
rt_sleep_on:
        move.l  4(%sp),%a0
        move.l  8(%sp),%d0
        jmp     sleep
        .size   rt_sleep_on,.-rt_sleep_on

/* (IPL 4, a task) a switch now when another task should run; d1 kept, d0 = 1 when it switched.  (want's test
 * inline: a jsr from a task pushes on its stack, SDRAM: +48 cycles a notification, RTBENCH emulator) */
        .type   rt_check,@function
rt_check:
        tst.l   rt_cur
        jeq     9f                              /* before the start */
        tst.l   rt_lock
        jne     9f
        move.l  rt_ready,%d0
        jeq     8f
        neg.l   %d0
        and.l   rt_ready,%d0
        mulu.w  #0x0F65,%d0                     /* tcb_of */
        lsr.l   #8,%d0
        lsr.l   #2,%d0
        andi.l  #60,%d0
        lea     rt_tcb,%a0
        move.l  (%a0,%d0.l),%a0
        tst.l   RT_MTX(%a0)
        jne     8f
        cmp.l   rt_cur,%a0
        jeq     9f
8:      move.l  %d1,-(%sp)
        trap    #14
        move.l  (%sp)+,%d1
        moveq   #1,%d0
        rts
9:      moveq   #0,%d0
        rts
        .size   rt_check,.-rt_check

/* (2.1) the notifications in a section of their own: a port with no task notifications (the drum machine, JT-4000,
 * ECHOFIELD) drops them (--gc-sections, 112 B of SRAM; tools/kcheck.py found them); rtsram moves it with rt_api */
        .section .text.rt_notify,"ax"
rt_notify:                                      /* (the section's name for tools/rtsram.py) */

/* uint32_t rt_notify_take(int clear, uint32_t timeout) */
        .type   rt_notify_take,@function
rt_notify_take:
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        move.l  rt_cur,%a0
        tst.l   RT_NOTIFY(%a0)
        jne     2f
        move.l  8(%sp),%d0
        jeq     2f                              /* no wait */
        bset    #0,RT_FLAGS(%a0)                /* RT_F_WN */
        jsr     block
        move.l  %d1,-(%sp)
        trap    #14
        move.l  (%sp)+,%d1
        move.l  rt_cur,%a0
2:      move.l  RT_NOTIFY(%a0),%d0
        jeq     3f
        tst.l   4(%sp)
        jne     4f
        subq.l  #1,RT_NOTIFY(%a0)
        jra     3f
4:      clr.l   RT_NOTIFY(%a0)
3:      move.w  %d1,%sr
        rts
        .size   rt_notify_take,.-rt_notify_take

/* void rt_notify_give(rt_task *t) */
        .type   rt_notify_give,@function
rt_notify_give:
        move.l  4(%sp),%a0
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        addq.l  #1,RT_NOTIFY(%a0)
        bclr    #0,RT_FLAGS(%a0)                /* it was waiting for one? */
        jeq     9f
        jsr     unwait
        jsr     rt_check
9:      move.w  %d1,%sr
        rts
        .size   rt_notify_give,.-rt_notify_give

        .section .text.rt_api,"ax"

/* long rt_sem_take(rt_sem *s, uint32_t timeout): a free mutex, a given binary semaphore here; a wait in rt.c */
        .type   rt_sem_take,@function
rt_sem_take:
        move.l  4(%sp),%a0
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        tst.b   8(%a0)                          /* kind */
        jne     2f
        tst.l   (%a0)                           /* owner */
        jne     5f
        move.l  rt_cur,(%a0)                    /* (before the start: NULL, the mutex stays free) */
        jra     4f
2:      tst.b   9(%a0)                          /* count */
        jeq     5f
        clr.b   9(%a0)
4:      move.w  %d1,%sr
        moveq   #1,%d0
        rts
5:      move.w  %d1,%sr
        jmp     rt_sem_take_slow
        .size   rt_sem_take,.-rt_sem_take

/* long rt_sem_give(rt_sem *s): nobody waiting here; a hand-over in rt.c */
        .type   rt_sem_give,@function
rt_sem_give:
        move.l  4(%sp),%a0
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        tst.l   4(%a0)                          /* waiters */
        jne     5f
        tst.b   8(%a0)
        jne     2f
        move.l  rt_cur,%d0
        cmp.l   (%a0),%d0
        jne     5f                              /* not the owner: rt.c says no */
        clr.l   (%a0)
        jra     4f
2:      moveq   #1,%d0
        move.b  %d0,9(%a0)
4:      move.w  %d1,%sr
        moveq   #1,%d0
        rts
5:      move.w  %d1,%sr
        jmp     rt_sem_give_slow
        .size   rt_sem_give,.-rt_sem_give

/* long rt_unlock_all(void): xTaskResumeAll; 1 = it switched */
        .type   rt_unlock_all,@function
rt_unlock_all:
        move.w  %sr,%d1
        move.w  #0x2400,%sr
        moveq   #0,%d0
        subq.l  #1,rt_lock
        jne     9f
        jbsr    rt_check
9:      move.w  %d1,%sr
        rts
        .size   rt_unlock_all,.-rt_unlock_all

/* rt_start (rt.c): the first task */
        .type   rt_go,@function
rt_go:
        move.w  #0x2300,%sr
        jmp     rt_dispatch
        .size   rt_go,.-rt_go

        .end
