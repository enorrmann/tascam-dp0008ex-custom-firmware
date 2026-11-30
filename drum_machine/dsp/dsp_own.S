/*
 * Own program for the DP-008EX effects DSP (second ColdFire, no RAM of its
 * own).  Loaded by the DSP's resident loader as "part 0": exactly 0x20d8
 * bytes at DSP 0x708ac0; the loader jumps to 0x708c38 as soon as it is in.
 *
 * It only routes audio, in hardware.  Measured on the unit (v0.45): the
 * DSP's IIS1 receiver hears the codec ADC (same data as the main CPU's
 * IIS1 receiver) and its IIS2 transmitter goes to the main CPU's IIS3
 * receiver.  So: IIS1 TX (codec DAC) = IIS3 RcvData, IIS2 TX (back to the
 * main CPU, for measuring) = IIS4 RcvData
 * (MCF5249 UM table 17-7, TXSOURCE 100 = IIS1 RcvData), clocked by the
 * main CPU (CLOCKSEL 0000 = SCLK/LRCK inputs).  Then it idles, servicing the
 * software watchdog and toggling GPIO_OUT bit 1 (seen by the main CPU as
 * GPIO_INT_STAT bit 1 edges) as a heartbeat, and listens on the UART for a
 * larger program (second-stage loader, rx_byte below).
 */
        .text
        .org    0x178                   /* 0x708c38 - 0x708ac0 */
entry:
        move.w  #0x2700,%sr             /* no interrupts: the loader's UART is done */
        lea     0x80000000,%a0          /* MBAR2 */
        move.l  #0x8090,%d0             /* IIS3, IIS4 receivers: follow IIS1 (as stock) */
        move.l  %d0,0x18(%a0)
        move.l  %d0,0x1c(%a0)
        move.l  #0x0c90,%d0             /* IIS1: FIFO reset, slave, TX = IIS1 rcv */
        move.l  %d0,0x10(%a0)
        move.l  #0x0490,%d0             /* same, FIFO running */
        move.l  %d0,0x10(%a0)
        move.l  #0x8d90,%d0             /* IIS2: FIFO reset, follow IIS1, TX = IIS3 rcv */
        move.l  %d0,0x14(%a0)
        move.l  #0x8590,%d0             /* same, FIFO running */
        move.l  %d0,0x14(%a0)
        move.w  #0x17dc,%d0             /* AUDIOGLOB as the stock DSP program */
        move.w  %d0,0xce(%a0)
        clr.l   0x54(%a0)               /* first long-word into PDOR2 */
        lea     0x40000003,%a1          /* MBAR SWSR */
        lea     0x40000000,%a2          /* MBAR (UARTs) */
        lea     LDR,%a4                 /* loader scratch (see below) */
        clr.l   (%a4)
        clr.l   4(%a4)
        clr.l   8(%a4)
        moveq   #-1,%d0
        move.l  %d0,12(%a4)             /* UART that delivered a program: none */
        moveq   #0x55,%d3
        move.l  #0xaa,%d4
        moveq   #0,%d2
        moveq   #0,%d5                  /* loader state */
loop:
        move.b  %d3,(%a1)               /* service the software watchdog */
        move.b  %d4,(%a1)
        move.b  0x1c4(%a2),%d0          /* UART0 USR: RXRDY? */
        btst    #0,%d0
        beq.s   1f
        moveq   #0,%d1
        move.b  0x1cc(%a2),%d0          /* URB0 */
        bsr     rx_byte
1:      move.b  0x204(%a2),%d0          /* UART1 USR: RXRDY? */
        btst    #0,%d0
        beq.s   2f
        moveq   #1,%d1
        move.b  0x20c(%a2),%d0          /* URB1 */
        bsr     rx_byte
2:      addq.l  #1,%d2
        move.l  %d2,%d0
        andi.l  #0x3ffff,%d0
        bne.s   loop
        move.l  4(%a0),%d0              /* heartbeat: toggle GPIO_OUT bit 1 */
        eori.l  #2,%d0
        move.l  %d0,4(%a0)
        bra.s   loop

