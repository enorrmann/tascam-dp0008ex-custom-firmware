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
        .long   rt_tick                 /* 27 level 3 autovector: TIMER1 tick (rtos/rt_cf.S) */
        .rept   18                      /* 28..45 */
        .long   exc_default
        .endr
        .long   rt_trap                 /* 46 TRAP #14: a task switch (rtos/rt_cf.S) */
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
#ifdef DM_NOLOG
        .long   0                       /* flags (IMG_LOG, kernel.h) */
#else
        .long   1                       /* a build with the log: the launcher writes its own too */
#endif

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
        .global kernel_vbr
kernel_vbr:                             /* (1.61) the live vector table (board.h) */
        .long   _vectors
/* (1.61) The vector table's copy, for SRAM0 at 0xA0000000 (tools/rtsram.py moves it to .sram.vbr when SRAM0 has
 * room): every interrupt reads its vector there, ~24 cycles off the SDRAM.  (2.1) 69 vectors, up to the highest this
 * kernel arms (68, the stock audio's; cpu.c clears INTERRUPTEN and GPIO_INT_EN at boot), and the scheduler's state in
 * the ones the MCF5249 never takes (UM Table 3-6: 0-1 only at reset, 6-7, 13, 16-23 and 48-63 reserved): 276 B
 * where 512 held 128 vectors, the hottest variables in SRAM with it.  Where SRAM0 has no room the block goes, as data,
 * where tools/rtsram.py finds some, and the VBR stays on the SDRAM table (_vectors, all 256). */
#define VBR_N   69
        .section .bss.vbr_sram,"aw",@nobits
        .balign 4
        .global vbr_sram, rt_crit, rt_idle_n, rt_pdiv
        .global rt_ready, rt_cur, rt_ticks, rt_until, rt_isp, rt_mac, rt_lock, rt_sleep, rt_tcb
vbr_sram:
rt_crit:        .skip   4               /*  0 taskENTER_CRITICAL's count */
rt_idle_n:      .skip   4               /*  1 the idle loop's passes */
                .skip   16              /*  2-5 */
rt_pdiv:        .skip   4               /*  6 the tick's count to the panel's scan */
                .skip   24              /*  7-12 (7 free) */
                .skip   4               /* 13 (free) */
                .skip   8               /* 14-15 */
rt_ready:       .skip   4               /* 16 the ready tasks' bits */
rt_cur:         .skip   4               /* 17 the running task */
rt_ticks:       .skip   4               /* 18 */
rt_until:       .skip   4               /* 19 ticks to the next timeout */
rt_isp:         .skip   4               /* 20 the tick: the SP it came on */
rt_mac:         .skip   4               /* 21 whose registers the EMAC holds */
rt_lock:        .skip   4               /* 22 vTaskSuspendAll's count */
rt_sleep:       .skip   4               /* 23 the sleeping tasks' bits */
                .skip   96              /* 24-47: spurious, autovectors, traps */
rt_tcb:         .skip   64              /* 48-63 the bit -> task table (rtos.h RT_HASH) */
                .skip   20              /* 64-68 */
        .size   vbr_sram,.-vbr_sram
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
        /* (1.61) the vector table into SRAM0 when tools/rtsram.py gave vbr_sram its place at 0xA0000000 (above);
         * (2.1) only the vectors, around the scheduler's state: 2-5, 8-12, 14-15, 24-47, 64-68.  kernel_vbr tells
         * the vbr[n] = handler writes where it is. */
        lea     vbr_sram,%a1
        cmpa.l  #0xA0000000,%a1
        bne.s   8f
        lea     vranges,%a2
9:      move.l  (%a2)+,%d1                      /* the first vector of a range, x4; 0: the end */
        beq.s   10f
        lea     _vectors,%a0
        adda.l  %d1,%a0
        lea     vbr_sram,%a1
        adda.l  %d1,%a1
        move.l  (%a2)+,%d1                      /* how many */
11:     move.l  (%a0)+,(%a1)+
        subq.l  #1,%d1
        bne.s   11b
        bra.s   9b
10:     move.l  #0xA0000000,%d0
        movec   %d0,%vbr
        move.l  %d0,kernel_vbr
8:
        /* (1.61) clear what tools/rtsram.py moved from .bss into SRAM1's NOLOAD areas (kernel.ld _rtz_*) */
        lea     _rtz_sram1_start,%a0
        lea     _rtz_sram1_end,%a1
        bsr.s   clr_range
        lea     _rtz_sram1m_start,%a0
        lea     _rtz_sram1m_end,%a1
        bsr.s   clr_range
        lea     _rtz_sram1hi_start,%a0
        lea     _rtz_sram1hi_end,%a1
        bsr.s   clr_range
        /* clear .bss */
        lea     _bss_start,%a0
        lea     _bss_end,%a1
        bsr.s   clr_range
        jsr     main
3:      bra.s   3b

        .balign 4
vranges:                                /* (2.1) the vectors vbr_sram holds: {first x 4, how many} */
        .long   2*4, 4, 8*4, 5, 14*4, 2, 24*4, 24, 64*4, VBR_N-64, 0

/* clear the longs from a0 up to a1 */
clr_range:
1:      cmpa.l  %a1,%a0
        bcc.s   2f
        clr.l   (%a0)+
        bra.s   1b
2:      rts

/* Any unexpected exception: save d0-a6 below the frame, show it.  (1.60) The report runs on the reset stack (8 KB,
 * unused once the scheduler runs): the fault may come on the level-6 interrupts' 160-byte stack (audio.c ISR6_ENTRY)
 * or on a task's stack that ran over; regs points at what was saved where it came.  A fault at boot, on the reset
 * stack already, stays where it is (moving to its top would write over the registers). */
        .text
        .global exc_default
exc_default:
        move.w  #0x2700,%sr
        lea     -60(%sp),%sp
        movem.l %d0-%fp,(%sp)
        move.l  %sp,%a0
        cmpa.l  #_stack_bottom,%a0
        bcs.s   8f
        cmpa.l  #_stack_top,%a0
        bcs.s   9f
8:      lea     _stack_top,%sp
9:      move.l  %a0,-(%sp)
        jsr     panic_exception
4:      bra.s   4b

        .end
