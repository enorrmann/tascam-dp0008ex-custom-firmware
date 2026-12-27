/*
 * kboot: hook on FUN_0003314c + kernel launcher + kernel payload.
 * usbprobe's copy (via SLOOP's) (from echofield/kboot) of drum_machine/kernel/kboot/kboot.S: the payload is
 * LZ4-compressed (jt4000/tools/mkpayload_lz.py writes payload.inc: size,
 * checksum, raw size, path) and inflated to KBASE by kboot_unlz (unlz.c).
 */
#include "payload.inc"

#define KBASE 0x00600000

/* --- hook: the first 8 bytes of FUN_0003314c --- */
        .section .at.0x3314c,"ax"
        jmp     kboot_entry
        nop

/* --- everything below goes to the app extension (ext = true) --- */
        .text
        .global kboot_entry
kboot_entry:
        moveq   #0,%d0
        move.b  7(%sp),%d0              /* mode argument (byte, upper bits 0) */
        bne.s   2f
        jsr     kboot_check             /* mode 0: starts the kernel if F1+F4 are held */
        bra.s   1f
2:      cmpi.l  #2,%d0                  /* mode 2 = UPDATE combo query */
        bne.s   1f
        jsr     kboot_update_requested  /* kernel menu asked for UPDATE MODE? */
        tst.l   %d0
        beq.s   1f
        moveq   #1,%d0                  /* yes: "REPEAT + UN/REDO held" */
        rts
1:      link.w  %fp,#-28                /* displaced instructions */
        movem.l %d2-%d5/%a2-%a4,(%sp)
        jmp     0x33154

/*
 * Called from the stock early init (FUN_0003314c mode 0).  Verify the
 * payload where the flash loader put it (nothing touched yet), then mask
 * everything, stop DMA, inflate it to KBASE and start it.  On a bad checksum
 * return to the stock firmware unchanged.
 */
        .global kboot_launch
kboot_launch:
        move.l  %d2,-(%sp)
        lea     kernel_payload,%a0
        move.l  #KPAYLOAD_WORDS,%d0
        moveq   #0,%d1
2:      move.l  (%a0)+,%d2
        add.l   %d2,%d1
        subq.l  #1,%d0
        bne.s   2b
        cmp.l   #KPAYLOAD_SUM,%d1
        beq.s   3f
        move.l  (%sp)+,%d2
        rts                             /* corrupt: keep booting TASCAM */
3:      move.w  #0x2700,%sr             /* leaving the stock firmware for good */
        lea     0x40000308,%a0          /* stop DMA 0-3: DCR = 0, DSR = DONE */
        moveq   #4,%d0
        moveq   #1,%d1
5:      clr.l   (%a0)
        move.b  %d1,8(%a0)
        lea     0x40(%a0),%a0
        subq.l  #1,%d0
        bne.s   5b
        pea     KBASE+KPAYLOAD_RAW      /* inflate it (LZ4) to KBASE */
        pea     KBASE
        pea     kernel_payload
        jsr     kboot_unlz
        move.l  #0x81000500,%d0         /* same CACR as the flash loader: */
        movec   %d0,%cacr               /* enable + invalidate the cache */
        nop
        move.l  KBASE,%sp               /* start it like a reset */
        move.l  KBASE+4,%a0
        jmp     (%a0)

/* --- the kernel image (opaque blob, see fwkit build.py) --- */
        .section .ext.payload,"a"
        .balign 4
        .global kernel_payload
kernel_payload:
        .incbin KPAYLOAD_PATH
        .balign 4
