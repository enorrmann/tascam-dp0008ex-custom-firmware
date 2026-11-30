/*
 * DSP probe (kernel 1.07): entry, configuration block, exception handlers.
 * Loaded by the second-stage loader of dsp_own.S at DSP 0x70B000.
 */
        .text
        .global _start
_start:
        bra.w   entry
        .org    0x10
        .global probe_cfg
probe_cfg:                              /* patched by the main CPU before sending */
        .long   0                       /* +0  magic "PCFG" */
        .long   0                       /* +4  signature seed (main SDRAM 0x5F0000) */
        .long   0, 0, 0, 0              /* +8  main SDRAM words 0x0..0xC */
        .long   0, 0                    /* +24 reserved */

entry:
        move.w  #0x2700,%sr
        lea     0x70f800,%sp            /* own stack 0x70F000..0x70F800 */
        move.l  #0x700000,%d0           /* VBR must be 1 MB aligned: the only choice in SRAM */
        movec   %d0,%vbr
        lea     0x700000,%a0
        lea     exc_catch,%a1
        moveq   #2,%d0                  /* vectors 2 (access), 3 (address), 4 (illegal), */
1:      move.l  %a1,(%a0,%d0.l*4)       /* 5..9, 10 (line A), 11 (line F) */
        addq.l  #1,%d0
        cmpi.l  #12,%d0
        bne.s   1b
        moveq   #24,%d0                 /* 24..31 (spurious + autovectors), never expected */
2:      move.l  %a1,(%a0,%d0.l*4)
        addq.l  #1,%d0
        cmpi.l  #32,%d0
        bne.s   2b
        jsr     probe_main
3:      bra.s   3b

/*
 * Any exception: count it, keep the format/vector word and the faulting PC,
 * and resume at exc_resume (set just before each risky instruction).
 * ColdFire frame: (sp) = format/FS/vector + SR, 4(sp) = PC.
 */
        .global exc_catch, exc_resume, exc_count, exc_fmt, exc_pc
exc_catch:
        move.l  %d0,-(%sp)              /* frame now at 4(sp) */
        addq.l  #1,exc_count
        move.l  4(%sp),%d0
        move.l  %d0,exc_fmt
        move.l  8(%sp),%d0
        move.l  %d0,exc_pc
        move.l  exc_resume,%d0
        move.l  %d0,8(%sp)
        move.l  (%sp)+,%d0
        rte

/* uint32_t probe_rd(uint32_t addr): read a long word; exc_count tells if it faulted */
        .global probe_rd
probe_rd:
        move.l  4(%sp),%a0
        moveq   #0,%d0
        lea     9f,%a1
        move.l  %a1,exc_resume
        move.l  (%a0),%d0
        nop
9:      rts

/* EMAC check: ACC0 = a*b (16x16 signed integer, MACSR = 0), returned;
 * exc_count != 0 afterwards = no EMAC (line A / illegal instruction). */
        .global emac_mul
emac_mul:
        move.l  4(%sp),%d1
        move.l  8(%sp),%d2
        moveq   #0,%d0
        lea     9f,%a1
        move.l  %a1,exc_resume
        move.l  #0,%macsr
        move.l  #0,%acc0
        mac.w   %d1l,%d2l,%acc0
        move.l  %acc0,%d0
9:      rts

/* n x mac.w (EMAC timing) and n x muls.w; n in 4(sp) */
        .global emac_loop, muls_loop, reg_loop, ram_loop
emac_loop:
        move.l  4(%sp),%d0
        moveq   #3,%d1
        moveq   #5,%d2
        lea     9f,%a1
        move.l  %a1,exc_resume
1:      mac.w   %d1l,%d2l,%acc0
        mac.w   %d1l,%d2l,%acc0
        mac.w   %d1l,%d2l,%acc0
        mac.w   %d1l,%d2l,%acc0
        subq.l  #1,%d0
        bne.s   1b
9:      rts
muls_loop:
        move.l  4(%sp),%d0
        moveq   #3,%d1
        moveq   #5,%d2
1:      muls.w  %d2,%d1
        muls.w  %d2,%d1
        muls.w  %d2,%d1
        muls.w  %d2,%d1
        subq.l  #1,%d0
        bne.s   1b
        rts
reg_loop:                               /* 1 x subq + bne per pass */
        move.l  4(%sp),%d0
1:      subq.l  #1,%d0
        bne.s   1b
        rts
ram_loop:                               /* 4 SRAM long reads per pass; addr in 8(sp) */
        move.l  4(%sp),%d0
        movea.l 8(%sp),%a0
1:      move.l  (%a0),%d1
        move.l  4(%a0),%d1
        move.l  8(%a0),%d1
        move.l  12(%a0),%d1
        subq.l  #1,%d0
        bne.s   1b
        rts

        .bss
        .balign 4
exc_count:  .space 4
exc_fmt:    .space 4
exc_pc:     .space 4
exc_resume: .space 4