/*
 * Second-stage loader (kernel 1.07): a program sent over the UART link
 *   A5 5A 4C  len(4, BE)  addr(4, BE)  data[len]  sum16(2, BE) of data
 * is stored at addr and started there, once the sum matches.  addr..addr+len
 * must lie in 0x70B000..0x70F000 (above this program, below the probe's
 * stack).  Bytes from either UART feed the same state machine, so it works
 * whichever one is wired to the main CPU; the one that completed the load
 * is left at LDR+12 (0 or 1) for the new program.  Anything else on the
 * link (the main CPU's log text) is ignored.
 * In: d0 byte, d1 UART.  State d5, data pointer a3, count d6, sum d7.
 * LDR: +0 len, +4 addr, +8 sum high byte, +12 UART.
 */
rx_byte:
        andi.l  #0xff,%d0
        cmpi.l  #11,%d5
        beq.w   rx_data
        tst.l   %d5
        bne.s   rx_s1
        cmpi.l  #0xa5,%d0
        bne.w   rx_rts
        moveq   #1,%d5
rx_rts: rts
rx_s1:  cmpi.l  #1,%d5
        bne.s   rx_s2
        cmpi.l  #0x5a,%d0
        bne.s   rx_restart
        moveq   #2,%d5
        rts
rx_s2:  cmpi.l  #2,%d5
        bne.s   rx_len
        cmpi.l  #0x4c,%d0
        bne.s   rx_restart
        moveq   #3,%d5
        clr.l   (%a4)
        clr.l   4(%a4)
        rts
rx_restart:                             /* wrong byte: maybe a new start */
        moveq   #0,%d5
        cmpi.l  #0xa5,%d0
        bne.w   rx_rts
        moveq   #1,%d5
        rts
rx_len: cmpi.l  #7,%d5                  /* states 3..6: length */
        bcc.s   rx_addr
        move.l  (%a4),%d1
        lsl.l   #8,%d1
        or.l    %d0,%d1
        move.l  %d1,(%a4)
        addq.l  #1,%d5
        rts
rx_addr: cmpi.l #11,%d5                 /* states 7..10: address */
        bcc.w   rx_sum
        move.l  4(%a4),%d1
        lsl.l   #8,%d1
        or.l    %d0,%d1
        move.l  %d1,4(%a4)
        addq.l  #1,%d5
        cmpi.l  #11,%d5
        bne.w   rx_rts
        move.l  4(%a4),%d1              /* header complete: check the range */
        cmpi.l  #0x70b000,%d1
        bcs.s   rx_bad
        move.l  (%a4),%d6
        beq.s   rx_bad
        cmpi.l  #0x4000,%d6
        bhi.s   rx_bad
        add.l   %d6,%d1
        cmpi.l  #0x70f000,%d1
        bhi.s   rx_bad
        movea.l 4(%a4),%a3
        moveq   #0,%d7
        rts
rx_bad: moveq   #0,%d5
        rts
rx_data:
        move.b  %d0,(%a3)+
        add.l   %d0,%d7
        subq.l  #1,%d6
        bne.w   rx_rts
        moveq   #12,%d5
        rts
rx_sum: cmpi.l  #12,%d5
        bne.s   rx_sum2
        move.l  %d0,8(%a4)
        moveq   #13,%d5
        rts
rx_sum2:
        move.l  8(%a4),%d6
        lsl.l   #8,%d6
        or.l    %d0,%d6
        andi.l  #0xffff,%d7
        moveq   #0,%d5
        cmp.l   %d6,%d7
        bne.w   rx_rts
        move.l  %d1,12(%a4)             /* d1 still holds the UART number */
        movea.l 4(%a4),%a3
        jmp     (%a3)                   /* never returns */

        .set    LDR, 0x70af00           /* scratch after this program (ends 0x70ab98) */
        .org    0x20d8                  /* the loader only accepts this length */
