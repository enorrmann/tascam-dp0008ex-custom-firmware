#NO_APP
	.file	"<artificial>"
	.text
#APP
	.section .sram.text,"ax"
	.balign 2
	.global audio_dma_in_isr
	.type   audio_dma_in_isr,@function
audio_dma_in_isr:
	cmpa.l  #rt_kstack,%sp
	jcs     1f
	cmpa.l  #rt_kstack+384,%sp
	jcs     2f
1:	move.l  %sp,rt_kstack+380
	lea     rt_kstack+364,%sp
	jra     3f
2:	move.l  %sp,-4(%sp)
	lea     -20(%sp),%sp
3:	movem.l %d0-%d1/%a0-%a1,(%sp)
	jsr     dma_in_irq
	movem.l (%sp),%d0-%d1/%a0-%a1
	move.l  16(%sp),%sp
	rte
	.size   audio_dma_in_isr,.-audio_dma_in_isr
	.previous
	.section .sram.text,"ax"
	.balign 2
	.global audio_send_isr
	.type   audio_send_isr,@function
audio_send_isr:
	move.l  %a0,send_sv
	lea     send_sv+4,%a0
	movem.l %d0-%d2/%a1,(%a0)
	move.l  s_rd,%d0
	move.l  s_wr,%d1
	sub.l   %d0,%d1
	subq.l  #4,%d1
	cmp.l   #2044,%d1
	jhi     9f
	move.l  %d0,%d1
	and.l   #2047,%d1
	cmp.l   #2044,%d1
	jhi     9f
	addq.l  #4,%d0
	move.l  %d0,s_rd
	lea     send_ring,%a0
	lea     (%a0,%d1.l*4),%a0
	lea     0x80000034,%a1
	moveq   #4,%d0
1:	move.l  (%a0)+,%d1
	move.l  %d1,%d2
	clr.w   %d2
	asr.l   #2,%d2
	move.l  %d2,(%a1)
	swap    %d1
	clr.w   %d1
	asr.l   #2,%d1
	move.l  %d1,16(%a1)
	subq.l  #1,%d0
	jne     1b
	addq.l  #1,audio_send_irqs
	lea     send_sv+4,%a0
	movem.l (%a0),%d0-%d2/%a1
	move.l  send_sv,%a0
	rte
9:	lea     send_sv+4,%a0
	movem.l (%a0),%d0-%d2/%a1
	move.l  send_sv,%a0
	jra     audio_send_isr_c
	.size   audio_send_isr,.-audio_send_isr
	.previous
	.section .text.audio_send_isr_c,"ax"
	.balign 2
	.global audio_send_isr_c
	.type   audio_send_isr_c,@function
audio_send_isr_c:
	cmpa.l  #rt_kstack,%sp
	jcs     1f
	cmpa.l  #rt_kstack+384,%sp
	jcs     2f
1:	move.l  %sp,rt_kstack+380
	lea     rt_kstack+364,%sp
	jra     3f
2:	move.l  %sp,-4(%sp)
	lea     -20(%sp),%sp
3:	movem.l %d0-%d1/%a0-%a1,(%sp)
	jsr     send_irq
	movem.l (%sp),%d0-%d1/%a0-%a1
	move.l  16(%sp),%sp
	rte
	.size   audio_send_isr_c,.-audio_send_isr_c
	.previous
	.section .sram.text.input,"ax"
	.balign 2
	.global audio_input_isr
	.type   audio_input_isr,@function
audio_input_isr:
	move.l  %a0,ain_sv
	lea     ain_sv+4,%a0
	movem.l %d0-%d4/%a1,(%a0)
	lea     0x80000034,%a1
	move.l  100(%a1),%d0
	btst    #0,%d0
	jeq     9f
	move.l  ain_w,%d3
	move.l  %d3,%d0
	and.l   #2047,%d0
	cmp.l   #2045,%d0
	jhi     9f
	lea     ain_ring,%a0
	lea     (%a0,%d0.l*4),%a0
	move.l  (%a1),%d0
	move.l  32(%a1),%d1
	lsl.l   #2,%d0
	lsl.l   #2,%d1
	swap    %d1
	move.w  %d1,%d0
	move.l  %d0,(%a0)+
	move.l  (%a1),%d0
	move.l  32(%a1),%d1
	lsl.l   #2,%d0
	lsl.l   #2,%d1
	swap    %d1
	move.w  %d1,%d0
	move.l  %d0,(%a0)+
	move.l  (%a1),%d0
	move.l  32(%a1),%d1
	move.l  %d0,%d2
	or.l    %d1,%d2
	or.l    %d2,ain_bits
	move.l  %d0,%d2
	add.l   %d2,%d2
	eor.l   %d0,%d2
	move.l  %d1,%d4
	add.l   %d4,%d4
	eor.l   %d1,%d4
	and.l   %d4,%d2
	and.l   %d2,ain_frm
	lsl.l   #2,%d0
	lsl.l   #2,%d1
	swap    %d1
	move.w  %d1,%d0
	move.l  %d0,(%a0)+
	addq.l  #3,%d3
	move.l  %d3,ain_w
	addq.l  #1,audio_input_irqs
	lea     ain_sv+4,%a0
	movem.l (%a0),%d0-%d4/%a1
	move.l  ain_sv,%a0
	rte
9:	lea     ain_sv+4,%a0
	movem.l (%a0),%d0-%d4/%a1
	move.l  ain_sv,%a0
	jra     audio_input_isr_c
	.size   audio_input_isr,.-audio_input_isr
	.previous
	.section .text.audio_input_isr_c,"ax"
	.balign 2
	.global audio_input_isr_c
	.type   audio_input_isr_c,@function
audio_input_isr_c:
	cmpa.l  #rt_kstack,%sp
	jcs     1f
	cmpa.l  #rt_kstack+384,%sp
	jcs     2f
1:	move.l  %sp,rt_kstack+380
	lea     rt_kstack+364,%sp
	jra     3f
2:	move.l  %sp,-4(%sp)
	lea     -20(%sp),%sp
3:	movem.l %d0-%d1/%a0-%a1,(%sp)
	jsr     input_irq
	movem.l (%sp),%d0-%d1/%a0-%a1
	move.l  16(%sp),%sp
	rte
	.size   audio_input_isr_c,.-audio_input_isr_c
	.previous
#NO_APP
	.section	.text.scheduler_running.lto_priv.0,"ax",@progbits
	.align	2
	.type	scheduler_running.lto_priv.0, @function
scheduler_running.lto_priv.0:
	move.b rt_started,%d0
	jeq .L3
	move.l rt_lock,%d0
	tst.l %d0
	seq %d0
	extb.l %d0
	neg.l %d0
.L1:
	rts
.L3:
	clr.l %d0
	jra .L1
	.size	scheduler_running.lto_priv.0, .-scheduler_running.lto_priv.0
	.set	scheduler_running.lto_priv.1,scheduler_running.lto_priv.0
	.set	scheduler_running.lto_priv.2,scheduler_running.lto_priv.0
	.set	scheduler_running.lto_priv.3,scheduler_running.lto_priv.0
	.section	.text.put.lto_priv.0,"ax",@progbits
	.align	2
	.type	put.lto_priv.0, @function
put.lto_priv.0:
	move.l 4(%sp),%a0
	move.l 8(%a0),%d0
	move.l %d0,%a1
	addq.l #1,%a1
	move.l 8(%sp),%d1
	cmp.l 4(%a0),%a1
	jcc .L5
	move.l (%a0),%a1
	move.b %d1,(%a1,%d0.l)
.L5:
	addq.l #1,8(%a0)
	rts
	.size	put.lto_priv.0, .-put.lto_priv.0
	.section	.text.dmac_kick,"ax",@progbits
	.align	2
	.type	dmac_kick, @function
dmac_kick:
	move.l (q_r.lto_priv.0),%d0
	moveq #15,%d1
	lea q,%a0
	and.l %d1,%d0
	move.l %d3,-(%sp)
	moveq #20,%d3
	muls.l %d3,%d0
	move.l %d2,-(%sp)
	move.l 8(%a0,%d0.l),%d1
	cmp.l #65520,%d1
	jls .L7
	move.l #65520,%d1
.L7:
	move.l (%a0,%d0.l),%d2
	moveq #15,%d3
	or.l 4(%a0,%d0.l),%d2
	or.l %d1,%d2
	and.l %d3,%d2
	tst.l %d2
	jeq .L10
	clr.l %d2
.L8:
	clr.l 1073742728
	moveq #1,%d3
	move.b %d3,1073742736
	move.l 4(%a0,%d0.l),%a1
	move.l %a1,1073742720
	move.l (%a0,%d0.l),%d3
	move.l %d3,1073742724
	move.b 1073741836,%d3
	btst #0,%d3
	jne .L11
	move.l %d1,%d3
	swap %d3
	clr.w %d3
.L9:
	move.l %d3,1073742732
	add.l %d1,(%a0,%d0.l)
	add.l %d0,%a0
	moveq #1,%d0
	add.l %d1,4(%a0)
	sub.l %d1,8(%a0)
	moveq #25,%d1
	moveq #18,%d3
	swap %d3
	move.l %d0,(running.lto_priv.0)
	move.l 16(%a0),%d0
	muls.l %d3,%d2
	lsl.l %d1,%d0
	or.l %d2,%d0
	move.l (%sp)+,%d2
	or.l #-2142699520,%d0
	move.l (%sp)+,%d3
	move.l %d0,1073742728
	rts
.L10:
	moveq #3,%d2
	jra .L8
.L11:
	move.l %d1,%d3
	jra .L9
	.size	dmac_kick, .-dmac_kick
	.section	.text.dmac_done,"ax",@progbits
	.align	2
	.type	dmac_done, @function
dmac_done:
	moveq #1,%d1
	move.b 1073742736,%d0
	move.b %d1,1073742736
	moveq #48,%d1
	and.l %d1,%d0
	tst.b %d0
	jeq .L13
	move.l dmac_err,%d0
	addq.l #1,%d0
	move.l %d0,dmac_err
.L13:
	move.l (q_r.lto_priv.0),%d0
	moveq #15,%d1
	lea q,%a0
	and.l %d1,%d0
	moveq #20,%d1
	muls.l %d1,%d0
	tst.l 8(%a0,%d0.l)
	jne .L14
	move.l (q_r.lto_priv.0),%d0
	moveq #15,%d1
	and.l %d1,%d0
	moveq #20,%d1
	muls.l %d1,%d0
	move.l 12(%a0,%d0.l),%d0
	move.l %d0,t_done
	move.l (q_r.lto_priv.0),%d0
	addq.l #1,%d0
	move.l %d0,(q_r.lto_priv.0)
.L14:
	clr.l (running.lto_priv.0)
	move.l (q_r.lto_priv.0),%d1
	move.l (q_w.lto_priv.0),%d0
	cmp.l %d1,%d0
	jeq .L12
	jra dmac_kick
.L12:
	rts
	.size	dmac_done, .-dmac_done
	.section	.text.dma_copy_isr,"ax",@progbits
	.align	2
	.type	dma_copy_isr, @function
dma_copy_isr:
	lea (-16,%sp),%sp
	movem.l #771,(%sp)
	jsr dmac_done
	movem.l (%sp),#771
	lea (16,%sp),%sp
	rte
	.size	dma_copy_isr, .-dma_copy_isr
	.section	.text.dma_copy_wait,"ax",@progbits
	.align	2
	.type	dma_copy_wait, @function
dma_copy_wait:
	lea (-16,%sp),%sp
	movem.l #1052,(%sp)
	move.l 20(%sp),%d2
	lea dmac_done,%a2
	move.l rt_ticks,%d3
	tst.l %d2
	jne .L21
.L26:
	clr.l %d0
.L20:
	movem.l (%sp),#1052
	lea (16,%sp),%sp
	rts
.L21:
	move.l t_done,%d0
	sub.l %d2,%d0
	jpl .L26
	moveq #64,%d0
.L23:
#APP
| 145 "../drum_machine/kernel/src/dmacopy.c" 1
	nop
| 0 "" 2
#NO_APP
	subq.l #1,%d0
	tst.l %d0
	jne .L23
#APP
| 146 "../drum_machine/kernel/src/dmacopy.c" 1
	move.w %sr,%d0
| 0 "" 2
#NO_APP
	and.l #1536,%d0
	tst.l %d0
	jeq .L24
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d4
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l (running.lto_priv.0),%d0
	tst.l %d0
	jeq .L25
	move.b 1073742736,%d0
	btst #0,%d0
	jeq .L25
	jsr (%a2)
.L25:
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d4,%sr
| 0 "" 2
#NO_APP
.L24:
	moveq #100,%d1
	move.l rt_ticks,%d0
	sub.l %d3,%d0
	cmp.l %d0,%d1
	jcc .L21
	move.l dmac_err,%d0
	addq.l #1,%d0
	move.l %d0,dmac_err
	moveq #-1,%d0
	jra .L20
	.size	dma_copy_wait, .-dma_copy_wait
	.section	.text.qsetup,"ax",@progbits
	.align	2
	.type	qsetup, @function
qsetup:
	move.l 4(%sp),%d0
	cmp.l (cur.lto_priv.0).l,%d0
	jeq .L39
	moveq #6,%d1
	muls.l %d0,%d1
	lea setup,%a0
	move.w (%a0,%d1.l),%a1
	add.l %d1,%a0
	move.w 2(%a0),%d1
	move.w %a1,1073742848
	move.w 4(%a0),%a0
	move.w %d1,1073742852
	moveq #32,%d1
	move.w %d1,1073742864
	moveq #16,%d1
.L41:
	subq.l #1,%d1
	move.w %a0,1073742868
	tst.l %d1
	jne .L41
	move.l %d0,(cur.lto_priv.0)
.L39:
	rts
	.size	qsetup, .-qsetup
	.section	.text.start_next,"ax",@progbits
	.align	2
	.type	start_next, @function
start_next:
	move.l led_word,%d0
	move.l %d2,-(%sp)
	tst.l %d0
	jeq .L44
	move.l led_word,%d2
	pea 2.w
	clr.l led_word
	jsr qsetup
	addq.l #4,%sp
	move.w #4096,%d0
	move.w %d0,1073742856
	clr.w %d0
	move.w %d0,1073742864
	move.w #257,%d0
	move.w %d2,1073742868
	move.w %d0,1073742860
	move.w #-27392,%d0
	move.w %d0,1073742852
	moveq #1,%d0
.L43:
	move.l (%sp)+,%d2
	rts
.L44:
	move.l eng_start,%a0
	tst.l %a0
	jeq .L46
	move.l (%sp)+,%d2
	jmp (%a0)
.L46:
	clr.l %d0
	jra .L43
	.size	start_next, .-start_next
	.section	.text.qspi_isr,"ax",@progbits
	.align	2
	.type	qspi_isr, @function
qspi_isr:
	lea (-16,%sp),%sp
	movem.l #771,(%sp)
	moveq #1,%d0
	move.w %d0,1073742860
	move.l qspi_irqs,%d0
	addq.l #1,%d0
	move.l %d0,qspi_irqs
	clr.b %d0
	move.b %d0,eng_busy
	move.b eng_hold,%d0
	jne .L47
	jsr start_next
	move.b %d0,eng_busy
.L47:
	movem.l (%sp),#771
	lea (16,%sp),%sp
	rte
	.size	qspi_isr, .-qspi_isr
	.section	.text.lcd_busy,"ax",@progbits
	.align	2
	.type	lcd_busy, @function
lcd_busy:
	move.l dirty,%d0
	tst.l %d0
	jne .L51
	move.b eng_busy,%d0
	sne %d0
	extb.l %d0
	neg.l %d0
.L49:
	rts
.L51:
	moveq #1,%d0
	jra .L49
	.size	lcd_busy, .-lcd_busy
	.section	.text.post.lto_priv.0,"ax",@progbits
	.align	2
	.type	post.lto_priv.0, @function
post.lto_priv.0:
	move.l ev_w,%d0
	lea (-12,%sp),%sp
	move.l %d0,%d1
	move.l ev_r,%a0
	sub.l %a0,%d1
	lsr.l #5,%d1
	movem.l #28,(%sp)
	move.l 16(%sp),%d3
	move.l 20(%sp),%d2
	move.l 24(%sp),%a1
	tst.l %d1
	jne .L52
	moveq #31,%d1
	lea evbuf,%a0
	and.l %d0,%d1
	move.b %d3,(%a0,%d1.l*4)
	move.b %d2,1(%a0,%d1.l*4)
	move.w %a1,2(%a0,%d1.l*4)
	addq.l #1,%d0
	move.l %d0,ev_w
	moveq #1,%d0
	move.b %d0,ev_new
.L52:
	movem.l (%sp),#28
	lea (12,%sp),%sp
	rts
	.size	post.lto_priv.0, .-post.lto_priv.0
	.section	.text.send_cmd,"ax",@progbits
	.align	2
	.type	send_cmd, @function
send_cmd:
	lea (-48,%sp),%sp
	moveq #24,%d1
	lea (43,%sp),%a1
	movem.l #23804,(%sp)
	move.l 56(%sp),%d4
	moveq #64,%d5
	move.l %d4,%d3
	move.l %d4,%d0
	lsr.l %d1,%d0
	move.l %d4,%d7
	move.l %d0,%a3
	lsr.l #8,%d7
	lea (48,%sp),%a6
	or.l 52(%sp),%d5
	clr.w %d3
	swap %d3
	clr.b %d2
	move.b %d5,43(%sp)
	move.l 60(%sp),%a4
	move.l %d3,%a2
	move.l %d4,44(%sp)
.L57:
	move.w #8,%a0
	move.b (%a1)+,%d1
.L56:
	move.l %d2,%d0
	subq.l #1,%a0
	add.l %d0,%d0
	move.l %d0,%d3
	eor.l %d1,%d3
	move.b %d0,%d2
	add.l %d1,%d1
	tst.b %d3
	jlt .L84
	tst.l %a0
	jne .L56
.L87:
	cmp.l %a6,%a1
	jne .L57
	move.l %d4,%d0
	moveq #31,%d6
	move.l %a3,%d4
	move.l %a2,%d3
	move.l %a3,%d1
	lsr.l #1,%d1
	lsl.l #7,%d0
	lsl.l %d6,%d4
	moveq #23,%d6
	and.l #32640,%d0
	lsl.l %d6,%d3
	clr.l %d6
	or.l %d4,%d0
	moveq #15,%d4
	lsl.l %d4,%d7
	move.w %a4,%d4
	and.l #2139095040,%d3
	lsl.l #7,%d5
	move.b %d4,%d6
	moveq #46,%d4
	or.l %d3,%d0
	and.l #8355840,%d7
	swap %d6
	clr.w %d6
	moveq #127,%d3
	and.l #16256,%d5
	or.l %d7,%d0
	and.l %d3,%d2
	or.l %d4,%d6
	or.l %d1,%d5
	move.l %d6,-2147482520
	move.l rt_ticks,%a0
	or.l %d0,%d2
.L61:
	move.l #200,%d0
.L60:
	move.l -2147482500,%d1
	subq.l #1,%d0
	btst #5,%d1
	jne .L85
	tst.l %d0
	jne .L60
	move.l rt_ticks,%d0
	moveq #5,%d1
	sub.l %a0,%d0
	cmp.l %d0,%d1
	jcc .L61
	move.l rt_ticks,%a0
.L66:
	move.l #200,%d0
.L64:
	move.l -2147482500,%d1
	subq.l #1,%d0
	btst #11,%d1
	jne .L86
	tst.l %d0
	jne .L64
	move.l rt_ticks,%d0
	moveq #50,%d6
	sub.l %a0,%d0
	cmp.l %d0,%d6
	jcc .L66
	moveq #-10,%d0
	movem.l (%sp),#23804
	lea (48,%sp),%sp
	rts
.L84:
	moveq #9,%d2
	eor.l %d0,%d2
	tst.l %a0
	jne .L56
	jra .L87
.L85:
	moveq #32,%d6
	move.l %d6,-2147482500
	move.l rt_ticks,%a0
	jra .L66
.L86:
	move.l #2048,%d3
	moveq #18,%d4
	move.l %d3,-2147482500
	lsl.l %d4,%d5
	move.l %d5,-2147482512
	move.l rt_ticks,%a0
.L63:
	move.l #200,%d0
.L69:
	move.l -2147482500,%d1
	subq.l #1,%d0
	btst #11,%d1
	jne .L88
	tst.l %d0
	jne .L69
	move.l rt_ticks,%d0
	moveq #50,%d1
	sub.l %a0,%d0
	cmp.l %d0,%d1
	jcc .L63
	moveq #-11,%d0
	movem.l (%sp),#23804
	lea (48,%sp),%sp
	rts
.L88:
	move.l #2048,%d0
	move.l %d0,-2147482500
	move.l %d2,-2147482512
	move.l rt_ticks,%a0
.L68:
	move.l #200,%d0
.L71:
	move.l -2147482500,%d1
	subq.l #1,%d0
	btst #4,%d1
	jne .L89
	tst.l %d0
	jne .L71
	move.l rt_ticks,%d0
	moveq #50,%d4
	sub.l %a0,%d0
	cmp.l %d0,%d4
	jcc .L68
	moveq #-12,%d0
	movem.l (%sp),#23804
	lea (48,%sp),%sp
	rts
.L89:
	moveq #16,%d3
	clr.l %d0
	move.l %d3,-2147482500
	movem.l (%sp),#23804
	lea (48,%sp),%sp
	rts
	.size	send_cmd, .-send_cmd
	.section	.text.cmd_r,"ax",@progbits
	.align	2
	.type	cmd_r, @function
cmd_r:
	lea (-64,%sp),%sp
	move.l #255,%d1
	movem.l #1276,(%sp)
	move.l 68(%sp),%d0
	move.l 76(%sp),%d3
	move.l 80(%sp),%a2
	move.l %d1,-2147482500
	pea 6.w
	move.l 76(%sp),-(%sp)
	and.l %d1,%d0
	move.l %d0,-(%sp)
	jsr send_cmd
	lea (12,%sp),%sp
	tst.l %d0
	jne .L126
	tst.l %d3
	jne .L127
.L90:
	movem.l (%sp),#1276
	lea (64,%sp),%sp
	rts
.L127:
	moveq #46,%d5
	cmp.l %d3,%d5
	seq %d4
	move.l rt_ticks,%a0
	neg.l %d4
.L101:
	move.l #200,%d1
.L99:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #5,%d2
	jne .L128
	tst.l %d1
	jne .L99
	move.l rt_ticks,%d1
	sub.l %a0,%d1
	cmp.l 84(%sp),%d1
	jls .L101
	clr.l -2147482524
	moveq #-1,%d7
	moveq #-20,%d0
	clr.l -2147482520
	move.l %d7,-2147482500
.L131:
	movem.l (%sp),#1276
	lea (64,%sp),%sp
	rts
.L126:
	clr.l -2147482524
	moveq #-1,%d2
	clr.l -2147482520
	move.l %d2,-2147482500
	movem.l (%sp),#1276
	lea (64,%sp),%sp
	rts
.L128:
	moveq #32,%d7
	lea (44,%sp),%a0
	move.l %d7,-2147482500
	move.l %d3,-2147482520
	tst.b %d4
	jne .L129
	moveq #5,%d1
	lsl.l #2,%d1
	lea (%a0,%d1.l),%a1
.L98:
	move.l rt_ticks,%d4
.L105:
	move.l #200,%d1
.L104:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #10,%d2
	jne .L130
	tst.l %d1
	jne .L104
	move.l rt_ticks,%d1
	moveq #50,%d2
	sub.l %d4,%d1
	cmp.l %d1,%d2
	jcc .L105
	clr.l -2147482524
	moveq #-1,%d7
	moveq #-21,%d0
	clr.l -2147482520
	move.l %d7,-2147482500
	jra .L131
.L129:
	moveq #2,%d1
	lsl.l #2,%d1
	lea (%a0,%d1.l),%a1
	jra .L98
.L130:
	move.l #1024,%d1
	move.l %d1,-2147482500
	move.l -2147482512,%d1
	move.l %d1,(%a0)+
	cmp.l %a1,%a0
	jne .L98
	move.l rt_ticks,%a0
.L110:
	move.l #200,%d1
.L109:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #4,%d2
	jne .L132
	tst.l %d1
	jne .L109
	move.l rt_ticks,%d1
	moveq #50,%d5
	sub.l %a0,%d1
	cmp.l %d1,%d5
	jcc .L110
	clr.l -2147482524
	moveq #-1,%d7
	moveq #-22,%d0
	clr.l -2147482520
	move.l %d7,-2147482500
	jra .L131
.L132:
	moveq #16,%d4
	move.l %d4,-2147482500
	tst.l %a2
	jeq .L90
	moveq #46,%d1
	cmp.l %d3,%d1
	jne .L112
	move.l 44(%sp),%d1
	moveq #25,%d4
	move.l %d1,%d3
	lsr.l #7,%d3
	moveq #63,%d5
	move.l 48(%sp),%d2
	lsr.l #7,%d2
	lsl.l %d4,%d1
	and.l %d3,%d5
	or.l %d1,%d2
	move.l %d5,4(%a2)
	move.l %d2,(%a2)
	movem.l (%sp),#1276
	lea (64,%sp),%sp
	rts
.L112:
	move.l 48(%sp),%d7
	clr.l %d1
	move.l 52(%sp),%d4
	move.l %d4,%d6
	move.l 56(%sp),%d3
	move.l %d3,%d5
	add.l %d7,%d7
	move.l 60(%sp),%d2
	move.l %d7,%a0
	move.l %d2,%d7
	add.l %d5,%d5
	subx.l %d5,%d5
	neg.l %d5
	add.l %d4,%d4
	add.l %d7,%d7
	subx.l %d7,%d7
	neg.l %d7
	add.l %d6,%d6
	subx.l %d6,%d6
	neg.l %d6
	or.l %d5,%d4
	move.l %d7,%a1
	move.l %a0,%d7
	moveq #1,%d5
	add.l %d3,%d3
	add.l %d2,%d2
	move.l %d4,32(%sp)
	move.l %a1,%d4
	or.l %d6,%d7
	or.l %d3,%d4
	or.l %d2,%d5
	move.l %d7,28(%sp)
	move.l %d4,36(%sp)
	move.l %d5,40(%sp)
.L113:
	move.l %d1,%d2
	not.l %d2
	moveq #3,%d7
	move.l %d1,%d3
	asr.l #2,%d3
	and.l %d7,%d2
	move.l 28(%sp,%d3.l*4),%d3
	lsl.l #3,%d2
	lsr.l %d2,%d3
	moveq #16,%d2
	move.b %d3,(%a2,%d1.l)
	addq.l #1,%d1
	cmp.l %d1,%d2
	jeq .L90
	move.l %d1,%d2
	not.l %d2
	moveq #3,%d7
	move.l %d1,%d3
	asr.l #2,%d3
	and.l %d7,%d2
	move.l 28(%sp,%d3.l*4),%d3
	lsl.l #3,%d2
	lsr.l %d2,%d3
	moveq #16,%d2
	move.b %d3,(%a2,%d1.l)
	addq.l #1,%d1
	cmp.l %d1,%d2
	jne .L113
	jra .L90
	.size	cmd_r, .-cmd_r
	.section	.text.wait_tran,"ax",@progbits
	.align	2
	.type	wait_tran, @function
wait_tran:
	lea (-24,%sp),%sp
	movem.l #1052,(%sp)
	clr.l %d2
	move.l %sp,%d3
	add.l #16,%d3
	lea cmd_r,%a2
	move.w sdh+24,%d2
	move.l rt_ticks,%d4
	swap %d2
	clr.w %d2
.L136:
	pea 100.w
	move.l %d3,-(%sp)
	pea 46.w
	move.l %d2,-(%sp)
	pea 13.w
	jsr (%a2)
	lea (20,%sp),%sp
	tst.l %d0
	jne .L134
	move.l 16(%sp),%d1
	and.l #7680,%d1
	cmp.l #2048,%d1
	jeq .L133
.L134:
	move.l rt_ticks,%d0
	sub.l %d4,%d0
	cmp.l #499,%d0
	jls .L136
	moveq #-30,%d0
.L133:
	movem.l (%sp),#1052
	lea (24,%sp),%sp
	rts
	.size	wait_tran, .-wait_tran
	.section	.text.pull_sdram,"ax",@progbits
	.align	2
	.type	pull_sdram, @function
pull_sdram:
	lea (-24,%sp),%sp
	movem.l #1148,(%sp)
	move.l 28(%sp),%a2
	move.l 32(%sp),%d2
	move.l 36(%sp),%d3
	move.l 40(%sp),%d5
	move.l rt_ticks,%d4
	tst.l %d2
	jeq .L144
	sub.l %a0,%a0
	clr.l %d0
	sub.l %a1,%a1
.L151:
	move.l -2147482500,%d1
	tst.l %a1
	jne .L145
	btst #1,%d1
	jeq .L146
	moveq #2,%d6
	move.l %d6,-2147482500
	move.l %d5,-2147482524
.L145:
	move.w #1,%a1
.L146:
	btst #8,%d1
	jeq .L147
	move.l -2147482516,%d1
	cmp.l %d3,%d0
	jcc .L148
	move.l %d1,(%a2,%d0.l*4)
.L148:
	addq.l #1,%d0
.L149:
	cmp.l %d2,%d0
	jcs .L151
.L144:
	clr.l %d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
.L147:
	addq.l #1,%a0
	cmp.l #255,%a0
	jls .L149
	move.l rt_ticks,%d1
	sub.l %d4,%d1
	cmp.l #300,%d1
	jhi .L163
	sub.l %a0,%a0
	cmp.l %d2,%d0
	jcs .L151
	jra .L144
.L163:
	tst.l %d0
	jeq .L153
	moveq #-51,%d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
.L153:
	moveq #-50,%d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
	.size	pull_sdram, .-pull_sdram
	.section	.sram.text,"ax",@progbits
	.align	2
	.type	pull_sram_o2, @function
pull_sram_o2:
	lea (-24,%sp),%sp
	movem.l #1148,(%sp)
	move.l 28(%sp),%a2
	move.l 32(%sp),%d2
	move.l 36(%sp),%d3
	move.l 40(%sp),%d5
	move.l rt_ticks,%d4
	tst.l %d2
	jeq .L165
	sub.l %a0,%a0
	clr.l %d0
	sub.l %a1,%a1
.L172:
	move.l -2147482500,%d1
	tst.l %a1
	jne .L166
	btst #1,%d1
	jeq .L167
	moveq #2,%d6
	move.l %d6,-2147482500
	move.l %d5,-2147482524
.L166:
	move.w #1,%a1
.L167:
	btst #8,%d1
	jeq .L168
	move.l -2147482516,%d1
	cmp.l %d3,%d0
	jcc .L169
	move.l %d1,(%a2,%d0.l*4)
.L169:
	addq.l #1,%d0
.L170:
	cmp.l %d2,%d0
	jcs .L172
.L165:
	clr.l %d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
.L168:
	addq.l #1,%a0
	cmp.l #255,%a0
	jls .L170
	move.l rt_ticks,%d1
	sub.l %d4,%d1
	cmp.l #300,%d1
	jhi .L184
	sub.l %a0,%a0
	cmp.l %d2,%d0
	jcs .L172
	jra .L165
.L184:
	tst.l %d0
	jeq .L174
	moveq #-51,%d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
.L174:
	moveq #-50,%d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
	.size	pull_sram_o2, .-pull_sram_o2
	.section	.sram.text.c0,"ax",@progbits
	.align	2
	.type	pull_sram_o2_swap, @function
pull_sram_o2_swap:
	lea (-24,%sp),%sp
	movem.l #1148,(%sp)
	move.l 28(%sp),%a2
	move.l 32(%sp),%d2
	move.l 36(%sp),%d4
	move.l 40(%sp),%d6
	move.l rt_ticks,%d5
	tst.l %d2
	jeq .L186
	sub.l %a0,%a0
	clr.l %d0
	sub.l %a1,%a1
.L193:
	move.l -2147482500,%d1
	tst.l %a1
	jne .L187
	btst #1,%d1
	jeq .L188
	moveq #2,%d3
	move.l %d3,-2147482500
	move.l %d6,-2147482524
.L187:
	move.w #1,%a1
.L188:
	btst #8,%d1
	jeq .L189
	move.l -2147482516,%d1
	cmp.l %d4,%d0
	jcc .L190
	move.l %d1,%d3
	lsr.l #8,%d3
	lsl.l #8,%d1
	and.l #16711935,%d3
	and.l #-16711936,%d1
	or.l %d3,%d1
	move.l %d1,(%a2,%d0.l*4)
.L190:
	addq.l #1,%d0
.L191:
	cmp.l %d2,%d0
	jcs .L193
.L186:
	clr.l %d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
.L189:
	addq.l #1,%a0
	cmp.l #255,%a0
	jls .L191
	move.l rt_ticks,%d1
	sub.l %d5,%d1
	cmp.l #300,%d1
	jhi .L205
	sub.l %a0,%a0
	cmp.l %d2,%d0
	jcs .L193
	jra .L186
.L205:
	tst.l %d0
	jeq .L195
	moveq #-51,%d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
.L195:
	moveq #-50,%d0
	movem.l (%sp),#1148
	lea (24,%sp),%sp
	rts
	.size	pull_sram_o2_swap, .-pull_sram_o2_swap
	.section	.text.read_data,"ax",@progbits
	.align	2
	.type	read_data, @function
read_data:
	lea (-56,%sp),%sp
	move.l #255,%d1
	movem.l #31996,(%sp)
	move.l 60(%sp),%d0
	move.l 72(%sp),%d3
	move.l 76(%sp),%a2
	moveq #68,%d7
	swap %d7
	move.l %d1,-2147482500
	and.l %d1,%d0
	move.l %d7,-2147482524
	pea 70.w
	move.l 68(%sp),-(%sp)
	move.l %d0,-(%sp)
	jsr send_cmd
	move.l %d0,60(%sp)
	lea (12,%sp),%sp
	tst.l %d0
	jne .L206
	move.l %d3,%d5
	move.l %d3,%d7
	lsr.l #5,%d5
	lsr.l #3,%d3
	move.l %d5,%d4
	add.l #64,%d7
	addq.l #2,%d4
	moveq #2,%d2
	lea sdh_rs,%a4
	move.l 68(%sp),%a6
	subq.l #1,%a6
	move.l rt_ticks,%a3
	move.l %d3,52(%sp)
.L236:
	tst.l %a6
	seq %d0
	moveq #68,%d6
	swap %d6
	neg.l %d0
	tst.b %d0
	jeq .L209
	moveq #64,%d6
	swap %d6
.L209:
	sub.l %a1,%a1
	clr.l %d3
	clr.l %d1
	sub.l %a0,%a0
	or.l %d7,%d6
	move.l %d7,44(%sp)
.L210:
	cmp.l %a0,%d4
	jhi .L229
.L276:
	tst.l %d2
	jeq .L274
	move.l -2147482500,%d0
	tst.l %d3
	jne .L219
	btst #5,%d0
	jeq .L219
	moveq #32,%d7
	move.l #4194350,%a5
	moveq #1,%d3
	move.l %d7,-2147482500
	move.l %a5,-2147482520
.L223:
	btst #10,%d0
	jeq .L222
	tst.l %d2
	jne .L221
.L222:
	tst.l %a1
	jne .L224
	btst #1,%d0
	jeq .L225
	moveq #2,%d7
	move.l %d7,-2147482500
	move.l %d6,-2147482524
.L224:
	move.w #1,%a1
.L225:
	btst #8,%d0
	jeq .L226
	move.l -2147482516,%d0
	cmp.l %a0,%d5
	jls .L227
	move.l %d0,(%a2,%a0.l*4)
.L227:
	addq.l #1,%a0
.L226:
	addq.l #1,%d1
	cmp.l #256,%d1
	jne .L210
	move.l rt_ticks,%d0
	sub.l %a3,%d0
	cmp.l #300,%d0
	jhi .L275
	clr.l %d1
	cmp.l %a0,%d4
	jls .L276
.L229:
	move.l -2147482500,%d0
	tst.l %d3
	jne .L223
	btst #5,%d0
	jeq .L223
	moveq #32,%d7
	move.l #4194350,%a5
	moveq #1,%d3
	move.l %d7,-2147482500
	move.l %a5,-2147482520
	jra .L223
.L219:
	btst #10,%d0
	jeq .L222
.L221:
	move.l -2147482512,%a5
	subq.l #1,%d2
	jra .L222
.L275:
	tst.l %a0
	jeq .L240
	moveq #-51,%d1
	move.l %d1,48(%sp)
.L206:
	move.l 48(%sp),%d0
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L274:
	move.l 44(%sp),%d7
	move.l rt_ticks,%a0
.L234:
	move.l #200,%d0
.L233:
	move.l -2147482500,%d1
	subq.l #1,%d0
	btst #0,%d1
	jne .L277
	tst.l %d0
	jne .L233
	move.l rt_ticks,%d0
	moveq #20,%d1
	sub.l %a0,%d0
	cmp.l %d0,%d1
	jcc .L234
.L232:
	addq.l #1,(%a4)
	move.l -2147482508,%d0
	btst #0,%d0
	jeq .L235
	add.l 52(%sp),%a2
	move.l %a6,%d6
	subq.l #1,%d6
	tst.l %a6
	jeq .L217
	move.l rt_ticks,%a3
	tst.l %d3
	jne .L278
	move.l %d6,%a6
	jra .L236
.L277:
	moveq #1,%d0
	move.l %d0,-2147482500
	jra .L232
.L278:
	move.l 52(%sp),%d3
	lea pull_sram_o2,%a3
	moveq #68,%d2
	swap %d2
	move.l %d2,%d0
	tst.l %d6
	jeq .L279
.L211:
	or.l %d7,%d0
	move.l %d0,-(%sp)
	move.l %d5,-(%sp)
	move.l %d4,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (16,%sp),%sp
	tst.l %d0
	jne .L238
	move.l rt_ticks,%a0
.L215:
	move.l #200,%d0
.L214:
	move.l -2147482500,%d1
	subq.l #1,%d0
	btst #0,%d1
	jne .L280
	tst.l %d0
	jne .L214
	move.l rt_ticks,%d0
	moveq #20,%d1
	sub.l %a0,%d0
	cmp.l %d0,%d1
	jcc .L215
.L213:
	addq.l #1,(%a4)
	move.l -2147482508,%d0
	btst #0,%d0
	jeq .L235
	move.l %d6,%d0
	add.l %d3,%a2
	subq.l #1,%d0
	tst.l %d6
	jeq .L217
	move.l %d0,%d6
	move.l %d2,%d0
	move.l rt_ticks,%d1
	tst.l %d6
	jne .L211
.L279:
	moveq #64,%d0
	swap %d0
	jra .L211
.L240:
	moveq #-50,%d7
	move.l %d7,48(%sp)
	move.l 48(%sp),%d0
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L280:
	moveq #1,%d0
	move.l %d0,-2147482500
	jra .L213
.L217:
	move.l #255,%d3
	move.l %d3,-2147482500
	move.l 48(%sp),%d0
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L235:
	moveq #-60,%d3
	move.l %d3,48(%sp)
	move.l 48(%sp),%d0
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L238:
	move.l %d0,48(%sp)
	move.l 48(%sp),%d0
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
	.size	read_data, .-read_data
	.section	.text.write_cmd,"ax",@progbits
	.align	2
	.type	write_cmd, @function
write_cmd:
	lea (-24,%sp),%sp
	movem.l #16412,(%sp)
	move.l 28(%sp),%d3
	move.l 32(%sp),%d0
	tst.l sdh+8
	jne .L282
	moveq #9,%d1
	lsl.l %d1,%d0
.L282:
	move.l #255,%d2
	move.l %d2,-2147482500
	pea 198.w
	and.l #255,%d3
	move.l %d0,-(%sp)
	move.l %d3,-(%sp)
	jsr send_cmd
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L309
.L281:
	movem.l (%sp),#16412
	lea (24,%sp),%sp
	rts
.L309:
	move.l rt_ticks,%a0
.L287:
	move.l #200,%d1
.L286:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #5,%d2
	jne .L310
	tst.l %d1
	jne .L286
	move.l rt_ticks,%d1
	moveq #100,%d2
	sub.l %a0,%d1
	cmp.l %d1,%d2
	jcc .L287
	moveq #-70,%d0
	movem.l (%sp),#16412
	lea (24,%sp),%sp
	rts
.L310:
	moveq #32,%d4
	moveq #46,%d1
	lea (24,%sp),%a6
	lea (16,%sp),%a0
	move.l %d4,-2147482500
	move.l %d1,-2147482520
.L285:
	move.l rt_ticks,%a1
.L292:
	move.l #200,%d1
.L290:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #10,%d2
	jne .L311
	tst.l %d1
	jne .L290
	move.l rt_ticks,%d1
	moveq #50,%d2
	sub.l %a1,%d1
	cmp.l %d1,%d2
	jcc .L292
	moveq #-71,%d0
	movem.l (%sp),#16412
	lea (24,%sp),%sp
	rts
.L311:
	move.l #1024,%d4
	move.l %d4,-2147482500
	move.l -2147482512,%d1
	move.l %d1,(%a0)+
	cmp.l %a0,%a6
	jne .L285
	move.l rt_ticks,%a0
.L296:
	move.l #200,%d1
.L295:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #4,%d2
	jne .L312
	tst.l %d1
	jne .L295
	move.l rt_ticks,%d1
	moveq #50,%d2
	sub.l %a0,%d1
	cmp.l %d1,%d2
	jcc .L296
.L294:
	move.l 16(%sp),%d2
	move.l %d2,%d1
	lsr.l #7,%d1
	moveq #63,%d4
	and.l %d4,%d1
	cmp.l %d1,%d3
	jne .L300
	moveq #25,%d3
	move.l 20(%sp),%d1
	lsr.l #7,%d1
	lsl.l %d3,%d2
	or.l %d2,%d1
	and.l #-34013184,%d1
	tst.l %d1
	jeq .L281
.L300:
	moveq #-72,%d0
	movem.l (%sp),#16412
	lea (24,%sp),%sp
	rts
.L312:
	moveq #16,%d4
	move.l %d4,-2147482500
	jra .L294
	.size	write_cmd, .-write_cmd
	.section	.text.push_sdram,"ax",@progbits
	.align	2
	.type	push_sdram, @function
push_sdram:
	lea (-12,%sp),%sp
	sub.l %a1,%a1
	clr.l %d0
	movem.l #1036,(%sp)
	move.l 16(%sp),%a2
	move.l rt_ticks,%d2
.L320:
	move.l #-2147482500,%a0
	move.l (%a0),%d1
	btst #9,%d1
	jne .L319
.L314:
	addq.l #1,%a1
	cmp.l #255,%a1
	jls .L320
	move.l rt_ticks,%d1
	moveq #50,%d3
	sub.l %d2,%d1
	cmp.l %d1,%d3
	jcs .L321
	move.l (%a0),%d1
	btst #9,%d1
	jne .L322
	move.l (%a0),%d1
	btst #9,%d1
	jne .L323
	move.w #2,%a1
	move.l #-2147482500,%a0
	move.l (%a0),%d1
	btst #9,%d1
	jeq .L314
.L319:
	move.l %d0,%d1
	subq.l #1,%d1
	cmp.l #128,%d1
	jcc .L315
	move.l -4(%a2,%d0.l*4),%d1
	addq.l #1,%d0
	move.l %d1,-2147482516
	jra .L320
.L315:
	addq.l #1,%d0
	clr.l -2147482516
	cmp.l #131,%d0
	jne .L320
	clr.l %d0
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
.L322:
	sub.l %a1,%a1
	jra .L319
.L323:
	move.w #1,%a1
	jra .L319
.L321:
	moveq #-73,%d0
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
	.size	push_sdram, .-push_sdram
	.section	.sram.text
	.align	2
	.type	push_sram_o2, @function
push_sram_o2:
	lea (-12,%sp),%sp
	sub.l %a1,%a1
	clr.l %d0
	movem.l #1036,(%sp)
	move.l 16(%sp),%a2
	move.l rt_ticks,%d2
.L333:
	move.l #-2147482500,%a0
	move.l (%a0),%d1
	btst #9,%d1
	jne .L332
.L327:
	addq.l #1,%a1
	cmp.l #255,%a1
	jls .L333
	move.l rt_ticks,%d1
	moveq #50,%d3
	sub.l %d2,%d1
	cmp.l %d1,%d3
	jcs .L334
	move.l (%a0),%d1
	btst #9,%d1
	jne .L335
	move.l (%a0),%d1
	btst #9,%d1
	jne .L336
	move.w #2,%a1
	move.l #-2147482500,%a0
	move.l (%a0),%d1
	btst #9,%d1
	jeq .L327
.L332:
	move.l %d0,%d1
	subq.l #1,%d1
	cmp.l #128,%d1
	jcc .L328
	move.l -4(%a2,%d0.l*4),%d1
	addq.l #1,%d0
	move.l %d1,-2147482516
	jra .L333
.L328:
	addq.l #1,%d0
	clr.l -2147482516
	cmp.l #131,%d0
	jne .L333
	clr.l %d0
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
.L335:
	sub.l %a1,%a1
	jra .L332
.L336:
	move.w #1,%a1
	jra .L332
.L334:
	moveq #-73,%d0
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
	.size	push_sram_o2, .-push_sram_o2
	.section	.text.send_zero,"ax",@progbits
	.align	2
	.type	send_zero, @function
send_zero:
	move.l %d3,-(%sp)
	move.l send_mux,%d1
	clr.l %d3
	move.b s_zmux,%d0
	move.l %d2,-(%sp)
	move.l 16(%sp),%d2
	move.b %d0,%d3
	and.l #255,%d1
	cmp.l %d3,%d1
	jeq .L340
	move.l send_mux,%d1
	move.b %d1,%d0
	move.b %d1,s_zmux
	clr.l s_zrun
.L340:
	move.w #23205,%a0
	tst.b %d0
	jne .L341
	sub.l %a0,%a0
.L341:
	clr.l %d0
	lea send_ring,%a1
.L343:
	moveq #1,%d3
	and.l %d0,%d3
	btst #0,%d0
	jeq .L342
	move.l %a0,%d3
.L342:
	move.l 12(%sp),%d1
	add.l %d0,%d1
	addq.l #1,%d0
	and.l #2047,%d1
	move.l %d3,(%a1,%d1.l*4)
	cmp.l %d2,%d0
	jne .L343
	add.l %d2,s_zrun
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
	.size	send_zero, .-send_zero
	.section	.sram.text
	.align	2
	.type	audio_dma_out_isr, @function
audio_dma_out_isr:
	lea (-20,%sp),%sp
	movem.l #775,(%sp)
	move.l o_tail,%d1
	moveq #1,%d2
	move.b 1073742608,%d0
	clr.l 1073742600
	move.b %d2,1073742608
	moveq #112,%d2
	and.l %d2,%d0
	tst.b %d0
	jeq .L348
	move.l audio_dmaerr,%d0
	addq.l #1,%d0
	move.l %d0,audio_dmaerr
.L348:
	move.l o_head,%d0
	cmp.l %d0,%d1
	jeq .L349
	move.l %d1,%d0
	moveq #9,%d2
	lsl.l #7,%d0
	move.l s_rd,%a1
	move.l %d0,%a0
	moveq #7,%d0
	add.l fr_base,%a0
	and.l %d1,%d0
	addq.l #1,%d1
	lsl.l %d2,%d0
	move.l %d1,o_tail
	move.b send_park,%d1
	add.l #out_blk,%d0
	tst.b %d1
	jeq .L350
	move.l %a0,s_rd
.L353:
	move.l %d0,1073742592
	tst.l b24
	jeq .L354
	move.l #512,%d0
	move.l %d0,1073742604
.L355:
	move.l #-261095424,%d0
	move.l %d0,1073742600
	move.l audio_irqs,%d0
	addq.l #1,%d0
	move.l %d0,audio_irqs
	move.l audio_send_irqs,%d1
	move.l %d1,%d0
	sub.l send_irqs_blk,%d0
	cmp.l #400,%d0
	jls .L356
	moveq #-9,%d2
	move.l #-2147483500,%a0
	move.l (%a0),%d0
	and.l %d2,%d0
	move.l %d0,(%a0)
	move.l audio_send_storm,%d0
	addq.l #1,%d0
	move.l %d0,audio_send_storm
.L356:
	move.l %d1,send_irqs_blk
	movem.l (%sp),#775
	lea (20,%sp),%sp
	rte
.L350:
	move.l %a1,%d1
	add.l #12,%d1
	sub.l %a0,%d1
	moveq #24,%d2
	cmp.l %d1,%d2
	jcc .L353
	move.l %a0,s_rd
	move.l audio_send_resync,%d1
	addq.l #1,%d1
	move.l %d1,audio_send_resync
	jra .L353
.L349:
	move.l audio_underruns,%d0
	add.l #128,%d0
	move.l %d0,audio_underruns
	move.l #silence,%d0
	jra .L353
.L354:
	move.w #512,%d2
	move.w %d2,1073742604
	jra .L355
	.size	audio_dma_out_isr, .-audio_dma_out_isr
	.section	.text.dma_out_kick,"ax",@progbits
	.align	2
	.type	dma_out_kick, @function
dma_out_kick:
	clr.l 1073742600
	moveq #1,%d0
	move.b %d0,1073742608
	move.l #silence,%d0
	move.l %d0,1073742592
	tst.l b24
	jeq .L361
	move.l #512,%d0
	move.l %d0,1073742604
.L362:
	move.l #-261029888,%d0
	move.l %d0,1073742600
	rts
.L361:
	move.w #512,%d0
	move.w %d0,1073742604
	jra .L362
	.size	dma_out_kick, .-dma_out_kick
	.section	.text.dsp_poll_rx,"ax",@progbits
	.align	2
	.type	dsp_poll_rx, @function
dsp_poll_rx:
	move.l %d2,-(%sp)
	lea dsp,%a0
.L364:
	move.b 1073742276,%d0
	btst #0,%d0
	jne .L366
	move.l (%sp)+,%d2
	rts
.L366:
	move.l dsp+128,%d0
	moveq #95,%d2
	move.b 1073742284,%d1
	cmp.l %d0,%d2
	jcs .L365
	move.b %d1,32(%a0,%d0.l)
.L365:
	addq.l #1,%d0
	move.l %d0,dsp+128
	jra .L364
	.size	dsp_poll_rx, .-dsp_poll_rx
	.section	.text.put.lto_priv.1,"ax",@progbits
	.align	2
	.type	put.lto_priv.1, @function
put.lto_priv.1:
	move.l %d2,-(%sp)
	move.l 8(%sp),%d1
	move.l #200000,%d0
.L368:
	move.b 1073742276,%d2
	move.w %d2,%ccr
	jne .L370
	move.b %d1,1073742284
	jsr dsp_poll_rx
	clr.l %d0
.L367:
	move.l (%sp)+,%d2
	rts
.L370:
	subq.l #1,%d0
	tst.l %d0
	jne .L368
	moveq #-1,%d0
	jra .L367
	.size	put.lto_priv.1, .-put.lto_priv.1
	.section	.text.dspfx_uart_isr,"ax",@progbits
	.align	2
	.type	dspfx_uart_isr, @function
dspfx_uart_isr:
	lea (-12,%sp),%sp
	movem.l #259,(%sp)
	move.l (q_r.lto_priv.1),%d0
	move.l (q_w.lto_priv.1),%d1
	cmp.l %d1,%d0
	jeq .L373
	move.b 1073742276,%d1
	move.w %d1,%ccr
	jne .L373
	lea txq,%a0
	move.b (%a0,%d0.l),%d1
	addq.l #1,%d0
	and.l #511,%d0
	move.b %d1,1073742284
	move.l %d0,(q_r.lto_priv.1)
.L373:
	move.l (q_w.lto_priv.1),%d1
	cmp.l %d1,%d0
	jne .L372
	clr.b %d0
	move.b %d0,1073742292
.L372:
	movem.l (%sp),#259
	lea (12,%sp),%sp
	rte
	.size	dspfx_uart_isr, .-dspfx_uart_isr
	.section	.text.q_usable,"ax",@progbits
	.align	2
	.type	q_usable, @function
q_usable:
	move.l %d2,-(%sp)
#APP
| 90 "../drum_machine/kernel/src/dspfx.c" 1
	move.w %sr,%d2
| 0 "" 2
#NO_APP
	tst.l q_on
	jne .L379
.L381:
	clr.l %d0
.L378:
	move.l (%sp)+,%d2
	rts
.L379:
	jsr (scheduler_running.lto_priv.3)
	tst.l %d0
	jeq .L381
	move.l %d2,%d0
	moveq #7,%d1
	lsr.l #8,%d0
	and.l %d1,%d0
	moveq #4,%d1
	cmp.l %d0,%d1
	scc %d0
	extb.l %d0
	neg.l %d0
	jra .L378
	.size	q_usable, .-q_usable
	.section	.text.dspfx_info,"ax",@progbits
	.align	2
	.type	dspfx_info, @function
dspfx_info:
	move.l 4(%sp),%d0
	moveq #5,%d1
	cmp.l %d0,%d1
	jcs .L387
	lea mods,%a0
	lsl.l #3,%d0
	move.l (%a0,%d0.l),%a0
.L385:
	move.l %a0,%d0
	rts
.L387:
	sub.l %a0,%a0
	jra .L385
	.size	dspfx_info, .-dspfx_info
	.section	.text.defaults,"ax",@progbits
	.align	2
	.type	defaults, @function
defaults:
	lea (-12,%sp),%sp
	movem.l #1036,(%sp)
	move.l 16(%sp),%d2
	move.l %d2,-(%sp)
	jsr dspfx_info
	addq.l #4,%sp
	tst.l %a0
	jeq .L388
	moveq #11,%d0
	cmp.l %d2,%d0
	jlt .L388
	move.l %d2,%a2
	add.l #dspfx,%a2
	tst.b 852(%a2)
	jne .L388
	move.l 28(%a0),%d3
	clr.l %d0
	lea (52,%a0),%a0
	and.l #65535,%d2
	lsl.l #6,%d2
	move.l %d2,%a1
	add.l #dspfx+84,%a1
.L391:
	cmp.l %d3,%d0
	jcc .L392
	move.w (%a0),%d1
.L390:
	addq.l #1,%d0
	lea (20,%a0),%a0
	move.w %d1,(%a1)+
	moveq #32,%d1
	cmp.l %d0,%d1
	jne .L391
	moveq #1,%d0
	move.b %d0,852(%a2)
.L388:
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
.L392:
	clr.w %d1
	jra .L390
	.size	defaults, .-defaults
	.section	.text.ui_list_move,"ax",@progbits
	.align	2
	.type	ui_list_move, @function
ui_list_move:
	move.l 4(%sp),%a0
	move.l 8(%a0),%d1
	tst.l %d1
	jne .L398
	clr.l 4(%a0)
	clr.l (%a0)
.L397:
	rts
.L398:
	move.l 8(%sp),%d0
	add.l (%a0),%d0
	tst.l %d0
	jlt .L404
	move.l %d0,%a1
.L400:
	cmp.l %d1,%d0
	jge .L401
	move.l %a1,(%a0)
.L402:
	move.l 4(%a0),%d1
	cmp.l %d1,%d0
	jge .L403
	move.l %d0,4(%a0)
	move.l %d0,%d1
.L403:
	move.l 12(%a0),%a1
	add.l %a1,%d1
	cmp.l %d1,%d0
	jlt .L397
	sub.l %a1,%d0
	addq.l #1,%d0
	move.l %d0,4(%a0)
	jra .L397
.L404:
	sub.l %a1,%a1
	clr.l %d0
	jra .L400
.L401:
	move.l %d1,%d0
	subq.l #1,%d0
	move.l %d0,(%a0)
	jra .L402
	.size	ui_list_move, .-ui_list_move
	.section	.text.ld_32,"ax",@progbits
	.align	2
	.type	ld_32, @function
ld_32:
	move.l 4(%sp),%a0
	clr.l %d1
	move.w 2(%a0),%d0
	move.w %d0,%d1
	lsl.l #8,%d0
	lsr.l #8,%d1
	or.l %d0,%d1
	clr.l %d0
	move.b 1(%a0),%d0
	and.l #65535,%d1
	lsl.l #8,%d1
	or.l %d1,%d0
	clr.l %d1
	move.b (%a0),%d1
	lsl.l #8,%d0
	or.l %d1,%d0
	rts
	.size	ld_32, .-ld_32
	.section	.text.clst2sect,"ax",@progbits
	.align	2
	.type	clst2sect, @function
clst2sect:
	move.l 4(%sp),%a0
	move.l 8(%sp),%d1
	subq.l #2,%d1
	move.l 24(%a0),%d0
	subq.l #2,%d0
	cmp.l %d0,%d1
	jcc .L408
	clr.l %d0
	move.w 10(%a0),%d0
	muls.l %d1,%d0
	add.l 48(%a0),%d0
.L406:
	rts
.L408:
	clr.l %d0
	jra .L406
	.size	clst2sect, .-clst2sect
	.section	.text.st_clust,"ax",@progbits
	.align	2
	.type	st_clust, @function
st_clust:
	move.l %d2,-(%sp)
	move.l 16(%sp),%d0
	clr.l %d1
	move.l %d0,%d2
	move.w %d0,%d1
	lsl.l #8,%d2
	move.l 12(%sp),%a0
	lsr.l #8,%d1
	or.l %d2,%d1
	move.l 8(%sp),%a1
	move.w %d1,26(%a0)
	clr.l %d1
	move.b (%a1),%d1
	subq.l #3,%d1
	tst.l %d1
	jne .L409
	clr.w %d0
	swap %d0
	move.b %d0,20(%a0)
	lsr.l #8,%d0
	move.b %d0,21(%a0)
.L409:
	move.l (%sp)+,%d2
	rts
	.size	st_clust, .-st_clust
	.section	.text.sum_sfn,"ax",@progbits
	.align	2
	.type	sum_sfn, @function
sum_sfn:
	move.l %d2,-(%sp)
	move.l 8(%sp),%a0
	sub.l %a1,%a1
	clr.b %d1
.L412:
	clr.l %d0
	move.b %d1,%d0
	lsr.l #1,%d0
	moveq #11,%d2
	lsl.l #7,%d1
	or.l %d1,%d0
	move.b (%a0,%a1.l),%d1
	addq.l #1,%a1
	add.l %d1,%d0
	move.b %d0,%d1
	cmp.l %a1,%d2
	jne .L412
	move.l (%sp)+,%d2
	rts
	.size	sum_sfn, .-sum_sfn
	.section	.text.get_ldnumber,"ax",@progbits
	.align	2
	.type	get_ldnumber, @function
get_ldnumber:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%a2
	move.l (%a2),%a0
	tst.l %a0
	jeq .L420
	move.l %a0,%a1
.L417:
	clr.l %d1
	move.b (%a1)+,%d0
	move.b %d0,%d1
	lsr.l #5,%d1
	jeq .L416
	extb.l %d0
	moveq #58,%d1
	cmp.l %d0,%d1
	jne .L417
	moveq #48,%d2
	move.b (%a0),%d0
	extb.l %d0
	cmp.l %d0,%d2
	jne .L420
	addq.l #2,%a0
	cmp.l %a1,%a0
	jne .L420
	move.l %a1,(%a2)
.L416:
	clr.l %d0
.L414:
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
.L420:
	moveq #-1,%d0
	jra .L414
	.size	get_ldnumber, .-get_ldnumber
	.section	.text.ff_uni2oem.part.0,"ax",@progbits
	.align	2
	.type	ff_uni2oem.part.0, @function
ff_uni2oem.part.0:
	lea uc850,%a0
	clr.w %d0
.L423:
	clr.l %d1
	move.w (%a0)+,%d1
	cmp.l 4(%sp),%d1
	jeq .L424
	move.l %d0,%d1
	addq.l #1,%d1
	move.w %d1,%d0
	and.l #65535,%d1
	cmp.l #128,%d1
	jne .L423
.L424:
	add.l #128,%d0
	and.l #255,%d0
	rts
	.size	ff_uni2oem.part.0, .-ff_uni2oem.part.0
	.section	.text.ff_wtoupper.part.0,"ax",@progbits
	.align	2
	.type	ff_wtoupper.part.0, @function
ff_wtoupper.part.0:
	lea (-24,%sp),%sp
	lea (cvt2.0),%a0
	move.l 28(%sp),%d1
	movem.l #252,(%sp)
	move.w %d1,%d0
	cmp.l #4095,%d1
	jhi .L430
	lea (cvt1.1),%a0
.L430:
	clr.l %d6
	move.w %d0,%d6
.L443:
	move.w (%a0),%d4
	jeq .L431
	clr.l %d5
	move.w %d4,%d5
	cmp.l %d6,%d5
	jhi .L431
	clr.l %d3
	addq.l #4,%a0
	move.w -2(%a0),%d2
	move.w %d2,%d3
	and.l #255,%d2
	lsr.l #8,%d3
	move.l %d2,%a1
	add.l %d5,%a1
	cmp.l %d1,%a1
	jle .L432
	clr.l %d2
	moveq #8,%d6
	move.w %d3,%d2
	cmp.l %d3,%d6
	jcs .L431
	add.l %d2,%d2
	move.w .L434(%pc,%d2.l),%d0
	ext.l %d0
	jmp %pc@(2,%d0:l)
	.balignw 2,0x284c
.L434:
	.word .L442-.L434
	.word .L441-.L434
	.word .L440-.L434
	.word .L439-.L434
	.word .L438-.L434
	.word .L437-.L434
	.word .L436-.L434
	.word .L435-.L434
	.word .L433-.L434
.L442:
	sub.l %d5,%d1
	move.w (%a0,%d1.l*2),%d0
.L431:
	and.l #65535,%d0
	movem.l (%sp),#252
	lea (24,%sp),%sp
	rts
.L441:
	move.l %d1,%d2
	moveq #1,%d0
	sub.l %d4,%d2
	and.l %d0,%d2
	move.l %d1,%d0
	sub.l %d2,%d0
	jra .L431
.L440:
	move.l %d1,%d0
	add.l #-16,%d0
	jra .L431
.L439:
	move.l %d1,%d0
	add.l #-32,%d0
	jra .L431
.L438:
	move.l %d1,%d0
	add.l #-48,%d0
	jra .L431
.L437:
	move.l %d1,%d0
	add.l #-26,%d0
	jra .L431
.L436:
	move.l %d1,%d0
	addq.l #8,%d0
	jra .L431
.L435:
	move.l %d1,%d0
	add.l #-80,%d0
	jra .L431
.L433:
	move.l %d1,%d0
	add.l #-7264,%d0
	jra .L431
.L432:
	tst.w %d3
	jne .L443
	add.l %d2,%d2
	add.l %d2,%a0
	jra .L443
	.size	ff_wtoupper.part.0, .-ff_wtoupper.part.0
	.section	.text.line,"ax",@progbits
	.align	2
	.type	line, @function
line:
	move.l 4(%sp),%a0
	move.l 4(%a0),4(%sp)
	move.l (%a0),%a0
	jmp (%a0)
	.size	line, .-line
	.section	.text.field,"ax",@progbits
	.align	2
	.type	field, @function
field:
	move.l 4(%sp),%a1
	add.l 8(%sp),%a1
	sub.l %a0,%a0
	clr.l %d0
.L452:
	clr.l %d1
	move.b (%a1,%a0.l),%d1
	addq.l #1,%a0
	add.l %d0,%d0
	or.l %d1,%d0
	cmp.l 12(%sp),%a0
	jne .L452
	rts
	.size	field, .-field
	.section	.text.best_blk,"ax",@progbits
	.align	2
	.type	best_blk, @function
best_blk:
	lea (-20,%sp),%sp
	movem.l #1084,(%sp)
	move.l 24(%sp),%a2
	moveq #3,%d3
	moveq #-1,%d2
.L457:
	jsr (%a2)
	clr.l %d4
	move.w 1073742156,%d5
.L455:
	addq.l #1,%d4
	jsr (%a2)
	cmp.l 28(%sp),%d4
	jne .L455
	move.w 1073742156,%d0
	sub.l %d5,%d0
	and.l #65535,%d0
	cmp.l %d2,%d0
	jcc .L456
	move.l %d0,%d2
.L456:
	subq.l #1,%d3
	tst.l %d3
	jne .L457
	move.l %d2,%d0
	movem.l (%sp),#1084
	lea (20,%sp),%sp
	rts
	.size	best_blk, .-best_blk
	.section	.text.dcyc,"ax",@progbits
	.align	2
	.type	dcyc, @function
dcyc:
	move.l %d2,-(%sp)
	move.l 8(%sp),%d2
	move.l #160,%d0
	muls.l %d0,%d2
	move.l 12(%sp),%d1
	move.l %d1,%d0
	asr.l #1,%d0
	tst.l %d2
	jlt .L461
	add.l %d2,%d0
	divs.l %d1,%d0
.L460:
	move.l (%sp)+,%d2
	rts
.L461:
	sub.l %d2,%d0
	divs.l %d1,%d0
	neg.l %d0
	jra .L460
	.size	dcyc, .-dcyc
	.section	.text.tcn_us,"ax",@progbits
	.align	2
	.type	tcn_us, @function
tcn_us:
	move.l %d2,-(%sp)
	moveq #35,%d2
	move.w 1073742156,%d0
	and.l #65535,%d0
	sub.l 8(%sp),%d0
	and.l #65535,%d0
	lsl.l #2,%d0
	add.l #17,%d0
	divu.l %d2,%d0
	move.l (%sp)+,%d2
	rts
	.size	tcn_us, .-tcn_us
	.section	.text.cpu_during,"ax",@progbits
	.align	2
	.type	cpu_during, @function
cpu_during:
	lea (-12,%sp),%sp
	movem.l #28,(%sp)
	move.l 20(%sp),%d4
	tst.l %d4
	jeq .L465
	clr.l 1073742728
	lea (32,%sp),%a0
	moveq #1,%d0
	move.b %d0,1073742736
	move.l #-2147483648,%d0
	move.l (%a0),1073742720
	lea (28,%sp),%a0
	move.l (%a0),1073742724
	move.b 1073741836,%d1
	btst #0,%d1
	jeq .L466
	move.l #32768,%d0
.L466:
	move.l %d0,1073742732
	move.l 24(%sp),%d0
	moveq #25,%d1
	lsl.l %d1,%d0
	or.l #8323072,%d0
	move.l %d0,1073742728
.L465:
	clr.l %d2
	clr.l %d0
	move.w 1073742156,%d1
	and.l #65535,%d1
.L467:
	clr.l %d3
	move.b %d0,%d3
	addq.l #1,%d0
	lsl.l #2,%d3
	move.l 16(%sp),%a0
	add.l %d3,%a0
	move.l (%a0),%a0
	add.l %a0,%d2
	cmp.l #1000,%d0
	jne .L467
	move.l %d1,-(%sp)
	jsr tcn_us
	addq.l #4,%sp
	tst.l %d4
	jne .L473
.L469:
	movem.l (%sp),#28
	lea (12,%sp),%sp
	rts
.L473:
	move.l #2000000,%d1
.L468:
	move.b 1073742736,%d3
	btst #0,%d3
	jne .L470
	subq.l #1,%d1
	tst.l %d1
	jne .L468
.L470:
	moveq #1,%d1
	move.b %d1,1073742736
	clr.l 1073742728
	jra .L469
	.size	cpu_during, .-cpu_during
	.section	.text.vec_set,"ax",@progbits
	.align	2
	.type	vec_set, @function
vec_set:
	move.l kernel_vbr,%a0
	tst.l 4(%sp)
	jeq .L483
	move.l #send_isr_old,%d0
	move.l %d0,268(%a0)
	move.l #input_isr_old,%d0
.L484:
	move.l %d0,256(%a0)
	rts
.L483:
	move.l #audio_send_isr,%d0
	move.l %d0,268(%a0)
	move.l #audio_input_isr,%d0
	jra .L484
	.size	vec_set, .-vec_set
	.section	.sram.text
	.align	2
	.type	rtb_probe, @function
rtb_probe:
	lea (-24,%sp),%sp
	movem.l #252,(%sp)
	move.l 28(%sp),%a0
	move.l 32(%sp),%d5
	move.w 1073742156,%d6
	sub.l %a1,%a1
	clr.l %d2
	clr.l %d3
	clr.l %d4
	clr.l %d1
.L486:
	cmp.l %d1,%d5
	jhi .L489
	move.l %d4,(%a0)
	move.l %d3,4(%a0)
	move.l %d2,8(%a0)
	movem.l (%sp),#252
	move.l %d1,12(%a0)
	move.l %a1,16(%a0)
	lea (24,%sp),%sp
	rts
.L489:
	addq.l #1,%a1
	move.w 1073742156,%d7
	move.l %d7,%d0
	sub.l %d6,%d0
	moveq #2,%d6
	and.l #65535,%d0
	add.l %d0,%d1
	cmp.l %d0,%d6
	jcc .L487
	add.l %d0,%d4
	addq.l #1,%d3
	cmp.l %d2,%d0
	jls .L487
	move.l %d0,%d2
.L487:
	move.w %d7,%d6
	jra .L486
	.size	rtb_probe, .-rtb_probe
	.align	2
	.type	probe_on, @function
probe_on:
	lea (-12,%sp),%sp
	movem.l #1036,(%sp)
	move.l 16(%sp),%d2
	move.l 20(%sp),%d3
	move.l 24(%sp),%a2
	tst.l %a2
	jne .L491
	move.l %d3,20(%sp)
	move.l %d2,16(%sp)
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	jra rtb_probe
.L491:
#APP
| 104 "rtbench.c" 1
	move.l %sp,-(%a2)
	move.l %a2,%sp
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	jsr    rtb_probe
	addq.l #8,%sp
	move.l (%sp),%sp
| 0 "" 2
#NO_APP
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
	.size	probe_on, .-probe_on
	.section	.text.cyc_s,"ax",@progbits
	.align	2
	.type	cyc_s, @function
cyc_s:
	lea (-20,%sp),%sp
	move.l 24(%sp),%a0
	movem.l #124,(%sp)
	move.l 4(%a0),%d2
	move.l 16(%a0),%d3
	sub.l %d2,%d3
	move.l 12(%a0),%d1
	move.l (%a0),%d0
	tst.l %d3
	jeq .L493
	move.l %d1,%d4
	sub.l %d0,%d4
	lsl.l #8,%d4
	move.l %d4,%d5
	divu.l %d3,%d5
	move.l %d5,%d3
.L493:
	muls.l %d3,%d2
	lsl.l #8,%d0
	cmp.l %d0,%d2
	jcc .L495
	sub.l %d2,%d0
.L494:
	move.l #1000,%d3
	move.l #8750,%d5
	divu.l %d3,%d1
	divu.l %d1,%d0
	muls.l %d5,%d0
	movem.l (%sp),#124
	lsr.l #4,%d0
	lea (20,%sp),%sp
	rts
.L495:
	clr.l %d0
	jra .L494
	.size	cyc_s, .-cyc_s
	.section	.text.per10,"ax",@progbits
	.align	2
	.type	per10, @function
per10:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%d1
	move.l 16(%sp),%a0
	move.l 20(%sp),%d0
	tst.l %d0
	jeq .L500
	cmp.l %d1,%a0
	jcc .L501
	sub.l %a0,%d1
	moveq #10,%d3
	remu.l %d0,%d2:%d1
	divu.l %d0,%d1
	muls.l %d3,%d2
	divu.l %d0,%d2
	moveq #10,%d0
	muls.l %d0,%d1
	move.l %d2,%d0
	add.l %d1,%d0
.L500:
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
.L501:
	clr.l %d0
	jra .L500
	.size	per10, .-per10
	.section	.text.in_null,"ax",@progbits
	.align	2
	.type	in_null, @function
in_null:
	rts
	.size	in_null, .-in_null
	.section	.text.dma_run.constprop.0,"ax",@progbits
	.align	2
	.type	dma_run.constprop.0, @function
dma_run.constprop.0:
	lea (-12,%sp),%sp
	lea (20,%sp),%a0
	movem.l #1036,(%sp)
	move.l 36(%sp),%a2
	moveq #1,%d0
	clr.l 1073742728
	move.b %d0,1073742736
	move.l #67108864,%d0
	move.l (%a0),1073742720
	lea (16,%sp),%a0
	move.l (%a0),1073742724
	move.b 1073741836,%d1
	btst #0,%d1
	jeq .L507
	move.l #1024,%d0
.L507:
	move.l %d0,1073742732
	move.l 32(%sp),%d0
	moveq #25,%d2
	moveq #17,%d3
	lsl.l %d2,%d0
	move.l 28(%sp),%d2
	lsl.l %d3,%d2
	moveq #20,%d3
	or.l %d2,%d0
	move.l 24(%sp),%d2
	lsl.l %d3,%d2
	move.w 1073742156,%d1
	or.l %d2,%d0
	and.l #65535,%d1
	or.l #4784128,%d0
	move.l %d0,1073742728
	move.l #1000001,%d0
.L508:
	move.b 1073742736,%d2
	btst #0,%d2
	jne .L509
	subq.l #1,%d0
	tst.l %d0
	jne .L508
	moveq #1,%d0
	or.l %d0,(%a2)
.L509:
	move.l %d1,-(%sp)
	jsr tcn_us
	addq.l #4,%sp
	moveq #48,%d1
	and.l %d1,%d2
	tst.b %d2
	jeq .L511
	moveq #2,%d2
	or.l %d2,(%a2)
.L511:
	moveq #1,%d3
	move.b %d3,1073742736
	clr.l 1073742728
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
	.size	dma_run.constprop.0, .-dma_run.constprop.0
	.section	.text.best_ticks.constprop.0,"ax",@progbits
	.align	2
	.type	best_ticks.constprop.0, @function
best_ticks.constprop.0:
	lea (-24,%sp),%sp
	movem.l #3132,(%sp)
	move.l 28(%sp),%a2
	moveq #3,%d3
	moveq #-1,%d2
	move.l 32(%sp),%d4
.L520:
	move.l %d4,-(%sp)
	pea 1.w
	move.l #1073742156,%a3
	jsr (%a2)
	move.w (%a3),%d5
	move.l %d4,-(%sp)
	pea 256.w
	jsr (%a2)
	lea (16,%sp),%sp
	move.w (%a3),%d1
	sub.l %d5,%d1
	and.l #65535,%d1
	cmp.l %d2,%d1
	jcc .L519
	move.l %d1,%d2
.L519:
	subq.l #1,%d3
	tst.l %d3
	jne .L520
	move.l %d2,%d0
	movem.l (%sp),#3132
	lea (24,%sp),%sp
	rts
	.size	best_ticks.constprop.0, .-best_ticks.constprop.0
	.section	.text.led_set.constprop.0,"ax",@progbits
	.align	2
	.type	led_set.constprop.0, @function
led_set.constprop.0:
	lea (-12,%sp),%sp
	move.b led_mode+8,%d1
	movem.l #28,(%sp)
	move.l 16(%sp),%d0
	clr.l %d2
	move.b %d0,%d2
	and.l #255,%d1
	cmp.l %d1,%d2
	jeq .L523
#APP
| 113 "../drum_machine/kernel/src/panel.c" 1
	move.w %sr,%d2
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	moveq #1,%d4
	move.b %d0,led_mode+8
	move.l panel_led_gen,%d1
	addq.l #1,%d1
	move.l %d1,panel_led_gen
	cmp.l %d0,%d4
	seq %d1
	move.w led_on,%d3
	ext.w %d1
	neg.l %d1
	bclr #8,%d3
	lsl.l #8,%d1
	or.l %d3,%d1
	moveq #3,%d3
	move.w %d1,led_on
	cmp.l %d0,%d3
	seq %d0
	move.w led_slow,%d1
	ext.w %d0
	neg.l %d0
	bclr #8,%d1
	lsl.l #8,%d0
	move.w %d1,led_slow
	move.w led_fast,%d1
	bclr #8,%d1
	or.l %d1,%d0
	move.w %d0,led_fast
#APP
| 116 "../drum_machine/kernel/src/panel.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
.L523:
	moveq #1,%d4
	move.l %d4,led_named
	movem.l (%sp),#28
	lea (12,%sp),%sp
	rts
	.size	led_set.constprop.0, .-led_set.constprop.0
	.section	.text.ipl_raise.constprop.0,"ax",@progbits
	.align	2
	.type	ipl_raise.constprop.0, @function
ipl_raise.constprop.0:
#APP
| 42 "../drum_machine/kernel/src/qspi.c" 1
	move.w %sr,%d0
| 0 "" 2
#NO_APP
	btst #10,%d0
	jne .L524
	move.l %d0,%d1
	and.l #-1793,%d1
	bset #10,%d1
#APP
| 46 "../drum_machine/kernel/src/qspi.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
.L524:
	rts
	.size	ipl_raise.constprop.0, .-ipl_raise.constprop.0
	.section	.text.async_stop.part.0,"ax",@progbits
	.align	2
	.type	async_stop.part.0, @function
async_stop.part.0:
	move.l %d2,-(%sp)
	jsr (ipl_raise.constprop.0)
	move.b eng_busy,%d1
	jeq .L527
	move.l #200000,%d1
.L529:
	move.w 1073742860,%d2
	btst #0,%d2
	jne .L528
	subq.l #1,%d1
	tst.l %d1
	jne .L529
.L528:
	moveq #1,%d1
	move.w %d1,1073742860
	clr.b %d1
	move.b %d1,eng_busy
.L527:
	clr.l eng_start
#APP
| 51 "../drum_machine/kernel/src/qspi.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	moveq #-1,%d0
	move.l (%sp)+,%d2
	clr.l async_on
	clr.l dirty
	move.l %d0,e_col
	move.l %d0,e_data
	clr.l shadow_ok
	rts
	.size	async_stop.part.0, .-async_stop.part.0
	.section	.text.qspi_xfer,"ax",@progbits
	.align	2
	.type	qspi_xfer, @function
qspi_xfer:
	lea (-16,%sp),%sp
	movem.l #1052,(%sp)
	move.l 20(%sp),%d2
	move.l 24(%sp),%a2
	move.l 28(%sp),%d4
	jsr (ipl_raise.constprop.0)
	move.l %d0,%d3
	moveq #1,%d0
	move.b %d0,eng_hold
	move.b eng_busy,%d0
	jeq .L535
	move.l #200000,%d0
.L537:
	move.w 1073742860,%d1
	btst #0,%d1
	jne .L536
	subq.l #1,%d0
	tst.l %d0
	jne .L537
.L536:
	clr.b %d0
	move.b %d0,eng_busy
.L535:
	moveq #3,%d0
	cmp.l %d2,%d0
	jne .L538
	move.l #300,%d0
.L539:
	subq.l #1,%d0
	move.w 1073742860,%d1
	tst.l %d0
	jne .L539
.L538:
	move.l %d2,-(%sp)
	jsr qsetup
	addq.l #4,%sp
	move.l %d4,%d1
	subq.l #1,%d1
	lsl.l #8,%d1
	clr.w %d0
	bset #12,%d1
	move.w %d1,1073742856
	move.w %d0,1073742864
	clr.l %d1
.L540:
	move.w (%a2,%d1.l*2),%d0
	addq.l #1,%d1
	move.w %d0,1073742868
	cmp.l %d4,%d1
	jne .L540
	moveq #1,%d0
	move.w %d0,1073742860
	moveq #6,%d0
	muls.l %d2,%d0
	move.l %d0,%a0
	add.l #setup+2,%a0
	move.w (%a0),%d0
	or.l #-32768,%d0
	move.w %d0,1073742852
	move.l #200000,%d0
.L541:
	move.w 1073742860,%d1
	btst #0,%d1
	jeq .L543
	clr.l %d4
.L542:
	subq.l #3,%d2
	tst.l %d2
	jne .L544
	move.l #300,%d0
.L545:
	subq.l #1,%d0
	move.w 1073742860,%d1
	tst.l %d0
	jne .L545
.L544:
	moveq #1,%d0
	move.w %d0,1073742860
	clr.b %d0
	move.b %d0,eng_hold
	jsr start_next
	move.b %d0,eng_busy
#APP
| 51 "../drum_machine/kernel/src/qspi.c" 1
	move.w %d3,%sr
| 0 "" 2
#NO_APP
	move.l %d4,%d0
	movem.l (%sp),#1052
	lea (16,%sp),%sp
	rts
.L543:
	subq.l #1,%d0
	tst.l %d0
	jne .L541
	moveq #-2,%d4
	jra .L542
	.size	qspi_xfer, .-qspi_xfer
	.section	.text.us_of.isra.0,"ax",@progbits
	.align	2
	.type	us_of.isra.0, @function
us_of.isra.0:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%d0
	move.l 16(%sp),%d1
	tst.l %d0
	jeq .L555
	move.l #1000,%d3
	remu.l %d0,%d2:%d1
	divu.l %d0,%d1
	muls.l %d3,%d2
	divu.l %d0,%d2
	move.l #1000,%d0
	muls.l %d0,%d1
	move.l %d2,%d0
	add.l %d1,%d0
.L555:
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
	.size	us_of.isra.0, .-us_of.isra.0
	.section	.text.ld_clust.isra.0,"ax",@progbits
	.align	2
	.type	ld_clust.isra.0, @function
ld_clust.isra.0:
	move.l %d2,-(%sp)
	move.l 12(%sp),%a0
	clr.l %d0
	move.w 26(%a0),%d1
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	clr.l %d1
	move.b 11(%sp),%d1
	subq.l #3,%d1
	and.l #65535,%d0
	tst.l %d1
	jne .L559
	clr.l %d1
	move.w 20(%a0),%d2
	move.w %d2,%d1
	lsl.l #8,%d2
	lsr.l #8,%d1
	or.l %d2,%d1
	swap %d1
	clr.w %d1
	or.l %d1,%d0
.L559:
	move.l (%sp)+,%d2
	rts
	.size	ld_clust.isra.0, .-ld_clust.isra.0
	.section	.text.qspi_unlock,"ax",@progbits
	.align	2
	.type	qspi_unlock, @function
qspi_unlock:
	jsr (scheduler_running.lto_priv.1)
	tst.l %d0
	jeq .L561
	move.l (mtx.lto_priv.0),%d0
	tst.l %d0
	jeq .L561
	move.l %d0,-(%sp)
	jsr rt_sem_give
	addq.l #4,%sp
.L561:
	rts
	.size	qspi_unlock, .-qspi_unlock
	.section	.text.unlock.lto_priv.0,"ax",@progbits
	.align	2
	.type	unlock.lto_priv.0, @function
unlock.lto_priv.0:
	move.l (mtx.lto_priv.1),%d0
	tst.l %d0
	jeq .L569
	move.l %d0,-(%sp)
	jsr rt_sem_give
	addq.l #4,%sp
.L569:
	rts
	.size	unlock.lto_priv.0, .-unlock.lto_priv.0
	.section	.text.unlock_volume,"ax",@progbits
	.align	2
	.type	unlock_volume, @function
unlock_volume:
	move.l 4(%sp),%a0
	move.l 8(%sp),%d0
	tst.l %a0
	jeq .L574
	moveq #12,%d1
	cmp.l %d0,%d1
	jcs .L576
	moveq #10,%d1
	cmp.l %d0,%d1
	jcs .L574
.L577:
	clr.l %d0
	move.b 2(%a0),%d0
	lea ffmtx,%a0
	lea (%a0,%d0.l*4),%a0
	move.l (%a0),4(%sp)
	jra rt_sem_give
.L576:
	moveq #15,%d1
	cmp.l %d0,%d1
	jne .L577
.L574:
	rts
	.size	unlock_volume, .-unlock_volume
	.section	.text.lock.lto_priv.0,"ax",@progbits
	.align	2
	.type	lock.lto_priv.0, @function
lock.lto_priv.0:
	move.l (mtx.lto_priv.1),%d0
	tst.l %d0
	jeq .L584
	pea -1.w
	move.l %d0,-(%sp)
	jsr rt_sem_take
	addq.l #8,%sp
.L584:
	rts
	.size	lock.lto_priv.0, .-lock.lto_priv.0
	.section	.text.lock.lto_priv.1,"ax",@progbits
	.align	2
	.type	lock.lto_priv.1, @function
lock.lto_priv.1:
	move.l (mtx.lto_priv.2),%d0
	tst.l %d0
	jeq .L589
	pea -1.w
	move.l %d0,-(%sp)
	jsr rt_sem_take
	addq.l #8,%sp
.L589:
	rts
	.size	lock.lto_priv.1, .-lock.lto_priv.1
	.section	.text.walk,"ax",@progbits
	.align	2
	.type	walk, @function
walk:
	move.l %a2,-(%sp)
	sub.l %a2,%a2
	move.l %d2,-(%sp)
	clr.l %d2
	jsr (lock.lto_priv.1)
	move.l top,%d1
	move.l #65536,%a0
.L595:
	cmp.l %a0,%d1
	jhi .L598
	move.l (mtx.lto_priv.2),%d0
	tst.l %d0
	jeq .L599
	move.l %d0,-(%sp)
	jsr rt_sem_give
	addq.l #4,%sp
.L599:
	tst.l 12(%sp)
	jeq .L594
	move.l %d2,%a2
.L594:
	move.l (%sp)+,%d2
	move.l %a2,%d0
	move.l (%sp)+,%a2
	rts
.L598:
	move.l (%a0),%a1
	tst.l 8(%a0)
	jne .L596
	move.l %a1,%d0
	add.l #-16,%d0
	lea -16(%a1,%a2.l),%a2
	cmp.l %d2,%d0
	jls .L596
	move.l %d0,%d2
.L596:
	add.l %a1,%a0
	jra .L595
	.size	walk, .-walk
	.section	.text.validate,"ax",@progbits
	.align	2
	.type	validate, @function
validate:
	move.l %a2,-(%sp)
	move.l 8(%sp),%a2
	tst.l %a2
	jeq .L611
	move.l (%a2),%a0
	tst.l %a0
	jne .L609
.L613:
	moveq #9,%d0
.L617:
	sub.l %a2,%a2
	jra .L608
.L609:
	tst.b (%a0)
	jeq .L613
	clr.l %d1
	clr.l %d0
	move.w 4(%a2),%d1
	move.w 6(%a0),%d0
	cmp.l %d1,%d0
	jne .L613
	pea 5000.w
	clr.l %d0
	move.b 2(%a0),%d0
	lea ffmtx,%a0
	move.l (%a0,%d0.l*4),-(%sp)
	jsr rt_sem_take
	addq.l #8,%sp
	moveq #1,%d1
	cmp.l %d0,%d1
	jne .L614
	move.l (%a2),%a2
	move.b dstat,%d0
	and.l %d1,%d0
	move.b 1(%a2),%d1
	or.l %d0,%d1
	clr.l %d0
	tst.b %d1
	jeq .L608
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	jra .L613
.L611:
	moveq #9,%d0
.L608:
	move.l 12(%sp),%a0
	move.l %a2,(%a0)
	move.l (%sp)+,%a2
	rts
.L614:
	moveq #15,%d0
	jra .L617
	.size	validate, .-validate
	.section	.text.qspi_lock.isra.0,"ax",@progbits
	.align	2
	.type	qspi_lock.isra.0, @function
qspi_lock.isra.0:
	jsr (scheduler_running.lto_priv.1)
	tst.l %d0
	jeq .L618
	move.l (mtx.lto_priv.0),%d0
	tst.l %d0
	jeq .L618
	move.l 4(%sp),-(%sp)
	move.l %d0,-(%sp)
	jsr rt_sem_take
	addq.l #8,%sp
.L618:
	rts
	.size	qspi_lock.isra.0, .-qspi_lock.isra.0
	.section	.text.codec_write.constprop.0,"ax",@progbits
	.align	2
	.type	codec_write.constprop.0, @function
codec_write.constprop.0:
	move.l %d2,-(%sp)
	pea -1.w
	jsr (qspi_lock.isra.0)
	pea 2.w
	move.l 16(%sp),-(%sp)
	pea 3.w
	jsr qspi_xfer
	move.l %d0,%d2
	jsr qspi_unlock
	lea (16,%sp),%sp
	move.l %d2,%d0
	move.l (%sp)+,%d2
	rts
	.size	codec_write.constprop.0, .-codec_write.constprop.0
	.section	.text.w2,"ax",@progbits
	.align	2
	.type	w2, @function
w2:
	link.w %fp,#-4
	move.w 10(%fp),-4(%fp)
	pea -4(%fp)
	move.w 14(%fp),-2(%fp)
	jsr (codec_write.constprop.0)
	addq.l #4,%sp
	unlk %fp
	rts
	.size	w2, .-w2
	.section	.text.vPortFree,"ax",@progbits
	.align	2
	.type	vPortFree, @function
vPortFree:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%a1
	tst.l %a1
	jeq .L628
	move.l %a1,%d0
	add.l #-16,%d0
	tst.l -12(%a1)
	jlt .L630
#APP
| 76 "../drum_machine/kernel/rtos/heap.c" 1
	trap #15
| 0 "" 2
#NO_APP
.L630:
	move.l rt_lock,%d1
	addq.l #1,%d1
	lea head,%a0
	move.l %d1,rt_lock
	move.l -12(%a1),%d1
	bclr #31,%d1
	move.l %d1,-12(%a1)
	add.l %d1,free_b
.L631:
	move.l %a0,%a2
	move.l (%a0),%a0
	cmp.l %a0,%d0
	jhi .L631
	cmp.l tail.l,%a0
	jeq .L632
	move.l %d0,%d2
	add.l %d1,%d2
	cmp.l %a0,%d2
	jne .L632
	add.l 4(%a0),%d1
	move.l (%a0),%a0
	move.l %d1,-12(%a1)
.L632:
	move.l %a0,-16(%a1)
	cmp.l #head,%a2
	jeq .L633
	move.l 4(%a2),%d1
	move.l %a2,%d2
	add.l %d1,%d2
	cmp.l %d0,%d2
	jne .L633
	add.l -12(%a1),%d1
	move.l %a0,%d0
	move.l %d1,4(%a2)
.L633:
	move.l (%sp)+,%d2
	move.l %d0,(%a2)
	move.l (%sp)+,%a2
	jra rt_unlock_all
.L628:
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
	.size	vPortFree, .-vPortFree
	.section	.sram.text
	.align	2
	.type	probe_task, @function
probe_task:
	lea (-40,%sp),%sp
	movem.l #15364,(%sp)
	lea rt_notify_take,%a4
	lea probe_on,%a5
	lea rt_notify_give,%a3
.L640:
	pea -1.w
	pea 1.w
	jsr (%a4)
	move.l (cur.lto_priv.1),%a2
	move.l audio_send_irqs,%d0
	move.l %d0,28(%sp)
	move.l audio_in_irqs,%d0
	move.l %d0,32(%sp)
	move.l audio_irqs,%d0
	move.l %d0,36(%sp)
	move.l audio_input_irqs,%d0
	move.l %d0,40(%sp)
	move.l rt_ticks,%d0
	move.l %d0,44(%sp)
#APP
| 65 "rtbench.c" 1
	move.w %sr,%d2
| 0 "" 2
#NO_APP
	move.l (%a2),%d0
	move.l %d2,%d1
	lsl.l #8,%d0
	and.l #-1793,%d1
	or.l %d1,%d0
#APP
| 67 "rtbench.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	move.l 8(%a2),-(%sp)
	move.l 4(%a2),-(%sp)
	pea 12(%a2)
	jsr (%a5)
#APP
| 70 "rtbench.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
	lea (32,%a2),%a0
	lea (40,%sp),%a1
	lea (52,%a2),%a2
	lea (20,%sp),%sp
	move.l audio_send_irqs,%d0
	move.l %d0,-20(%a2)
	move.l audio_in_irqs,%d0
	move.l %d0,-16(%a2)
	move.l audio_irqs,%d0
	move.l %d0,-12(%a2)
	move.l audio_input_irqs,%d0
	move.l %d0,-8(%a2)
	move.l rt_ticks,%d0
	move.l %d0,-4(%a2)
.L639:
	move.l (%a0),%d0
	sub.l (%a1)+,%d0
	move.l %d0,(%a0)+
	cmp.l %a0,%a2
	jne .L639
	move.l waiter,-(%sp)
	jsr (%a3)
	addq.l #4,%sp
	jra .L640
	.size	probe_task, .-probe_task
	.section	.text.run,"ax",@progbits
	.align	2
	.type	run, @function
run:
	move.l 8(%sp),%a0
	move.l 4(%sp),%d1
	move.l #stk_probe+1024,%d0
	move.l 12(%sp),(%a0)
	move.l 16(%sp),4(%a0)
	tst.l 20(%sp)
	jne .L643
	clr.l %d0
.L643:
	move.l %d0,8(%a0)
	move.l %a0,(cur.lto_priv.1)
	move.l %d1,-(%sp)
	jsr rt_notify_give
	addq.l #4,%sp
	moveq #-1,%d0
	move.l %d0,8(%sp)
	moveq #1,%d0
	move.l %d0,4(%sp)
	jra rt_notify_take
	.size	run, .-run
	.section	.sram.text
	.align	2
	.type	ping_task, @function
ping_task:
	lea (-48,%sp),%sp
	movem.l #31996,(%sp)
	move.l 52(%sp),%a2
	lea rt_notify_take,%a4
	lea rt_delay,%a6
	lea rt_notify_give,%a3
.L646:
	pea -1.w
	pea 1.w
	jsr (%a4)
	move.l 24(%a2),%d0
	addq.l #8,%sp
	move.l 12(%a2),%d2
	tst.l %d0
	jne .L647
	move.l 20(%a2),%d0
	move.l (%a2),%d3
	addq.l #4,%d3
	move.l %d0,44(%sp)
	move.l 16(%a2),%d4
	clr.l %d7
	move.l #65535,%d6
	clr.l %d5
	move.w 1073742156,%a5
.L652:
	cmp.l %d5,%d3
	jne .L658
	move.l %d7,4(%a2)
	move.l %d6,8(%a2)
	jra .L667
.L650:
	tst.l %d2
	jeq .L649
#APP
| 72 "rtbench.c" 1
	move.l #0x81000500,%d0
	movec %d0,%cacr
| 0 "" 2
#NO_APP
.L649:
	pea 1.w
	jsr (%a6)
	addq.l #4,%sp
.L647:
	move.l 28(%a2),%d0
	tst.l %d0
	jeq .L650
.L667:
	move.l waiter,-(%sp)
	jsr (%a3)
	addq.l #4,%sp
	jra .L646
.L658:
	tst.l %d2
	jeq .L653
#APP
| 72 "rtbench.c" 1
	move.l #0x81000500,%d0
	movec %d0,%cacr
| 0 "" 2
#NO_APP
.L653:
	tst.l %d4
	jeq .L654
#APP
| 129 "../drum_machine/kernel/rtos/rtos.h" 1
	trap #14
| 0 "" 2
#NO_APP
.L655:
	moveq #3,%d0
	move.w 1073742156,%d1
	cmp.l %d5,%d0
	jcc .L656
	move.l %d1,%d0
	sub.l %a5,%d0
	and.l #65535,%d0
	add.l %d0,%d7
	cmp.l %d6,%d0
	jcc .L656
	move.l %d0,%d6
.L656:
	addq.l #1,%d5
	move.w %d1,%a5
	jra .L652
.L654:
	move.l 44(%sp),-(%sp)
	jsr (%a3)
	pea -1.w
	pea 1.w
	jsr (%a4)
	lea (12,%sp),%sp
	jra .L655
	.size	ping_task, .-ping_task
	.align	2
	.type	pong_task, @function
pong_task:
	move.l %a3,-(%sp)
	lea rt_notify_take,%a3
	move.l %a2,-(%sp)
	lea rt_notify_give,%a2
.L669:
	pea -1.w
	pea 1.w
	jsr (%a3)
	move.l 20(%sp),%a0
	move.l (%a0),-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	jra .L669
	.size	pong_task, .-pong_task
	.align	2
	.type	crit_t, @function
crit_t:
	lea (-28,%sp),%sp
	movem.l #7228,(%sp)
	move.l rt_cur,%d5
	moveq #64,%d2
	lea rt_notify_give,%a2
	lea rt_notify_take,%a3
	lea rt_unlock_all,%a4
	move.w 1073742156,%d4
	move.l 32(%sp),%d3
.L677:
	tst.l 36(%sp)
	jeq .L671
#APP
| 72 "rtbench.c" 1
	move.l #0x81000500,%d0
	movec %d0,%cacr
| 0 "" 2
#NO_APP
.L671:
	moveq #1,%d0
	cmp.l %d3,%d0
	jne .L672
#APP
| 253 "rtbench.c" 1
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	move.l rt_crit,%d0
	addq.l #1,%d0
	move.l %d0,rt_crit
	move.l rt_crit,%d0
	subq.l #1,%d0
	move.l %d0,rt_crit
	tst.l %d0
	jne .L674
#APP
| 254 "rtbench.c" 1
	move.w #0x2000,%sr
| 0 "" 2
#NO_APP
.L674:
	subq.l #1,%d2
	tst.l %d2
	jne .L677
	move.w 1073742156,%d0
	sub.l %d4,%d0
	movem.l (%sp),#7228
	and.l #65535,%d0
	lea (28,%sp),%sp
	rts
.L672:
	moveq #2,%d0
	cmp.l %d3,%d0
	jne .L675
	move.l rt_lock,%d0
	addq.l #1,%d0
	move.l %d0,rt_lock
	jsr (%a4)
	jra .L674
.L675:
	moveq #3,%d0
	cmp.l %d3,%d0
	jne .L674
	move.l %d5,-(%sp)
	jsr (%a2)
	clr.l -(%sp)
	pea 1.w
	jsr (%a3)
	lea (12,%sp),%sp
	jra .L674
	.size	crit_t, .-crit_t
	.section	.text.crit10,"ax",@progbits
	.align	2
	.type	crit10, @function
crit10:
	lea (-20,%sp),%sp
	movem.l #1084,(%sp)
	move.l 28(%sp),%d5
	moveq #5,%d2
	moveq #-1,%d3
	moveq #-1,%d4
	lea crit_t,%a2
.L685:
	move.l %d5,-(%sp)
	clr.l -(%sp)
	jsr (%a2)
	addq.l #8,%sp
	cmp.l %d3,%d0
	jcc .L683
	move.l %d0,%d3
.L683:
	move.l %d5,-(%sp)
	move.l 28(%sp),-(%sp)
	jsr (%a2)
	addq.l #8,%sp
	cmp.l %d4,%d0
	jcc .L684
	move.l %d0,%d4
.L684:
	subq.l #1,%d2
	tst.l %d2
	jne .L685
	cmp.l %d3,%d4
	jls .L682
	move.l %d4,%d2
	sub.l %d3,%d2
	move.l #160,%d0
	muls.l %d0,%d2
	lsr.l #6,%d2
.L682:
	move.l %d2,%d0
	movem.l (%sp),#1084
	lea (20,%sp),%sp
	rts
	.size	crit10, .-crit10
	.section	.text.irq_disable,"ax",@progbits
	.align	2
	.globl	irq_disable
	.type	irq_disable, @function
irq_disable:
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d0
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	rts
	.size	irq_disable, .-irq_disable
	.section	.text.irq_restore,"ax",@progbits
	.align	2
	.globl	irq_restore
	.type	irq_restore, @function
irq_restore:
	move.l 4(%sp),%d0
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	rts
	.size	irq_restore, .-irq_restore
	.section	.text.gpio_out_modify,"ax",@progbits
	.align	2
	.globl	gpio_out_modify
	.type	gpio_out_modify, @function
gpio_out_modify:
	move.l %d2,-(%sp)
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d1
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l 8(%sp),%d0
	not.l %d0
	move.l #-2147483644,%a0
	move.l (%a0),%d2
	and.l %d2,%d0
	or.l 12(%sp),%d0
	move.l %d0,(%a0)
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
	move.l (%sp)+,%d2
	rts
	.size	gpio_out_modify, .-gpio_out_modify
	.section	.text.lcd_start,"ax",@progbits
	.align	2
	.type	lcd_start, @function
lcd_start:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l e_data,%d2
	tst.l %d2
	jge .L692
	move.l dirty,%d0
	tst.l %d0
	jeq .L699
	clr.l %d2
.L694:
	btst #0,%d0
	jeq .L695
	moveq #1,%d0
	lsl.l %d2,%d0
	move.l dirty,%d1
	not.l %d0
	and.l %d1,%d0
	move.l %d0,dirty
	cmp.l e_col.l,%d2
	jeq .L692
	clr.l -(%sp)
	moveq #3,%d3
	move.l #1073741824,-(%sp)
	and.l %d2,%d3
	jsr gpio_out_modify
	pea 1.w
	move.l %d2,%d0
	asr.l #2,%d0
	add.l %d3,%d3
	lsl.l #8,%d0
	move.l %d2,e_data
	or.l %d0,%d3
	jsr qsetup
	lea (12,%sp),%sp
	move.w #4352,%d0
	or.l #-20464,%d3
	move.w %d0,1073742856
	clr.w %d0
	move.w %d0,1073742864
	move.w #1251,%d0
	move.w %d3,1073742868
	move.w %d0,1073742868
	move.w #257,%d0
	move.w %d0,1073742860
	move.w #-32511,%d0
	move.w %d0,1073742852
.L696:
	moveq #1,%d0
.L691:
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
.L695:
	lsr.l #1,%d0
	addq.l #1,%d2
	jra .L694
.L692:
	moveq #3,%d3
	move.l #1073741824,-(%sp)
	and.l %d2,%d3
	clr.l -(%sp)
	jsr gpio_out_modify
	addq.l #8,%sp
	moveq #-1,%d0
	move.l %d0,e_data
	moveq #3,%d0
	cmp.l %d3,%d0
	jeq .L700
	move.l %d2,%d0
	addq.l #1,%d0
.L697:
	pea 1.w
	addq.l #1,st_chunks
	asr.l #2,%d2
	lsl.l #7,%d2
	move.l %d0,e_col
	lsl.l #5,%d3
	jsr qsetup
	addq.l #4,%sp
	move.l %d2,%a0
	add.l %d3,%a0
	add.l #shadow,%a0
	move.l %a0,%d1
	add.l #32,%d1
	move.w #7936,%d0
	move.w %d0,1073742856
	clr.w %d0
	move.w %d0,1073742864
.L698:
	move.l (%a0)+,%d0
	move.l %d0,%d2
	move.l #1073742868,%a1
	clr.w %d2
	swap %d2
	move.w %d2,(%a1)
	move.w %d0,(%a1)
	cmp.l %d1,%a0
	jne .L698
	move.w #257,%d0
	move.w %d0,1073742860
	move.w #-32511,%d0
	move.w %d0,1073742852
	jra .L696
.L700:
	moveq #-1,%d0
	jra .L697
.L699:
	clr.l %d0
	jra .L691
	.size	lcd_start, .-lcd_start
	.section	.text.cmd.lto_priv.0,"ax",@progbits
	.align	2
	.type	cmd.lto_priv.0, @function
cmd.lto_priv.0:
	lea (-32,%sp),%sp
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 48(%sp),%d2
	clr.l -(%sp)
	move.l #1073741824,-(%sp)
	jsr gpio_out_modify
	lea (16,%sp),%a0
	addq.l #8,%sp
	clr.l %d0
	move.l %a0,%d1
.L703:
	move.l 44(%sp),%a1
	clr.l %d3
	move.b (%a1,%d0.l),%d3
	addq.l #1,%d0
	move.w %d3,(%a0)+
	cmp.l %d2,%d0
	jne .L703
	move.l %d2,-(%sp)
	move.l %d1,-(%sp)
	clr.l -(%sp)
	jsr qspi_xfer
	lea (12,%sp),%sp
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	lea (32,%sp),%sp
	rts
	.size	cmd.lto_priv.0, .-cmd.lto_priv.0
	.section	.text.lcd_raw_flush,"ax",@progbits
	.align	2
	.type	lcd_raw_flush, @function
lcd_raw_flush:
	lea (-76,%sp),%sp
	movem.l #15612,(%sp)
	tst.l async_on
	jeq .L706
	jsr (async_stop.part.0)
.L706:
	move.l %sp,%d5
	move.l #lcd_fb,%d4
	clr.l %d2
	add.l #41,%d5
	lea (cmd.lto_priv.0),%a3
	lea gpio_out_modify,%a4
	lea (44,%sp),%a2
	lea qspi_xfer,%a5
	move.w #4100,%d6
.L710:
	moveq #-80,%d0
	clr.l %d3
	or.l %d2,%d0
	move.w %d6,42(%sp)
	move.b %d0,41(%sp)
	pea 3.w
	move.l %d5,-(%sp)
	jsr (%a3)
	move.l #1073741824,-(%sp)
	clr.l -(%sp)
	jsr (%a4)
	lea (16,%sp),%sp
.L707:
	move.l %d3,%a0
	add.l %d4,%a0
	clr.l %d0
.L708:
	clr.l %d7
	move.b (%a0),%d7
	clr.l %d1
	move.b 1(%a0),%d1
	addq.l #2,%d0
	addq.l #2,%a0
	lsl.l #8,%d7
	or.l %d7,%d1
	move.w %d1,-2(%a2,%d0.l)
	moveq #32,%d1
	cmp.l %d0,%d1
	jne .L708
	pea 16.w
	add.l #32,%d3
	move.l %a2,-(%sp)
	pea 1.w
	jsr (%a5)
	lea (12,%sp),%sp
	cmp.l #128,%d3
	jne .L707
	addq.l #1,%d2
	add.l #128,%d4
	moveq #8,%d0
	cmp.l %d2,%d0
	jne .L710
	movem.l (%sp),#15612
	lea (76,%sp),%sp
	rts
	.size	lcd_raw_flush, .-lcd_raw_flush
	.section	.text.gpio1_out_modify,"ax",@progbits
	.align	2
	.globl	gpio1_out_modify
	.type	gpio1_out_modify, @function
gpio1_out_modify:
	move.l %d2,-(%sp)
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d1
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l 8(%sp),%d0
	not.l %d0
	move.l #-2147483468,%a0
	move.l (%a0),%d2
	and.l %d2,%d0
	or.l 12(%sp),%d0
	move.l %d0,(%a0)
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
	move.l (%sp)+,%d2
	rts
	.size	gpio1_out_modify, .-gpio1_out_modify
	.section	.text.delay_loops,"ax",@progbits
	.align	2
	.globl	delay_loops
	.type	delay_loops, @function
delay_loops:
	clr.l %d0
.L715:
	cmp.l 4(%sp),%d0
	jne .L716
	rts
.L716:
#APP
| 38 "../drum_machine/kernel/src/cpu.c" 1
	nop
| 0 "" 2
#NO_APP
	addq.l #1,%d0
	jra .L715
	.size	delay_loops, .-delay_loops
	.section	.text.sdh_to_idle.isra.0,"ax",@progbits
	.align	2
	.type	sdh_to_idle.isra.0, @function
sdh_to_idle.isra.0:
	clr.l -2147482524
	moveq #-1,%d0
	clr.l -2147482520
	move.l %d0,-2147482500
	tst.l sdh
	jeq .L718
	move.l #3168344,%d0
	tst.l rx_fall
	jeq .L719
	move.l #3692632,%d0
.L719:
	move.l #-2147482528,%a0
	move.l %d0,(%a0)
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
	jsr wait_tran
	move.l #255,%d0
	move.l %d0,-2147482500
	pea 6.w
	clr.l -(%sp)
	clr.l -(%sp)
	jsr send_cmd
	lea (12,%sp),%sp
	tst.l %d0
	jne .L728
	jsr (scheduler_running.lto_priv.0)
	tst.l %d0
	jeq .L721
.L729:
	pea 2.w
	jsr rt_delay
	addq.l #4,%sp
.L718:
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	clr.l sdh
	clr.l hs_on
	rts
.L721:
	move.l #80000,-(%sp)
	jsr delay_loops
	addq.l #4,%sp
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	clr.l sdh
	clr.l hs_on
	rts
.L728:
	clr.l -2147482524
	moveq #-1,%d0
	clr.l -2147482520
	move.l %d0,-2147482500
	jsr (scheduler_running.lto_priv.0)
	tst.l %d0
	jeq .L721
	jra .L729
	.size	sdh_to_idle.isra.0, .-sdh_to_idle.isra.0
	.section	.text.delay_ms,"ax",@progbits
	.align	2
	.globl	delay_ms
	.type	delay_ms, @function
delay_ms:
	move.l %d2,-(%sp)
	move.l 8(%sp),%d2
	jsr (scheduler_running.lto_priv.0)
	tst.l %d0
	jeq .L731
	move.l %d2,%d0
	tst.l %d2
	jne .L732
	moveq #1,%d0
.L732:
	move.l %d0,8(%sp)
	move.l (%sp)+,%d2
	jra rt_delay
.L731:
	move.l #40000,%d0
	muls.l %d2,%d0
	move.l %d0,8(%sp)
	move.l (%sp)+,%d2
	jra delay_loops
	.size	delay_ms, .-delay_ms
	.section	.text.probe_row,"ax",@progbits
	.align	2
	.type	probe_row, @function
probe_row:
	move.l audio_probe_n,%d0
	moveq #15,%d1
	lea (-12,%sp),%sp
	and.l %d1,%d0
	movem.l #1036,(%sp)
	pea 200.w
	mulu.w #12,%d0
	moveq #1,%d2
	clr.l m_n
	move.l %d0,%a2
	add.l #audio_probe_row,%a2
	clr.l m_sum+4
	move.b %d2,in_meter
	clr.l m_sum
	clr.b %d3
	clr.l m_pk+4
	clr.l m_pk
	jsr delay_ms
	move.l m_n,%d0
	move.l #65535,%d1
	move.w 22(%sp),(%a2)
	move.w 26(%sp),2(%a2)
	addq.l #4,%sp
	move.b %d3,in_meter
	tst.l %d0
	jeq .L734
	moveq #10,%d3
	move.l %d0,%d2
	divu.l %d3,%d2
	move.l m_sum,%d1
	addq.l #1,%d2
	divu.l %d2,%d1
.L734:
	move.l m_pk,%a0
	cmp.l #65536,%a0
	jcs .L735
	move.l #65535,%a0
.L735:
	move.w %a0,4(%a2)
	cmp.l #65536,%d1
	jcs .L736
	move.l #65535,%d1
.L736:
	move.w %d1,8(%a2)
	move.l #65535,%d1
	tst.l %d0
	jeq .L737
	moveq #10,%d2
	divu.l %d2,%d0
	move.l m_sum+4,%d1
	addq.l #1,%d0
	divu.l %d0,%d1
.L737:
	move.l m_pk+4,%d0
	cmp.l #65536,%d0
	jcs .L738
	move.l #65535,%d0
.L738:
	move.w %d0,6(%a2)
	move.l %d1,%d0
	cmp.l #65536,%d1
	jcs .L739
	move.l #65535,%d0
.L739:
	move.w %d0,10(%a2)
	move.l audio_probe_n,%d0
	addq.l #1,%d0
	movem.l (%sp),#1036
	move.l %d0,audio_probe_n
	lea (12,%sp),%sp
	rts
	.size	probe_row, .-probe_row
	.section	.text.codec_probe,"ax",@progbits
	.align	2
	.type	codec_probe, @function
codec_probe:
	lea (-44,%sp),%sp
	movem.l #31868,(%sp)
	move.l 48(%sp),%d4
	lea probe_row,%a3
	lea w2,%a2
	lea delay_ms,%a4
	clr.l -(%sp)
	move.l %d4,-(%sp)
	jsr (%a3)
	pea 17.w
	pea 87.w
	jsr (%a2)
	pea 200.w
	move.l %d0,%d2
	jsr (%a4)
	pea 1.w
	move.l %d4,-(%sp)
	jsr (%a3)
	pea 63.w
	pea 82.w
	jsr (%a2)
	lea (36,%sp),%sp
	pea 200.w
	or.l %d0,%d2
	jsr (%a4)
	pea 2.w
	move.l %d4,-(%sp)
	jsr (%a3)
	clr.l -(%sp)
	pea 81.w
	jsr (%a2)
	pea 200.w
	or.l %d0,%d2
	jsr (%a4)
	pea 3.w
	move.l %d4,-(%sp)
	jsr (%a3)
	lea (28,%sp),%sp
	clr.l (%sp)
	pea 90.w
	jsr (%a2)
	addq.l #8,%sp
	or.l %d0,%d2
	move.b in_mode,%d0
	jmi .L745
	extb.l %d0
	moveq #4,%d3
	move.b in_mode+1,%d1
	move.b %d1,%d5
	extb.l %d5
	cmp.l %d0,%d3
	jcs .L749
	and.l #255,%d1
	cmp.l %d1,%d3
	jcs .L749
	lea (gain.1),%a6
	move.b (%a6,%d0.l),%d0
	move.l %sp,%d6
	add.l #40,%d6
	lea (codec_write.constprop.0),%a5
	moveq #79,%d1
	and.l #255,%d0
	move.w %d1,40(%sp)
	move.w %d0,42(%sp)
	move.l %d6,-(%sp)
	jsr (%a5)
	move.l %d0,%d3
	moveq #80,%d0
	move.w %d0,44(%sp)
	clr.l %d0
	move.b (%a6,%d5.l),%d0
	move.w %d0,46(%sp)
	move.l %d6,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	or.l %d3,%d0
	jeq .L746
	moveq #-2,%d0
.L746:
	or.l %d0,%d2
.L745:
	pea 200.w
	jsr (%a4)
	pea 4.w
	move.l %d4,-(%sp)
	jsr (%a3)
	clr.l -(%sp)
	pea 83.w
	jsr (%a2)
	move.l %d0,%d3
	clr.l -(%sp)
	pea 84.w
	or.l %d3,%d2
	jsr (%a2)
	pea 1.w
	move.l %d0,%d5
	pea 86.w
	or.l %d2,%d5
	jsr (%a2)
	lea (36,%sp),%sp
	move.l %d0,%d3
	pea 17.w
	pea 88.w
	or.l %d5,%d3
	jsr (%a2)
	pea 119.w
	move.l %d0,%d2
	pea 89.w
	or.l %d3,%d2
	jsr (%a2)
	pea 200.w
	or.l %d0,%d2
	jsr (%a4)
	pea 5.w
	move.l %d4,-(%sp)
	jsr (%a3)
	lea (28,%sp),%sp
	tst.b in_mode.l
	jlt .L744
	lea gpio_out_modify,%a2
	move.l #-2147483644,%a0
	move.l (%a0),%d3
	move.l (%a0),%d5
	pea 128.w
	pea 128.w
	and.l #147456,%d3
	jsr (%a2)
	move.l #147456,%d1
	eor.l %d3,%d1
	and.l #128,%d5
	move.l %d1,-(%sp)
	move.l #147456,-(%sp)
	jsr (%a2)
	pea 200.w
	jsr (%a4)
	pea 6.w
	move.l %d4,-(%sp)
	jsr (%a3)
	move.l %d3,-(%sp)
	move.l #147456,-(%sp)
	jsr (%a2)
	lea (36,%sp),%sp
	pea 200.w
	jsr (%a4)
	pea 7.w
	move.l %d4,-(%sp)
	jsr (%a3)
	move.l %d5,-(%sp)
	pea 128.w
	jsr (%a2)
	lea (20,%sp),%sp
.L744:
	move.l %d2,%d0
	movem.l (%sp),#31868
	lea (44,%sp),%sp
	rts
.L749:
	moveq #-1,%d0
	jra .L746
	.size	codec_probe, .-codec_probe
	.section	.text.audio_fx_calibrate,"ax",@progbits
	.align	2
	.type	audio_fx_calibrate, @function
audio_fx_calibrate:
	move.l %a2,-(%sp)
	moveq #1,%d0
	lea delay_ms,%a2
	move.l %d2,-(%sp)
	move.l rt_ticks,%d2
	move.l %d0,calib
.L754:
	move.l calib,%d0
	subq.l #3,%d0
	tst.l %d0
	jne .L755
.L759:
	move.l calib,%d0
	subq.l #3,%d0
	tst.l %d0
	jeq .L761
	clr.l calib
	moveq #-1,%d0
.L753:
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
.L755:
	move.l rt_ticks,%d0
	sub.l %d2,%d0
	cmp.l 12(%sp),%d0
	jcc .L759
	pea 2.w
	jsr (%a2)
	addq.l #4,%sp
	jra .L754
.L761:
	clr.l calib
	move.l calib_g,%d0
	move.l calib_f0,%d1
	sub.l %d1,%d0
	jra .L753
	.size	audio_fx_calibrate, .-audio_fx_calibrate
	.section	.text.tx,"ax",@progbits
	.align	2
	.type	tx, @function
tx:
	lea (-28,%sp),%sp
	movem.l #7228,(%sp)
	move.l 32(%sp),%a2
	lea dspfx_uart_isr,%a3
	move.l 36(%sp),%d4
	jsr q_usable
	tst.l %d0
	jeq .L763
	add.l %a2,%d4
	lea delay_ms,%a3
	lea txq,%a4
.L764:
	cmp.l %a2,%d4
	jne .L776
	moveq #1,%d1
	move.b %d1,1073742292
	jra .L770
.L765:
	jsr (%a3)
.L763:
	move.l (q_r.lto_priv.1),%d1
	move.l (q_w.lto_priv.1),%d0
	cmp.l %d1,%d0
	jne .L765
	clr.l %d0
.L766:
	cmp.l %d0,%d4
	jne .L777
.L770:
	clr.l %d0
	jra .L762
.L769:
	subq.l #1,%d1
	tst.l %d1
	jne .L767
.L773:
	moveq #-1,%d0
.L762:
	movem.l (%sp),#7228
	lea (28,%sp),%sp
	rts
.L777:
	move.l #200000,%d1
.L767:
	move.b 1073742276,%d3
	move.w %d3,%ccr
	jne .L769
	move.b (%a2,%d0.l),%d1
	addq.l #1,%d0
	move.b %d1,1073742284
	jra .L766
.L776:
	move.l (q_w.lto_priv.1),%d3
	move.l %d3,%d2
	addq.l #1,%d2
	move.l (q_r.lto_priv.1),%d0
	and.l #511,%d2
	cmp.l %d0,%d2
	jeq .L771
.L775:
	move.l %d2,(q_w.lto_priv.1)
	move.b (%a2)+,(%a4,%d3.l)
	jra .L764
.L771:
	moveq #1,%d0
	move.b %d0,1073742292
	move.l rt_ticks,%d5
.L772:
	move.l (q_r.lto_priv.1),%d0
	cmp.l %d0,%d2
	jne .L775
	move.l rt_ticks,%d0
	sub.l %d5,%d0
	cmp.l #200,%d0
	jhi .L773
	pea 1.w
	jsr (%a3)
	addq.l #4,%sp
	jra .L772
	.size	tx, .-tx
	.section	.text.cmd.lto_priv.1,"ax",@progbits
	.align	2
	.type	cmd.lto_priv.1, @function
cmd.lto_priv.1:
	link.w %fp,#-24
	move.l 16(%fp),%d1
	movem.l #3084,(%sp)
	move.w #-23206,%d2
	move.l 8(%fp),%d0
	clr.l %d3
	move.b %d1,%d3
	move.w %d2,-6(%fp)
	moveq #70,%d2
	move.b %d0,-3(%fp)
	and.l #255,%d0
	move.l 12(%fp),%a3
	add.l %d3,%d0
	move.b %d2,-4(%fp)
	move.l %d1,%d2
	lsr.l #8,%d2
	and.l #255,%d2
	move.w %d1,-2(%fp)
	add.l %d2,%d0
	clr.l %d2
.L782:
	cmp.l %d2,%d1
	jne .L783
	pea 6.w
	lea tx,%a2
	pea -6(%fp)
	move.w %d0,-8(%fp)
	jsr (%a2)
	addq.l #8,%sp
	tst.l %d0
	jeq .L784
.L786:
	moveq #-1,%d0
.L781:
	movem.l -24(%fp),#3084
	unlk %fp
	rts
.L783:
	clr.l %d3
	move.b (%a3,%d2.l),%d3
	addq.l #1,%d2
	add.l %d3,%d0
	jra .L782
.L784:
	move.l %d2,-(%sp)
	move.l %a3,-(%sp)
	jsr (%a2)
	addq.l #8,%sp
	tst.l %d0
	jne .L786
	pea 2.w
	pea -8(%fp)
	jsr (%a2)
	addq.l #8,%sp
	tst.l %d0
	sne %d0
	extb.l %d0
	jra .L781
	.size	cmd.lto_priv.1, .-cmd.lto_priv.1
	.section	.text.dspfx_mode,"ax",@progbits
	.align	2
	.type	dspfx_mode, @function
dspfx_mode:
	link.w %fp,#-4
	move.b 11(%fp),-1(%fp)
	tst.l dspfx
	jeq .L787
	pea 1.w
	pea -1(%fp)
	pea 4.w
	jsr (cmd.lto_priv.1)
	lea (12,%sp),%sp
.L787:
	unlk %fp
	rts
	.size	dspfx_mode, .-dspfx_mode
	.section	.text.tx_done,"ax",@progbits
	.align	2
	.type	tx_done, @function
tx_done:
	lea (-16,%sp),%sp
	movem.l #7172,(%sp)
	move.l rt_ticks,%d2
	lea q_usable,%a2
	lea delay_ms,%a3
	lea dspfx_uart_isr,%a4
.L790:
	move.l (q_r.lto_priv.1),%d1
	move.l (q_w.lto_priv.1),%d0
	cmp.l %d1,%d0
	jne .L795
	move.l #200000,%d0
.L796:
	move.b 1073742276,%d1
	move.w %d1,%ccr
	jpl .L798
	clr.l %d0
	jra .L789
.L795:
	jsr (%a2)
	tst.l %d0
	jne .L791
	jsr (%a4)
	jra .L790
.L791:
	move.l rt_ticks,%d0
	sub.l %d2,%d0
	cmp.l #500,%d0
	jls .L793
.L797:
	moveq #-1,%d0
.L789:
	movem.l (%sp),#7172
	lea (16,%sp),%sp
	rts
.L793:
	pea 1.w
	jsr (%a3)
	addq.l #4,%sp
	jra .L790
.L798:
	subq.l #1,%d0
	tst.l %d0
	jne .L796
	jra .L797
	.size	tx_done, .-tx_done
	.section	.text.cpu_us,"ax",@progbits
	.align	2
	.globl	cpu_us
	.type	cpu_us, @function
cpu_us:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
#APP
| 251 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d2
	move.w #0x2500,%sr
| 0 "" 2
#NO_APP
	move.l rt_ticks,%d0
	move.w 1073742220,%d1
	move.l 1073741888,%d3
	and.l #65535,%d1
	btst #10,%d3
	jeq .L803
	cmp.l #128,%d1
	jcc .L803
	addq.l #1,%d0
.L803:
	move.l #3758337,%d3
	muls.l %d3,%d1
	moveq #20,%d3
	lsr.l %d3,%d1
	move.l #1000,%d3
	muls.l %d3,%d0
	add.l %d0,%d1
	move.l %d1,%a0
	move.l (last.0),%d0
	sub.l %d0,%a0
	tst.l %a0
	jlt .L804
	move.l %d1,%d0
.L804:
	move.l %d0,(last.0)
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
	.size	cpu_us, .-cpu_us
	.section	.rodata.vsnprintf.str1.1,"aMS",@progbits,1
.LC0:
	.string	"0123456789abcdef"
.LC1:
	.string	"0123456789ABCDEF"
.LC2:
	.string	"(null)"
	.section	.text.vsnprintf,"ax",@progbits
	.align	2
	.globl	vsnprintf
	.type	vsnprintf, @function
vsnprintf:
	lea (-84,%sp),%sp
	clr.l %d0
	movem.l #31996,(%sp)
	move.l 88(%sp),%a0
	lea (put.lto_priv.0),%a4
	move.l 92(%sp),%d1
	move.l 96(%sp),%a3
	move.l 100(%sp),%a2
.L809:
	move.b (%a3),%d2
	jne .L861
	tst.l %d1
	jeq .L884
	cmp.l %d1,%d0
	jcs .L874
	subq.l #1,%d1
.L863:
	clr.b %d2
	move.b %d2,(%a0,%d1.l)
.L884:
	movem.l (%sp),#31996
	lea (84,%sp),%sp
	rts
.L861:
	extb.l %d2
	moveq #37,%d3
	cmp.l %d2,%d3
	jne .L810
	addq.l #1,%a3
	clr.l %d6
	clr.l 56(%sp)
	clr.l 52(%sp)
.L811:
	move.l %a3,%a5
	moveq #45,%d4
	move.b (%a5)+,%d2
	extb.l %d2
	cmp.l %d2,%d4
	jeq .L865
	moveq #48,%d5
	cmp.l %d2,%d5
	jeq .L866
	moveq #43,%d7
	cmp.l %d2,%d7
	jne .L814
	moveq #1,%d2
	move.l %d2,56(%sp)
.L813:
	move.l %a5,%a3
	jra .L811
.L810:
	move.l %a0,60(%sp)
	move.l %d1,64(%sp)
	move.l %d0,68(%sp)
	move.l %d2,-(%sp)
	pea 64(%sp)
	jsr (%a4)
	move.l 68(%sp),%a0
	move.l 72(%sp),%d1
	move.l 76(%sp),%d0
	addq.l #8,%sp
.L812:
	addq.l #1,%a3
	jra .L809
.L865:
	moveq #1,%d3
	move.l %d3,52(%sp)
	jra .L813
.L866:
	moveq #1,%d6
	jra .L813
.L814:
	moveq #42,%d4
	cmp.l %d2,%d4
	jne .L867
	move.l (%a2)+,44(%sp)
.L816:
	moveq #46,%d4
	move.b (%a5),%d3
	extb.l %d3
	cmp.l %d3,%d4
	jne .L868
	moveq #42,%d5
	move.b 1(%a5),%d3
	extb.l %d3
	cmp.l %d3,%d5
	jeq .L819
	lea (1,%a5),%a3
	sub.l %a1,%a1
.L820:
	move.l %a3,%a5
	moveq #9,%d2
	move.b (%a3)+,%d3
	move.l %d3,%d4
	add.l #-48,%d4
	and.l #255,%d4
	cmp.l %d4,%d2
	jcs .L822
	move.l %a1,%d4
	moveq #10,%d7
	muls.l %d7,%d4
	extb.l %d3
	move.l %d4,%a5
	lea -48(%a5,%d3.l),%a1
	jra .L820
.L817:
	move.l 44(%sp),%d2
	moveq #10,%d5
	muls.l %d5,%d2
	extb.l %d3
	move.l %d2,%a1
	lea -48(%a1,%d3.l),%a1
	move.l %a1,44(%sp)
.L815:
	move.l %a3,%a5
	moveq #9,%d2
	move.b (%a3)+,%d3
	move.l %d3,%d4
	add.l #-48,%d4
	and.l #255,%d4
	cmp.l %d4,%d2
	jcc .L817
	jra .L816
.L867:
	clr.l 44(%sp)
	jra .L815
.L819:
	move.l (%a2)+,%a1
	addq.l #2,%a5
.L822:
	moveq #-5,%d4
	move.l %a5,%a3
	addq.l #1,%a5
	moveq #104,%d5
	move.b -1(%a5),%d3
	and.l %d3,%d4
	extb.l %d4
	cmp.l %d4,%d5
	jeq .L822
	moveq #99,%d7
	move.b %d3,%d4
	extb.l %d4
	cmp.l %d4,%d7
	jeq .L823
	jlt .L824
	moveq #37,%d2
	cmp.l %d4,%d2
	jeq .L825
	moveq #88,%d5
	cmp.l %d4,%d5
	jeq .L826
	tst.b %d3
	jeq .L827
.L828:
	moveq #1,%d4
	lea (72,%sp),%a6
	moveq #63,%d7
	move.b %d7,72(%sp)
	jra .L835
.L868:
	move.w #-1,%a1
	jra .L822
.L824:
	move.l %d3,%d5
	add.l #-100,%d5
	moveq #20,%d7
	and.l #255,%d5
	cmp.l %d5,%d7
	jcs .L828
	moveq #1,%d7
	lsl.l %d5,%d7
	move.l %d7,%a6
	and.l #1183744,%d7
	tst.l %d7
	jne .L826
	move.l %a6,%d7
	moveq #33,%d2
	and.l %d2,%d7
	tst.l %d7
	jne .L829
	moveq #15,%d4
	cmp.l %d5,%d4
	jne .L828
	move.l (%a2)+,%a6
	tst.l %a6
	jne .L839
	lea .LC2,%a6
.L839:
	clr.l %d4
	jra .L841
.L829:
	move.l (%a2)+,%d4
	tst.l %d4
	jlt .L832
	sub.l %a1,%a1
.L833:
	lea (84,%sp),%a6
.L834:
	move.l %d4,%d7
	moveq #10,%d2
	remu.l %d2,%d5:%d7
	divu.l %d2,%d7
	add.l #48,%d5
	move.b %d5,-(%a6)
	move.l %d4,%d5
	move.l %d7,%d4
	moveq #9,%d7
	cmp.l %d5,%d7
	jcs .L834
	moveq #84,%d4
	add.l %sp,%d4
	sub.l %a6,%d4
	tst.l %a1
	jeq .L835
	moveq #45,%d5
.L836:
	move.l 44(%sp),%d2
	sub.l %d4,%d2
	tst.b %d5
	sne %d3
	extb.l %d3
	add.l %d3,%d2
	tst.l 52(%sp)
	jne .L846
	tst.l %d6
	jne .L847
	move.l %sp,%d3
	move.l %d2,%d7
	add.l #60,%d3
	lea (put.lto_priv.0),%a5
.L848:
	tst.l %d7
	jgt .L849
	move.l %d2,%d3
	subq.l #1,%d3
	move.l %d2,%a1
	tst.l %d2
	jge .L850
	sub.l %a1,%a1
.L850:
	move.l %d3,%d2
	sub.l %a1,%d2
.L847:
	tst.b %d5
	jeq .L851
.L864:
	move.l %a0,60(%sp)
	extb.l %d5
	move.l %d1,64(%sp)
	move.l %d0,68(%sp)
	move.l %d5,-(%sp)
	pea 64(%sp)
	jsr (%a4)
	move.l 68(%sp),%a0
	move.l 72(%sp),%d1
	move.l 76(%sp),%d0
	addq.l #8,%sp
	tst.l 52(%sp)
	jne .L852
.L851:
	tst.l %d6
	jeq .L852
	move.l %sp,%d3
	move.l %d2,%d5
	add.l #60,%d3
	lea (put.lto_priv.0),%a5
.L854:
	tst.l %d5
	jgt .L855
	move.l %d2,%d3
	subq.l #1,%d3
	move.l %d2,%a1
	tst.l %d2
	jge .L856
	sub.l %a1,%a1
.L856:
	move.l %d3,%d2
	sub.l %a1,%d2
.L852:
	clr.l %d3
.L857:
	cmp.l %d3,%d4
	jgt .L858
	tst.l 52(%sp)
	jeq .L812
	move.l %sp,%d3
	add.l #60,%d3
	lea (put.lto_priv.0),%a5
.L859:
	tst.l %d2
	jle .L812
	move.l %a0,60(%sp)
	subq.l #1,%d2
	move.l %d1,64(%sp)
	move.l %d0,68(%sp)
	pea 32.w
	move.l %d3,-(%sp)
	jsr (%a5)
	move.l 68(%sp),%a0
	move.l 72(%sp),%d1
	move.l 76(%sp),%d0
	addq.l #8,%sp
	jra .L859
.L832:
	neg.l %d4
	move.w #1,%a1
	jra .L833
.L826:
	move.l (%a2)+,48(%sp)
	moveq #117,%d2
	cmp.l %d4,%d2
	jeq .L869
	moveq #88,%d5
	lea .LC1,%a1
	cmp.l %d4,%d5
	jeq .L905
	moveq #112,%d7
	lea .LC0,%a1
	cmp.l %d4,%d7
	jeq .L871
.L905:
	moveq #16,%d4
	jra .L837
.L869:
	lea .LC0,%a1
	moveq #10,%d4
.L837:
	lea (84,%sp),%a6
.L838:
	move.l 48(%sp),%d7
	move.l 48(%sp),%a5
	remu.l %d4,%d5:%d7
	divu.l %d4,%d7
	move.b (%a1,%d5.l),-(%a6)
	move.l %d7,48(%sp)
	cmp.l %a5,%d4
	jls .L838
	moveq #84,%d4
	add.l %sp,%d4
	sub.l %a6,%d4
.L835:
	tst.l 56(%sp)
	jne .L844
.L845:
	clr.b %d5
	jra .L836
.L871:
	moveq #8,%d2
	moveq #16,%d4
	moveq #1,%d6
	move.l %d2,44(%sp)
	jra .L837
.L823:
	move.l (%a2)+,%d3
.L825:
	lea (72,%sp),%a6
	moveq #1,%d4
	move.b %d3,72(%sp)
	jra .L845
.L843:
	addq.l #1,%d4
.L841:
	tst.b (%a6,%d4.l)
	jeq .L842
	cmp.l %d4,%a1
	jne .L843
.L842:
	clr.l %d6
	jra .L835
.L827:
	subq.l #1,%a3
	jra .L812
.L844:
	extb.l %d3
	moveq #100,%d2
	cmp.l %d3,%d2
	jeq .L873
	moveq #105,%d5
	cmp.l %d3,%d5
	jne .L845
.L873:
	moveq #43,%d5
	jra .L836
.L849:
	move.l %a0,60(%sp)
	subq.l #1,%d7
	move.l %d1,64(%sp)
	move.l %d0,68(%sp)
	pea 32.w
	move.l %d3,-(%sp)
	jsr (%a5)
	move.l 68(%sp),%a0
	move.l 72(%sp),%d1
	move.l 76(%sp),%d0
	addq.l #8,%sp
	jra .L848
.L855:
	move.l %a0,60(%sp)
	subq.l #1,%d5
	move.l %d1,64(%sp)
	move.l %d0,68(%sp)
	pea 48.w
	move.l %d3,-(%sp)
	jsr (%a5)
	move.l 68(%sp),%a0
	move.l 72(%sp),%d1
	move.l 76(%sp),%d0
	addq.l #8,%sp
	jra .L854
.L858:
	move.l %a0,60(%sp)
	move.b (%a6,%d3.l),%d7
	move.l %d1,64(%sp)
	addq.l #1,%d3
	extb.l %d7
	move.l %d0,68(%sp)
	move.l %d7,-(%sp)
	pea 64(%sp)
	jsr (%a4)
	move.l 68(%sp),%a0
	move.l 72(%sp),%d1
	move.l 76(%sp),%d0
	addq.l #8,%sp
	jra .L857
.L874:
	move.l %d0,%d1
	jra .L863
.L846:
	tst.b %d5
	jeq .L852
	jra .L864
	.size	vsnprintf, .-vsnprintf
	.section	.text.snprintf,"ax",@progbits
	.align	2
	.globl	snprintf
	.type	snprintf, @function
snprintf:
	link.w %fp,#0
	pea 20(%fp)
	move.l 16(%fp),-(%sp)
	move.l 12(%fp),-(%sp)
	move.l 8(%fp),-(%sp)
	jsr vsnprintf
	lea (16,%sp),%sp
	unlk %fp
	rts
	.size	snprintf, .-snprintf
	.section	.rodata.put_dc.str1.1,"aMS",@progbits,1
.LC3:
	.string	"-"
.LC4:
	.string	""
.LC5:
	.string	"%-14s %s%d.%d cyc # %s"
	.section	.text.put_dc,"ax",@progbits
	.align	2
	.type	put_dc, @function
put_dc:
	lea (-160,%sp),%sp
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 180(%sp),%d1
	move.l %d1,%d0
	tst.l %d1
	jge .L908
	neg.l %d0
.L908:
	moveq #10,%d3
	lea .LC4,%a0
	rems.l %d3,%d2:%d0
	divs.l %d3,%d0
	tst.l %d1
	jge .L909
	lea .LC3,%a0
.L909:
	move.l 184(%sp),-(%sp)
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %a0,-(%sp)
	move.l 192(%sp),-(%sp)
	pea .LC5
	pea 160.w
	move.l %sp,%d2
	add.l #36,%d2
	move.l %d2,-(%sp)
	jsr snprintf
	lea (28,%sp),%sp
	move.l %d2,(%sp)
	move.l 176(%sp),%a0
	jsr (%a0)
	addq.l #4,%sp
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	lea (160,%sp),%sp
	rts
	.size	put_dc, .-put_dc
	.section	.rodata.put_n.str1.1,"aMS",@progbits,1
.LC6:
	.string	"%-14s %u %s # %s"
	.section	.text.put_n,"ax",@progbits
	.align	2
	.type	put_n, @function
put_n:
	lea (-160,%sp),%sp
	move.l %d2,-(%sp)
	move.l 184(%sp),-(%sp)
	move.l 184(%sp),-(%sp)
	move.l 184(%sp),-(%sp)
	move.l 184(%sp),-(%sp)
	pea .LC6
	pea 160.w
	move.l %sp,%d2
	add.l #28,%d2
	move.l %d2,-(%sp)
	jsr snprintf
	move.l %d2,-(%sp)
	move.l 200(%sp),%a0
	jsr (%a0)
	lea (32,%sp),%sp
	move.l (%sp)+,%d2
	lea (160,%sp),%sp
	rts
	.size	put_n, .-put_n
	.section	.rodata.put.lto_priv.2.str1.1,"aMS",@progbits,1
.LC7:
	.string	"%-14s %u.%u %s # %s"
	.section	.text.put.lto_priv.2,"ax",@progbits
	.align	2
	.type	put.lto_priv.2, @function
put.lto_priv.2:
	lea (-200,%sp),%sp
	move.l %d2,-(%sp)
	move.l 220(%sp),-(%sp)
	moveq #10,%d2
	move.l 220(%sp),-(%sp)
	move.l 220(%sp),%d0
	remu.l %d2,%d1:%d0
	divu.l %d2,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l 224(%sp),-(%sp)
	pea .LC7
	pea 200.w
	move.l %sp,%d2
	add.l #32,%d2
	move.l %d2,-(%sp)
	jsr snprintf
	lea (28,%sp),%sp
	move.l out,%a0
	move.l %d2,(%sp)
	jsr (%a0)
	addq.l #4,%sp
	move.l (%sp)+,%d2
	lea (200,%sp),%sp
	rts
	.size	put.lto_priv.2, .-put.lto_priv.2
	.section	.text.put_i,"ax",@progbits
	.align	2
	.type	put_i, @function
put_i:
	lea (-200,%sp),%sp
	move.l %d2,-(%sp)
	move.l 220(%sp),-(%sp)
	move.l 220(%sp),-(%sp)
	move.l 220(%sp),-(%sp)
	move.l 220(%sp),-(%sp)
	pea .LC6
	pea 200.w
	move.l %sp,%d2
	add.l #28,%d2
	move.l %d2,-(%sp)
	jsr snprintf
	move.l out,%a0
	move.l %d2,-(%sp)
	jsr (%a0)
	lea (32,%sp),%sp
	move.l (%sp)+,%d2
	lea (200,%sp),%sp
	rts
	.size	put_i, .-put_i
	.section	.rodata.put2.constprop.0.str1.1,"aMS",@progbits,1
.LC8:
	.string	"%"
.LC9:
	.string	"%-14s %u.%02u %s # %s"
	.section	.text.put2.constprop.0,"ax",@progbits
	.align	2
	.type	put2.constprop.0, @function
put2.constprop.0:
	lea (-200,%sp),%sp
	move.l %d2,-(%sp)
	move.l 216(%sp),-(%sp)
	moveq #100,%d2
	pea .LC8
	move.l 220(%sp),%d0
	remu.l %d2,%d1:%d0
	divu.l %d2,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l 224(%sp),-(%sp)
	pea .LC9
	pea 200.w
	move.l %sp,%d2
	add.l #32,%d2
	move.l %d2,-(%sp)
	jsr snprintf
	lea (28,%sp),%sp
	move.l out,%a0
	move.l %d2,(%sp)
	jsr (%a0)
	addq.l #4,%sp
	move.l (%sp)+,%d2
	lea (200,%sp),%sp
	rts
	.size	put2.constprop.0, .-put2.constprop.0
	.section	.text.memset,"ax",@progbits
	.align	2
	.globl	memset
	.type	memset, @function
memset:
	lea (-36,%sp),%sp
	movem.l #7420,(%sp)
	move.l 44(%sp),%d4
	move.l %d4,%d3
	move.l #16843009,%d0
	and.l #255,%d3
	move.l 40(%sp),%a4
	muls.l %d0,%d3
	move.l %a4,%a2
	move.l 48(%sp),%d2
.L916:
	tst.l %d2
	jeq .L918
	move.l %a2,%d0
	moveq #3,%d1
	and.l %d1,%d0
	tst.l %d0
	jne .L919
.L918:
	moveq #3,%d5
	cmp.l %d2,%d5
	jcc .L921
	move.l %a2,%d0
	moveq #15,%d1
	move.l %a2,%a3
	and.l %d1,%d0
	tst.l %d0
	jne .L922
	cmp.l %d2,%d1
	jcs .L923
.L921:
	move.l %d2,%d1
	move.l %a2,%a0
	add.l %a2,%d1
.L924:
	move.l %d1,%d0
	sub.l %a0,%d0
	moveq #3,%d5
	cmp.l %d0,%d5
	jcs .L926
	move.l %d2,%d0
	and.l %d5,%d2
	and.l #262140,%d0
	move.l %d2,%d1
	add.l %a2,%d0
	add.l %d0,%d1
.L927:
	cmp.l %d0,%d1
	jne .L928
	move.l %a4,%a0
	move.l %a4,%d0
	movem.l (%sp),#7420
	lea (36,%sp),%sp
	rts
.L919:
	subq.l #1,%d2
	move.b %d4,(%a2)+
	jra .L916
.L922:
	move.l %d3,(%a2)+
	subq.l #4,%d2
	jra .L918
.L923:
	move.l %a2,%d7
	move.l %d3,%d0
	move.l %d3,%d1
	move.l %d3,%a0
	move.l %d3,%a1
	add.l %d2,%d7
.L925:
#APP
| 30 "../drum_machine/kernel/src/libc.c" 1
	movem.l %d0-%d1/%a0-%a1,(%a2)
| 0 "" 2
#NO_APP
	lea (16,%a2),%a2
	move.l %d7,%d6
	sub.l %a2,%d6
	moveq #15,%d5
	cmp.l %d6,%d5
	jcs .L925
	move.l %d2,%d0
	add.l #-16,%d0
	moveq #-16,%d1
	and.l %d1,%d0
	and.l %d5,%d2
	lea 16(%a3,%d0.l),%a2
	jra .L921
.L926:
	move.l %d3,(%a0)+
	jra .L924
.L928:
	move.l %d0,%a0
	move.b %d4,(%a0)+
	move.l %a0,%d0
	jra .L927
	.size	memset, .-memset
	.section	.text.dma_start,"ax",@progbits
	.align	2
	.type	dma_start, @function
dma_start:
	lea (-12,%sp),%sp
	moveq #1,%d1
	movem.l #7168,(%sp)
	move.l kernel_vbr,%a3
	lea memset,%a2
	move.b 1073741836,%d0
	and.l %d0,%d1
	moveq #1,%d0
	move.l %d1,b24
	clr.l 1073742600
	move.b %d0,1073742608
	clr.l 1073742664
	move.b %d0,1073742672
	pea 512.w
	clr.l -(%sp)
	pea silence
	jsr (%a2)
	pea 4096.w
	clr.l -(%sp)
	pea out_blk
	jsr (%a2)
	pea 512.w
	clr.l -(%sp)
	pea fill_buf
	jsr (%a2)
	lea (36,%sp),%sp
	move.l #1024,%d1
	pea 4096.w
	clr.l -(%sp)
	pea in_blk
	move.l %d1,o_zrun
	jsr (%a2)
	lea (12,%sp),%sp
	move.l #-2147483500,%a0
	moveq #-17,%d1
	move.l (%a0),%d0
	and.l %d1,%d0
	move.l #audio_dma_out_isr,%d1
	move.l %d0,(%a0)
	move.l #-2147483256,%a0
	moveq #1,%d0
	move.b %d0,-2147483489
	move.l (%a0),%d0
	and.l #-65536,%d0
	or.l #33152,%d0
	move.l %d0,(%a0)
	move.l #audio_dma_in_isr,%d0
	move.l #1073741892,%a0
	move.l %d1,124(%a3)
	moveq #-97,%d1
	move.l %d0,120(%a3)
	moveq #-102,%d0
	move.b %d1,1073741906
	move.b %d0,1073741907
	move.l #-2147483532,%d1
	move.l (%a0),%d0
	and.l #-49153,%d0
	move.l %d0,(%a0)
	clr.l o_tail
	clr.l o_head
	move.l frames_total,%d0
	clr.l i_head
	move.l %d0,fr_base
	move.l #silence,%d0
	move.l %d1,1073742596
	move.l %d0,1073742592
	tst.l b24
	jeq .L931
	move.l #512,%d1
	move.l %d1,1073742604
.L932:
	move.l #-2147483532,%d1
	move.l #in_blk,%d0
	move.l %d1,1073742656
	move.l %d0,1073742660
	tst.l b24
	jeq .L933
	move.l #512,%d1
	move.l %d1,1073742668
.L934:
	move.l #-536346624,%d1
	move.l #-261095424,%d0
	move.l %d1,1073742664
	move.l #-2147483500,%a3
	moveq #-9,%d1
	move.l %d0,1073742600
	clr.l -2147483532
	move.l (%a3),%d0
	move.l kernel_vbr,%a4
	and.l %d1,%d0
	move.l %d0,(%a3)
	pea 8192.w
	clr.b %d0
	clr.l -(%sp)
	pea send_ring
	move.b %d0,send_park
	clr.l s_zrun
	move.l s_wr,%d0
	move.l %d0,s_rd
	jsr (%a2)
	pea 256.w
	clr.l -(%sp)
	pea audio_aux
	jsr (%a2)
	moveq #64,%d0
	move.l #audio_send_isr,%d1
	move.l #-2147483328,%a0
	move.l %d1,268(%a4)
	moveq #8,%d1
	move.b %d0,-2147483285
	move.l (%a0),%d0
	and.l #-61441,%d0
	or.l #24576,%d0
	move.l %d0,(%a0)
	move.l (%a3),%d0
	or.l %d1,%d0
	move.l %d0,(%a3)
	movem.l 24(%sp),#7168
	clr.l -2147483596
	clr.l -2147483580
	lea (36,%sp),%sp
	rts
.L931:
	move.w #512,%d0
	move.w %d0,1073742604
	jra .L932
.L933:
	move.w #512,%d0
	move.w %d0,1073742668
	jra .L934
	.size	dma_start, .-dma_start
	.section	.sram.text
	.align	2
	.type	fill_full, @function
fill_full:
	lea (-64,%sp),%sp
	move.l calib,%d0
	subq.l #1,%d0
	movem.l #31996,(%sp)
	move.l 72(%sp),%d2
	move.l 76(%sp),%a2
	tst.l %d0
	jeq .L936
	tst.l %a2
	jeq .L969
	move.l ret_gain,%d3
	tst.l %d3
	jeq .L937
	clr.l %d0
	move.l %a2,%a0
	clr.l %d1
	move.w %d2,%d0
	lsl.l #2,%d0
	add.l %a2,%d0
.L938:
	cmp.l %d0,%a0
	jne .L939
	tst.l %d1
	jeq .L969
.L936:
	clr.l %d3
	lea memset,%a3
	move.w %d2,%d3
	lsl.l #3,%d3
	move.l %d3,-(%sp)
	clr.l -(%sp)
	pea fill_buf
	jsr (%a3)
	move.l %d3,-(%sp)
	moveq #1,%d3
	clr.l -(%sp)
	pea sbuf
	jsr (%a3)
	lea (24,%sp),%sp
.L937:
	move.l calib,%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L940
	move.l frames_total,%d0
	moveq #2,%d7
	moveq #64,%d5
	swap %d5
	move.l %d0,calib_f0
	move.l %d5,sbuf+4
	move.l %d5,sbuf
	move.l %d7,calib
.L940:
	move.l frames_total,%d4
	move.l %d4,%d1
	move.l s_rd,%d0
	sub.l %d0,%d1
	move.l #2048,%d0
	sub.l %d2,%d0
	cmp.l %d1,%d0
	jge .L941
	move.l audio_send_drop,%d0
	add.l %d2,%d0
	move.l %d0,audio_send_drop
.L941:
	tst.l %a2
	jeq .L970
	move.l ret_gain,%d0
	move.l %d0,48(%sp)
	move.l calib,%d0
	subq.l #2,%d0
	tst.l %d0
	jne .L942
	clr.l %d0
.L945:
	move.w (%a2,%d0.l*4),%d1
	ext.l %d1
	add.l #8192,%d1
	cmp.l #16384,%d1
	jls .L944
	move.l frames_total,%d1
	add.l %d1,%d0
	moveq #3,%d5
	move.l %d0,calib_g
	move.l %d5,calib
.L942:
	moveq #1,%d7
	cmp.l %d3,%d7
	jeq .L947
	move.w #2047,%a1
	cmp.l s_zrun.l,%a1
	jcc .L948
	move.l send_mux,%d0
	clr.l %d1
	move.b s_zmux,%d1
	and.l #255,%d0
	cmp.l %d1,%d0
	jeq .L949
.L948:
	move.l %d2,-(%sp)
	move.l %d4,-(%sp)
	jsr send_zero
	addq.l #8,%sp
.L949:
	add.l %d2,%d4
	move.l #2047,%d0
	move.l %d4,s_wr
	cmp.l s_zrun.l,%d0
	jcc .L960
	move.l send_mux,%d0
	tst.l %d0
	jne .L960
	move.b audio_send_bench,%d0
	jne .L960
	move.b send_park,%d0
	jne .L961
#APP
| 137 "../drum_machine/kernel/src/audio.c" 1
	move.w %sr,%d1
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	moveq #-9,%d5
	move.l #-2147483500,%a0
	moveq #1,%d4
	move.b %d4,send_park
	move.l (%a0),%d0
	and.l %d5,%d0
	move.l %d0,(%a0)
#APP
| 141 "../drum_machine/kernel/src/audio.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
.L961:
	tst.l %d3
	jeq .L962
	clr.l %d0
	lea fill_buf,%a0
	move.w %d2,%d0
	move.l 68(%sp),%d5
	lsl.l #2,%d0
	move.l 68(%sp),%a1
	add.l %d0,%d5
.L963:
	cmp.l %d5,%a1
	jcs .L966
	clr.l o_zrun
.L967:
	move.l frames_total,%d0
	add.l %d2,%d0
	movem.l (%sp),#31996
	move.l %d0,frames_total
	lea (64,%sp),%sp
	rts
.L939:
	or.l (%a0)+,%d1
	jra .L938
.L969:
	clr.l %d3
	jra .L937
.L944:
	addq.l #1,%d0
	cmp.l %d2,%d0
	jne .L945
	jra .L942
.L970:
	clr.l 48(%sp)
	jra .L942
.L947:
	move.l %d4,%d1
	move.l %d2,%d6
	lea fill_buf,%a3
	lea sbuf,%a0
	and.l #2047,%d1
	move.l send_mux,%d0
.L959:
	move.l #2048,%d0
	sub.l %d1,%d0
	cmp.l %d0,%d6
	jcc .L950
	move.l %d6,%d0
.L950:
	lsl.l #2,%d1
	move.l %d1,%a5
	add.l #send_ring,%a5
	move.l %a5,52(%sp)
	tst.l 48(%sp)
	jeq .L971
	clr.l %d1
	move.l %a3,%a1
	move.l %a0,%a4
	clr.l %d7
	move.w %d0,%d1
	lsl.l #2,%d1
	move.l %d1,60(%sp)
.L954:
	move.l (%a2,%d7.l),%d1
	move.l %d1,56(%sp)
	move.l 4(%a4),%d1
	add.l #128,%d1
	move.l %d1,%d5
	asr.l #8,%d5
	move.w %d5,%a5
	move.l (%a4),44(%sp)
	cmp.l %d5,%a5
	jeq .L952
	add.l %d1,%d1
	subx.l %d1,%d1
	eor.l #32767,%d1
	move.l %d1,%a5
.L952:
	move.l 44(%sp),%d5
	add.l #128,%d5
	move.l %d5,%d1
	asr.l #8,%d1
	move.l %d1,%a6
	ext.l %d1
	cmp.l %a6,%d1
	jeq .L953
	move.l #32767,%d1
	add.l %d5,%d5
	subx.l %d5,%d5
	eor.l %d5,%d1
.L953:
	move.l %a5,%d5
#APP
| 529 "../drum_machine/kernel/dsplib/cfint.h" 1
	swap %d1
	move.w %d5,%d1
| 0 "" 2
#NO_APP
	move.l 52(%sp),%a5
	addq.l #8,%a4
	move.l %d1,(%a5,%d7.l)
	addq.l #4,%d7
	move.l 56(%sp),%d1
	clr.w %d1
	swap %d1
	muls.w 50(%sp),%d1
	asr.l #7,%d1
	add.l %d1,(%a1)
	move.w 50(%sp),%d1
	muls.w 58(%sp),%d1
	asr.l #7,%d1
	add.l %d1,4(%a1)
	addq.l #8,%a1
	cmp.l 60(%sp),%d7
	jne .L954
	move.l %d0,%d1
	subq.l #1,%d1
	and.l #65535,%d1
	move.l %d1,%d5
	lsl.l #2,%d1
	lsl.l #3,%d5
	lea 4(%a2,%d1.l),%a2
	lea 8(%a3,%d5.l),%a3
	lea 8(%a0,%d5.l),%a0
	jra .L958
.L971:
	move.l %a0,%a4
	sub.l %a1,%a1
.L951:
	move.l 4(%a4),%d1
	add.l #128,%d1
	move.l %d1,%d7
	asr.l #8,%d7
	move.l %d7,%a5
	ext.l %d7
	move.l (%a4),%d5
	cmp.l %a5,%d7
	jeq .L956
	move.l #32767,%d7
	add.l %d1,%d1
	subx.l %d1,%d1
	eor.l %d1,%d7
.L956:
	add.l #128,%d5
	move.l %d5,%d1
	asr.l #8,%d1
	move.l %d1,%a5
	ext.l %d1
	cmp.l %a5,%d1
	jeq .L957
	move.l #32767,%d1
	add.l %d5,%d5
	subx.l %d5,%d5
	eor.l %d5,%d1
.L957:
#APP
| 529 "../drum_machine/kernel/dsplib/cfint.h" 1
	swap %d1
	move.w %d7,%d1
| 0 "" 2
#NO_APP
	move.l 52(%sp),%a5
	addq.l #8,%a4
	move.l %d1,(%a5,%a1.l*4)
	addq.l #1,%a1
	cmp.l %d0,%a1
	jne .L951
	move.l %d0,%d1
	subq.l #1,%d1
	and.l #65535,%d1
	lsl.l #3,%d1
	lea 8(%a0,%d1.l),%a0
.L958:
	sub.l %d0,%d6
	clr.l %d1
	tst.l %d6
	jne .L959
	clr.l s_zrun
	jra .L949
.L960:
	move.b send_park,%d0
	jeq .L961
#APP
| 137 "../drum_machine/kernel/src/audio.c" 1
	move.w %sr,%d1
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	moveq #8,%d4
	move.l #-2147483500,%a0
	clr.b %d7
	move.b %d7,send_park
	move.l (%a0),%d0
	or.l %d4,%d0
	move.l %d0,(%a0)
#APP
| 141 "../drum_machine/kernel/src/audio.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
	move.l #536870912,%d5
	move.l %d5,-2147483496
	jra .L961
.L966:
	move.l 4(%a0),%d0
	add.l #128,%d0
	move.l %d0,%d4
	asr.l #8,%d4
	move.w %d4,%d3
	move.l (%a0),%d1
	ext.l %d3
	cmp.l %d4,%d3
	jeq .L964
	move.l #32767,%d3
	add.l %d0,%d0
	subx.l %d0,%d0
	eor.l %d0,%d3
.L964:
	add.l #128,%d1
	move.l %d1,%d4
	asr.l #8,%d4
	move.w %d4,%d0
	ext.l %d0
	cmp.l %d4,%d0
	jeq .L965
	move.l #32767,%d0
	add.l %d1,%d1
	subx.l %d1,%d1
	eor.l %d1,%d0
.L965:
#APP
| 529 "../drum_machine/kernel/dsplib/cfint.h" 1
	swap %d0
	move.w %d3,%d0
| 0 "" 2
#NO_APP
	move.l %d0,(%a1)+
	addq.l #8,%a0
	jra .L963
.L962:
	move.l o_zrun,%d3
	cmp.l #1023,%d3
	jhi .L967
	move.l %d2,%d0
	add.l %d2,%d3
	lsl.l #2,%d0
	and.l #262140,%d0
	move.l %d0,-(%sp)
	clr.l -(%sp)
	move.l 76(%sp),-(%sp)
	jsr memset
	lea (12,%sp),%sp
	move.l %d3,o_zrun
	jra .L967
	.size	fill_full, .-fill_full
	.align	2
	.type	fill, @function
fill:
	jra fill_full
	.size	fill, .-fill
	.section	.text.span.constprop.0,"ax",@progbits
	.align	2
	.type	span.constprop.0, @function
span.constprop.0:
	lea (-28,%sp),%sp
	move.l 32(%sp),%d1
	move.l %d1,%a0
	add.l 40(%sp),%a0
	movem.l #1276,(%sp)
	move.l 36(%sp),%d0
	move.l 44(%sp),%d6
	cmp.l #128,%a0
	jle .L988
	move.w #128,%a0
.L988:
	cmp.l %d1,%a0
	jle .L987
	move.l %d0,%d3
	tst.l %d0
	jge .L990
	clr.l %d3
.L990:
	addq.l #8,%d0
	moveq #64,%d2
	cmp.l %d0,%d2
	jge .L991
	moveq #64,%d0
.L991:
	cmp.l %d3,%d0
	jle .L987
	subq.l #1,%d0
	move.l %d0,%d2
	moveq #1,%d4
	asr.l #3,%d3
	asr.l #3,%d2
	move.l #255,%d7
	cmp.l %d6,%d4
	seq %d0
	neg.l %d0
	tst.b %d0
	jne .L994
	clr.l %d7
.L994:
	clr.l %d0
	move.l %d1,%d5
	sub.l %a0,%d5
	lea memset,%a2
	move.w %d3,%d0
	lsl.l #7,%d0
	move.l %d0,%d4
	add.l %a0,%d4
	add.l #lcd_fb,%d4
.L995:
	cmp.l %d2,%d3
	jle .L999
.L987:
	movem.l (%sp),#1276
	lea (28,%sp),%sp
	rts
.L999:
	move.l %d5,%a0
	add.l %d4,%a0
	moveq #2,%d0
	cmp.l %d6,%d0
	jeq .L996
	move.l %d4,%d0
	sub.l %a0,%d0
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
.L997:
	addq.l #1,%d3
	add.l #128,%d4
	jra .L995
.L998:
	move.b (%a0),%d0
	not.l %d0
	move.b %d0,(%a0)+
.L996:
	cmp.l %a0,%d4
	jhi .L998
	jra .L997
	.size	span.constprop.0, .-span.constprop.0
	.section	.text.memcpy,"ax",@progbits
	.align	2
	.globl	memcpy
	.type	memcpy, @function
memcpy:
	lea (-32,%sp),%sp
	movem.l #15420,(%sp)
	move.l 40(%sp),%a0
	move.l %a0,%d1
	moveq #3,%d5
	move.l 36(%sp),%d3
	move.l %d3,%a1
	eor.l %d3,%d1
	move.l 44(%sp),%d2
	and.l %d1,%d5
	tst.l %d5
	jeq .L1004
	moveq #1,%d0
	and.l %d1,%d0
	btst #0,%d1
	jne .L1015
	tst.l %d2
	jeq .L1016
	move.l %a0,%d4
	btst #0,%d4
	jeq .L1018
	subq.l #1,%d2
	move.b (%a0)+,(%a1)+
.L1018:
	move.l %d2,%d1
	sub.l %d0,%d1
	lsr.l #1,%d1
	jne .L1019
.L1016:
	moveq #-2,%d0
	and.l %d2,%d0
	add.l %d0,%a0
	add.l %d0,%a1
	moveq #1,%d0
	and.l %d0,%d2
	jra .L1015
.L1007:
	subq.l #1,%d2
	move.b (%a0)+,(%a1)+
.L1004:
	move.l %a1,%a3
	tst.l %d2
	jeq .L1006
	move.l %a0,%d0
	moveq #3,%d1
	and.l %d1,%d0
	tst.l %d0
	jne .L1007
.L1006:
	move.l %a0,%a2
	jra .L1008
.L1010:
	move.l (%a2)+,(%a3)+
	subq.l #4,%d2
.L1008:
	moveq #3,%d4
	cmp.l %d2,%d4
	jcc .L1022
	move.l %a2,%d4
	moveq #15,%d0
	and.l %d0,%d4
	tst.l %d4
	jne .L1010
.L1011:
	move.l %d2,%d0
	move.l %a2,%a5
	move.l %a3,%a4
	add.l %d4,%d0
	sub.l %d4,%a5
	sub.l %d4,%a4
	lsr.l #4,%d0
	jne .L1012
	moveq #-16,%d0
	and.l %d2,%d0
	lea (%a2,%d0.l),%a0
	lea (%a3,%d0.l),%a1
	moveq #15,%d0
	and.l %d2,%d0
.L1013:
	move.l %a1,%a3
	move.l %a0,%a2
	move.l %d0,%d1
	sub.l %d5,%a3
	sub.l %d5,%a2
	add.l %d5,%d1
	moveq #3,%d4
	cmp.l %d1,%d4
	jcs .L1014
	moveq #12,%d1
	and.l %d1,%d0
	and.l %d4,%d2
	add.l %d0,%a0
	add.l %d0,%a1
.L1015:
	clr.l %d0
.L1020:
	cmp.l %d2,%d0
	jne .L1021
	move.l %d3,%a0
	move.l %d3,%d0
	movem.l (%sp),#15420
	lea (32,%sp),%sp
	rts
.L1012:
#APP
| 10 "../drum_machine/kernel/src/libc.c" 1
	movem.l (%a5),%d0-%d1/%a0-%a1
	movem.l %d0-%d1/%a0-%a1,(%a4)
| 0 "" 2
#NO_APP
	add.l #-16,%d4
	jra .L1011
.L1022:
	clr.l %d4
	jra .L1011
.L1014:
	move.l (%a2),(%a3)
	subq.l #4,%d5
	jra .L1013
.L1019:
	lea (%a0,%d0.l),%a2
	move.w (%a2),(%a1,%d0.l)
	addq.l #2,%d0
	jra .L1018
.L1021:
	lea (%a0,%d0.l),%a2
	move.b (%a2),(%a1,%d0.l)
	addq.l #1,%d0
	jra .L1020
	.size	memcpy, .-memcpy
	.section	.rodata.klog.str1.1,"aMS",@progbits,1
.LC10:
	.string	"[%5u.%03u] %s\r\n"
	.section	.text.klog,"ax",@progbits
	.align	2
	.globl	klog
	.type	klog, @function
klog:
	link.w %fp,#-116
	movem.l #124,(%sp)
	pea 12(%fp)
	move.l %fp,%d3
	add.l #-96,%d3
	move.l 8(%fp),-(%sp)
	pea 40.w
	move.l %d3,-(%sp)
	jsr vsnprintf
	move.l rt_ticks,%d2
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d6
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l #200,%d1
	pea 40.w
	move.l total,%d4
	move.l %d4,%d0
	addq.l #1,%d4
	remu.l %d1,%d5:%d0
	move.l %d3,-(%sp)
	move.w %d5,%d0
	mulu.w #40,%d0
	add.l #lines,%d0
	move.l %d0,-(%sp)
	jsr memcpy
	lea stamps,%a0
	move.l %d4,total
	move.l %d2,(%a0,%d5.l*4)
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d6,%sr
| 0 "" 2
#NO_APP
	move.l #1000,%d1
	move.l %d3,-(%sp)
	remu.l %d1,%d0:%d2
	divu.l %d1,%d2
	move.l %d0,-(%sp)
	move.l %d2,-(%sp)
	pea .LC10
	move.l %fp,%d2
	pea 56.w
	add.l #-56,%d2
	move.l %d2,-(%sp)
	jsr snprintf
	move.l klog_uart_off,%d0
	lea (52,%sp),%sp
	tst.l %d0
	jne .L1032
	move.l %d2,%a0
.L1034:
	move.b (%a0)+,%d1
	jeq .L1032
	move.l #2000,%d0
.L1036:
	move.b 1073742276,%d2
	move.w %d2,%ccr
	jeq .L1035
	subq.l #1,%d0
	tst.l %d0
	jne .L1036
.L1032:
	movem.l -116(%fp),#124
	unlk %fp
	rts
.L1035:
	move.b %d1,1073742284
	jra .L1034
	.size	klog, .-klog
	.section	.rodata.sdh_init.str1.1,"aMS",@progbits,1
.LC11:
	.string	"ACMD6"
.LC12:
	.string	"CMD3"
.LC13:
	.string	"CMD7"
.LC14:
	.string	"CMD16"
.LC15:
	.string	"CMD0"
.LC16:
	.string	"CMD8"
.LC17:
	.string	"sdh: CMD8 r%d %03x"
.LC18:
	.string	"ACMD41"
.LC19:
	.string	"CMD2"
.LC20:
	.string	"CMD9"
.LC21:
	.string	"ok"
.LC22:
	.string	"sdh: OCR %08x RCA %04x %u sect"
.LC23:
	.string	"sdh: %s fallo %d INT %03x ST %02x"
	.section	.text.sdh_init,"ax",@progbits
	.align	2
	.type	sdh_init, @function
sdh_init:
	lea (-68,%sp),%sp
	movem.l #31996,(%sp)
	pea 60.w
	moveq #1,%d2
	moveq #-1,%d3
	clr.l -(%sp)
	pea sdh
	jsr memset
	lea (12,%sp),%sp
	moveq #1,%d0
	moveq #1,%d1
	clr.l hs_on
	move.b %d0,clk_div
	move.l %d2,rd_multi
	move.l #3168344,%d0
	move.l %d2,rx_fall
	move.b %d1,wrm_div
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	tst.l rx_fall
	jeq .L1040
	move.l #3692632,%d0
.L1040:
	lea (scheduler_running.lto_priv.0),%a3
	move.l #-2147482528,%a0
	move.l %d0,(%a0)
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
	jsr (%a3)
	tst.l %d0
	jeq .L1041
	pea 2.w
	move.l #.LC15,%d4
	jsr rt_delay
	addq.l #4,%sp
	move.l #255,%d0
	move.l %d0,-2147482500
	pea 6.w
	clr.l -(%sp)
	move.l %d4,sdh+12
	clr.l -(%sp)
	jsr send_cmd
	lea (12,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jne .L1084
.L1043:
	jsr (%a3)
	tst.l %d0
	jeq .L1045
	pea 2.w
	jsr rt_delay
	addq.l #4,%sp
.L1046:
	move.l %sp,%d5
	pea 100.w
	add.l #52,%d5
	move.l #.LC16,%d2
	lea cmd_r,%a2
	move.l #16515072,%d6
	move.l %d5,-(%sp)
	pea 46.w
	pea 426.w
	pea 8.w
	move.l %d2,sdh+12
	clr.l 72(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
	lea klog,%a6
	move.l 52(%sp),%d2
	move.l %d2,%d1
	and.l #4095,%d1
	tst.l %d0
	seq %d4
	move.l %d1,-(%sp)
	neg.l %d4
	move.l %d0,-(%sp)
	pea .LC17
	cmp.l #426,%d1
	seq %d3
	jsr (%a6)
	lea (12,%sp),%sp
	neg.l %d3
	move.l #.LC18,%d0
	and.l %d4,%d3
	move.l rt_ticks,%d4
	move.l %d0,sdh+12
	tst.b %d3
	jeq .L1048
	move.l #1090256896,%d6
.L1048:
	move.l %sp,%d3
	add.l #44,%d3
	lea delay_loops,%a5
	lea rt_delay,%a4
.L1049:
	pea 100.w
	clr.l %d0
	move.w sdh+24,%d0
	move.l %d3,-(%sp)
	pea 46.w
	swap %d0
	clr.w %d0
	move.l %d0,-(%sp)
	pea 55.w
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	add.l #-100,%d7
	tst.l %d0
	jne .L1051
	pea 100.w
	move.l %d5,-(%sp)
	pea 46.w
	move.l %d6,-(%sp)
	pea 41.w
	move.l %d2,72(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	move.l 52(%sp),%d2
	tst.l %d0
	jne .L1051
	tst.l %d2
	jlt .L1052
.L1051:
	move.l rt_ticks,%d0
	sub.l %d4,%d0
	cmp.l #1500,%d0
	jhi .L1085
	jsr (%a3)
	tst.l %d0
	jeq .L1055
	pea 5.w
	jsr (%a4)
	addq.l #4,%sp
	jra .L1049
.L1041:
	move.l #80000,-(%sp)
	move.l #.LC15,%d4
	jsr delay_loops
	addq.l #4,%sp
	move.l #255,%d0
	move.l %d0,-2147482500
	pea 6.w
	clr.l -(%sp)
	move.l %d4,sdh+12
	clr.l -(%sp)
	jsr send_cmd
	lea (12,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jeq .L1043
.L1084:
	clr.l -2147482524
	moveq #-1,%d1
	move.l %d4,%a0
	lea klog,%a6
	clr.l -2147482520
	move.l %d1,-2147482500
.L1044:
	move.l -2147482508,%d1
	moveq #63,%d2
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
.L1039:
	move.l %d7,%d0
	movem.l (%sp),#31996
	lea (68,%sp),%sp
	rts
.L1045:
	move.l #80000,-(%sp)
	jsr delay_loops
	addq.l #4,%sp
	jra .L1046
.L1055:
	move.l #200000,-(%sp)
	jsr (%a5)
	addq.l #4,%sp
	jra .L1049
.L1085:
	move.l sdh+12,%a0
	tst.l %d7
	jne .L1044
	move.l -2147482508,%d1
	moveq #63,%d2
	moveq #-40,%d7
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1052:
	pea 100.w
	moveq #30,%d1
	pea sdh+28
	move.l %d2,%d0
	pea 134.w
	lsr.l %d1,%d0
	moveq #1,%d1
	move.l #.LC19,%d4
	clr.l -(%sp)
	pea 2.w
	and.l %d0,%d1
	move.l %d4,sdh+12
	move.l %d1,sdh+8
	move.l %d2,sdh+16
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jne .L1081
	pea 100.w
	move.l #.LC12,%d2
	move.l %d5,-(%sp)
	pea 46.w
	clr.l -(%sp)
	pea 3.w
	move.l %d2,sdh+12
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jeq .L1086
	move.l -2147482508,%d1
	moveq #63,%d2
	lea .LC12,%a0
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1081:
	move.l -2147482508,%d1
	moveq #63,%d2
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l sdh+12,%a0
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	move.l %d7,sdh+4
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1086:
	pea 100.w
	move.l #.LC20,%d4
	pea sdh+44
	move.l %d4,sdh+12
	move.l 60(%sp),%d4
	pea 134.w
	move.l %d4,%d0
	and.l #-65536,%d0
	move.l %d0,-(%sp)
	move.l %d4,%d0
	pea 9.w
	clr.w %d0
	swap %d0
	move.w %d0,sdh+24
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jne .L1081
	move.l #3146242,%d0
	tst.l rx_fall
	jeq .L1059
	move.l #3670530,%d0
.L1059:
	clr.l %d2
	move.l #.LC13,%d1
	move.l %d1,sdh+12
	move.l #-2147482528,%a0
	move.l %d0,(%a0)
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.w sdh+24,%d2
	move.l %d0,(%a0)
	pea 100.w
	move.l %d2,%d6
	swap %d6
	clr.w %d6
	move.l %d5,-(%sp)
	pea 46.w
	move.l %d6,-(%sp)
	pea 7.w
	move.l %d4,72(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jne .L1072
	jsr wait_tran
	tst.l %d0
	jne .L1073
	pea 100.w
	move.l #.LC11,%d4
	move.l %d3,-(%sp)
	pea 46.w
	move.l %d6,-(%sp)
	pea 55.w
	move.l %d4,sdh+12
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jeq .L1060
	move.l -2147482508,%d1
	moveq #63,%d2
	add.l #-100,%d7
	move.l %d4,%a0
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1072:
	move.l -2147482508,%d1
	moveq #63,%d2
	lea .LC13,%a0
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1073:
	move.l -2147482508,%d1
	moveq #63,%d2
	moveq #-30,%d7
	lea .LC13,%a0
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1060:
	pea 100.w
	move.l %d5,-(%sp)
	pea 46.w
	pea 2.w
	pea 6.w
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jne .L1074
	pea 100.w
	move.l #.LC14,%d0
	move.l %d5,-(%sp)
	pea 46.w
	pea 512.w
	pea 16.w
	move.l %d0,sdh+12
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d7
	tst.l %d0
	jne .L1075
	clr.l %d0
	move.b sdh+44,%d0
	moveq #1,%d3
	move.l %d0,%d1
	asr.l #6,%d1
	lsr.l #7,%d0
	and.l %d3,%d1
	add.l %d0,%d0
	or.l %d1,%d0
	cmp.l %d0,%d3
	jeq .L1087
	moveq #73,%d1
	clr.l %d0
	lea sdh+59,%a0
.L1061:
	moveq #7,%d4
	move.l %d1,%d3
	and.l %d1,%d4
	add.l %d0,%d0
	tst.l %d1
	jlt .L1088
.L1065:
	asr.l #3,%d3
	neg.l %d3
	move.b (%a0,%d3.l),%d3
	subq.l #1,%d1
	and.l #255,%d3
	asr.l %d4,%d3
	moveq #1,%d4
	and.l %d4,%d3
	or.l %d3,%d0
	moveq #61,%d3
	cmp.l %d1,%d3
	jne .L1061
	move.l %d0,%a0
	moveq #3,%d0
	clr.l %d1
	move.b sdh+54,%d1
	addq.l #1,%a0
	asr.l #7,%d1
	clr.l %d6
	move.b sdh+49,%d6
	moveq #83,%d5
	clr.l %d3
	move.b sdh+53,%d4
	and.l %d0,%d4
	move.l %a0,%d0
	add.l %d4,%d4
	or.l %d4,%d1
	addq.l #2,%d1
	lsl.l %d1,%d0
.L1066:
	moveq #7,%d4
	move.l %d6,%d1
	and.l %d5,%d4
	add.l %d3,%d3
	subq.l #1,%d5
	asr.l %d4,%d1
	moveq #1,%d4
	and.l %d4,%d1
	or.l %d1,%d3
	moveq #79,%d1
	cmp.l %d5,%d1
	jne .L1066
	lsl.l %d3,%d0
	moveq #9,%d3
	move.l #-2147482528,%a0
	lsr.l %d3,%d0
	move.l #.LC21,%d4
	move.l %d0,sdh+20
	move.l (%a0),%d1
	and.l #-196609,%d1
	move.l %d4,sdh+12
	bset #16,%d1
	move.l %d1,(%a0)
	move.l %d0,-(%sp)
	moveq #1,%d0
	move.l %d2,-(%sp)
	move.l sdh+16,-(%sp)
	pea .LC22
	move.l %d0,sdh
	jsr (%a6)
	lea (16,%sp),%sp
.L1090:
	move.l %d7,%d0
	movem.l (%sp),#31996
	lea (68,%sp),%sp
	rts
.L1088:
	addq.l #7,%d3
	jra .L1065
.L1075:
	move.l -2147482508,%d1
	moveq #63,%d2
	lea .LC14,%a0
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
.L1087:
	moveq #69,%d1
	clr.l %d0
	lea sdh+59,%a0
.L1063:
	moveq #7,%d4
	move.l %d1,%d3
	and.l %d1,%d4
	add.l %d0,%d0
	tst.l %d1
	jlt .L1089
.L1062:
	asr.l #3,%d3
	neg.l %d3
	move.b (%a0,%d3.l),%d3
	subq.l #1,%d1
	and.l #255,%d3
	asr.l %d4,%d3
	moveq #1,%d4
	and.l %d4,%d3
	or.l %d3,%d0
	moveq #47,%d3
	cmp.l %d1,%d3
	jne .L1063
	moveq #10,%d4
	addq.l #1,%d0
	move.l #-2147482528,%a0
	lsl.l %d4,%d0
	move.l #.LC21,%d4
	move.l %d0,sdh+20
	move.l (%a0),%d1
	and.l #-196609,%d1
	move.l %d4,sdh+12
	bset #16,%d1
	move.l %d1,(%a0)
	move.l %d0,-(%sp)
	moveq #1,%d0
	move.l %d2,-(%sp)
	move.l sdh+16,-(%sp)
	pea .LC22
	move.l %d0,sdh
	jsr (%a6)
	lea (16,%sp),%sp
	jra .L1090
.L1089:
	addq.l #7,%d3
	jra .L1062
.L1074:
	move.l -2147482508,%d1
	moveq #63,%d2
	lea .LC11,%a0
	moveq #-1,%d3
	move.l -2147482500,%d0
	and.l %d1,%d2
	and.l #4095,%d0
	move.l %d7,sdh+4
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	move.l %d7,-(%sp)
	move.l %a0,-(%sp)
	pea .LC23
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #-2147482528,%a0
	clr.l -2147482524
	clr.l -2147482520
	move.l %d3,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1039
	.size	sdh_init, .-sdh_init
	.section	.rodata.sdh_high_speed.str1.1,"aMS",@progbits,1
.LC24:
	.string	"q"
.LC25:
	.string	"CMD6 %s mA%u sop%02x%02x sel%x v%u"
.LC26:
	.string	"sdh: CMD6 error %d"
.LC27:
	.string	"c"
	.section	.text.sdh_high_speed,"ax",@progbits
	.align	2
	.type	sdh_high_speed, @function
sdh_high_speed:
	lea (-92,%sp),%sp
	movem.l #7228,(%sp)
	tst.l sdh
	jeq .L1097
	move.b clk_div,%d1
	moveq #48,%d2
	swap %d2
	tst.l rx_fall
	jne .L1102
	lea read_data,%a3
	and.l #255,%d1
	move.l #-2147482528,%a2
	move.l %d1,%d0
	lsl.l #8,%d0
	add.l %d1,%d0
	or.l %d2,%d0
	move.l %d0,(%a2)
	move.l (%a2),%d0
	and.l #-196609,%d0
	move.l %d0,(%a2)
	clr.w %d0
	move.w %d0,28(%sp)
	pea 28(%sp)
	pea 512.w
	pea 1.w
	move.w %d0,52(%sp)
	move.l #16777201,-(%sp)
	pea 6.w
	move.w %d0,64(%sp)
	jsr (%a3)
	lea (20,%sp),%sp
	move.l %d0,%d2
	tst.l %d0
	jeq .L1094
.L1103:
	move.l (%a2),%d0
	lea klog,%a4
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a2)
.L1095:
	clr.l -2147482524
	moveq #-1,%d5
	clr.l -2147482520
	move.l %d5,-2147482500
	move.l %d2,-(%sp)
	pea .LC26
	jsr (%a4)
	addq.l #8,%sp
.L1091:
	move.l %d2,%d0
	movem.l (%sp),#7228
	lea (92,%sp),%sp
	rts
.L1102:
	lea read_data,%a3
	and.l #255,%d1
	moveq #56,%d2
	swap %d2
	move.l %d1,%d0
	move.l #-2147482528,%a2
	lsl.l #8,%d0
	add.l %d1,%d0
	or.l %d2,%d0
	move.l %d0,(%a2)
	move.l (%a2),%d0
	and.l #-196609,%d0
	move.l %d0,(%a2)
	clr.w %d0
	move.w %d0,28(%sp)
	pea 28(%sp)
	pea 512.w
	pea 1.w
	move.w %d0,52(%sp)
	move.l #16777201,-(%sp)
	pea 6.w
	move.w %d0,64(%sp)
	jsr (%a3)
	lea (20,%sp),%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1103
.L1094:
	clr.l %d1
	move.b 45(%sp),%d1
	lea klog,%a4
	move.b 44(%sp),%d0
	move.l %d1,-(%sp)
	moveq #15,%d1
	and.l %d0,%d1
	clr.l %d0
	move.l %d1,-(%sp)
	clr.l %d1
	move.b 49(%sp),%d0
	move.b 48(%sp),%d1
	move.l %d0,-(%sp)
	move.w 40(%sp),%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC24
	pea .LC25
	jsr (%a4)
	pea 56(%sp)
	pea 512.w
	pea 1.w
	move.l #-2130706447,-(%sp)
	pea 6.w
	jsr (%a3)
	move.l (%a2),%d5
	move.l %d0,%d2
	lea (48,%sp),%sp
	and.l #-196609,%d5
	move.w 28(%sp),%a0
	move.b 40(%sp),%d0
	bset #16,%d5
	move.b 41(%sp),%d1
	move.b 44(%sp),%d3
	move.b 45(%sp),%d4
	move.l %d5,(%a2)
	tst.l %d2
	jne .L1095
	moveq #15,%d5
	and.l #255,%d4
	and.l %d5,%d3
	and.l #255,%d1
	move.l %d4,-(%sp)
	and.l #255,%d0
	move.l %d3,-(%sp)
	subq.l #1,%d3
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.w %a0,-(%sp)
	clr.w -(%sp)
	pea .LC27
	pea .LC25
	jsr (%a4)
	lea (28,%sp),%sp
	tst.l %d3
	jeq .L1091
	moveq #-90,%d2
	move.l %d2,%d0
	movem.l (%sp),#7228
	lea (92,%sp),%sp
	rts
.L1097:
	moveq #-1,%d2
	move.l %d2,%d0
	movem.l (%sp),#7228
	lea (92,%sp),%sp
	rts
	.size	sdh_high_speed, .-sdh_high_speed
	.section	.rodata.write_packet.str1.1,"aMS",@progbits,1
.LC28:
	.string	"sdh: CRC status %x"
	.section	.text.write_packet,"ax",@progbits
	.align	2
	.type	write_packet, @function
write_packet:
	move.l %d2,-(%sp)
	move.l #6688836,%d0
	move.l %d0,-2147482524
	move.l 8(%sp),-(%sp)
	clr.l sdh_ws+36
	jsr push_sram_o2
	addq.l #4,%sp
	tst.l %d0
	jne .L1117
	move.l rt_ticks,%a0
.L1109:
	move.l #200,%d1
.L1108:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #0,%d2
	jne .L1130
	tst.l %d1
	jne .L1108
	move.l rt_ticks,%d1
	moveq #100,%d2
	sub.l %a0,%d1
	cmp.l %d1,%d2
	jcc .L1109
	moveq #-74,%d0
.L1104:
	move.l (%sp)+,%d2
	rts
.L1130:
	moveq #1,%d1
	move.l sdh_ws+36,%d2
	sub.l %d2,sdh_ws+16
	move.l %d1,-2147482500
	move.l rt_ticks,%a0
	clr.l sdh_ws+36
.L1107:
	move.l #200,%d1
.L1112:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #1,%d2
	jne .L1131
	tst.l %d1
	jne .L1112
	move.l rt_ticks,%d1
	moveq #100,%d2
	sub.l %a0,%d1
	cmp.l %d1,%d2
	jcc .L1107
	move.l (%sp)+,%d2
	moveq #-75,%d0
	rts
.L1131:
	moveq #2,%d1
	moveq #3,%d2
	move.l %d1,-2147482500
	move.l %d2,-2147482524
	move.l rt_ticks,%a0
.L1111:
	move.l #200,%d1
.L1115:
	move.l -2147482500,%d2
	subq.l #1,%d1
	btst #8,%d2
	jne .L1132
	tst.l %d1
	jne .L1115
	move.l rt_ticks,%d1
	moveq #50,%d2
	sub.l %a0,%d1
	cmp.l %d1,%d2
	jcc .L1111
	move.l (%sp)+,%d2
	moveq #-76,%d0
	rts
.L1132:
	move.l #256,%d1
	moveq #1,%d2
	move.l %d1,-2147482500
	move.l sdh_ws+36,%d1
	sub.l %d1,sdh_ws+20
	moveq #8,%d1
	swap %d1
	move.l %d2,-2147482500
	move.l -2147482516,%d2
	move.l %d1,-2147482524
	move.l rt_ticks,%a0
	clr.l sdh_ws+36
.L1114:
	move.l -2147482508,%d1
	move.w %d1,%ccr
	jne .L1133
	move.l rt_ticks,%d1
	sub.l %a0,%d1
	cmp.l #1000,%d1
	jls .L1114
	move.l (%sp)+,%d2
	moveq #-77,%d0
	clr.l -2147482524
	rts
.L1133:
	moveq #7,%d1
	addq.l #1,sdh_ws+4
	and.l %d1,%d2
	moveq #2,%d1
	clr.l -2147482524
	cmp.l %d2,%d1
	jeq .L1104
	move.l %d2,-(%sp)
	pea .LC28
	jsr klog
	addq.l #8,%sp
	moveq #-78,%d0
	move.l (%sp)+,%d2
	rts
.L1117:
	move.l (%sp)+,%d2
	moveq #-73,%d0
	rts
	.size	write_packet, .-write_packet
	.section	.rodata.write_multi.str1.1,"aMS",@progbits,1
.LC29:
	.string	"sdh: ACMD23 err %d %08x %u: off"
.LC30:
	.string	"sdh: ACMD23 ok (%u blocks)"
	.section	.text.write_multi,"ax",@progbits
	.align	2
	.type	write_multi, @function
write_multi:
	link.w %fp,#-48
	addq.l #1,sdh_ws
	movem.l #3324,(%sp)
	move.l 12(%fp),%d4
	move.l 16(%fp),%d3
	clr.l sdh_ws+36
	tst.l wr_pre
	jne .L1167
	move.l %fp,%d6
	clr.l %d5
	clr.l %d7
	lea cmd_r,%a3
	add.l #-16,%d6
.L1135:
	move.l 8(%fp),-(%sp)
	pea 25.w
	jsr write_cmd
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1141
	lea write_packet,%a2
.L1142:
	move.l %d3,-(%sp)
	subq.l #1,%d4
	add.l #512,%d3
	jsr (%a2)
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1141
	tst.l %d4
	jne .L1142
.L1141:
	clr.l -2147482524
	clr.l -2147482520
	pea 100.w
	move.l %d6,-(%sp)
	pea 46.w
	clr.l -(%sp)
	pea 12.w
	clr.l sdh_ws+36
	move.l %d7,-16(%fp)
	move.l %d5,-12(%fp)
	jsr (%a3)
	lea (20,%sp),%sp
	moveq #8,%d1
	swap %d1
	move.l %d1,-2147482524
	move.l rt_ticks,%a0
.L1143:
	move.l -2147482508,%d1
	move.w %d1,%ccr
	jne .L1168
	move.l rt_ticks,%d1
	sub.l %a0,%d1
	cmp.l #1000,%d1
	jls .L1143
	tst.l %d0
	jeq .L1169
	move.l sdh_ws+36,%d1
	sub.l %d1,sdh_ws+32
	move.l #255,%d1
	clr.l -2147482524
	move.l %d1,-2147482500
	tst.l %d2
	jne .L1150
.L1151:
	add.l #-200,%d0
.L1134:
	movem.l -48(%fp),#3324
	unlk %fp
	rts
.L1168:
	move.l sdh_ws+36,%d1
	sub.l %d1,sdh_ws+32
	move.l #255,%d1
	clr.l -2147482524
	move.l %d1,-2147482500
	tst.l %d2
	jne .L1150
	tst.l %d0
	jne .L1151
	movem.l -48(%fp),#3324
	unlk %fp
	rts
.L1167:
	pea 100.w
	clr.l %d0
	pea -8(%fp)
	lea cmd_r,%a3
	pea 46.w
	move.w sdh+24,%d0
	swap %d0
	clr.w %d0
	move.l %d0,-(%sp)
	pea 55.w
	jsr (%a3)
	lea (20,%sp),%sp
	tst.l %d0
	jeq .L1136
	move.l %fp,%d6
	add.l #-100,%d0
	clr.l %d5
	clr.l %d7
	add.l #-16,%d6
.L1137:
	move.l %d5,-(%sp)
	move.l %d7,-(%sp)
	move.l %d0,-(%sp)
	pea .LC29
	clr.l wr_pre
	jsr klog
	lea (16,%sp),%sp
	jra .L1135
.L1169:
	move.l sdh_ws+36,%d1
	sub.l %d1,sdh_ws+32
	move.l #255,%d1
	move.l #-279,%d0
	clr.l -2147482524
	move.l %d1,-2147482500
	tst.l %d2
	jeq .L1134
.L1150:
	move.l %d2,%d0
	movem.l -48(%fp),#3324
	unlk %fp
	rts
.L1136:
	pea 100.w
	move.l %fp,%d6
	add.l #-16,%d6
	move.l %d4,%d0
	move.l %d6,-(%sp)
	pea 46.w
	and.l #8388607,%d0
	move.l %d0,-(%sp)
	pea 23.w
	clr.l -16(%fp)
	clr.l -12(%fp)
	jsr (%a3)
	move.l -16(%fp),%d7
	lea (20,%sp),%sp
	move.l -12(%fp),%d5
	tst.l %d0
	jne .L1137
	moveq #23,%d1
	cmp.l %d5,%d1
	jne .L1137
	move.l %d7,%d1
	and.l #-34013184,%d1
	tst.l %d1
	jne .L1137
	tst.l wr_pre_logged
	jne .L1135
	move.l %d4,-(%sp)
	pea .LC30
	moveq #1,%d0
	move.l %d0,wr_pre_logged
	jsr klog
	addq.l #8,%sp
	jra .L1135
	.size	write_multi, .-write_multi
	.section	.rodata.sdh_read.str1.1,"aMS",@progbits,1
.LC31:
	.string	"read"
.LC32:
	.string	"sdh: %s error at 35 MHz -> 17.5 MHz"
.LC33:
	.string	"sdh: read %u err %d"
	.section	.text.sdh_read,"ax",@progbits
	.align	2
	.type	sdh_read, @function
sdh_read:
	lea (-52,%sp),%sp
	movem.l #31996,(%sp)
	move.l 56(%sp),%a6
	move.l 60(%sp),%d7
	tst.l sdh
	jeq .L1196
	lea (scheduler_running.lto_priv.0),%a3
	lea delay_loops,%a5
	move.b clk_div,%d1
.L1197:
	moveq #48,%d2
	swap %d2
	tst.l rx_fall
	jeq .L1173
	moveq #56,%d2
	swap %d2
.L1173:
	and.l #255,%d1
	move.l #-2147482528,%a0
	move.l %d1,%d0
	lsl.l #8,%d0
	add.l %d1,%d0
	or.l %d2,%d0
	move.l %d0,(%a0)
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
	tst.l rd_multi
	jeq .L1175
	moveq #1,%d0
	cmp.l %d7,%d0
	jcs .L1215
.L1175:
	tst.l %d7
	jeq .L1212
	move.l 64(%sp),%d6
	move.l %a6,%d4
	lea read_data,%a2
	lea rt_delay,%a4
.L1190:
	move.l %d4,%d5
	moveq #9,%d0
	moveq #3,%d3
	lsl.l %d0,%d5
.L1194:
	move.l %d5,%d0
	tst.l sdh+8
	jeq .L1188
	move.l %d4,%d0
.L1188:
	move.l %d6,-(%sp)
	pea 4096.w
	pea 1.w
	move.l %d0,-(%sp)
	pea 17.w
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d2
	tst.l %d0
	jeq .L1216
	clr.l -2147482524
	moveq #-1,%d1
	clr.l -2147482520
	move.l %d1,-2147482500
	jsr (%a3)
	tst.l %d0
	jeq .L1192
	pea 1.w
	subq.l #1,%d3
	jsr (%a4)
	addq.l #4,%sp
	tst.l %d3
	jne .L1194
.L1218:
	addq.l #1,%d4
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	tst.l hs_on
	jeq .L1217
.L1199:
	pea .LC31
	pea .LC32
	moveq #1,%d0
	clr.l hs_on
	move.b %d0,clk_div
	move.b %d0,wrm_div
	jsr klog
	addq.l #8,%sp
	moveq #1,%d1
	tst.l sdh
	jne .L1197
.L1196:
	moveq #-1,%d2
	move.l %d2,%d0
	movem.l (%sp),#31996
	lea (52,%sp),%sp
	rts
.L1215:
	move.l %a6,%d6
	moveq #9,%d1
	move.l %sp,%d4
	moveq #3,%d3
	lea read_data,%a2
	add.l #44,%d4
	lea cmd_r,%a4
	move.l #rt_delay,%d5
	lsl.l %d1,%d6
.L1186:
	tst.l sdh+8
	jne .L1202
	move.l 64(%sp),-(%sp)
	move.l %d6,%d0
	pea 4096.w
	move.l %d7,-(%sp)
	move.l %d0,-(%sp)
	pea 18.w
	jsr (%a2)
	pea 100.w
	move.l %d0,%d2
	move.l %d4,-(%sp)
	pea 46.w
	clr.l -(%sp)
	pea 12.w
	jsr (%a4)
	lea (40,%sp),%sp
	move.l #524288,%a0
	move.l %a0,-2147482524
	move.l rt_ticks,%a0
.L1177:
	move.l -2147482508,%d1
	move.w %d1,%ccr
	jne .L1178
	move.l rt_ticks,%d1
	sub.l %a0,%d1
	cmp.l #200,%d1
	jls .L1177
.L1178:
	clr.l -2147482524
	move.l #255,%d1
	move.l %d1,-2147482500
	tst.l %d2
	jne .L1180
	tst.l %d0
	jeq .L1181
	move.l %d0,%d2
	add.l #-200,%d2
.L1180:
	clr.l -2147482524
	moveq #-1,%d0
	clr.l -2147482520
	move.l %d0,-2147482500
	jsr (%a3)
	tst.l %d0
	jeq .L1184
	pea 1.w
	move.l %d5,%a0
	subq.l #1,%d3
	jsr (%a0)
	addq.l #4,%sp
	tst.l %d3
	jne .L1186
.L1219:
	move.l %a6,%d4
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	tst.l hs_on
	jne .L1199
.L1217:
	move.l %d2,-(%sp)
	move.l %d4,-(%sp)
	pea .LC33
	move.l %d2,sdh+4
	jsr klog
	lea (12,%sp),%sp
	move.l %d2,%d0
	movem.l (%sp),#31996
	lea (52,%sp),%sp
	rts
.L1192:
	subq.l #1,%d3
	move.l #40000,-(%sp)
	jsr (%a5)
	addq.l #4,%sp
	tst.l %d3
	jne .L1194
	jra .L1218
.L1216:
	move.l %a6,%d0
	add.l %d7,%d0
	addq.l #1,%d4
	add.l #512,%d6
	cmp.l %d0,%d4
	jne .L1190
.L1181:
	move.l #-2147482528,%a0
.L1212:
	move.l (%a0),%d0
	clr.l %d2
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	move.l %d2,%d0
	movem.l (%sp),#31996
	lea (52,%sp),%sp
	rts
.L1202:
	move.l 64(%sp),-(%sp)
	move.l %a6,%d0
	pea 4096.w
	move.l %d7,-(%sp)
	move.l %d0,-(%sp)
	pea 18.w
	jsr (%a2)
	pea 100.w
	move.l %d0,%d2
	move.l %d4,-(%sp)
	pea 46.w
	clr.l -(%sp)
	pea 12.w
	jsr (%a4)
	lea (40,%sp),%sp
	move.l #524288,%a0
	move.l %a0,-2147482524
	move.l rt_ticks,%a0
	jra .L1177
.L1184:
	subq.l #1,%d3
	move.l #40000,-(%sp)
	jsr (%a5)
	addq.l #4,%sp
	tst.l %d3
	jne .L1186
	jra .L1219
	.size	sdh_read, .-sdh_read
	.section	.text.sd_read,"ax",@progbits
	.align	2
	.type	sd_read, @function
sd_read:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%d2
	move.l 16(%sp),%d3
	tst.l sd
	jeq .L1224
	move.l sd+16,%d0
	cmp.l %d0,%d2
	jcc .L1226
	sub.l %d2,%d0
	cmp.l %d0,%d3
	jhi .L1226
	jsr (lock.lto_priv.0)
	move.l 20(%sp),-(%sp)
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	jsr sdh_read
	move.l %d0,%d2
	jsr (unlock.lto_priv.0)
	lea (12,%sp),%sp
	tst.l %d2
	jne .L1220
	add.l %d3,n_reads
.L1220:
	move.l %d2,%d0
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
.L1224:
	moveq #-1,%d2
	jra .L1220
.L1226:
	moveq #-2,%d2
	jra .L1220
	.size	sd_read, .-sd_read
	.section	.rodata.sd_tests.str1.1,"aMS",@progbits,1
.LC34:
	.string	"sd_read of that many blocks (ERRORS)"
.LC35:
	.string	"sd_read of that many blocks, one call"
.LC36:
	.string	"sd_read_%u%s"
.LC37:
	.string	"us"
	.section	.text.sd_tests,"ax",@progbits
	.align	2
	.type	sd_tests, @function
sd_tests:
	lea (-68,%sp),%sp
	movem.l #31996,(%sp)
	tst.l mounted
	jeq .L1234
	move.l fatfs+36,%a3
.L1228:
	lea (NB.1),%a2
	clr.l %d3
	lea cpu_us,%a5
	lea sd_read,%a6
	lea (44,%sp),%a4
.L1229:
	lea (REP.0),%a0
	clr.l %d5
	clr.l %d4
	clr.l %d6
	clr.l %d2
	move.w (%a0,%d3.l),%d5
	jra .L1233
.L1234:
	sub.l %a3,%a3
	jra .L1228
.L1230:
	jsr (%a5)
	move.l %d0,%d7
	clr.l %d0
	move.w (%a2),%d0
	pea sdb
	move.l %d0,-(%sp)
	mulu.w %d4,%d0
	addq.l #1,%d4
	pea (%a3,%d0.l)
	jsr (%a6)
	lea (12,%sp),%sp
	tst.l %d0
	sne %d0
	extb.l %d0
	sub.l %d0,%d6
	jsr (%a5)
	add.l %d2,%d0
	move.l %d0,%d2
	sub.l %d7,%d2
.L1233:
	cmp.l %d5,%d4
	jcs .L1230
	move.l 76(%sp),-(%sp)
	clr.l %d0
	move.w (%a2)+,%d0
	move.l %d0,-(%sp)
	pea .LC36
	pea 24.w
	move.l %a4,-(%sp)
	jsr snprintf
	lea (20,%sp),%sp
	move.l #.LC35,%d0
	tst.l %d6
	jeq .L1231
	move.l #.LC34,%d0
.L1231:
	move.l %d0,-(%sp)
	pea .LC37
	addq.l #2,%d3
	divu.l %d5,%d2
	move.l %d2,-(%sp)
	move.l %a4,-(%sp)
	move.l 88(%sp),-(%sp)
	jsr put_n
	lea (20,%sp),%sp
	moveq #6,%d0
	cmp.l %d3,%d0
	jne .L1229
	movem.l (%sp),#31996
	lea (68,%sp),%sp
	rts
	.size	sd_tests, .-sd_tests
	.section	.text.disk_read.constprop.0,"ax",@progbits
	.align	2
	.type	disk_read.constprop.0, @function
disk_read.constprop.0:
	moveq #1,%d1
	move.b dstat,%d0
	and.l %d1,%d0
	or.l 4(%sp),%d0
	tst.b %d0
	jne .L1238
	move.l 8(%sp),-(%sp)
	pea 1.w
	move.l 20(%sp),-(%sp)
	jsr sd_read
	lea (12,%sp),%sp
	tst.l %d0
	sne %d0
	extb.l %d0
	neg.l %d0
.L1236:
	rts
.L1238:
	moveq #3,%d0
	jra .L1236
	.size	disk_read.constprop.0, .-disk_read.constprop.0
	.section	.rodata.sdh_recover.isra.0.str1.1,"aMS",@progbits,1
.LC38:
	.string	"sdh: recover CMD12 %d"
.LC39:
	.string	"sdh: recover init %d"
	.section	.text.sdh_recover.isra.0,"ax",@progbits
	.align	2
	.type	sdh_recover.isra.0, @function
sdh_recover.isra.0:
	moveq #-1,%d0
	move.l #-2147482528,%a0
	link.w %fp,#-8
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	clr.l -2147482524
	clr.l -2147482520
	move.l %d0,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
	pea 100.w
	pea -8(%fp)
	pea 46.w
	clr.l -(%sp)
	pea 12.w
	jsr cmd_r
	lea (20,%sp),%sp
	tst.l %d0
	jeq .L1240
	move.l %d0,-(%sp)
	pea .LC38
	lea klog,%a2
	jsr (%a2)
	addq.l #8,%sp
.L1241:
	jsr sdh_init
	move.l %d0,-(%sp)
	pea .LC39
	jsr (%a2)
	addq.l #8,%sp
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l -16(%fp),%d2
	bset #16,%d0
	move.l -12(%fp),%a2
	move.l %d0,(%a0)
	unlk %fp
	rts
.L1240:
	jsr wait_tran
	lea klog,%a2
	move.l %d0,%d2
	move.l %d0,-(%sp)
	pea .LC38
	jsr (%a2)
	addq.l #8,%sp
	tst.l %d2
	jne .L1241
	move.l -16(%fp),%d2
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l -12(%fp),%a2
	bset #16,%d0
	move.l %d0,(%a0)
	unlk %fp
	rts
	.size	sdh_recover.isra.0, .-sdh_recover.isra.0
	.section	.rodata.sdh_write.str1.1,"aMS",@progbits,1
.LC40:
	.string	"write"
.LC41:
	.string	"sdh: CMD25 %u+%u err %d: CMD24 from now"
.LC42:
	.string	"sdh: write %u err %d"
	.section	.text.sdh_write,"ax",@progbits
	.align	2
	.type	sdh_write, @function
sdh_write:
	lea (-36,%sp),%sp
	movem.l #15420,(%sp)
	move.l 40(%sp),%d2
	move.l 44(%sp),%d3
	move.l 48(%sp),%d4
	tst.l sdh
	jeq .L1266
	tst.l wr_multi
	jeq .L1251
	moveq #1,%d0
	cmp.l %d3,%d0
	jcc .L1251
	move.b wrm_div,%d1
	moveq #48,%d5
	swap %d5
	tst.l rx_fall
	jeq .L1252
	moveq #56,%d5
	swap %d5
.L1252:
	lea write_multi,%a3
	and.l #255,%d1
	move.l #-2147482528,%a2
	move.l %d1,%d0
	lsl.l #8,%d0
	add.l %d1,%d0
	or.l %d5,%d0
	move.l %d0,(%a2)
	move.l (%a2),%d0
	and.l #-196609,%d0
	move.l %d0,(%a2)
	move.l %d4,-(%sp)
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l (%a2),%d1
	lea (12,%sp),%sp
	and.l #-196609,%d1
	bset #16,%d1
	move.l %d1,(%a2)
	tst.l %d0
	jeq .L1260
	clr.l -2147482524
	moveq #-1,%d1
	clr.l -2147482520
	move.l %d1,-2147482500
	tst.l hs_on
	jne .L1275
	lea klog,%a5
	lea (sdh_recover.isra.0),%a4
.L1254:
	move.l %d0,-(%sp)
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	pea .LC41
	jsr (%a5)
	clr.l wr_multi
	jsr (%a4)
	lea (16,%sp),%sp
	move.l #-2147482528,%a0
	tst.l rx_fall
	jne .L1257
	move.l #3146242,%d0
	move.l %d0,-2147482528
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
.L1258:
	add.l %d2,%d3
	lea write_cmd,%a2
	lea write_packet,%a3
.L1264:
	move.l %d2,-(%sp)
	pea 24.w
	jsr (%a2)
	addq.l #8,%sp
	tst.l %d0
	jeq .L1261
	clr.l -2147482524
	clr.l -2147482520
.L1262:
	clr.l -2147482524
	moveq #-1,%d1
	clr.l -2147482520
	move.l #-2147482528,%a0
	move.l %d1,-2147482500
	move.l (%a0),%d1
	and.l #-196609,%d1
	move.l %d0,sdh+4
	bset #16,%d1
	move.l %d1,(%a0)
	move.l %d0,-(%sp)
	move.l %d2,-(%sp)
	pea .LC42
	move.l %d0,44(%sp)
	jsr klog
	jsr (sdh_recover.isra.0)
	lea (12,%sp),%sp
	move.l 32(%sp),%d0
	movem.l (%sp),#15420
	lea (36,%sp),%sp
	rts
.L1251:
	move.l #3146242,%d0
	tst.l rx_fall
	jeq .L1259
	move.l #3670530,%d0
.L1259:
	move.l #-2147482528,%a0
	move.l %d0,(%a0)
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
	tst.l %d3
	jne .L1258
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
.L1260:
	clr.l %d0
	movem.l (%sp),#15420
	lea (36,%sp),%sp
	rts
.L1261:
	move.l %d4,-(%sp)
	add.l #512,%d4
	jsr (%a3)
	addq.l #4,%sp
	clr.l -2147482524
	clr.l -2147482520
	tst.l %d0
	jne .L1262
	addq.l #1,%d2
	cmp.l %d2,%d3
	jne .L1264
	move.l #-2147482528,%a0
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	jra .L1260
.L1275:
	pea .LC40
	lea klog,%a5
	pea .LC32
	lea (sdh_recover.isra.0),%a4
	moveq #1,%d0
	clr.l hs_on
	move.b %d0,clk_div
	move.b %d0,wrm_div
	jsr (%a5)
	moveq #48,%d5
	swap %d5
	jsr (%a4)
	addq.l #8,%sp
	move.b wrm_div,%d1
	tst.l rx_fall
	jne .L1278
.L1255:
	and.l #255,%d1
	move.l #-2147482528,%a2
	move.l %d1,%d0
	lsl.l #8,%d0
	add.l %d1,%d0
	or.l %d5,%d0
	move.l %d0,(%a2)
	move.l (%a2),%d0
	and.l #-196609,%d0
	move.l %d0,(%a2)
	move.l %d4,-(%sp)
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l (%a2),%d1
	lea (12,%sp),%sp
	and.l #-196609,%d1
	bset #16,%d1
	move.l %d1,(%a2)
	tst.l %d0
	jeq .L1260
	clr.l -2147482524
	moveq #-1,%d1
	clr.l -2147482520
	move.l %d1,-2147482500
	jra .L1254
.L1257:
	add.l %d2,%d3
	move.l #3670530,%d0
	lea write_cmd,%a2
	lea write_packet,%a3
	move.l %d0,-2147482528
	move.l (%a0),%d0
	and.l #-196609,%d0
	move.l %d0,(%a0)
	jra .L1264
.L1278:
	moveq #56,%d5
	swap %d5
	jra .L1255
.L1266:
	moveq #-1,%d0
	movem.l (%sp),#15420
	lea (36,%sp),%sp
	rts
	.size	sdh_write, .-sdh_write
	.section	.rodata.disk_write.str1.1,"aMS",@progbits,1
.LC43:
	.string	"SD: escritura %u+%u fuera de FAT: NO"
	.section	.text.disk_write,"ax",@progbits
	.align	2
	.type	disk_write, @function
disk_write:
	moveq #1,%d1
	move.b dstat,%d0
	move.l %d3,-(%sp)
	and.l %d1,%d0
	move.l %d2,-(%sp)
	move.l 20(%sp),%d2
	or.l 12(%sp),%d0
	move.l 24(%sp),%d3
	tst.b %d0
	jne .L1285
	tst.l sd
	jeq .L1286
	cmp.l wr_lo.l,%d2
	jcs .L1282
	move.l wr_hi,%d0
	cmp.l %d2,%d0
	jls .L1282
	sub.l %d2,%d0
	cmp.l %d3,%d0
	jcs .L1282
	tst.l %d2
	jne .L1283
.L1282:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	pea .LC43
	moveq #-2,%d2
	jsr klog
	lea (12,%sp),%sp
.L1281:
	tst.l %d2
	sne %d0
	extb.l %d0
	neg.l %d0
.L1279:
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
.L1283:
	jsr (lock.lto_priv.0)
	move.l 16(%sp),-(%sp)
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	jsr sdh_write
	move.l %d0,%d2
	jsr (unlock.lto_priv.0)
	lea (12,%sp),%sp
	tst.l %d2
	jne .L1281
	add.l %d3,n_writes
	jra .L1281
.L1286:
	moveq #-1,%d2
	jra .L1281
.L1285:
	moveq #3,%d0
	jra .L1279
	.size	disk_write, .-disk_write
	.section	.text.sync_window,"ax",@progbits
	.align	2
	.type	sync_window, @function
sync_window:
	lea (-12,%sp),%sp
	movem.l #3076,(%sp)
	move.l 16(%sp),%a2
	tst.b 4(%a2)
	jeq .L1289
	pea 1.w
	move.l %a2,%d2
	add.l #52,%d2
	clr.l %d0
	lea disk_write,%a3
	move.l 32(%a2),-(%sp)
	move.l %d2,-(%sp)
	move.b 1(%a2),%d0
	move.l %d0,-(%sp)
	jsr (%a3)
	lea (16,%sp),%sp
	tst.l %d0
	jne .L1292
	move.l 32(%a2),%a1
	move.b %d0,4(%a2)
	move.l %a1,%d0
	sub.l 40(%a2),%d0
	move.l 28(%a2),%a0
	cmp.l %d0,%a0
	jls .L1289
	clr.l %d0
	move.b 3(%a2),%d0
	subq.l #2,%d0
	tst.l %d0
	jne .L1289
	pea 1.w
	pea (%a1,%a0.l)
	clr.l %d0
	move.l %d2,-(%sp)
	move.b 1(%a2),%d0
	move.l %d0,-(%sp)
	jsr (%a3)
	lea (16,%sp),%sp
.L1289:
	clr.l %d0
.L1287:
	movem.l (%sp),#3076
	lea (12,%sp),%sp
	rts
.L1292:
	moveq #1,%d0
	jra .L1287
	.size	sync_window, .-sync_window
	.section	.text.move_window,"ax",@progbits
	.align	2
	.type	move_window, @function
move_window:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%a2
	move.l 16(%sp),%d2
	cmp.l 32(%a2),%d2
	jeq .L1296
	move.l %a2,-(%sp)
	jsr sync_window
	addq.l #4,%sp
	tst.l %d0
	jne .L1293
	move.l %d2,-(%sp)
	pea 52(%a2)
	clr.l %d0
	move.b 1(%a2),%d0
	move.l %d0,-(%sp)
	jsr (disk_read.constprop.0)
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L1295
	moveq #1,%d0
	moveq #-1,%d2
.L1295:
	move.l %d2,32(%a2)
.L1293:
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
.L1296:
	clr.l %d0
	jra .L1293
	.size	move_window, .-move_window
	.section	.text.put_fat,"ax",@progbits
	.align	2
	.type	put_fat, @function
put_fat:
	lea (-28,%sp),%sp
	moveq #1,%d0
	movem.l #3196,(%sp)
	move.l 32(%sp),%a2
	move.l 36(%sp),%d3
	move.l 40(%sp),%d2
	cmp.l %d3,%d0
	jcc .L1310
	cmp.l 24(%a2),%d3
	jcc .L1310
	clr.l %d0
	move.b (%a2),%d0
	moveq #2,%d1
	cmp.l %d0,%d1
	jeq .L1300
	moveq #3,%d1
	cmp.l %d0,%d1
	jeq .L1301
	subq.l #1,%d0
	tst.l %d0
	jne .L1310
	move.l %d3,%d4
	lsr.l #1,%d4
	add.l %d3,%d4
	moveq #9,%d1
	move.l %d4,%d0
	lsr.l %d1,%d0
	add.l 40(%a2),%d0
	lea move_window,%a3
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
	tst.l %d0
	jeq .L1302
.L1304:
	moveq #1,%d0
.L1298:
	movem.l (%sp),#3196
	lea (28,%sp),%sp
	rts
.L1302:
	move.l %d4,%d6
	move.l %a2,%d5
	add.l #52,%d5
	move.l %d5,%a0
	addq.l #1,%d6
	and.l #511,%d4
	move.b %d2,%d0
	add.l %d4,%a0
	moveq #1,%d4
	and.l %d3,%d4
	btst #0,%d3
	jeq .L1303
	moveq #15,%d1
	move.b (%a0),%d0
	and.l %d1,%d0
	move.l %d2,%d1
	lsl.l #4,%d1
	or.l %d1,%d0
.L1303:
	moveq #9,%d1
	move.b %d0,(%a0)
	moveq #1,%d0
	move.b %d0,4(%a2)
	move.l %d6,%d0
	lsr.l %d1,%d0
	add.l 40(%a2),%d0
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
	tst.l %d0
	jne .L1304
	move.l %d5,%a0
	and.l #511,%d6
	add.l %d6,%a0
	tst.l %d4
	jeq .L1305
	lsr.l #4,%d2
.L1306:
	move.b %d2,(%a0)
.L1314:
	moveq #1,%d0
	move.b %d0,4(%a2)
	jra .L1307
.L1305:
	moveq #-16,%d1
	lsr.l #8,%d2
	move.b (%a0),%d0
	and.l %d1,%d0
	moveq #15,%d1
	and.l %d1,%d2
	or.l %d0,%d2
	jra .L1306
.L1300:
	move.l %d3,%d0
	lsr.l #8,%d0
	add.l 40(%a2),%d0
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	tst.l %d0
	jne .L1304
	clr.l %d0
	move.w %d2,%d0
	add.l %d3,%d3
	lsl.l #8,%d2
	lsr.l #8,%d0
	and.l #510,%d3
	or.l %d0,%d2
	moveq #1,%d1
	move.w %d2,52(%a2,%d3.l)
	move.b %d1,4(%a2)
.L1307:
	clr.l %d0
	jra .L1298
.L1301:
	move.l %d3,%d0
	lsr.l #7,%d0
	add.l 40(%a2),%d0
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	tst.l %d0
	jne .L1304
	lsl.l #2,%d3
	and.l #268435455,%d2
	and.l #508,%d3
	lea 52(%a2,%d3.l),%a3
	move.l %a3,-(%sp)
	jsr ld_32
	addq.l #4,%sp
	clr.l %d1
	and.l #-268435456,%d0
	move.w %d2,%d1
	or.l %d2,%d0
	lsl.l #8,%d2
	lsr.l #8,%d1
	or.l %d2,%d1
	move.w %d1,(%a3)
	move.l %d0,%d1
	clr.w %d1
	swap %d1
	move.b %d1,2(%a3)
	moveq #24,%d1
	lsr.l %d1,%d0
	move.b %d0,3(%a3)
	jra .L1314
.L1310:
	moveq #2,%d0
	jra .L1298
	.size	put_fat, .-put_fat
	.section	.text.get_fat.isra.0,"ax",@progbits
	.align	2
	.type	get_fat.isra.0, @function
get_fat.isra.0:
	lea (-20,%sp),%sp
	moveq #1,%d0
	movem.l #3100,(%sp)
	move.l 24(%sp),%a2
	move.l 28(%sp),%d2
	cmp.l %d2,%d0
	jcc .L1324
	cmp.l 24(%a2),%d2
	jcc .L1324
	clr.l %d0
	move.b (%a2),%d0
	moveq #2,%d1
	cmp.l %d0,%d1
	jeq .L1317
	moveq #3,%d1
	cmp.l %d0,%d1
	jeq .L1318
	subq.l #1,%d0
	tst.l %d0
	jne .L1324
	move.l %d2,%d3
	lsr.l #1,%d3
	add.l %d2,%d3
	moveq #9,%d1
	move.l %d3,%d0
	lsr.l %d1,%d0
	add.l 40(%a2),%d0
	lea move_window,%a3
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
	tst.l %d0
	jeq .L1319
.L1320:
	moveq #-1,%d0
.L1315:
	movem.l (%sp),#3100
	lea (20,%sp),%sp
	rts
.L1319:
	move.l %d3,%d4
	addq.l #1,%d4
	moveq #9,%d1
	move.l %d4,%d0
	lsr.l %d1,%d0
	add.l 40(%a2),%d0
	and.l #511,%d3
	move.b 52(%a2,%d3.l),%d3
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
	tst.l %d0
	jne .L1320
	clr.l %d0
	and.l #511,%d4
	and.l #255,%d3
	move.b 52(%a2,%d4.l),%d0
	lsl.l #8,%d0
	or.l %d3,%d0
	btst #0,%d2
	jeq .L1321
	lsr.l #4,%d0
	jra .L1315
.L1321:
	and.l #4095,%d0
	jra .L1315
.L1317:
	move.l %d2,%d0
	lsr.l #8,%d0
	add.l 40(%a2),%d0
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	tst.l %d0
	jne .L1320
	clr.l %d0
	add.l %d2,%d2
	and.l #510,%d2
	move.w 52(%a2,%d2.l),%d1
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	and.l #65535,%d0
	jra .L1315
.L1318:
	move.l %d2,%d0
	lsr.l #7,%d0
	add.l 40(%a2),%d0
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	tst.l %d0
	jne .L1320
	lsl.l #2,%d2
	and.l #508,%d2
	pea 52(%a2,%d2.l)
	jsr ld_32
	addq.l #4,%sp
	and.l #268435455,%d0
	jra .L1315
.L1324:
	moveq #1,%d0
	jra .L1315
	.size	get_fat.isra.0, .-get_fat.isra.0
	.section	.text.create_chain,"ax",@progbits
	.align	2
	.type	create_chain, @function
create_chain:
	lea (-28,%sp),%sp
	movem.l #7228,(%sp)
	move.l 32(%sp),%a3
	move.l 36(%sp),%d4
	move.l (%a3),%a2
	tst.l %d4
	jne .L1326
	move.l 16(%a2),%d3
	tst.l %d3
	jeq .L1347
	cmp.l 24(%a2),%d3
	jcc .L1347
.L1327:
	tst.l 20(%a2)
	jne .L1331
.L1339:
	clr.l %d2
	jra .L1325
.L1326:
	move.l %d4,-(%sp)
	move.l %a2,-(%sp)
	jsr (get_fat.isra.0)
	addq.l #8,%sp
	move.l %d0,%d2
	moveq #1,%d0
	cmp.l %d2,%d0
	jcs .L1328
.L1334:
	moveq #1,%d2
.L1325:
	move.l %d2,%d0
	movem.l (%sp),#7228
	lea (28,%sp),%sp
	rts
.L1328:
	moveq #-1,%d1
	cmp.l %d2,%d1
	jeq .L1330
	cmp.l 24(%a2),%d2
	jcs .L1325
	move.l %d4,%d3
	jra .L1327
.L1347:
	moveq #1,%d3
	jra .L1327
.L1331:
	cmp.l %d3,%d4
	jne .L1332
	move.l %d3,%d2
	addq.l #1,%d2
	cmp.l 24(%a2),%d2
	jcs .L1333
	moveq #2,%d2
.L1333:
	move.l %d2,-(%sp)
	move.l (%a3),-(%sp)
	jsr (get_fat.isra.0)
	addq.l #8,%sp
	moveq #1,%d1
	cmp.l %d0,%d1
	jeq .L1334
	moveq #-1,%d1
	cmp.l %d0,%d1
	jeq .L1330
	tst.l %d0
	jeq .L1335
	move.l 16(%a2),%d5
	moveq #1,%d0
	cmp.l %d5,%d0
	jcc .L1332
	cmp.l 24(%a2),%d5
	jcs .L1336
.L1332:
	move.l %d3,%d5
.L1336:
	move.l %d5,%d2
	lea (get_fat.isra.0),%a4
.L1340:
	addq.l #1,%d2
	cmp.l 24(%a2),%d2
	jcs .L1338
	moveq #1,%d1
	cmp.l %d5,%d1
	jeq .L1339
	moveq #2,%d2
.L1338:
	move.l %d2,-(%sp)
	move.l (%a3),-(%sp)
	jsr (%a4)
	addq.l #8,%sp
	tst.l %d0
	jeq .L1337
	moveq #1,%d1
	cmp.l %d0,%d1
	jeq .L1334
	addq.l #1,%d0
	tst.l %d0
	jeq .L1330
	cmp.l %d2,%d5
	jne .L1340
	jra .L1339
.L1335:
	tst.l %d2
	jeq .L1332
.L1337:
	pea -1.w
	lea put_fat,%a3
	move.l %d2,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (12,%sp),%sp
	tst.l %d0
	jne .L1341
	tst.l %d4
	jne .L1342
.L1345:
	move.l 20(%a2),%d0
	move.l %d2,16(%a2)
	tst.l %d0
	jeq .L1325
	move.l 24(%a2),%d1
	subq.l #2,%d1
	cmp.l %d0,%d1
	jcs .L1325
	subq.l #1,%d0
	moveq #1,%d1
	move.l %d0,20(%a2)
	move.b 5(%a2),%d0
	or.l %d1,%d0
	move.b %d0,5(%a2)
	jra .L1325
.L1342:
	move.l %d2,-(%sp)
	move.l %d4,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L1345
.L1341:
	subq.l #1,%d0
	tst.l %d0
	jne .L1334
.L1330:
	moveq #-1,%d2
	jra .L1325
	.size	create_chain, .-create_chain
	.section	.text.dir_sdi,"ax",@progbits
	.align	2
	.type	dir_sdi, @function
dir_sdi:
	lea (-28,%sp),%sp
	movem.l #7228,(%sp)
	move.l 32(%sp),%a2
	move.l 36(%sp),%d2
	cmp.l #2097152,%d2
	jcs .L1374
.L1376:
	moveq #2,%d4
.L1373:
	move.l %d4,%d0
	movem.l (%sp),#7228
	lea (28,%sp),%sp
	rts
.L1374:
	moveq #31,%d4
	and.l %d2,%d4
	tst.l %d4
	jne .L1376
	move.l (%a2),%a3
	move.l 8(%a2),%d3
	move.l %d2,16(%a2)
	tst.l %d3
	jne .L1377
	clr.l %d0
	move.b (%a3),%d0
	moveq #2,%d1
	cmp.l %d0,%d1
	jcc .L1378
	move.l 44(%a3),%d0
	tst.l %d0
	jne .L1382
.L1378:
	clr.l %d1
	move.l %d2,%d0
	lsr.l #5,%d0
	move.w 8(%a3),%d1
	cmp.l %d0,%d1
	jls .L1376
	move.l 44(%a3),%d0
.L1379:
	move.l %d0,24(%a2)
	move.l %d3,20(%a2)
	tst.l %d0
	jeq .L1376
	move.l %d2,%d1
	moveq #9,%d3
	lsr.l %d3,%d1
	add.l %d0,%d1
	and.l #511,%d2
	move.l %d1,24(%a2)
	lea 52(%a3,%d2.l),%a3
	move.l %a3,28(%a2)
	jra .L1373
.L1382:
	move.l %d0,%d3
.L1377:
	clr.l %d5
	moveq #9,%d0
	lea (get_fat.isra.0),%a4
	move.w 10(%a3),%d5
	lsl.l %d0,%d5
.L1380:
	cmp.l %d2,%d5
	jls .L1381
	move.l %d3,-(%sp)
	move.l %a3,-(%sp)
	jsr clst2sect
	addq.l #8,%sp
	jra .L1379
.L1381:
	move.l %d3,-(%sp)
	move.l (%a2),-(%sp)
	jsr (%a4)
	addq.l #8,%sp
	moveq #-1,%d1
	move.l %d0,%d3
	cmp.l %d0,%d1
	jeq .L1383
	moveq #1,%d0
	cmp.l %d3,%d0
	jcc .L1376
	cmp.l 24(%a3),%d3
	jcc .L1376
	sub.l %d5,%d2
	jra .L1380
.L1383:
	moveq #1,%d4
	jra .L1373
	.size	dir_sdi, .-dir_sdi
	.section	.text.remove_chain.constprop.0,"ax",@progbits
	.align	2
	.type	remove_chain.constprop.0, @function
remove_chain.constprop.0:
	lea (-24,%sp),%sp
	moveq #1,%d0
	movem.l #15372,(%sp)
	move.l 28(%sp),%a3
	move.l 32(%sp),%d2
	move.l (%a3),%a2
	cmp.l %d2,%d0
	jcc .L1388
	cmp.l 24(%a2),%d2
	jcc .L1388
	lea (get_fat.isra.0),%a4
	lea put_fat,%a5
.L1392:
	move.l %d2,-(%sp)
	move.l (%a3),-(%sp)
	move.l %d2,%d3
	jsr (%a4)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1389
.L1393:
	clr.l %d0
.L1387:
	movem.l (%sp),#15372
	lea (24,%sp),%sp
	rts
.L1389:
	moveq #1,%d0
	cmp.l %d2,%d0
	jeq .L1388
	moveq #-1,%d0
	cmp.l %d2,%d0
	jeq .L1394
	clr.l -(%sp)
	move.l %d3,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	lea (12,%sp),%sp
	tst.l %d0
	jne .L1387
	move.l 24(%a2),%d1
	move.l %d1,%a0
	subq.l #2,%a0
	move.l 20(%a2),%d0
	cmp.l %d0,%a0
	jls .L1391
	addq.l #1,%d0
	moveq #1,%d3
	move.l %d0,20(%a2)
	move.b 5(%a2),%d0
	or.l %d3,%d0
	move.b %d0,5(%a2)
.L1391:
	cmp.l %d2,%d1
	jhi .L1392
	jra .L1393
.L1388:
	moveq #2,%d0
	jra .L1387
.L1394:
	moveq #1,%d0
	jra .L1387
	.size	remove_chain.constprop.0, .-remove_chain.constprop.0
	.section	.text.sync_fs,"ax",@progbits
	.align	2
	.type	sync_fs, @function
sync_fs:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%a2
	move.l %a2,-(%sp)
	jsr sync_window
	addq.l #4,%sp
	tst.l %d0
	jeq .L1400
.L1405:
	moveq #1,%d0
.L1399:
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
.L1400:
	clr.l %d0
	move.b 5(%a2),%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L1403
	clr.b %d0
	move.b %d0,5(%a2)
	clr.l %d0
	move.b (%a2),%d0
	subq.l #3,%d0
	tst.l %d0
	jne .L1403
	pea 512.w
	move.l %a2,%d2
	add.l #52,%d2
	clr.l -(%sp)
	move.l %d2,-(%sp)
	jsr memset
	move.l #1920090465,%d1
	move.l #1381130561,%d0
	move.l %d1,536(%a2)
	move.w 20(%a2),%d1
	move.l %d0,52(%a2)
	clr.l %d0
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	move.l 20(%a2),%d1
	move.b %d1,540(%a2)
	lsr.l #8,%d1
	move.b %d1,541(%a2)
	move.w 16(%a2),%d1
	move.w %d0,542(%a2)
	clr.l %d0
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	move.l 16(%a2),%d1
	move.w %d0,546(%a2)
	move.l #21930,%d0
	move.l %d0,560(%a2)
	move.l 36(%a2),%d0
	addq.l #1,%d0
	move.b %d1,544(%a2)
	lsr.l #8,%d1
	move.b %d1,545(%a2)
	move.l %d0,32(%a2)
	pea 1.w
	move.l %d0,-(%sp)
	clr.l %d0
	move.l %d2,-(%sp)
	move.b 1(%a2),%d0
	move.l %d0,-(%sp)
	jsr disk_write
	lea (28,%sp),%sp
.L1403:
	tst.b 1(%a2)
	jne .L1405
	moveq #1,%d1
	move.b dstat,%d0
	and.l %d1,%d0
	jra .L1399
	.size	sync_fs, .-sync_fs
	.section	.text.f_close,"ax",@progbits
	.align	2
	.type	f_close, @function
f_close:
	lea (-28,%sp),%sp
	movem.l #31748,(%sp)
	move.l 32(%sp),%a2
	pea 24(%sp)
	lea validate,%a6
	lea unlock_volume,%a5
	move.l %a2,-(%sp)
	jsr (%a6)
	move.l 32(%sp),%a4
	move.l %d0,%d2
	addq.l #8,%sp
	tst.l %d0
	jne .L1407
	move.b 16(%a2),%d0
	btst #6,%d0
	jeq .L1407
	tst.b %d0
	jge .L1408
	pea 1.w
	clr.l %d0
	move.l 28(%a2),-(%sp)
	pea 44(%a2)
	move.b 1(%a4),%d0
	move.l %d0,-(%sp)
	jsr disk_write
	lea (16,%sp),%sp
	tst.l %d0
	jeq .L1409
	pea 1.w
	moveq #1,%d2
	move.l %a4,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
.L1406:
	move.l %d2,%d0
	movem.l (%sp),#31748
	lea (28,%sp),%sp
	rts
.L1409:
	moveq #127,%d1
	move.b 16(%a2),%d0
	and.l %d1,%d0
	move.b %d0,16(%a2)
.L1408:
	move.l 32(%a2),-(%sp)
	move.l %a4,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1407
	move.l 36(%a2),%a3
	moveq #32,%d1
	move.b 11(%a3),%d0
	or.l %d1,%d0
	move.b %d0,11(%a3)
	move.l 8(%a2),-(%sp)
	move.l %a3,-(%sp)
	move.l (%a2),-(%sp)
	jsr st_clust
	move.w 12(%a2),%d1
	clr.l %d0
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	move.l 12(%a2),%d1
	move.b %d1,28(%a3)
	move.w %d0,30(%a3)
	lsr.l #8,%d1
	move.l #8540,%d0
	move.b %d1,29(%a3)
	move.l %d0,22(%a3)
	clr.w %d1
	moveq #1,%d0
	move.w %d1,18(%a3)
	move.b %d0,4(%a4)
	move.l %a4,-(%sp)
	jsr sync_fs
	lea (16,%sp),%sp
	moveq #-65,%d1
	move.l %d0,%d2
	move.b 16(%a2),%d0
	and.l %d1,%d0
	move.b %d0,16(%a2)
.L1407:
	move.l %d2,-(%sp)
	move.l %a4,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	tst.l %d2
	jne .L1406
	pea 24(%sp)
	move.l %a2,-(%sp)
	jsr (%a6)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1406
	clr.l (%a2)
	clr.l -(%sp)
	move.l 28(%sp),-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	jra .L1406
	.size	f_close, .-f_close
	.section	.text.dma_copy_ex,"ax",@progbits
	.align	2
	.type	dma_copy_ex, @function
dma_copy_ex:
	lea (-20,%sp),%sp
	movem.l #124,(%sp)
	move.l 24(%sp),%d3
	move.l 28(%sp),%d0
	move.l 32(%sp),%d4
	tst.l dmac_on
	jeq .L1416
	move.l %d0,%d1
	moveq #3,%d2
	or.l %d4,%d1
	or.l %d3,%d1
	and.l %d2,%d1
	tst.l %d1
	jne .L1416
	move.l %d3,%d1
	add.l %d4,%d1
	cmp.l #8388607,%d3
	jhi .L1417
	cmp.l #8388608,%d1
	jhi .L1416
.L1418:
	move.l %d0,%d1
	add.l %d4,%d1
	cmp.l #8388607,%d0
	jhi .L1419
	cmp.l #8388608,%d1
	jhi .L1416
.L1420:
	move.l (q_w.lto_priv.0),%d1
	move.l (q_r.lto_priv.0),%a0
	sub.l %a0,%d1
	lsr.l #4,%d1
	jne .L1416
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d5
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l t_issued,%d2
	addq.l #1,%d2
	move.l %d2,t_issued
	tst.l %d2
	jne .L1423
	moveq #1,%d1
	moveq #1,%d2
	move.l %d1,t_issued
.L1423:
	move.l (q_w.lto_priv.0),%d1
	moveq #15,%d6
	lea q,%a0
	and.l %d6,%d1
	moveq #20,%d6
	muls.l %d6,%d1
	move.l %d3,(%a0,%d1.l)
	add.l %d1,%a0
	moveq #1,%d1
	move.l %d0,4(%a0)
	move.l 36(%sp),%d0
	eor.l %d1,%d0
	move.l %d4,8(%a0)
	move.l %d0,16(%a0)
	move.l (q_w.lto_priv.0),%d0
	addq.l #1,%d0
	move.l %d0,(q_w.lto_priv.0)
	move.l (running.lto_priv.0),%d0
	move.l %d2,12(%a0)
	tst.l %d0
	jne .L1424
	jsr dmac_kick
.L1424:
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d5,%sr
| 0 "" 2
#NO_APP
	addq.l #1,dma_copy_jobs
	jra .L1415
.L1417:
	cmp.l #-1610547201,%d3
	jls .L1416
	cmp.l #-1610481664,%d1
	jls .L1418
.L1416:
	move.l %d4,-(%sp)
	clr.l %d2
	move.l %d0,-(%sp)
	move.l %d3,-(%sp)
	jsr memcpy
	lea (12,%sp),%sp
	addq.l #1,dma_copy_cpu
.L1415:
	move.l %d2,%d0
	movem.l (%sp),#124
	lea (20,%sp),%sp
	rts
.L1419:
	cmp.l #-1610547201,%d0
	jls .L1416
	cmp.l #-1610481664,%d1
	jhi .L1416
	jra .L1420
	.size	dma_copy_ex, .-dma_copy_ex
	.section	.text.f_write,"ax",@progbits
	.align	2
	.type	f_write, @function
f_write:
	link.w %fp,#-48
	movem.l #15612,(%sp)
	move.l 20(%fp),%a5
	clr.l (%a5)
	pea -4(%fp)
	move.l 8(%fp),%a2
	move.l 12(%fp),%a4
	move.l %a2,-(%sp)
	move.l 16(%fp),%d4
	jsr validate
	move.l -4(%fp),%a3
	move.l %d0,%d3
	addq.l #8,%sp
	tst.l %d0
	jne .L1426
	clr.l %d3
	move.b 17(%a2),%d3
	tst.l %d3
	jeq .L1427
.L1426:
	move.l %d3,-(%sp)
.L1470:
	move.l %a3,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	jra .L1425
.L1427:
	move.b 16(%a2),%d0
	btst #1,%d0
	jne .L1429
	pea 7.w
	moveq #7,%d3
	move.l %a3,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
.L1425:
	move.l %d3,%d0
	movem.l -48(%fp),#15612
	unlk %fp
	rts
.L1429:
	move.l 20(%a2),%d0
	move.l %d0,%d1
	add.l %d4,%d1
	cmp.l %d0,%d1
	jcc .L1430
	move.l %d0,%d4
	not.l %d4
.L1430:
	lea (44,%a2),%a0
	move.l #disk_write,%d5
	move.l %a0,-8(%fp)
.L1431:
	tst.l %d4
	jeq .L1442
	move.l 20(%a2),%d1
	move.l %d1,%d0
	and.l #511,%d0
	tst.l %d0
	jne .L1432
	moveq #9,%d2
	move.l %d1,%d0
	lsr.l %d2,%d0
	clr.l %d2
	move.w 10(%a3),%d2
	subq.l #1,%d2
	and.l %d0,%d2
	tst.l %d2
	jne .L1434
	tst.l %d1
	jne .L1435
	move.l 8(%a2),%d0
	tst.l %d0
	jne .L1436
	clr.l -(%sp)
.L1466:
	move.l %a2,-(%sp)
	jsr create_chain
	addq.l #8,%sp
	jra .L1437
.L1435:
	move.l 40(%a2),%a1
	tst.l %a1
	jeq .L1438
	move.l (%a2),%a0
	clr.l %d1
	addq.l #4,%a1
	move.w 10(%a0),%d1
	divu.l %d1,%d0
.L1441:
	move.l (%a1),%d1
	tst.l %d1
	jne .L1439
.L1442:
	moveq #64,%d1
	move.b 16(%a2),%d0
	or.l %d1,%d0
	move.b %d0,16(%a2)
	clr.l -(%sp)
	jra .L1470
.L1439:
	cmp.l %d1,%d0
	jcs .L1440
	sub.l %d1,%d0
	addq.l #8,%a1
	jra .L1441
.L1440:
	add.l 4(%a1),%d0
.L1437:
	tst.l %d0
	jeq .L1442
.L1436:
	moveq #1,%d1
	cmp.l %d0,%d1
	jne .L1443
.L1467:
	moveq #2,%d3
	moveq #2,%d2
	move.b %d2,17(%a2)
	pea 2.w
	move.l %a3,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	jra .L1425
.L1438:
	move.l 24(%a2),-(%sp)
	jra .L1466
.L1443:
	moveq #-1,%d1
	cmp.l %d0,%d1
	jne .L1445
.L1471:
	moveq #1,%d2
	move.b %d2,17(%a2)
	jra .L1468
.L1445:
	move.l %d0,24(%a2)
	tst.l 8(%a2)
	jne .L1434
	move.l %d0,8(%a2)
.L1434:
	tst.b 16(%a2)
	jge .L1448
	pea 1.w
	clr.l %d0
	move.l %d5,%a0
	move.l 28(%a2),-(%sp)
	move.l -8(%fp),-(%sp)
	move.b 1(%a3),%d0
	move.l %d0,-(%sp)
	jsr (%a0)
	lea (16,%sp),%sp
	tst.l %d0
	jeq .L1449
.L1469:
	moveq #1,%d0
	move.b %d0,17(%a2)
.L1468:
	pea 1.w
	moveq #1,%d3
	move.l %a3,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	jra .L1425
.L1449:
	moveq #127,%d1
	move.b 16(%a2),%d0
	and.l %d1,%d0
	move.b %d0,16(%a2)
.L1448:
	move.l 24(%a2),-(%sp)
	move.l %a3,-(%sp)
	jsr clst2sect
	addq.l #8,%sp
	tst.l %d0
	jeq .L1467
	move.l %d2,%d6
	add.l %d0,%d6
	cmp.l #511,%d4
	jls .L1451
	moveq #9,%d0
	move.l %d4,%d7
	lsr.l %d0,%d7
	clr.l %d0
	move.l %d2,%a1
	add.l %d7,%a1
	move.w 10(%a3),%d0
	cmp.l %a1,%d0
	jcc .L1452
	move.l %d0,%d7
	sub.l %d2,%d7
.L1452:
	move.l %d7,-(%sp)
	clr.l %d0
	move.l %d5,%a0
	move.l %d6,-(%sp)
	move.l %a4,-(%sp)
	move.b 1(%a3),%d0
	move.l %d0,-(%sp)
	jsr (%a0)
	lea (16,%sp),%sp
	tst.l %d0
	jne .L1469
	move.l 28(%a2),%d0
	sub.l %d6,%d0
	cmp.l %d0,%d7
	jls .L1454
	moveq #9,%d1
	pea 512.w
	moveq #127,%d2
	lsl.l %d1,%d0
	pea (%a4,%d0.l)
	pea 44(%a2)
	jsr memcpy
	lea (12,%sp),%sp
	move.b 16(%a2),%d0
	and.l %d2,%d0
	move.b %d0,16(%a2)
.L1454:
	move.l %d7,%d2
	moveq #9,%d0
	lsl.l %d0,%d2
.L1455:
	add.l %d2,(%a5)
	sub.l %d2,%d4
	add.l %d2,%a4
	add.l 20(%a2),%d2
	move.l 12(%a2),%d0
	move.l %d2,20(%a2)
	cmp.l %d0,%d2
	jls .L1458
	move.l %d2,%d0
.L1458:
	move.l %d0,12(%a2)
	jra .L1431
.L1451:
	cmp.l 28(%a2),%d6
	jeq .L1456
	move.l 20(%a2),%d1
	cmp.l 12(%a2),%d1
	jcc .L1456
	move.l %d6,-(%sp)
	pea 44(%a2)
	clr.l %d0
	move.b 1(%a3),%d0
	move.l %d0,-(%sp)
	jsr (disk_read.constprop.0)
	lea (12,%sp),%sp
	tst.l %d0
	jne .L1471
.L1456:
	move.l %d6,28(%a2)
.L1432:
	move.l 20(%a2),%d0
	move.l #512,%d2
	and.l #511,%d0
	sub.l %d0,%d2
	cmp.l %d2,%d4
	jcc .L1457
	move.l %d4,%d2
.L1457:
	move.l %d2,-(%sp)
	move.l -8(%fp),%a0
	move.l %a4,-(%sp)
	pea (%a0,%d0.l)
	jsr memcpy
	lea (12,%sp),%sp
	moveq #-128,%d1
	move.b 16(%a2),%d0
	or.l %d1,%d0
	move.b %d0,16(%a2)
	jra .L1455
	.size	f_write, .-f_write
	.section	.text.fput,"ax",@progbits
	.align	2
	.type	fput, @function
fput:
	link.w %fp,#-108
	move.l %d2,-(%sp)
	pea 16(%fp)
	move.l %fp,%d2
	add.l #-104,%d2
	move.l 12(%fp),-(%sp)
	pea 104.w
	move.l %d2,-(%sp)
	jsr vsnprintf
	pea -108(%fp)
	moveq #103,%d1
	cmp.l %d0,%d1
	jge .L1473
	moveq #103,%d0
.L1473:
	move.l %d0,-(%sp)
	move.l %d2,-(%sp)
	move.l 8(%fp),-(%sp)
	jsr f_write
	move.l -112(%fp),%d2
	lea (32,%sp),%sp
	unlk %fp
	rts
	.size	fput, .-fput
	.section	.text.memmove,"ax",@progbits
	.align	2
	.globl	memmove
	.type	memmove, @function
memmove:
	move.l %a3,-(%sp)
	move.l %a2,-(%sp)
	move.l 12(%sp),%a0
	move.l 16(%sp),%a1
	move.l 20(%sp),%d1
	cmp.l %a0,%a1
	jcc .L1475
	lea (%a1,%d1.l),%a2
	cmp.l %a2,%a0
	jcs .L1476
.L1475:
	move.l %d1,20(%sp)
	move.l %a1,16(%sp)
	move.l %a0,12(%sp)
	move.l (%sp)+,%a2
	move.l (%sp)+,%a3
	jra memcpy
.L1476:
	lea (%a0,%d1.l),%a1
	clr.l %d0
	not.l %d1
.L1477:
	subq.l #1,%d0
	cmp.l %d0,%d1
	jne .L1478
	move.l (%sp)+,%a2
	move.l %a0,%d0
	move.l (%sp)+,%a3
	rts
.L1478:
	lea (%a2,%d0.l),%a3
	move.b (%a3),(%a1,%d0.l)
	jra .L1477
	.size	memmove, .-memmove
	.section	.text.memcmp,"ax",@progbits
	.align	2
	.globl	memcmp
	.type	memcmp, @function
memcmp:
	lea (-12,%sp),%sp
	move.l 16(%sp),%a0
	move.l %a0,%d1
	move.l 20(%sp),%a1
	move.l %a1,%d0
	movem.l #28,(%sp)
	move.l %a0,%d3
	moveq #3,%d4
	or.l %d0,%d3
	move.l 24(%sp),%d2
	and.l %d4,%d3
	tst.l %d3
	jeq .L1480
.L1481:
	clr.l %d1
.L1483:
	cmp.l %d2,%d1
	jne .L1485
	clr.l %d0
	jra .L1479
.L1482:
	subq.l #4,%d2
.L1480:
	move.l %d0,%a1
	move.l %d1,%a0
	moveq #3,%d3
	cmp.l %d2,%d3
	jcc .L1481
	move.l (%a1),%d4
	addq.l #4,%d1
	addq.l #4,%d0
	cmp.l (%a0),%d4
	jeq .L1482
	jra .L1481
.L1485:
	clr.l %d3
	move.b (%a0,%d1.l),%d0
	addq.l #1,%d1
	move.b -1(%a1,%d1.l),%d3
	and.l #255,%d0
	cmp.l %d0,%d3
	jeq .L1483
	sub.l %d3,%d0
.L1479:
	movem.l (%sp),#28
	lea (12,%sp),%sp
	rts
	.size	memcmp, .-memcmp
	.section	.rodata.check_fs.str1.1,"aMS",@progbits,1
.LC44:
	.string	"FAT32   "
	.section	.text.check_fs,"ax",@progbits
	.align	2
	.type	check_fs, @function
check_fs:
	lea (-12,%sp),%sp
	moveq #-1,%d1
	movem.l #1036,(%sp)
	move.l 16(%sp),%a2
	clr.b %d0
	move.l %d1,32(%a2)
	move.b %d0,4(%a2)
	move.l 20(%sp),-(%sp)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1495
	clr.l %d1
	clr.l %d3
	move.b 52(%a2),%d0
	move.w 562(%a2),%d3
	move.b %d0,%d1
	cmp.l #235,%d1
	jeq .L1491
	add.l #24,%d0
	and.l #255,%d0
	lsr.l #1,%d0
	jne .L1492
.L1491:
	cmp.l #21930,%d3
	jne .L1493
	pea 8.w
	pea .LC44
	pea 134(%a2)
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L1489
.L1493:
	clr.l %d0
	move.w 63(%a2),%d0
	subq.l #2,%d0
	tst.l %d0
	jne .L1492
	move.b 65(%a2),%d0
	jeq .L1492
	and.l #255,%d0
	move.l %d0,%d1
	subq.l #1,%d1
	and.l %d1,%d0
	tst.l %d0
	jne .L1492
	tst.w 66(%a2)
	jeq .L1492
	clr.l %d0
	move.b 68(%a2),%d0
	subq.l #1,%d0
	lsr.l #1,%d0
	jne .L1492
	tst.w 69(%a2)
	jeq .L1492
	clr.l %d0
	move.w 71(%a2),%d1
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	and.l #65535,%d0
	cmp.l #128,%d0
	jcc .L1494
	pea 84(%a2)
	jsr ld_32
	addq.l #4,%sp
	swap %d0
	tst.w %d0
	jls .L1492
.L1494:
	tst.w 74(%a2)
	jne .L1489
.L1492:
	cmp.l #21930,%d3
	jne .L1496
	moveq #2,%d2
.L1489:
	move.l %d2,%d0
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
.L1495:
	moveq #4,%d2
	jra .L1489
.L1496:
	moveq #3,%d2
	jra .L1489
	.size	check_fs, .-check_fs
	.section	.text.strlen,"ax",@progbits
	.align	2
	.globl	strlen
	.type	strlen, @function
strlen:
	move.l 4(%sp),%d0
	move.l %d0,%d1
.L1507:
	move.l %d1,%a0
	addq.l #1,%d1
	tst.b (%a0)
	jne .L1507
	sub.l %d0,%a0
	move.l %a0,%d0
	rts
	.size	strlen, .-strlen
	.section	.text.lcd_flush,"ax",@progbits
	.align	2
	.globl	lcd_flush
	.type	lcd_flush, @function
lcd_flush:
	lea (-44,%sp),%sp
	movem.l #31996,(%sp)
	tst.l async_on
	jne .L1510
	movem.l (%sp),#31996
	lea (44,%sp),%sp
	jra lcd_raw_flush
.L1510:
	moveq #63,%d0
	and.l st_flushes,%d0
	tst.l %d0
	jne .L1511
	clr.l shadow_ok
.L1511:
	sub.l %a3,%a3
	sub.l %a2,%a2
	move.w #1,%a4
.L1517:
	moveq #3,%d1
	move.l %a2,%d0
	and.l %d1,%d0
	move.l %a2,%d1
	lsl.l #5,%d1
	lsl.l #5,%d0
	and.l #8388480,%d1
	move.l %d0,%a0
	add.l %d1,%a0
	move.l %a0,%a5
	add.l #lcd_fb,%a5
	add.l #shadow,%a0
	tst.l shadow_ok
	jne .L1512
.L1516:
#APP
| 44 "../drum_machine/kernel/src/lcd.c" 1
	move.w %sr,%d2
| 0 "" 2
#NO_APP
	move.l %d2,%a1
	btst #10,%d2
	jeq .L1527
.L1513:
#APP
| 116 "../drum_machine/kernel/src/lcd.c" 1
	movem.l (%a5),%d0-%d7
	movem.l %d0-%d7,(%a0)
| 0 "" 2
#NO_APP
	move.l %a4,%d0
	move.l %a2,%d2
	move.l dirty,%d1
	lsl.l %d2,%d0
	or.l %d1,%d0
	move.l %d0,dirty
	move.l %a1,%d0
#APP
| 51 "../drum_machine/kernel/src/lcd.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	addq.l #1,%a3
	jra .L1515
.L1512:
#APP
| 89 "../drum_machine/kernel/src/lcd.c" 1
	movem.l (%a5),%d0-%d3
	movem.l (%a0),%d4-%d7
	eor.l %d4,%d0
	eor.l %d5,%d1
	eor.l %d6,%d2
	eor.l %d7,%d3
	or.l %d1,%d0
	or.l %d3,%d2
	or.l %d2,%d0
	movem.l 16(%a5),%d1-%d4
	movem.l 16(%a0),%d5-%d7/%a1
	eor.l %d5,%d1
	eor.l %d6,%d2
	eor.l %d7,%d3
	move.l %a1,%d5
	eor.l %d5,%d4
	or.l %d1,%d0
	or.l %d2,%d0
	or.l %d3,%d0
	or.l %d4,%d0
	move.l %d0,%a6
| 0 "" 2
#NO_APP
	tst.l %a6
	jne .L1516
.L1515:
	addq.l #1,%a2
	moveq #32,%d1
	cmp.l %a2,%d1
	jne .L1517
	moveq #1,%d2
	move.l %d2,shadow_ok
	tst.l %a3
	jeq .L1518
	jsr (ipl_raise.constprop.0)
	move.l %d0,%d2
	move.b eng_busy,%d0
	jne .L1519
	move.b eng_hold,%d0
	jne .L1519
	jsr start_next
	move.b %d0,eng_busy
.L1519:
#APP
| 51 "../drum_machine/kernel/src/qspi.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
.L1518:
	addq.l #1,st_flushes
	movem.l (%sp),#31996
	lea (44,%sp),%sp
	rts
.L1527:
	move.l %d2,%d0
	and.l #-1793,%d0
	bset #10,%d0
#APP
| 48 "../drum_machine/kernel/src/lcd.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	jra .L1513
	.size	lcd_flush, .-lcd_flush
	.section	.text.gfx_clear,"ax",@progbits
	.align	2
	.globl	gfx_clear
	.type	gfx_clear, @function
gfx_clear:
	pea 1024.w
	clr.l -(%sp)
	pea lcd_fb
	jsr memset
	lea (12,%sp),%sp
	rts
	.size	gfx_clear, .-gfx_clear
	.section	.text.hw_power_off,"ax",@progbits
	.align	2
	.type	hw_power_off, @function
hw_power_off:
	lea (-24,%sp),%sp
	movem.l #3100,(%sp)
	jsr irq_disable
	move.l %sp,%d3
	lea CODEC_DOWN,%a2
	move.l #-2147483644,%a0
	clr.l %d2
	add.l #20,%d3
	lea qspi_xfer,%a3
	move.l (%a0),%d0
	bset #7,%d0
	move.l %d0,(%a0)
.L1535:
	clr.l %d0
	move.b (%a2),%d0
	move.w %d0,20(%sp)
	move.b 1(%a2),%d0
	move.w %d0,22(%sp)
	moveq #8,%d0
	cmp.l %d2,%d0
	jne .L1530
	move.w #760,%a0
	move.w 1073742220,%d0
	and.l #65535,%d0
.L1531:
	move.l #20000,%d1
	jra .L1533
.L1532:
	subq.l #1,%d1
	tst.l %d1
	jeq .L1534
.L1533:
	move.l %d0,%a1
	clr.l %d0
	move.w 1073742220,%d4
	move.w %d4,%d0
	cmp.l %d0,%a1
	jls .L1532
.L1534:
	subq.l #1,%a0
	tst.l %a0
	jne .L1531
.L1530:
	pea 2.w
	addq.l #1,%d2
	addq.l #2,%a2
	move.l %d3,-(%sp)
	pea 3.w
	jsr (%a3)
	lea (12,%sp),%sp
	moveq #11,%d0
	cmp.l %d2,%d0
	jne .L1535
	jsr gfx_clear
	jsr lcd_raw_flush
	pea 3.w
	pea (off.0)
	jsr (cmd.lto_priv.0)
	addq.l #8,%sp
	move.l #-2147483468,%a0
	move.l (%a0),%d0
	bset #17,%d0
	move.l %d0,(%a0)
.L1536:
#APP
| 196 "../drum_machine/kernel/src/cpu.c" 1
	nop
| 0 "" 2
#NO_APP
	jra .L1536
	.size	hw_power_off, .-hw_power_off
	.section	.text.wait_power_off,"ax",@progbits
	.align	2
	.type	wait_power_off, @function
wait_power_off:
	lea (-12,%sp),%sp
	movem.l #1036,(%sp)
	clr.l %d2
	clr.l %d3
	lea delay_loops,%a2
.L1542:
	move.l -2147483472,%d0
	btst #13,%d0
	jeq .L1543
	tst.l %d3
	jeq .L1541
	addq.l #1,%d2
	moveq #100,%d0
	cmp.l %d2,%d0
	jge .L1541
	jsr hw_power_off
.L1543:
	clr.l %d2
	moveq #1,%d3
.L1541:
	pea 10000.w
	jsr (%a2)
	addq.l #4,%sp
	jra .L1542
	.size	wait_power_off, .-wait_power_off
	.section	.text.gfx_text,"ax",@progbits
	.align	2
	.globl	gfx_text
	.type	gfx_text, @function
gfx_text:
	lea (-56,%sp),%sp
	movem.l #31996,(%sp)
	move.l 64(%sp),%d5
	moveq #7,%d7
	move.l %d5,%d1
	and.l %d5,%d7
	and.l #-2147483641,%d1
	tst.l %d5
	jge .L1548
	subq.l #1,%d1
	moveq #-8,%d0
	or.l %d0,%d1
	addq.l #1,%d1
.L1548:
	moveq #7,%d2
	move.l %d5,%d6
	and.l %d2,%d1
	sub.l %d1,%d6
	jpl .L1549
	addq.l #7,%d6
.L1549:
	asr.l #3,%d6
	move.l %d6,%a6
	tst.l %d5
	jlt .L1551
	move.l %d7,%d1
.L1551:
	move.l #255,%d4
	lsl.l %d1,%d4
	move.l 68(%sp),%a1
	move.l %d4,%d6
	not.l %d6
	move.l %d6,%a2
	and.l #65535,%d4
	move.l 60(%sp),%d0
	lsr.l #8,%d4
	not.l %d4
	move.l %d4,44(%sp)
.L1552:
	move.b (%a1)+,%d2
	jeq .L1547
	cmp.l #128,%d0
	jlt .L1567
.L1547:
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L1567:
	move.l %d2,%a0
	subq.l #1,%a0
	moveq #1,%d6
	move.w %a0,%d4
	move.b %d2,%d3
	and.l #255,%d4
	cmp.l %d4,%d6
	jcs .L1553
	extb.l %d2
	move.l %d2,%d3
	subq.l #1,%d3
	and.l #65535,%d3
	move.l %d3,%d2
	lsl.l #2,%d2
	move.l %d2,%a0
	add.l %d3,%a0
	add.l #extra5x7,%a0
.L1554:
	move.l %d5,%d3
	asr.l #3,%d3
	move.b (%a0),%d6
	move.l (%a0),%a5
	move.l 1(%a0),%a4
	move.w %d6,%a3
	move.b 4(%a0),%d2
	tst.l %d7
	jne .L1556
	moveq #63,%d4
	cmp.l %d5,%d4
	jcs .L1556
	moveq #122,%d6
	cmp.l %d0,%d6
	jcs .L1556
	clr.l %d2
	move.w %d3,%d2
	lsl.l #7,%d3
	clr.b %d4
	lsl.l #7,%d2
	move.l %d3,%a5
	add.l #lcd_fb,%a5
	move.l %d2,%a0
	add.l %d0,%a0
	add.l #lcd_fb,%a0
	move.w %a3,%d2
	move.b %d2,(%a5,%d0.l)
	move.b %d4,5(%a0)
	move.l %a4,1(%a0)
.L1557:
	addq.l #6,%d0
	jra .L1552
.L1553:
	move.l %d3,%d2
	add.l #-32,%d2
	moveq #94,%d4
	and.l #255,%d2
	cmp.l %d2,%d4
	jcc .L1555
	moveq #63,%d3
.L1555:
	and.l #255,%d3
	add.l #-32,%d3
	and.l #65535,%d3
	move.l %d3,%d2
	lsl.l #2,%d2
	move.l %d2,%a0
	add.l %d3,%a0
	add.l #font5x7,%a0
	jra .L1554
.L1556:
	move.l %a5,50(%sp)
	clr.b %d6
	move.b %d2,54(%sp)
	move.b %d6,55(%sp)
	tst.l %d5
	jge .L1558
	move.l %a6,%d3
.L1558:
	move.l %d3,%d2
	move.l %d3,%a5
	sub.l %a4,%a4
	addq.l #1,%a5
	lsl.l #7,%d2
	move.l %d2,%a0
	add.l %d0,%a0
	add.l #lcd_fb,%a0
.L1560:
	move.l %d0,%d2
	add.l %a4,%d2
	cmp.l #128,%d2
	jcs .L1559
.L1564:
	addq.l #1,%a4
	addq.l #1,%a0
	moveq #6,%d2
	cmp.l %a4,%d2
	jne .L1560
	jra .L1557
.L1559:
	clr.l %d2
	move.b 50(%a4,%sp.l),%d2
	moveq #7,%d4
	lsl.l %d1,%d2
	cmp.l %d3,%d4
	jcc .L1562
.L1565:
	tst.l %d1
	jeq .L1564
	moveq #7,%d6
	cmp.l %a5,%d6
	jcs .L1564
	move.b 128(%a0),%d4
	and.l #65535,%d2
	move.w %d4,%a3
	lsr.l #8,%d2
	move.l %a3,%d6
	and.l 44(%sp),%d6
	or.l %d6,%d2
	move.b %d2,128(%a0)
	jra .L1564
.L1562:
	move.l %a2,%d6
	move.b (%a0),%d4
	move.w %d4,%a3
	move.l %a3,%d4
	and.l %d4,%d6
	or.l %d2,%d6
	move.b %d6,(%a0)
	jra .L1565
	.size	gfx_text, .-gfx_text
	.section	.text.gfx_printf,"ax",@progbits
	.align	2
	.type	gfx_printf, @function
gfx_printf:
	link.w %fp,#-24
	move.l %d2,-(%sp)
	pea 20(%fp)
	move.l %fp,%d2
	add.l #-22,%d2
	move.l 16(%fp),-(%sp)
	pea 22.w
	move.l %d2,-(%sp)
	jsr vsnprintf
	move.l 12(%fp),%d0
	move.l %d2,-(%sp)
	lsl.l #3,%d0
	move.l %d0,-(%sp)
	move.w 10(%fp),%d0
	muls.w #6,%d0
	move.l %d0,-(%sp)
	jsr gfx_text
	move.l -28(%fp),%d2
	lea (28,%sp),%sp
	unlk %fp
	rts
	.size	gfx_printf, .-gfx_printf
	.section	.rodata.boot_line.str1.1,"aMS",@progbits,1
.LC45:
	.string	"%-9s %.11s"
	.section	.text.boot_line,"ax",@progbits
	.align	2
	.type	boot_line, @function
boot_line:
	lea (-12,%sp),%sp
	movem.l #28,(%sp)
	move.l 16(%sp),%d2
	move.l 20(%sp),%d3
	move.l 24(%sp),%d4
	move.w %d2,%d0
	clr.l -(%sp)
	pea 128.w
	ext.l %d0
	lsl.l #3,%d0
	move.l %d0,-(%sp)
	clr.l -(%sp)
	jsr (span.constprop.0)
	move.l %d4,-(%sp)
	move.l %d3,-(%sp)
	pea .LC45
	move.l %d2,-(%sp)
	clr.l -(%sp)
	jsr gfx_printf
	movem.l 36(%sp),#28
	lea (48,%sp),%sp
	jra lcd_flush
	.size	boot_line, .-boot_line
	.section	.text.gfx_softkeys,"ax",@progbits
	.align	2
	.type	gfx_softkeys, @function
gfx_softkeys:
	lea (-40,%sp),%sp
	move.l 44(%sp),24(%sp)
	move.l 48(%sp),28(%sp)
	move.l 52(%sp),32(%sp)
	move.l 56(%sp),36(%sp)
	movem.l #31748,(%sp)
	clr.l -(%sp)
	pea 128.w
	lea (span.constprop.0),%a3
	pea 56.w
	sub.l %a2,%a2
	move.l #gfx_text,%d2
	clr.l -(%sp)
	lea (40,%sp),%a5
	jsr (%a3)
	lea (16,%sp),%sp
	lea strlen,%a6
.L1581:
	move.l (%a5)+,%a4
	tst.l %a4
	jeq .L1580
	tst.b (%a4)
	jeq .L1580
	move.l %a4,-(%sp)
	jsr (%a6)
	moveq #6,%d1
	muls.l %d1,%d0
	moveq #31,%d1
	move.l %d2,%a0
	sub.l %d0,%d1
	move.l %d1,%d1
	jpl .L1586
	addq.l #1,%d1
.L1586:
	move.l %a4,(%sp)
	pea 56.w
	asr.l #1,%d1
	pea 1(%a2,%d1.l)
	jsr (%a0)
	pea 2.w
	pea 31.w
	pea 56.w
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (28,%sp),%sp
.L1580:
	lea (32,%a2),%a2
	cmp.l #128,%a2
	jne .L1581
	movem.l (%sp),#31748
	lea (40,%sp),%sp
	rts
	.size	gfx_softkeys, .-gfx_softkeys
	.section	.rodata.reboot_mark.isra.0.str1.1,"aMS",@progbits,1
.LC46:
	.string	"Restarting..."
	.section	.text.reboot_mark.isra.0,"ax",@progbits
	.align	2
	.type	reboot_mark.isra.0, @function
reboot_mark.isra.0:
	jsr gfx_clear
	pea .LC46
	pea 28.w
	pea 18.w
	jsr gfx_text
	lea (12,%sp),%sp
	jra lcd_raw_flush
	.size	reboot_mark.isra.0, .-reboot_mark.isra.0
	.section	.text.hw_reboot_stock,"ax",@progbits
	.align	2
	.type	hw_reboot_stock, @function
hw_reboot_stock:
	move.l %a2,-(%sp)
	moveq #1,%d1
	move.l %d2,-(%sp)
	move.l 12(%sp),%d0
	move.l #1431323732,%d2
	cmp.l %d0,%d1
	jeq .L1589
	subq.l #2,%d0
	move.l #1398031179,%d2
	tst.l %d0
	jne .L1589
	move.l #1280197448,%d2
.L1589:
	jsr irq_disable
	lea (reboot_mark.isra.0),%a2
	jsr (%a2)
	clr.w %d0
	moveq #-1,%d1
	move.l #-2147483644,%a0
	move.w %d0,1073742144
	move.w %d0,1073742208
	moveq #1,%d0
	move.l %d1,1073741892
	moveq #-33,%d1
	clr.l -2147483328
	clr.l -2147483324
	clr.l -2147483320
	clr.l -2147483316
	clr.l -2147483312
	clr.l -2147483308
	clr.l -2147483304
	clr.l -2147483300
	clr.l 1073742600
	move.b %d0,1073742608
	clr.l 1073742664
	move.b %d0,1073742672
	clr.l 1073742728
	move.b %d0,1073742736
	clr.l 1073742792
	move.b %d0,1073742800
	move.l (%a0),%d0
	bset #7,%d0
	move.l %d0,(%a0)
	move.l (%a0),%d0
	and.l %d1,%d0
	move.l #4040,%d1
	move.l %d0,(%a0)
	clr.b %d0
	clr.l -2147483256
	move.b %d0,-2147483489
	move.b %d0,1073741906
	move.b %d0,1073741907
	moveq #-1,%d0
	clr.l -2147483500
	clr.l -2147483420
	clr.l -2147483452
	move.l %d1,-2147483632
	move.l %d1,-2147483628
	move.l %d1,-2147483624
	move.l %d1,-2147483620
	clr.b %d1
	move.l %d0,-2147483496
	move.l %d0,-2147483456
	move.b %d1,1073742292
	moveq #32,%d0
	moveq #48,%d1
	move.b %d0,1073742280
	move.b %d1,1073742280
	moveq #16,%d0
	moveq #10,%d1
	move.b %d0,1073742280
	move.b %d1,1073742280
	move.l #200000,%d0
.L1590:
#APP
| 143 "../drum_machine/kernel/src/cpu.c" 1
	nop
| 0 "" 2
#NO_APP
	subq.l #1,%d0
	tst.l %d0
	jne .L1590
	move.l #305419896,%d0
	move.l %d0,4456448
	move.l %d2,8388592
	not.l %d2
	move.l %d2,8388596
	jsr (%a2)
	move.l #316394609,%d1
	move.l #10000000,%d0
	move.l %d1,-2147483264
.L1591:
	move.l -2147483264,%d1
	tst.l %d1
	jlt .L1592
	subq.l #1,%d0
	tst.l %d0
	jne .L1591
.L1592:
	move.l -2147483264,%d0
	jsr (%a2)
	moveq #-32,%d0
	move.w #10624,%d1
	move.w %d0,1073741952
	move.l #2031649,%d0
	move.w %d1,1073741962
	move.l %d0,1073741956
	jsr (%a2)
	move.w #1028,%d1
	moveq #13,%d0
	move.w %d1,1073742852
	clr.w %d1
	move.w %d0,1073742860
	move.w #260,%d0
	move.w %d1,1073742856
	move.w %d0,1073742848
#APP
| 169 "../drum_machine/kernel/src/cpu.c" 1
	move.l #0x01000000,%d0
	movec %d0,%cacr
	nop
	moveq #0,%d0
	move.l %d0,%macsr
	move.l #0xffe00000,%d0
	movec %d0,%vbr
	move.w #0x2700,%sr
	move.l 0xffe00000,%sp
	move.l 0xffe00004,%a0
	jmp (%a0)
| 0 "" 2
#NO_APP
.L1594:
	jra .L1594
	.size	hw_reboot_stock, .-hw_reboot_stock
	.section	.text.leave_step.isra.0,"ax",@progbits
	.align	2
	.type	leave_step.isra.0, @function
leave_step.isra.0:
	jsr gfx_clear
	pea .LC46
	pea 28.w
	pea 18.w
	jsr gfx_text
	lea (12,%sp),%sp
	jra lcd_flush
	.size	leave_step.isra.0, .-leave_step.isra.0
	.section	.text.gfx_line_inv,"ax",@progbits
	.align	2
	.globl	gfx_line_inv
	.type	gfx_line_inv, @function
gfx_line_inv:
	pea 2.w
	pea 128.w
	move.l 12(%sp),%d0
	lsl.l #3,%d0
	move.l %d0,-(%sp)
	clr.l -(%sp)
	jsr (span.constprop.0)
	lea (16,%sp),%sp
	rts
	.size	gfx_line_inv, .-gfx_line_inv
	.section	.rodata.screen.str1.1,"aMS",@progbits,1
.LC47:
	.string	"POWER: off"
	.section	.text.screen,"ax",@progbits
	.align	2
	.type	screen, @function
screen:
	lea (-16,%sp),%sp
	movem.l #3084,(%sp)
	move.l 20(%sp),%d2
	lea gfx_text,%a2
	move.l 24(%sp),%a3
	move.l 28(%sp),%d3
	jsr gfx_clear
	move.l %d2,-(%sp)
	clr.l %d2
	clr.l -(%sp)
	clr.l -(%sp)
	jsr (%a2)
	clr.l -(%sp)
	jsr gfx_line_inv
	lea (16,%sp),%sp
.L1604:
	move.l (%a3,%d2.l*4),%d0
	addq.l #1,%d2
	move.l %d0,-(%sp)
	move.l %d2,%d0
	lsl.l #3,%d0
	and.l #524280,%d0
	move.l %d0,-(%sp)
	clr.l -(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	cmp.l %d2,%d3
	jne .L1604
	pea .LC47
	pea 56.w
	clr.l -(%sp)
	jsr (%a2)
	movem.l 12(%sp),#3084
	lea (28,%sp),%sp
	jra lcd_raw_flush
	.size	screen, .-screen
	.section	.rodata.panic.str1.1,"aMS",@progbits,1
.LC49:
	.string	" KERNEL PANIC"
	.section	.rodata
.LC48:
	.string	""
	.zero	21
	.string	""
	.zero	21
	.string	""
	.zero	21
	.section	.text.panic,"ax",@progbits
	.align	2
	.type	panic, @function
panic:
	link.w %fp,#-168
	movem.l #7196,(%sp)
	pea 66.w
	move.l %fp,%d3
	pea .LC48
	add.l #-66,%d3
	lea (-22,%fp),%a4
	lea (-130,%fp),%a2
	clr.l %d2
	move.l %d3,-(%sp)
	jsr memcpy
	lea (-44,%fp),%a0
	move.l %d3,-144(%fp)
	move.l %a0,-140(%fp)
	move.l %a4,-136(%fp)
	jsr irq_disable
	pea 12(%fp)
	move.l 8(%fp),-(%sp)
	pea 64.w
	move.l %a2,-(%sp)
	jsr vsnprintf
	move.l %a2,-(%sp)
	jsr strlen
	lea (32,%sp),%sp
	clr.l %d1
.L1610:
	move.l %d3,%a3
	move.l %d2,%a0
	sub.l %a1,%a1
	add.l %d1,%a3
.L1607:
	cmp.l %d0,%a0
	jge .L1608
	moveq #21,%d4
	cmp.l %a1,%d4
	jne .L1609
.L1608:
	moveq #22,%d4
	muls.l %d1,%d4
	addq.l #1,%d1
	add.l #21,%d2
	lea (%fp,%d4.l),%a0
	clr.b %d4
	move.b %d4,-66(%a1,%a0.l)
	moveq #3,%d4
	cmp.l %d1,%d4
	jne .L1610
	pea 3.w
	pea -144(%fp)
	pea .LC49
	jsr screen
	jsr wait_power_off
.L1609:
	lea (%a2,%a0.l),%a4
	addq.l #1,%a1
	move.b (%a4),(%a3,%a0.l)
	addq.l #1,%a0
	jra .L1607
	.size	panic, .-panic
	.section	.rodata.audio_task.str1.1,"aMS",@progbits,1
.LC50:
	.string	"kernel stack"
.LC51:
	.string	"dma0 stall s%02x b%u k%u"
	.section	.text.audio_task,"ax",@progbits
	.align	2
	.type	audio_task, @function
audio_task:
	lea (-56,%sp),%sp
	move.l rt_ticks,%d0
	movem.l #31996,(%sp)
	move.l %d0,52(%sp)
	lea fill,%a2
	clr.l 44(%sp)
.L1613:
	pea 2.w
	pea 56(%sp)
	jsr rt_delay_until
	move.l rt_ticks,%d0
	sub.l 60(%sp),%d0
	addq.l #8,%sp
	moveq #4,%d1
	cmp.l %d0,%d1
	jcc .L1614
	move.l rt_ticks,%d0
	move.l %d0,52(%sp)
.L1614:
	move.l #1381280542,%d2
	cmp.l rt_kstack.l,%d2
	jeq .L1615
	pea .LC50
	jsr panic
.L1615:
	tst.l hw
	jeq .L1616
	move.l in_fn,%d0
	tst.l %d0
	jeq .L1617
	move.l ain_w,%d5
	move.l in_r,%d0
	move.l -2147483496,%d1
	btst #12,%d1
	jeq .L1618
	move.l audio_input_over,%d1
	addq.l #1,%d1
	move.l #4096,%d4
	move.l %d1,audio_input_over
	move.l %d4,-2147483496
.L1618:
	move.l %d5,%d1
	sub.l %d0,%d1
	cmp.l #2040,%d1
	jls .L1619
	move.l audio_input_lost,%d0
	add.l #-1024,%d0
	add.l %d1,%d0
	move.l %d0,audio_input_lost
	move.l %d5,%d0
	add.l #-1024,%d0
.L1619:
	lea ain_ring,%a3
	lea m_sum,%a4
	jra .L1639
.L1640:
	move.l %d5,%d1
	sub.l %d0,%d1
	moveq #64,%d2
	cmp.l %d1,%d2
	jcc .L1620
	moveq #64,%d1
.L1620:
	move.l %d0,%d7
	add.l %d1,%d7
	move.l %d7,%d2
	subq.l #1,%d2
	and.l #2047,%d2
	move.l (%a3,%d2.l*4),%d6
	move.l %d6,%d2
	clr.w %d2
	swap %d2
	move.w %d2,%d3
	jpl .L1621
	move.l %d2,%d3
	neg.l %d3
.L1621:
	and.l #65535,%d3
	cmp.l #8191,%d3
	jls .L1623
	move.w %d6,%d4
	jpl .L1624
	move.l %d6,%d4
	neg.l %d4
.L1624:
	and.l #65535,%d4
	cmp.l #8191,%d4
	jls .L1623
	move.w %d2,%a0
	move.w %d6,%a1
	move.l %a0,%d2
	sub.l %a1,%d2
	jpl .L1627
	neg.l %d2
.L1627:
	move.l %d3,%d6
	asr.l #5,%d6
	cmp.l %d2,%d6
	jlt .L1626
	move.l in_twins,%a0
	addq.l #1,%a0
	move.l %a0,in_twins
.L1626:
	cmp.l #31999,%d3
	jls .L1623
	cmp.l #31999,%d4
	jls .L1623
	move.l in_rails,%a0
	addq.l #1,%a0
	move.l %a0,in_rails
.L1623:
	move.b in_meter,%d2
	jeq .L1628
	lea m_pk,%a1
	move.l %d0,%d6
	clr.b %d2
	clr.b %d4
	move.l (%a1),%a0
	move.b %d2,50(%sp)
	move.b %d4,51(%sp)
	move.l m_pk+4,%a1
	move.l (%a4),%a6
	move.l m_sum+4,%a5
.L1633:
	move.l %d6,%d2
	and.l #2047,%d2
	move.l (%a3,%d2.l*4),%d4
	move.w %d4,%d2
	jpl .L1629
	move.l %d4,%d2
	neg.l %d2
.L1629:
	clr.w %d4
	swap %d4
	move.w %d4,%d3
	jpl .L1630
	move.l %d4,%d3
	neg.l %d3
.L1630:
	and.l #65535,%d3
	cmp.l %d3,%a0
	jcc .L1631
	move.l %d3,%a0
	moveq #1,%d4
	move.b %d4,51(%sp)
.L1631:
	and.l #65535,%d2
	cmp.l %d2,%a1
	jcc .L1632
	move.l %d2,%a1
	moveq #1,%d4
	move.b %d4,50(%sp)
.L1632:
	add.l %d3,%a6
	add.l %d2,%a5
	addq.l #1,%d6
	cmp.l %d7,%d6
	jne .L1633
	move.l %a6,(%a4)
	move.l %a5,m_sum+4
	tst.b 50(%sp)
	jeq .L1634
	move.l %a1,m_pk+4
.L1634:
	tst.b 51(%sp)
	jeq .L1635
	lea m_pk,%a1
	move.l %a0,(%a1)
.L1635:
	add.l %d1,m_n
.L1628:
	lea in_pk,%a1
	move.l %a1,%a5
	sub.l %a0,%a0
.L1636:
	move.l %d0,%d2
	add.l %a0,%d2
	addq.l #1,%a0
	and.l #2047,%d2
	move.l (%a3,%d2.l*4),(%a5)+
	cmp.l %d1,%a0
	jne .L1636
	lea in_lr,%a0
	clr.l %d2
.L1638:
	move.l (%a1)+,%d0
	move.l %d0,%d3
	asr.l #8,%d3
	ext.l %d0
	addq.l #1,%d2
	addq.l #8,%a0
	and.l #-256,%d3
	lsl.l #8,%d0
	move.l %d3,-8(%a0)
	move.l %d0,-4(%a0)
	cmp.l %d1,%d2
	jne .L1638
	move.l in_ctx,-(%sp)
	move.l in_fn,%a0
	move.l %d1,-(%sp)
	pea in_lr
	jsr (%a0)
	lea (12,%sp),%sp
	move.l %d7,%d0
.L1639:
	cmp.l %d5,%d0
	jne .L1640
	move.l %d5,in_r
.L1617:
	moveq #5,%d4
	jra .L1649
.L1641:
	move.l o_head,%d3
	moveq #7,%d0
	moveq #9,%d1
	and.l %d3,%d0
	lsl.l %d1,%d0
	move.l %d0,%a3
	add.l #out_blk,%a3
	move.l ret_gain,%d0
	tst.l %d0
	jne .L1643
	move.l calib,%d0
	subq.l #2,%d0
	tst.l %d0
	jne .L1644
.L1643:
	move.l i_head,%a0
	tst.l r_on
	jeq .L1645
	move.l r_idx,%d0
	move.l %a0,%d1
	subq.l #1,%d1
	sub.l %d0,%d1
	moveq #5,%d2
	cmp.l %d1,%d2
	jcc .L1646
.L1645:
	moveq #1,%d1
	move.l %a0,%d0
	subq.l #2,%d0
	move.l %d1,r_on
	move.l audio_ret_resync,%d1
	addq.l #1,%d1
	move.l %d1,audio_ret_resync
.L1646:
	moveq #7,%d2
	moveq #9,%d1
	and.l %d0,%d2
	addq.l #1,%d0
	lsl.l %d1,%d2
	move.l %d0,r_idx
	add.l #in_blk,%d2
.L1647:
	move.l %d2,-(%sp)
	pea 64.w
	move.l %a3,-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	tst.l %d2
	jeq .L1648
	add.l #256,%d2
.L1648:
	move.l %d2,-(%sp)
	pea 64.w
	pea 256(%a3)
	jsr (%a2)
	addq.l #1,%d3
	lea (12,%sp),%sp
	move.l %d3,o_head
.L1649:
	move.l o_head,%d0
	move.l o_tail,%d1
	sub.l %d1,%d0
	lsr.l #2,%d0
	jne .L1642
	subq.l #1,%d4
	tst.l %d4
	jne .L1641
	move.l audio_overloads,%d0
	pea 1.w
	addq.l #1,%d0
	move.l %d0,audio_overloads
	jsr rt_delay
	move.l rt_ticks,%d0
	move.l %d0,56(%sp)
	addq.l #4,%sp
.L1642:
	move.l -2147483496,%d0
	move.l %d0,%d1
	and.l #-1610612736,%d1
	tst.l %d1
	jeq .L1651
	tst.l %d0
	jge .L1652
	move.l audio_txerr,%d1
	addq.l #1,%d1
	move.l %d1,audio_txerr
.L1652:
	btst #29,%d0
	jeq .L1653
	move.b send_park,%d1
	jne .L1653
	move.l audio_send_unov,%d1
	addq.l #1,%d1
	move.l %d1,audio_send_unov
.L1653:
	and.l #-268435456,%d0
	move.l %d0,-2147483496
.L1651:
	move.l audio_irqs,%d1
	move.l rt_ticks,%d0
	cmp.l wd_irqs.l,%d1
	jeq .L1654
	move.l %d1,wd_irqs
	move.l %d0,wd_t0
	jra .L1613
.L1644:
	clr.l r_on
	clr.l %d2
	jra .L1647
.L1654:
	move.l %d0,%d1
	sub.l wd_t0,%d1
	moveq #19,%d4
	cmp.l %d1,%d4
	jcc .L1613
	move.l %d0,wd_t0
	move.l audio_kicks,%d0
	addq.l #1,%d0
	move.l #1073742604,%a0
	move.l %d0,audio_kicks
	move.l audio_kicks,%a1
	tst.l b24
	jeq .L1656
	move.l (%a0),%d0
	and.l #16777215,%d0
.L1657:
	move.b 1073742608,%d1
	move.l %a1,-(%sp)
	and.l #255,%d1
	move.l %d0,-(%sp)
	move.l %d1,-(%sp)
	pea .LC51
	jsr klog
	jsr dma_out_kick
	lea (16,%sp),%sp
	jra .L1613
.L1656:
	move.w (%a0),%d0
	and.l #65535,%d0
	jra .L1657
.L1616:
	move.l 44(%sp),%d2
	move.l #1000,%d0
	add.l #44100,%d2
	remu.l %d0,%d1:%d2
	divu.l %d0,%d2
	move.l %d1,44(%sp)
.L1659:
	move.l %d2,%d3
	moveq #64,%d4
	cmp.l %d2,%d4
	jcc .L1658
	moveq #64,%d3
.L1658:
	clr.l -(%sp)
	sub.l %d3,%d2
	move.l %d3,-(%sp)
	pea (trash.0)
	jsr (%a2)
	lea (12,%sp),%sp
	tst.l %d2
	jne .L1659
	jra .L1613
	.size	audio_task, .-audio_task
	.section	.rodata.rt_exit.str1.1,"aMS",@progbits,1
.LC52:
	.string	"idle"
.LC53:
	.string	"task returned: %s"
	.section	.text.rt_exit,"ax",@progbits
	.align	2
	.type	rt_exit, @function
rt_exit:
	move.l rt_cur,%a0
	move.l #.LC52,%d0
	tst.l %a0
	jeq .L1693
	move.l 8(%a0),%d0
	move.l #3941,%d1
	muls.l %d1,%d0
	moveq #12,%d1
	lea rt_names,%a0
	lsr.l %d1,%d0
	moveq #15,%d1
	and.l %d1,%d0
	move.l (%a0,%d0.l*4),%d0
.L1693:
	move.l %d0,-(%sp)
	pea .LC53
	jsr panic
	.size	rt_exit, .-rt_exit
	.section	.rodata.pvPortMalloc.str1.1,"aMS",@progbits,1
.LC54:
	.string	"out of memory (heap)"
	.section	.text.pvPortMalloc,"ax",@progbits
	.align	2
	.type	pvPortMalloc, @function
pvPortMalloc:
	lea (-16,%sp),%sp
	move.l rt_lock,%d0
	addq.l #1,%d0
	movem.l #1052,(%sp)
	move.l 20(%sp),%d2
	move.l %d0,rt_lock
	tst.l tail
	jne .L1696
	lea ucHeap,%a0
	lea ucHeap+1048560,%a1
	move.l #ucHeap+1048560,%d0
	move.l #1048564,%d1
	move.l %d0,tail
	move.l #1048560,%d0
	move.l #-2147483648,%d4
	clr.l (%a0,%d0.l)
	move.l %d4,(%a0,%d1.l)
	move.l %a1,ucHeap
	move.l %d0,ucHeap+4
	move.l %a0,head
	move.l %d0,free_b
.L1696:
	move.l %d2,%d0
	subq.l #1,%d0
	cmp.l #1048574,%d0
	jls .L1697
	jsr rt_unlock_all
	tst.l %d2
	jne .L1698
.L1695:
	move.l %d2,%a0
	move.l %d2,%d0
	movem.l (%sp),#1052
	lea (16,%sp),%sp
	rts
.L1697:
	move.l %d2,%d0
	moveq #-16,%d1
	add.l #31,%d0
	lea head,%a1
	and.l %d1,%d0
	move.l (%a1),%a0
	move.l tail,%d1
.L1700:
	cmp.l %d1,%a0
	jeq .L1701
	cmp.l 4(%a0),%d0
	jhi .L1702
	move.l 4(%a0),%d1
	move.l %d1,%d3
	sub.l %d0,%d3
	moveq #31,%d4
	move.l (%a0),%d2
	cmp.l %d3,%d4
	jcc .L1703
	lea (%a0,%d0.l),%a2
	move.l %d0,%d1
	move.l %d2,(%a2)
	move.l %a2,%d2
	move.l %d3,4(%a2)
.L1703:
	move.l free_b,%d0
	sub.l %d1,%d0
	move.l %d2,(%a1)
	move.l %d0,free_b
	cmp.l min_b.l,%d0
	jcc .L1704
	move.l %d0,min_b
.L1704:
	move.l %a0,%d2
	add.l #16,%d2
	bset #31,%d1
	clr.l (%a0)
	move.l %d1,4(%a0)
	jsr rt_unlock_all
	jra .L1695
.L1702:
	move.l %a0,%a1
	move.l (%a0),%a0
	jra .L1700
.L1701:
	jsr rt_unlock_all
.L1698:
	pea .LC54
	jsr panic
	.size	pvPortMalloc, .-pvPortMalloc
	.section	.text.rt_sem_init,"ax",@progbits
	.align	2
	.type	rt_sem_init, @function
rt_sem_init:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%a2
	tst.l %a2
	seq %d2
	neg.l %d2
	tst.l %a2
	jne .L1706
	pea 12.w
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%a2
	tst.l %a0
	jeq .L1707
.L1706:
	pea 12.w
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr memset
	move.b %d2,10(%a2)
	move.b 31(%sp),8(%a2)
	lea (12,%sp),%sp
.L1707:
	move.l (%sp)+,%d2
	move.l %a2,%a0
	move.l %a2,%d0
	move.l (%sp)+,%a2
	rts
	.size	rt_sem_init, .-rt_sem_init
	.section	.rodata.rt_create.str1.1,"aMS",@progbits,1
.LC55:
	.string	"rt: no room for %s (prio %u)"
	.section	.text.rt_create,"ax",@progbits
	.align	2
	.type	rt_create, @function
rt_create:
	lea (-44,%sp),%sp
	movem.l #31996,(%sp)
	move.l 48(%sp),%a2
	move.l 64(%sp),%d2
	move.l 68(%sp),%d4
	move.l 72(%sp),%d5
	tst.l %d2
	jne .L1712
	clr.l %d6
	move.w %d4,%d6
	lsl.l #2,%d6
	tst.l %a2
	jeq .L1729
	sub.l %a0,%a0
.L1713:
	pea (%a0,%d6.l)
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%d2
	tst.l %a0
	jne .L1714
.L1717:
	sub.l %a2,%a2
.L1715:
	move.l %a2,%a0
	move.l %a2,%d0
	movem.l (%sp),#31996
	lea (44,%sp),%sp
	rts
.L1729:
	move.w #120,%a0
	jra .L1713
.L1714:
	tst.l %a2
	jne .L1716
	move.l %a0,%a2
	add.l %d6,%a2
.L1716:
	pea 120.w
	and.l #65535,%d4
	clr.l -(%sp)
	lsl.l #2,%d4
	move.l %a2,-(%sp)
	jsr memset
	moveq #4,%d0
	move.l %d2,%a0
	add.l %d4,%a0
	move.l #rt_exit,%d1
	move.l #1073750016,%d2
	lea (-16,%a0),%a0
	move.b %d0,24(%a2)
	move.l 72(%sp),12(%a0)
	move.l 64(%sp),4(%a0)
	move.l %d1,8(%a0)
	move.l %d2,(%a0)
	move.b %d5,25(%a2)
	move.l %a0,(%a2)
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d4
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	moveq #7,%d1
	sub.l %d5,%d1
	ext.l %d1
	lea (12,%sp),%sp
	sub.l %a1,%a1
	move.w #15,%a0
	clr.l %d0
	move.w #1,%a3
	lea rt_tcb,%a4
	move.w #3941,%a5
	add.l %d1,%d1
	move.l rt_used,%d6
.L1719:
	move.l %a3,%d2
	move.l %d0,%d7
	lsl.l %d0,%d2
	addq.l #1,%d0
	and.l %d6,%d2
	tst.l %d2
	jeq .L1718
	move.l %a5,%d2
	moveq #12,%d3
	lsl.l %d7,%d2
	lsr.l %d3,%d2
	moveq #15,%d3
	and.l %d3,%d2
	move.l (%a4,%d2.l*4),%a6
	clr.l %d2
	move.b 25(%a6),%d2
	cmp.l %d5,%d2
	jcc .L1730
	cmp.l %a0,%d7
	jgt .L1718
	move.l %d7,%a0
	subq.l #1,%a0
.L1718:
	moveq #16,%d2
	cmp.l %d0,%d2
	jne .L1719
	cmp.l %d1,%a1
	jle .L1720
	move.l %a1,%d1
.L1720:
	cmp.l %d1,%a0
	jge .L1721
	move.l %a0,%d1
.L1721:
	move.l %d1,%d0
	moveq #1,%d7
.L1722:
	cmp.l %d0,%a0
	jge .L1724
	move.l %d1,%d0
	subq.l #1,%d0
	moveq #1,%d2
.L1725:
	cmp.l %d0,%a1
	jle .L1727
.L1728:
	move.l %d5,-(%sp)
	move.l 60(%sp),-(%sp)
	pea .LC55
	jsr panic
.L1712:
	tst.l %a2
	jne .L1716
	pea 120.w
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%a2
	tst.l %a0
	jne .L1716
	jra .L1717
.L1730:
	move.l %d0,%a1
	jra .L1718
.L1724:
	move.l %d7,%d2
	lsl.l %d0,%d2
	and.l %d6,%d2
	tst.l %d2
	jeq .L1723
	addq.l #1,%d0
	jra .L1722
.L1727:
	move.l %d2,%d1
	lsl.l %d0,%d1
	and.l %d6,%d1
	tst.l %d1
	jeq .L1726
	subq.l #1,%d0
	jra .L1725
.L1723:
	moveq #-1,%d3
	cmp.l %d0,%d3
	jeq .L1728
.L1726:
	move.l #3941,%d1
	moveq #1,%d2
	moveq #12,%d3
	lea rt_tcb,%a0
	lsl.l %d0,%d1
	lsl.l %d0,%d2
	move.l %d1,%d0
	moveq #15,%d1
	lsr.l %d3,%d0
	and.l %d1,%d0
	move.l %d2,8(%a2)
	move.l 56(%sp),%d3
	move.l %a2,(%a0,%d0.l*4)
	lea rt_names,%a0
	move.l %d3,(%a0,%d0.l*4)
	move.l rt_ready,%d0
	or.l %d2,%d6
	or.l %d0,%d2
	move.l %d6,rt_used
	move.l %d2,rt_ready
	jsr rt_check
#APP
| 57 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %d4,%sr
| 0 "" 2
#NO_APP
	jra .L1715
	.size	rt_create, .-rt_create
	.section	.rodata.main.str1.1,"aMS",@progbits,1
.LC56:
	.string	"stock: TMR0 %04x TRR0 %04x -> %04x %04x"
.LC57:
	.string	"2.4"
.LC58:
	.string	"DP-008EX kernel"
.LC59:
	.string	"%s %s"
.LC60:
	.string	"rt scheduler (kernel %s), FatFs R0.16"
.LC61:
	.string	"stock: CS2 %04x %08x %04x"
.LC62:
	.string	"stock: IDE %08x %08x"
.LC63:
	.string	"stock: GO %08x GE %08x"
.LC64:
	.string	"stock: GF %08x"
.LC65:
	.string	"stock: G1O %08x G1E %08x"
.LC66:
	.string	"stock: G1F %08x"
.LC67:
	.string	"stock: IMR %08x PLL %08x"
.LC68:
	.string	"DP-008EX kernel 2.4"
.LC69:
	.string	"starting..."
.LC70:
	.string	"ADCONFIG %04x ADVALUE %04x"
.LC71:
	.string	"pool %uK @%06x + %uK @%06x"
.LC72:
	.string	"app"
.LC73:
	.string	"scheduler start"
	.section	.text.startup.main,"ax",@progbits
	.align	2
	.globl	main
	.type	main, @function
main:
	link.w %fp,#-28
	move.l #8388600,%a0
	move.l (%a0),%d1
	move.l 8388604,%d0
	not.l %d0
	movem.l #15372,(%sp)
	cmp.l %d1,%d0
	jne .L1742
	move.l (%a0),%d0
	move.l %d0,boot_by
.L1742:
	clr.l 8388604
	lea stock,%a4
	clr.l 8388600
	lea gpio1_out_modify,%a3
	move.w 1073741976,%d0
	move.l #1073742144,%a2
	and.l #65535,%d0
	move.l #1073742148,%a5
	move.l %d0,(%a4)
	move.l 1073741980,%d0
	move.l %d0,stock+4
	move.w 1073741986,%d0
	moveq #1,%d1
	move.w #1795,%a0
	and.l #65535,%d0
	move.l %d0,stock+8
	move.l -2147483252,%d0
	move.l %d0,stock+12
	move.l -2147483248,%d0
	move.l %d0,stock+16
	move.l -2147483644,%d0
	move.l %d0,stock+20
	move.l -2147483640,%d0
	move.l %d0,stock+24
	move.l -2147483636,%d0
	move.l %d0,stock+28
	move.l -2147483468,%d0
	move.l %d0,stock+32
	move.l -2147483464,%d0
	move.l %d0,stock+36
	move.l -2147483460,%d0
	move.l %d0,stock+40
	move.l 1073741892,%d0
	move.l %d0,stock+44
	move.l -2147483264,%d0
	move.l %d0,stock+48
	moveq #-1,%d0
	move.w (%a2),%d2
	move.w (%a5),%d3
	move.l %d0,1073741892
	clr.w %d0
	clr.l -2147483328
	clr.l -2147483324
	clr.l -2147483320
	clr.l -2147483316
	clr.l -2147483312
	clr.l -2147483308
	clr.l -2147483304
	clr.l -2147483300
	clr.l 1073742600
	move.b %d1,1073742608
	clr.l 1073742664
	move.b %d1,1073742672
	clr.l 1073742728
	move.b %d1,1073742736
	clr.l 1073742792
	move.b %d1,1073742800
	moveq #3,%d1
	move.w %d0,1073742144
	move.w %d0,1073742208
	move.b %d1,1073742161
	move.b %d1,1073742225
	move.w %d0,1073742156
	move.w %a0,1073742144
	clr.l -(%sp)
	move.l #131072,-(%sp)
	jsr (%a3)
	moveq #4,%d0
	move.b %d0,1073741825
	move.w (%a5),%d1
	move.w (%a2),%d0
	lea klog,%a2
	move.w %d1,-(%sp)
	clr.w -(%sp)
	move.w %d0,-(%sp)
	clr.w -(%sp)
	move.w %d3,-(%sp)
	clr.w -(%sp)
	move.w %d2,-(%sp)
	clr.w -(%sp)
	pea .LC56
	jsr (%a2)
	pea .LC57
	pea .LC58
	pea .LC59
	jsr (%a2)
	lea (36,%sp),%sp
	move.l #.LC57,(%sp)
	pea .LC60
	jsr (%a2)
	move.l stock+8,-(%sp)
	move.l stock+4,-(%sp)
	move.l (%a4),-(%sp)
	lea rt_sem_init,%a4
	pea .LC61
	jsr (%a2)
	move.l stock+16,-(%sp)
	move.l stock+12,-(%sp)
	pea .LC62
	jsr (%a2)
	lea (32,%sp),%sp
	move.l stock+24,(%sp)
	move.l stock+20,-(%sp)
	pea .LC63
	jsr (%a2)
	move.l stock+28,-(%sp)
	pea .LC64
	jsr (%a2)
	move.l stock+36,-(%sp)
	move.l stock+32,-(%sp)
	pea .LC65
	jsr (%a2)
	lea (28,%sp),%sp
	move.l stock+40,(%sp)
	pea .LC66
	jsr (%a2)
	move.l stock+48,-(%sp)
	move.l stock+44,-(%sp)
	pea .LC67
	jsr (%a2)
	move.l kernel_vbr,%a5
	lea (20,%sp),%sp
	tst.l (mtx.lto_priv.0)
	jne .L1743
	clr.l -(%sp)
	clr.l -(%sp)
	jsr (%a4)
	addq.l #8,%sp
	move.l %a0,(mtx.lto_priv.0)
.L1743:
	moveq #-1,%d1
	move.l #1073741892,%a0
	moveq #1,%d0
	move.l %d1,(cur.lto_priv.0)
	move.l #qspi_isr,%d1
	move.w %d0,1073742860
	moveq #-112,%d0
	move.l %d1,112(%a5)
	move.b %d0,1073741910
	move.l (%a0),%d0
	bclr #18,%d0
	move.l %d0,(%a0)
	tst.l dmac_on
	jne .L1744
	move.l kernel_vbr,%a1
	moveq #1,%d1
	clr.l 1073742728
	move.l #dma_copy_isr,%d0
	move.b %d1,1073742736
	moveq #-120,%d1
	clr.l t_done
	clr.l t_issued
	clr.l (q_w.lto_priv.0)
	clr.l (q_r.lto_priv.0)
	move.l %d0,104(%a1)
	move.b %d1,1073741908
	move.l (%a0),%d0
	bclr #16,%d0
	move.l %d0,(%a0)
	moveq #1,%d0
	move.l %d0,dmac_on
.L1744:
	pea -1.w
	lea (qspi_lock.isra.0),%a5
	jsr (%a5)
	addq.l #4,%sp
	tst.l async_on
	jeq .L1745
	jsr (async_stop.part.0)
.L1745:
	move.l #gpio_out_modify,%d2
	move.l %d2,%a0
	move.l #-2147483648,-(%sp)
	clr.l -(%sp)
	jsr (%a0)
	pea 2000.w
	jsr delay_loops
	move.l %d2,%a1
	clr.l -(%sp)
	move.l #-2147483648,-(%sp)
	jsr (%a1)
	pea 2000.w
	jsr delay_loops
	move.l %d2,%a0
	move.l #-2147483648,-(%sp)
	clr.l -(%sp)
	jsr (%a0)
	lea (32,%sp),%sp
	pea 20000.w
	jsr delay_loops
	pea 11.w
	pea init_seq
	jsr (cmd.lto_priv.0)
	jsr qspi_unlock
	jsr gfx_clear
	moveq #-1,%d0
	moveq #1,%d1
	clr.l shadow_ok
	move.l %d1,async_on
	move.l %d0,e_col
	move.l %d0,e_data
	clr.l dirty
	jsr (ipl_raise.constprop.0)
	lea lcd_start,%a0
	move.l %a0,eng_start
#APP
| 51 "../drum_machine/kernel/src/qspi.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	move.l #lcd_flush,%d2
	move.l %d2,%a1
	move.l #gfx_text,%d3
	jsr (%a1)
	pea .LC68
	move.l %d3,%a0
	clr.l -(%sp)
	clr.l -(%sp)
	jsr (%a0)
	clr.l -(%sp)
	jsr gfx_line_inv
	pea .LC69
	move.l %d3,%a1
	pea 16.w
	clr.l -(%sp)
	jsr (%a1)
	lea (40,%sp),%sp
	move.l %d2,%a0
	move.l #-2147482622,%d2
	jsr (%a0)
	move.w -2147482618,%d1
	move.l %d2,%a1
	move.w (%a1),%d0
	move.w %d1,-(%sp)
	clr.w -(%sp)
	move.w %d0,-(%sp)
	clr.w -(%sp)
	pea .LC70
	jsr (%a2)
	pea 1.w
	pea evs
	jsr (%a4)
	move.l -2147483648,%d0
	move.l #-2147483472,%a0
	moveq #13,%d1
	add.l %d0,%d0
	subx.l %d0,%d0
	move.l %d0,panel_jog_st+4
	move.l %d0,panel_jog_st
	move.l (%a0),%d0
	lsr.l %d1,%d0
	moveq #1,%d1
	and.l %d1,%d0
	moveq #21,%d1
	move.l %d0,pwr+4
	move.l %d0,pwr
	move.l (%a0),%d0
	lsr.l %d1,%d0
	moveq #1,%d1
	clr.l -(%sp)
	and.l %d1,%d0
	move.l #282624,-(%sp)
	move.l %d0,foot+4
	move.l %d0,foot
	clr.l row
	clr.l adc_state
	jsr (%a3)
	move.l %d2,%a0
	move.w (%a0),%d0
	and.l #-897,%d0
	bset #7,%d0
	move.w %d0,(%a0)
	clr.l -(%sp)
	move.l #524288,-(%sp)
	jsr (%a3)
	lea (36,%sp),%sp
	pea -1.w
	moveq #-1,%d0
	move.w %d0,-2(%fp)
	jsr (%a5)
	pea 1.w
	pea -2(%fp)
	pea 2.w
	jsr qspi_xfer
	jsr qspi_unlock
	clr.l -(%sp)
	move.l #33554432,-(%sp)
	jsr (%a3)
	pea 1.w
	jsr (led_set.constprop.0)
	lea (28,%sp),%sp
	moveq #-16,%d0
	lea app_name,%a0
	lea app_main,%a1
	moveq #1,%d1
	and.l #_end+15,%d0
	move.l %a0,appname
	move.l #6160384,%a0
	move.l %d0,%a3
	move.b %d1,panel_on
	moveq #95,%d1
	swap %d1
	move.l %a1,app_entry
	move.l %d1,top
	move.l #1347374924,%a1
	clr.l gap
	add.l #65536,%d0
	move.l %a0,65536
	clr.l 65540
	clr.l 65544
	move.l %a1,65548
	cmp.l #8388592,%d0
	jhi .L1746
	move.l #6160368,%d0
	move.l #-6225904,%a1
	add.l %a3,%a1
	move.l #6225904,%a0
	move.l %d0,65536
	move.l #1347374924,%d1
	move.l %a1,(%a0)
	move.l %d0,6225908
	moveq #1,%d0
	move.l %d0,6225912
	move.l #8388592,%d0
	sub.l %a3,%d0
	move.l %d1,6225916
	move.l %d0,(%a3)
	move.l (%a0),%d0
	move.l %d1,12(%a3)
	move.l #8388592,%d1
	move.l %d0,4(%a3)
	clr.l 8(%a3)
	move.l %d1,top
	move.l %d0,gap
.L1746:
	tst.l (mtx.lto_priv.2)
	jne .L1747
	clr.l -(%sp)
	clr.l -(%sp)
	jsr (%a4)
	addq.l #8,%sp
	move.l %a0,(mtx.lto_priv.2)
.L1747:
	move.l gap,%d0
	tst.l %d0
	jeq .L1748
	moveq #10,%d1
	move.l #8388592,%d0
	sub.l %a3,%d0
	lsr.l %d1,%d0
.L1748:
	move.l %a3,-(%sp)
	move.l %d0,-(%sp)
	move.l #65536,-(%sp)
	pea 6016.w
	pea .LC71
	jsr (%a2)
	pea 2.w
	pea 4096.w
	clr.l -(%sp)
	clr.l -(%sp)
	pea .LC72
	pea sys_task
	pea app_tcb
	jsr rt_create
	lea (44,%sp),%sp
	move.l #.LC73,(%sp)
	jsr (%a2)
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d0
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	move.l #2147483647,%a1
	move.l #1381280542,%a0
	moveq #2,%d0
	move.l %a1,rt_until
	clr.w %d1
	move.l %a0,rt_kstack
	move.w #278,%a0
	move.l %d0,rt_pdiv
	move.w %d1,1073742208
	move.w %d1,1073742220
	moveq #3,%d0
	move.w %a0,1073742212
	moveq #-116,%d1
	move.w #-1733,%a0
	move.b %d0,1073742225
	move.b %d1,1073741902
	move.w %a0,1073742208
	move.l #1073741892,%a0
	move.l (%a0),%d0
	bclr #10,%d0
	move.l %d0,(%a0)
	moveq #1,%d0
	move.b %d0,rt_started
	jsr rt_go
	.size	main, .-main
	.section	.text.dir_clear,"ax",@progbits
	.align	2
	.type	dir_clear, @function
dir_clear:
	lea (-32,%sp),%sp
	movem.l #15420,(%sp)
	move.l 36(%sp),%a2
	move.l %a2,-(%sp)
	jsr sync_window
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1752
	move.l 40(%sp),-(%sp)
	move.l %a2,%d5
	add.l #52,%d5
	move.l %a2,-(%sp)
	lea memset,%a4
	jsr clst2sect
	addq.l #8,%sp
	move.l %d0,%a3
	move.l %d0,32(%a2)
	pea 512.w
	clr.l -(%sp)
	move.l %d5,-(%sp)
	jsr (%a4)
	lea (12,%sp),%sp
	clr.l %d0
	moveq #9,%d1
	move.w 10(%a2),%d0
	move.l %d0,%d3
	lsl.l %d1,%d3
	moveq #64,%d1
	cmp.l %d0,%d1
	jcc .L1754
	move.l #32768,%d3
.L1754:
	lea pvPortMalloc,%a5
.L1755:
	cmp.l #512,%d3
	jhi .L1766
	lea disk_write,%a4
.L1756:
	clr.l %d0
	move.w 10(%a2),%d0
	cmp.l %d2,%d0
	jls .L1760
	pea 1.w
	pea (%a3,%d2.l)
	clr.l %d0
	move.l %d5,-(%sp)
	move.b 1(%a2),%d0
	move.l %d0,-(%sp)
	jsr (%a4)
	lea (16,%sp),%sp
	tst.l %d0
	jne .L1760
	addq.l #1,%d2
	jra .L1756
.L1757:
	lsr.l #1,%d3
	jra .L1755
.L1766:
	move.l %d3,-(%sp)
	jsr (%a5)
	addq.l #4,%sp
	move.l %a0,%d4
	tst.l %a0
	jeq .L1757
	move.l %d3,-(%sp)
	clr.l -(%sp)
	move.l %a0,-(%sp)
	jsr (%a4)
	lea (12,%sp),%sp
	moveq #9,%d0
	lsr.l %d0,%d3
	lea disk_write,%a4
.L1758:
	clr.l %d0
	move.w 10(%a2),%d0
	cmp.l %d2,%d0
	jhi .L1759
.L1762:
	move.l %d4,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
.L1760:
	clr.l %d0
	move.w 10(%a2),%d0
	cmp.l %d0,%d2
	sne %d0
	extb.l %d0
	move.l %d0,%d2
	neg.l %d2
.L1752:
	move.l %d2,%d0
	movem.l (%sp),#15420
	lea (32,%sp),%sp
	rts
.L1759:
	move.l %d3,-(%sp)
	pea (%a3,%d2.l)
	clr.l %d0
	move.l %d4,-(%sp)
	move.b 1(%a2),%d0
	move.l %d0,-(%sp)
	jsr (%a4)
	lea (16,%sp),%sp
	tst.l %d0
	jne .L1762
	add.l %d3,%d2
	jra .L1758
	.size	dir_clear, .-dir_clear
	.section	.text.dir_next,"ax",@progbits
	.align	2
	.type	dir_next, @function
dir_next:
	lea (-24,%sp),%sp
	movem.l #3132,(%sp)
	move.l 28(%sp),%a2
	move.l 16(%a2),%d3
	add.l #32,%d3
	move.l (%a2),%a3
	cmp.l #2097152,%d3
	jcs .L1768
	clr.l 24(%a2)
.L1768:
	move.l 24(%a2),%d0
	tst.l %d0
	jeq .L1769
	move.l %d3,%d4
	and.l #511,%d4
	tst.l %d4
	jne .L1771
	addq.l #1,%d0
	move.l 20(%a2),%d1
	move.l %d0,24(%a2)
	tst.l %d1
	jne .L1772
	clr.l %d1
	move.l %d3,%d0
	lsr.l #5,%d0
	move.w 8(%a3),%d1
	cmp.l %d0,%d1
	jhi .L1771
.L1778:
	clr.l 24(%a2)
.L1769:
	moveq #4,%d0
.L1767:
	movem.l (%sp),#3132
	lea (24,%sp),%sp
	rts
.L1772:
	clr.l %d0
	move.l %d3,%d2
	moveq #9,%d5
	lsr.l %d5,%d2
	move.w 10(%a3),%d0
	subq.l #1,%d0
	and.l %d2,%d0
	tst.l %d0
	jne .L1771
	move.l %d1,-(%sp)
	move.l %a3,-(%sp)
	jsr (get_fat.isra.0)
	addq.l #8,%sp
	move.l %d0,%d2
	moveq #1,%d0
	cmp.l %d2,%d0
	jcs .L1775
.L1779:
	moveq #2,%d0
	jra .L1767
.L1775:
	moveq #-1,%d5
	cmp.l %d2,%d5
	jne .L1776
.L1780:
	moveq #1,%d0
	jra .L1767
.L1776:
	cmp.l 24(%a3),%d2
	jcs .L1777
	tst.l 32(%sp)
	jeq .L1778
	move.l 20(%a2),-(%sp)
	move.l %a2,-(%sp)
	jsr create_chain
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jeq .L1781
	moveq #1,%d0
	cmp.l %d2,%d0
	jeq .L1779
	moveq #-1,%d5
	cmp.l %d2,%d5
	jeq .L1780
	move.l %d2,-(%sp)
	move.l %a3,-(%sp)
	jsr dir_clear
	addq.l #8,%sp
	tst.l %d0
	jne .L1780
.L1777:
	move.l %d2,20(%a2)
	move.l %d2,-(%sp)
	move.l %a3,-(%sp)
	jsr clst2sect
	addq.l #8,%sp
	move.l %d0,24(%a2)
.L1771:
	move.l %d3,16(%a2)
	clr.l %d0
	lea 52(%a3,%d4.l),%a3
	move.l %a3,28(%a2)
	jra .L1767
.L1781:
	moveq #7,%d0
	jra .L1767
	.size	dir_next, .-dir_next
	.section	.text.dir_find,"ax",@progbits
	.align	2
	.type	dir_find, @function
dir_find:
	lea (-56,%sp),%sp
	movem.l #31996,(%sp)
	move.l 60(%sp),%a2
	move.l (%a2),%a3
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr dir_sdi
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1794
	moveq #-1,%d0
	lea (32,%a2),%a0
	st %d4
	st %d5
	move.l %d0,44(%a2)
	move.l %a0,52(%sp)
.L1809:
	move.l 24(%a2),-(%sp)
	move.l %a3,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1794
	move.l 28(%a2),%a6
	move.b (%a6),%d3
	jeq .L1810
	moveq #63,%d6
	clr.l %d0
	move.b %d3,%d0
	move.b 11(%a6),%d1
	and.l %d1,%d6
	move.b %d6,6(%a2)
	cmp.l #229,%d0
	jeq .L1796
	move.w %d1,%ccr
	jpl .L1797
	moveq #15,%d1
	cmp.l %d6,%d1
	jeq .L1798
.L1796:
	moveq #-1,%d0
	move.l %d0,44(%a2)
.L1815:
	st %d5
	jra .L1799
.L1798:
	move.b 43(%a2),%d1
	btst #6,%d1
	jne .L1799
	btst #6,%d3
	jeq .L1800
	moveq #-65,%d1
	move.l 16(%a2),44(%a2)
	and.l %d1,%d3
	move.b 13(%a6),%d4
.L1801:
	tst.w 26(%a6)
	jne .L1815
	moveq #63,%d1
	moveq #13,%d0
	lea (ff_wtoupper.part.0),%a5
	move.b (%a6),%d6
	moveq #1,%d7
	move.l 12(%a3),%a4
	and.l %d6,%d1
	subq.l #1,%d1
	muls.l %d0,%d1
.L1805:
	lea LfnOfs,%a0
	clr.l %d0
	move.b (%a0,%d2.l),%d0
	move.w (%a6,%d0.l),%d0
	tst.w %d7
	jeq .L1803
	cmp.l #255,%d1
	jhi .L1815
	clr.l %d5
	move.w %d0,%d5
	lsl.l #8,%d0
	lsr.l #8,%d5
	or.l %d0,%d5
	move.w %d5,-(%sp)
	move.w %d5,%d7
	clr.w -(%sp)
	move.l %d1,48(%sp)
	jsr (%a5)
	move.l 48(%sp),%d1
	move.l %d0,%d5
	clr.l %d0
	move.l %d1,%a0
	addq.l #1,%a0
	move.w (%a4,%d1.l*2),%d0
	move.l %a0,52(%sp)
	move.l %d0,(%sp)
	jsr (%a5)
	addq.l #4,%sp
	cmp.l %d0,%d5
	jne .L1815
	move.l 48(%sp),%d1
.L1804:
	addq.l #1,%d2
	moveq #13,%d0
	cmp.l %d2,%d0
	jne .L1805
	btst #6,%d6
	jeq .L1806
	tst.w %d7
	jeq .L1806
	tst.w (%a4,%d1.l*2)
	jne .L1815
.L1806:
	move.l %d3,%d5
	subq.l #1,%d5
.L1799:
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr dir_next
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jeq .L1809
.L1794:
	move.l %d2,%d0
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L1800:
	and.l #255,%d5
	cmp.l %d5,%d0
	jne .L1815
	clr.l %d1
	move.b 13(%a6),%d1
	clr.l %d0
	move.b %d4,%d0
	cmp.l %d1,%d0
	jne .L1815
	jra .L1801
.L1803:
	and.l #65535,%d0
	cmp.l #65535,%d0
	jeq .L1804
	jra .L1815
.L1797:
	tst.b %d5
	jne .L1807
	move.l %a6,-(%sp)
	jsr sum_sfn
	addq.l #4,%sp
	clr.l %d1
	move.b %d4,%d1
	and.l #255,%d0
	cmp.l %d0,%d1
	jeq .L1794
.L1807:
	move.b 43(%a2),%d0
	btst #0,%d0
	jne .L1808
	pea 11.w
	move.l 56(%sp),-(%sp)
	move.l %a6,-(%sp)
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L1794
.L1808:
	moveq #-1,%d1
	move.l %d1,44(%a2)
	jra .L1815
.L1810:
	moveq #4,%d2
	jra .L1794
	.size	dir_find, .-dir_find
	.section	.rodata.follow_path.str1.1,"aMS",@progbits,1
.LC74:
	.string	"*:<>|\"?\177"
.LC75:
	.string	"+,;=[]"
	.section	.text.follow_path,"ax",@progbits
	.align	2
	.type	follow_path, @function
follow_path:
	lea (-56,%sp),%sp
	movem.l #31996,(%sp)
	move.l 60(%sp),%a2
	move.l 64(%sp),%a0
	move.l (%a2),%a5
.L1919:
	move.l %a0,%a3
	moveq #47,%d1
	move.b (%a0)+,%d0
	extb.l %d0
	cmp.l %d0,%d1
	jeq .L1919
	moveq #92,%d2
	cmp.l %d0,%d2
	jeq .L1919
	clr.l 8(%a2)
	clr.l %d0
	move.b (%a3),%d0
	lsr.l #5,%d0
	jeq .L1939
	lea (32,%a2),%a0
	move.l %a0,48(%sp)
	lea (52,%a5),%a0
	move.l %a0,52(%sp)
.L1833:
	move.l (%a2),%a0
	clr.l %d3
	move.l 12(%a0),%a4
.L1840:
	move.b (%a3)+,%d0
	jeq .L1881
	moveq #127,%d2
	and.l #255,%d0
	move.w %d0,%d1
	cmp.l %d0,%d2
	jcc .L1835
	lea uc850,%a0
	add.l #2147483520,%d0
	move.w (%a0,%d0.l*2),%d1
	jeq .L1836
.L1835:
	clr.l %d0
	moveq #31,%d2
	move.w %d1,%d0
	cmp.l %d0,%d2
	jcc .L1881
	moveq #47,%d4
	cmp.l %d0,%d4
	jeq .L1837
	moveq #92,%d2
	cmp.l %d0,%d2
	jeq .L1837
	cmp.l #128,%d0
	jcc .L1838
	lea .LC74,%a0
	move.b %d1,%d2
	extb.l %d2
.L1839:
	move.b (%a0)+,%d0
	move.b %d0,%d4
	extb.l %d4
	cmp.l %d4,%d2
	jeq .L1836
	tst.b %d0
	jne .L1839
.L1838:
	cmp.l #255,%d3
	jeq .L1836
	move.w %d1,(%a4,%d3.l*2)
	addq.l #1,%d3
	jra .L1840
.L1939:
	moveq #-128,%d0
	move.b %d0,43(%a2)
	move.l %a2,60(%sp)
	movem.l (%sp),#31996
	clr.l 64(%sp)
	lea (56,%sp),%sp
	jra dir_sdi
.L1881:
	moveq #4,%d2
	jra .L1843
.L1846:
	clr.l %d0
	moveq #32,%d4
	move.w -2(%a4,%d3.l*2),%d0
	cmp.l %d0,%d4
	jeq .L1844
	moveq #46,%d1
	cmp.l %d0,%d1
	jne .L1845
.L1844:
	subq.l #1,%d3
	jra .L1843
.L1856:
	cmp.l %d6,%d5
	jls .L1859
	cmp.l %d7,%d3
	jne .L1940
.L1860:
	moveq #11,%d0
	cmp.l %d5,%d0
	jne .L1863
	jra .L1877
.L1862:
	cmp.l %d7,%d3
	jeq .L1863
	moveq #3,%d1
	or.l %d1,%d2
	cmp.l %d7,%d3
	jcs .L1882
.L1863:
	move.l %d3,%d7
	moveq #11,%d5
	moveq #8,%d6
	lsl.l #2,%d4
	jra .L1858
.L1940:
	cmp.l #128,%a0
	jcs .L1864
	moveq #2,%d0
	move.l %a0,-(%sp)
	or.l %d0,%d2
	jsr (ff_uni2oem.part.0)
	addq.l #4,%sp
	tst.b %d0
	jpl .L1865
	moveq #127,%d1
	lea ExCvt,%a0
	and.l %d1,%d0
	move.b (%a0,%d0.l),%d0
	and.l #255,%d0
.L1865:
	tst.w %d0
	jeq .L1866
.L1864:
	lea .LC75,%a0
	move.b %d0,%d1
	extb.l %d1
	move.l %d1,%a1
.L1868:
	move.b (%a0)+,47(%sp)
	move.b 47(%sp),%d1
	extb.l %d1
	cmp.l %d1,%a1
	jeq .L1866
	tst.b 47(%sp)
	jne .L1868
	move.l %d0,%d1
	add.l #-65,%d1
	and.l #65535,%d1
	move.l %d1,%a0
	moveq #25,%d1
	cmp.l %a0,%d1
	jcc .L1878
	move.l %d0,%d1
	add.l #-97,%d1
	and.l #65535,%d1
	move.l %d1,%a0
	moveq #25,%d1
	cmp.l %a0,%d1
	jcs .L1869
	moveq #1,%d1
	add.l #-32,%d0
	or.l %d1,%d4
	jra .L1869
.L1866:
	moveq #3,%d0
	or.l %d0,%d2
	moveq #95,%d0
.L1869:
	move.b %d0,32(%a2,%d6.l)
	addq.l #1,%d6
	jra .L1858
.L1878:
	moveq #2,%d1
	or.l %d1,%d4
	jra .L1869
.L1882:
	moveq #8,%d5
	jra .L1854
.L1873:
	btst #1,%d2
	jne .L1874
	moveq #1,%d0
	and.l %d4,%d0
	lsl.l #4,%d0
	or.l %d2,%d0
	move.b %d0,%d2
	move.w %d4,%ccr
	jne .L1874
	moveq #8,%d2
	or.l %d0,%d2
	jra .L1874
.L1875:
	move.w %d2,%ccr
	jeq .L1831
	move.b 6(%a2),%d0
	btst #4,%d0
	jeq .L1884
	move.l 16(%a2),%d0
	and.l #511,%d0
	move.l 52(%sp),%a0
	pea (%a0,%d0.l)
	move.b (%a5),-(%sp)
	subq.l #3,%sp
	jsr (ld_clust.isra.0)
	addq.l #8,%sp
	move.l %d0,8(%a2)
	jra .L1833
.L1836:
	moveq #6,%d0
	jra .L1831
.L1884:
	moveq #5,%d0
	jra .L1831
.L1857:
	cmp.l %d6,%d5
	jhi .L1860
.L1859:
	moveq #11,%d1
	cmp.l %d5,%d1
	jne .L1862
.L1877:
	moveq #3,%d0
	moveq #11,%d5
	or.l %d0,%d2
.L1854:
	clr.l %d0
	move.b 32(%a2),%d0
	cmp.l #229,%d0
	jne .L1870
	moveq #5,%d0
	move.b %d0,32(%a2)
.L1870:
	subq.l #8,%d5
	tst.l %d5
	jne .L1871
	lsl.l #2,%d4
.L1871:
	moveq #12,%d0
	moveq #12,%d1
	and.l %d4,%d0
	cmp.l %d0,%d1
	jeq .L1872
	moveq #3,%d0
	and.l %d4,%d0
	subq.l #3,%d0
	tst.l %d0
	jne .L1873
.L1872:
	moveq #2,%d4
	or.l %d4,%d2
.L1874:
	move.b %d2,43(%a2)
	move.l %a2,-(%sp)
	jsr dir_find
	addq.l #4,%sp
	tst.l %d0
	jeq .L1875
	moveq #4,%d1
	cmp.l %d0,%d1
	jne .L1831
	move.w %d2,%ccr
	jne .L1884
.L1831:
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L1837:
	move.l %a3,%d1
.L1920:
	move.l %d1,%a3
	addq.l #1,%d1
	moveq #47,%d4
	move.b (%a3),%d0
	move.b %d0,%d2
	extb.l %d2
	cmp.l %d2,%d4
	jeq .L1920
	moveq #92,%d4
	cmp.l %d2,%d4
	jeq .L1920
	and.l #255,%d0
	moveq #1,%d2
	lsr.l #5,%d0
	jeq .L1842
	clr.b %d2
.L1842:
	lsl.l #2,%d2
.L1843:
	tst.l %d3
	jne .L1846
.L1845:
	clr.l %d0
	clr.w %d4
	move.w %d3,%d0
	move.w %d4,(%a4,%d0.l*2)
	tst.l %d3
	jeq .L1836
	clr.l %d1
.L1847:
	move.l %d1,%a6
	moveq #32,%d4
	move.w (%a4,%d1.l*2),%d0
	addq.l #1,%d1
	and.l #65535,%d0
	cmp.l %d0,%d4
	jeq .L1847
	tst.l %a6
	jne .L1848
	moveq #46,%d1
	cmp.l %d0,%d1
	jne .L1850
.L1848:
	moveq #3,%d4
	or.l %d4,%d2
.L1850:
	clr.l %d0
	moveq #46,%d1
	move.w -2(%a4,%d3.l*2),%d0
	cmp.l %d0,%d1
	jeq .L1851
	subq.l #1,%d3
	tst.l %d3
	jne .L1850
.L1851:
	pea 11.w
	moveq #8,%d5
	pea 32.w
	clr.l %d6
	move.l 56(%sp),-(%sp)
	clr.b %d4
	jsr memset
	lea (12,%sp),%sp
.L1853:
	move.l %a6,%d7
	addq.l #1,%d7
	move.w (%a4,%a6.l*2),%d0
	jeq .L1854
	clr.l %d1
	move.w %d0,%d1
	move.l %d1,%a0
	moveq #32,%d1
	cmp.l %a0,%d1
	jeq .L1855
	moveq #46,%d1
	cmp.l %a0,%d1
	jne .L1856
	cmp.l %d7,%d3
	jeq .L1857
.L1855:
	moveq #3,%d0
	or.l %d0,%d2
.L1858:
	move.l %d7,%a6
	jra .L1853
	.size	follow_path, .-follow_path
	.section	.text.dir_register,"ax",@progbits
	.align	2
	.type	dir_register, @function
dir_register:
	lea (-72,%sp),%sp
	moveq #-96,%d1
	movem.l #31996,(%sp)
	move.l 76(%sp),%a2
	move.b 43(%a2),%d0
	and.l %d1,%d0
	tst.b %d0
	jne .L1981
	move.l (%a2),%a3
	clr.l %d3
	move.l 12(%a3),%a0
.L1944:
	tst.w (%a0,%d3.l*2)
	jne .L1945
	pea 12.w
	move.l %a2,%d5
	add.l #32,%d5
	lea memcpy,%a4
	move.l %d5,-(%sp)
	move.l %sp,%d4
	add.l #68,%d4
	move.l %d4,-(%sp)
	jsr (%a4)
	move.b 83(%sp),%d0
	lea (12,%sp),%sp
	btst #0,%d0
	jeq .L1946
	moveq #1,%d6
	lea dir_find,%a5
	moveq #64,%d2
	move.b %d2,43(%a2)
.L1960:
	move.l 12(%a3),%d2
	pea 11.w
	moveq #5,%d7
	move.l %d4,-(%sp)
	move.l %d5,-(%sp)
	jsr (%a4)
	lea (12,%sp),%sp
	cmp.l %d6,%d7
	jcc .L1947
	move.l %d2,%a0
	move.l %d6,%d0
.L1948:
	move.w (%a0)+,%d1
	jne .L1982
	move.w %d0,%a6
	jra .L1949
.L1945:
	addq.l #1,%d3
	jra .L1944
.L1947:
	move.w %d6,%a6
.L1949:
	move.w #7,%a0
.L1954:
	move.l %a6,%d0
	moveq #15,%d1
	and.l %d0,%d1
	moveq #20,%d0
	move.l %d1,%a1
	lea (48,%a1),%a1
	move.w %a1,%d2
	move.b %d2,51(%sp)
	move.w %a6,%d2
	move.l %d2,%d7
	swap %d7
	clr.w %d7
	lsr.l %d0,%d7
	move.l %d7,%a6
	moveq #57,%d7
	cmp.l %a1,%d7
	jcc .L1952
	move.l %d1,%d7
	add.l #55,%d7
	move.b %d7,51(%sp)
.L1952:
	move.l %a0,%d1
	subq.l #1,%d1
	moveq #1,%d7
	move.b 51(%sp),%d0
	move.b %d0,52(%a0,%sp.l)
	cmp.l %a0,%d7
	jeq .L1953
	and.l #65535,%d2
	lsr.l #4,%d2
	jne .L1983
.L1953:
	clr.l %d0
	moveq #126,%d2
	move.b %d2,52(%sp,%d1.l)
.L1956:
	cmp.l %d0,%d1
	jeq .L1958
	clr.l %d2
	move.b 32(%a2,%d0.l),%d2
	move.l %d0,%a0
	addq.l #1,%a0
	moveq #32,%d7
	cmp.l %d2,%d7
	jne .L1985
.L1958:
	moveq #7,%d2
	cmp.l %d1,%d2
	jcs .L1986
	move.b 52(%sp,%d1.l),%d2
	addq.l #1,%d1
.L1957:
	addq.l #1,%d0
	moveq #8,%d7
	move.b %d2,31(%a2,%d0.l)
	cmp.l %d0,%d7
	jne .L1958
	move.l %a2,-(%sp)
	jsr (%a5)
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1959
	addq.l #1,%d6
	moveq #100,%d0
	cmp.l %d6,%d0
	jne .L1960
.L1979:
	moveq #7,%d2
.L1942:
	move.l %d2,%d0
	movem.l (%sp),#31996
	lea (72,%sp),%sp
	rts
.L1982:
	move.w #16,%a1
.L1951:
	move.l %d0,%d2
	moveq #1,%d0
	moveq #17,%d7
	and.l %d1,%d0
	add.l %d2,%d2
	swap %d1
	clr.w %d1
	add.l %d2,%d0
	lsr.l %d7,%d1
	btst #16,%d2
	jeq .L1950
	eor.l #69665,%d0
.L1950:
	subq.l #1,%a1
	tst.l %a1
	jne .L1951
	jra .L1948
.L1983:
	move.l %d1,%a0
	jra .L1954
.L1985:
	move.l %a0,%d0
	jra .L1956
.L1986:
	moveq #32,%d2
	jra .L1957
.L1987:
	moveq #1,%d3
	jra .L1961
.L1988:
	move.l %d7,%d2
	jra .L1966
.L1962:
	move.l 28(%a2),%a0
	clr.l %d1
	move.b (%a0),%d0
	move.b %d0,%d1
	cmp.l #229,%d1
	jeq .L1963
	tst.b %d0
	jne .L1964
.L1963:
	move.l %d2,%d7
	addq.l #1,%d7
	cmp.l %d3,%d7
	jeq .L1965
.L1964:
	pea 1.w
	move.l %a2,-(%sp)
	jsr (%a6)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jeq .L1988
	moveq #4,%d0
	cmp.l %d2,%d0
	jeq .L1979
	jra .L1942
.L1981:
	moveq #6,%d2
	jra .L1942
.L1965:
	move.l %d2,%d3
	tst.l %d2
	jeq .L1977
	move.l %d3,%d0
	lsl.l #5,%d0
	move.l 16(%a2),%d1
	sub.l %d0,%d1
	move.l %d1,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1942
	move.l %d5,-(%sp)
	lea dir_next,%a5
	jsr sum_sfn
	addq.l #4,%sp
	move.b %d0,51(%sp)
.L1976:
	move.l 24(%a2),-(%sp)
	move.l %a3,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1942
	move.l %d3,%d1
	move.l 28(%a2),%a0
	move.l 12(%a3),%a6
	move.b 51(%sp),%d4
	and.l #255,%d1
	move.w #3840,%d7
	move.b %d4,13(%a0)
	subq.l #1,%d1
	moveq #13,%d4
	muls.l %d4,%d1
	clr.w %d0
	move.b %d3,%d6
	move.w %d7,11(%a0)
	move.w %d0,26(%a0)
.L1973:
	clr.l %d4
	move.w %d0,%d4
	cmp.l #65535,%d4
	jeq .L1971
	move.w (%a6,%d1.l*2),%d0
	addq.l #1,%d1
.L1971:
	lea LfnOfs,%a1
	clr.l %d7
	move.b (%a1,%d2.l),%d7
	move.l %d7,44(%sp)
	move.w %d0,%d7
	lsr.l #8,%d7
	move.l %d7,%a1
	move.l %d0,%d7
	move.l %a1,%d4
	lsl.l #8,%d7
	or.l %d4,%d7
	move.l 44(%sp),%d4
	move.w %d7,(%a0,%d4.l)
	tst.w %d0
	jne .L1972
	moveq #-1,%d0
.L1972:
	addq.l #1,%d2
	moveq #13,%d7
	cmp.l %d2,%d7
	jne .L1973
	and.l #65535,%d0
	cmp.l #65535,%d0
	jeq .L1974
	tst.w (%a6,%d1.l*2)
	jne .L1975
.L1974:
	moveq #64,%d0
	or.l %d0,%d6
.L1975:
	moveq #1,%d1
	move.b %d6,(%a0)
	move.b %d1,4(%a3)
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1942
	subq.l #1,%d3
	tst.l %d3
	jne .L1976
.L1977:
	move.l 24(%a2),-(%sp)
	move.l %a3,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1969
	pea 32.w
	moveq #24,%d4
	moveq #1,%d7
	clr.l -(%sp)
	move.l 28(%a2),-(%sp)
	jsr memset
	pea 11.w
	move.l %d5,-(%sp)
	move.l 28(%a2),-(%sp)
	jsr (%a4)
	move.l 28(%a2),%a0
	lea (24,%sp),%sp
	move.b 43(%a2),%d0
	and.l %d4,%d0
	move.b %d0,12(%a0)
	move.b %d7,4(%a3)
	jra .L1942
.L1959:
	moveq #4,%d1
	cmp.l %d0,%d1
	jne .L1942
	move.b 71(%sp),%d0
	move.b %d0,43(%a2)
.L1946:
	btst #1,%d0
	jeq .L1987
	add.l #12,%d3
	moveq #13,%d1
	divu.l %d1,%d3
	addq.l #1,%d3
.L1961:
	move.l (%a2),%d4
	lea dir_sdi,%a5
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L1942
	lea dir_next,%a6
	move.l #move_window,%d6
.L1966:
	move.l 24(%a2),-(%sp)
	move.l %d6,%a0
	move.l %d4,-(%sp)
	jsr (%a0)
	addq.l #8,%sp
	move.l %d0,%d7
	tst.l %d0
	jeq .L1962
.L1969:
	moveq #1,%d2
	jra .L1942
	.size	dir_register, .-dir_register
	.section	.text.dir_remove,"ax",@progbits
	.align	2
	.type	dir_remove, @function
dir_remove:
	lea (-20,%sp),%sp
	moveq #-1,%d1
	movem.l #15364,(%sp)
	move.l 24(%sp),%a2
	move.l (%a2),%a3
	move.l 16(%a2),%d2
	move.l 44(%a2),%d0
	cmp.l %d0,%d1
	jne .L2019
.L2021:
	lea move_window,%a5
	lea dir_next,%a4
.L2020:
	move.l 24(%a2),-(%sp)
	move.l %a3,-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	tst.l %d0
	jne .L2018
	move.l 28(%a2),%a0
	moveq #1,%d1
	move.b #-27,(%a0)
	move.b %d1,4(%a3)
	cmp.l 16(%a2),%d2
	jls .L2018
	clr.l -(%sp)
	move.l %a2,-(%sp)
	jsr (%a4)
	addq.l #8,%sp
	tst.l %d0
	jeq .L2020
	moveq #4,%d1
	cmp.l %d0,%d1
	jne .L2018
	moveq #2,%d0
	jra .L2018
.L2019:
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr dir_sdi
	addq.l #8,%sp
	tst.l %d0
	jeq .L2021
.L2018:
	movem.l (%sp),#15364
	lea (20,%sp),%sp
	rts
	.size	dir_remove, .-dir_remove
	.section	.rodata.panic_exception.str1.1,"aMS",@progbits,1
.LC76:
	.string	"bus error"
.LC77:
	.string	"user irq"
.LC78:
	.string	"illegal instr"
.LC79:
	.string	"div by zero"
.LC80:
	.string	"privilege"
.LC81:
	.string	"trace"
.LC82:
	.string	"line A"
.LC83:
	.string	"line F"
.LC84:
	.string	"format error"
.LC85:
	.string	"spurious irq"
.LC86:
	.string	"assert"
.LC87:
	.string	"autovector irq"
.LC88:
	.string	"trap"
.LC89:
	.string	"?"
.LC90:
	.string	"address error"
.LC91:
	.string	"vec %u %s"
.LC92:
	.string	"PC %08x SR %04x"
.LC93:
	.string	"FS %x task %s"
.LC94:
	.string	"D0 %08x A0 %08x"
.LC95:
	.string	"D1 %08x A1 %08x"
.LC96:
	.string	"SP %08x"
.LC97:
	.string	" EXCEPCION"
	.section	.text.panic_exception,"ax",@progbits
	.align	2
	.globl	panic_exception
	.type	panic_exception, @function
panic_exception:
	moveq #18,%d0
	moveq #24,%d1
	link.w %fp,#-184
	lea (-132,%fp),%a0
	move.l %a0,-156(%fp)
	lea (-110,%fp),%a0
	movem.l #3196,(%sp)
	move.l 8(%fp),%a2
	moveq #12,%d6
	move.l #.LC3,%d5
	move.l %a0,-152(%fp)
	lea (-88,%fp),%a0
	move.l 60(%a2),%d3
	move.l %d3,%d2
	lsr.l %d0,%d2
	move.l %d3,%d0
	move.l %d3,%d4
	lsr.l %d1,%d4
	moveq #3,%d1
	move.l %a0,-148(%fp)
	lea (-66,%fp),%a0
	move.l %a0,-144(%fp)
	lea (-44,%fp),%a0
	clr.w %d0
	swap %d0
	move.l %a0,-140(%fp)
	lea (-22,%fp),%a0
	and.l %d1,%d0
	and.l %d6,%d4
	move.l %a0,-136(%fp)
	or.l %d0,%d4
	jsr irq_disable
	move.b rt_started,%d0
	and.l #255,%d2
	tst.b %d0
	jeq .L2031
	move.l rt_lock,%d0
	tst.l %d0
	jne .L2031
	move.l rt_cur,%a0
	move.l #.LC52,%d5
	tst.l %a0
	jeq .L2031
	move.l 8(%a0),%d0
	move.l #3941,%d6
	muls.l %d6,%d0
	moveq #12,%d1
	moveq #15,%d6
	lea rt_names,%a0
	lsr.l %d1,%d0
	and.l %d6,%d0
	move.l (%a0,%d0.l*4),%d5
.L2031:
	moveq #24,%d0
	cmp.l %d2,%d0
	jcs .L2032
	move.l %d3,%d0
	and.l #66584576,%d0
	tst.l %d0
	jeq .L2033
	move.l %d2,%d0
	subq.l #2,%d0
	moveq #22,%d1
	cmp.l %d0,%d1
	jcs .L2034
	add.l %d0,%d0
	move.w .L2036(%pc,%d0.l),%d0
	ext.l %d0
	jmp %pc@(2,%d0:l)
	.balignw 2,0x284c
.L2036:
	.word .L2045-.L2036
	.word .L2049-.L2036
	.word .L2043-.L2036
	.word .L2042-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2041-.L2036
	.word .L2040-.L2036
	.word .L2039-.L2036
	.word .L2038-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2037-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2034-.L2036
	.word .L2035-.L2036
.L2045:
	move.l #.LC76,%d0
.L2044:
	move.l %d0,-(%sp)
	lea snprintf,%a3
	move.l %d2,-(%sp)
	pea .LC91
	pea 22.w
	pea -132(%fp)
	jsr (%a3)
	move.l 60(%a2),%d0
	and.l #65535,%d0
	move.l %d0,-(%sp)
	move.l 64(%a2),-(%sp)
	pea .LC92
	pea 22.w
	pea -110(%fp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l %d5,(%sp)
	move.l %d4,-(%sp)
	pea .LC93
	pea 22.w
	pea -88(%fp)
	jsr (%a3)
	move.l 32(%a2),-(%sp)
	move.l (%a2),-(%sp)
	pea .LC94
	pea 22.w
	pea -66(%fp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l 36(%a2),(%sp)
	move.l 4(%a2),-(%sp)
	pea .LC95
	pea 22.w
	pea -44(%fp)
	jsr (%a3)
	pea 68(%a2)
	pea .LC96
	pea 22.w
	pea -22(%fp)
	jsr (%a3)
	lea (36,%sp),%sp
	pea 6.w
	pea -156(%fp)
	pea .LC97
	jsr screen
	jsr wait_power_off
.L2032:
	moveq #47,%d6
	move.l #.LC86,%d0
	cmp.l %d2,%d6
	jeq .L2044
.L2034:
	move.l %d2,%d1
	move.l #.LC87,%d0
	add.l #-25,%d1
	moveq #6,%d6
	cmp.l %d1,%d6
	jcc .L2044
	subq.l #7,%d1
	move.l #.LC88,%d0
	lsr.l #4,%d1
	jeq .L2044
.L2033:
	and.l #50331648,%d3
	move.l #.LC77,%d0
	tst.l %d3
	jne .L2044
	move.l #.LC89,%d0
	jra .L2044
.L2043:
	move.l #.LC78,%d0
	jra .L2044
.L2042:
	move.l #.LC79,%d0
	jra .L2044
.L2041:
	move.l #.LC80,%d0
	jra .L2044
.L2040:
	move.l #.LC81,%d0
	jra .L2044
.L2039:
	move.l #.LC82,%d0
	jra .L2044
.L2038:
	move.l #.LC83,%d0
	jra .L2044
.L2037:
	move.l #.LC84,%d0
	jra .L2044
.L2035:
	move.l #.LC85,%d0
	jra .L2044
.L2049:
	move.l #.LC90,%d0
	jra .L2044
	.size	panic_exception, .-panic_exception
	.section	.rodata.ui_title.str1.1,"aMS",@progbits,1
.LC98:
	.string	"%.21s"
	.section	.text.ui_title,"ax",@progbits
	.align	2
	.type	ui_title, @function
ui_title:
	move.l %d2,-(%sp)
	move.l 8(%sp),%d2
	clr.l -(%sp)
	pea 128.w
	clr.l -(%sp)
	clr.l -(%sp)
	jsr (span.constprop.0)
	move.l %d2,-(%sp)
	pea .LC98
	clr.l -(%sp)
	clr.l -(%sp)
	jsr gfx_printf
	lea (32,%sp),%sp
	clr.l 8(%sp)
	move.l (%sp)+,%d2
	jra gfx_line_inv
	.size	ui_title, .-ui_title
	.section	.text.panel_tick,"ax",@progbits
	.align	2
	.globl	panel_tick
	.type	panel_tick, @function
panel_tick:
	lea (-44,%sp),%sp
	movem.l #31996,(%sp)
	move.l panel_jog_cnt,%d2
	move.l %d2,%d1
	sub.l jog_posted,%d1
	clr.b %d0
	move.b %d0,ev_new
	tst.l %d1
	jeq .L2060
	move.l ev_r,%d0
	add.l #32,%d0
	moveq #4,%d3
	move.l ev_w,%a0
	sub.l %a0,%d0
	cmp.l %d0,%d3
	jcc .L2060
	move.w %d1,%a0
	move.l %a0,-(%sp)
	pea 64.w
	pea 4.w
	jsr (post.lto_priv.0)
	lea (12,%sp),%sp
	move.l %d2,jog_posted
.L2060:
	move.l (t.3),%d0
	moveq #3,%d1
	addq.l #2,%d0
	and.l %d0,%d1
	move.l %d0,(t.3)
	tst.l %d1
	jne .L2062
	move.w led_on,%d1
	move.l led_named,%a0
	tst.l %a0
	jeq .L2063
	move.l %d0,%d2
	move.l #500,%d4
	divu.l %d4,%d2
	btst #0,%d2
	jeq .L2064
	move.w led_slow,%d2
	or.l %d2,%d1
.L2064:
	moveq #125,%d5
	divu.l %d5,%d0
	btst #0,%d0
	jeq .L2065
	move.w led_fast,%d0
	or.l %d0,%d1
.L2065:
	move.w %d1,led_mask
.L2063:
	clr.l %d3
	clr.l %d0
	move.w led_mask,%d2
	move.w (sent.1),%d0
	not.l %d2
	move.w %d2,%d3
	cmp.l %d3,%d0
	jeq .L2062
	move.l (mtx.lto_priv.0),%a0
	tst.l %a0
	jeq .L2067
	tst.l (%a0)
	jne .L2062
.L2067:
	jsr (ipl_raise.constprop.0)
	move.l %d0,%d4
	bset #16,%d3
	move.l %d3,led_word
	move.b eng_busy,%d0
	jne .L2068
	move.b eng_hold,%d0
	jne .L2068
	jsr start_next
	move.b %d0,eng_busy
.L2068:
#APP
| 51 "../drum_machine/kernel/src/qspi.c" 1
	move.w %d4,%sr
| 0 "" 2
#NO_APP
	move.w %d2,(sent.1)
.L2062:
	move.l (dwell.2),%d0
	addq.l #1,%d0
	move.l %d0,(dwell.2)
	tst.l %d0
	jle .L2069
	move.w 1073742156,%d0
	move.w row_t,%d1
	sub.l %d1,%d0
	and.l #65535,%d0
	cmp.l #13124,%d0
	jhi .L2070
	move.l adc_late,%d0
	addq.l #1,%d0
	move.l %d0,adc_late
.L2069:
	clr.l %d1
	move.b rep_code,%d1
	moveq #34,%d5
	cmp.l %d1,%d5
	jeq .L2099
	move.l rep_t,%d0
	move.l %d0,%a0
	addq.l #2,%a0
	move.l %a0,rep_t
	cmp.l #499,%a0
	jls .L2099
	add.l #-498,%d0
	moveq #100,%d3
	remu.l %d3,%d2:%d0
	tst.l %d2
	jne .L2099
	clr.l -(%sp)
	move.l %d1,-(%sp)
	pea 3.w
	jsr (post.lto_priv.0)
	lea (12,%sp),%sp
.L2099:
	moveq #13,%d4
	move.l -2147483472,%d2
	move.l %d2,%d1
	and.l #8192,%d1
	move.l %d1,%d0
	lsr.l %d4,%d0
	cmp.l pwr.l,%d0
	jne .L2101
.L2160:
	clr.l pwr+8
.L2102:
	moveq #21,%d1
	and.l #2097152,%d2
	move.l %d2,%d0
	lsr.l %d1,%d0
	cmp.l foot.l,%d0
	jne .L2105
.L2161:
	clr.l foot+8
.L2106:
	move.l scans,%d0
	addq.l #1,%d0
	move.l %d0,scans
	tst.b ev_new.l
	jeq .L2116
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d2
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	move.l evs+4,%d1
	tst.l %d1
	jeq .L2110
	move.l %d1,%d0
	neg.l %d0
	move.l #3941,%d4
	moveq #12,%d5
	lea rt_tcb,%a0
	and.l %d1,%d0
	moveq #15,%d1
	muls.l %d4,%d0
	moveq #1,%d3
	lsr.l %d5,%d0
	and.l %d1,%d0
	move.l (%a0,%d0.l*4),%a0
	move.b %d3,26(%a0)
	move.l %a0,-(%sp)
	jsr rt_unwait
	addq.l #4,%sp
	moveq #1,%d0
.L2111:
#APP
| 57 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
.L2059:
	movem.l (%sp),#31996
	lea (44,%sp),%sp
	rts
.L2070:
	move.l row,%d2
	move.l %d2,%d0
	clr.l %d7
	move.w #1,%a6
	move.l #336594180,%d6
	lea keymap,%a3
	lea (post.lto_priv.0),%a2
	clr.l (dwell.2)
	move.l -2147483472,%d4
	not.l %d4
	lsl.l #2,%d0
	and.l #1114160,%d4
	move.l %d0,%a4
.L2076:
	move.l %d6,%d0
	lsr.l %d7,%d0
	moveq #31,%d5
	move.l %a4,%d1
	move.l %a6,%d3
	and.l %d5,%d0
	lsl.l %d1,%d3
	move.l %d4,%d1
	lsr.l %d0,%d1
	moveq #1,%d0
	and.l %d1,%d0
	btst #0,%d1
	jeq .L2071
	move.l %d3,%d0
.L2071:
	move.l keys_prev,%a0
	move.l %d3,%d1
	not.l %d1
	move.l %a0,%d5
	and.l %d1,%d5
	or.l %d0,%d5
	move.l %d5,keys_prev
	move.l %a0,%d5
	and.l %d3,%d5
	cmp.l %d5,%d0
	jne .L2073
	move.l keys_stable,%a0
	move.l %a0,%d5
	and.l %d5,%d3
	cmp.l %d0,%d3
	jeq .L2073
	move.l keys_stable,%d3
	moveq #34,%d5
	and.l %d3,%d1
	clr.l %d3
	or.l %d0,%d1
	move.l %d1,keys_stable
	move.b (%a3,%a4.l),%d1
	move.b %d1,%d3
	move.w %d1,%a5
	cmp.l %d3,%d5
	jeq .L2073
	tst.l %d0
	jeq .L2075
	clr.l -(%sp)
	move.l %d3,-(%sp)
	pea 1.w
	jsr (%a2)
	lea (12,%sp),%sp
	move.w %a5,%d0
	clr.l rep_t
	move.b %d0,rep_code
.L2073:
	addq.l #1,%a4
	addq.l #8,%d7
	moveq #32,%d3
	cmp.l %d7,%d3
	jne .L2076
	move.l adc_state,%d3
	move.l %d3,%d0
	lsl.l #3,%d0
	move.w -2147482618,%d1
	move.l %d0,%a0
	add.l #adcmap,%a0
	move.b (%a0,%d2.l),%d0
	tst.w %d1
	jne .L2077
	moveq #3,%d4
	cmp.l %d3,%d4
	jeq .L2078
	jlt .L2079
	tst.l %d3
	jeq .L2078
	moveq #1,%d5
	cmp.l %d3,%d5
	jeq .L2080
.L2081:
	move.l -2147483648,%d4
	and.l #268435456,%d4
	jra .L2082
.L2075:
	clr.l -(%sp)
	move.l %d3,-(%sp)
	pea 2.w
	jsr (%a2)
	lea (12,%sp),%sp
	clr.l %d0
	move.b rep_code,%d0
	cmp.l %d3,%d0
	jne .L2073
	moveq #34,%d1
	move.b %d1,rep_code
	jra .L2073
.L2079:
	moveq #4,%d4
	cmp.l %d3,%d4
	jne .L2081
.L2080:
	move.l -2147483472,%d4
	and.l #128,%d4
	jra .L2082
.L2078:
	move.l -2147483472,%d4
	moveq #64,%d5
	and.l %d5,%d4
.L2082:
	tst.l %d4
	jeq .L2077
	move.w #4095,%d1
.L2077:
	moveq #28,%d4
	and.l #255,%d0
	cmp.l %d0,%d4
	jcs .L2084
	not.l %d1
	move.l %d1,%d4
	lea fader_raw,%a0
	clr.l %d6
	and.l #4095,%d4
	move.w %d4,(%a0,%d0.l*2)
	lea fader_f,%a0
	move.l %d4,%d5
	move.w (%a0,%d0.l*2),%d1
	lsl.l #4,%d5
	move.w %d1,%d6
	sub.l %d6,%d5
	move.l %d5,%a1
	lea (1536,%a1),%a1
	cmp.l #3072,%a1
	jls .L2085
	move.l %d4,%d1
	lsl.l #4,%d1
.L2086:
	move.w %d1,(%a0,%d0.l*2)
	and.l #65535,%d1
	lsr.l #4,%d1
	add.l #-150,%d1
	tst.l %d1
	jle .L2112
	move.l #2202,%d5
	muls.l %d5,%d1
	move.l %d1,%d4
	swap %d4
	ext.l %d4
	cmp.l #8388607,%d1
	jgt .L2113
.L2087:
	move.b %d4,%d5
.L2088:
	lea fader7,%a0
	clr.l %d6
	move.b %d5,%d6
	move.b (%a0,%d0.l),%d1
	and.l #255,%d1
	addq.l #1,%d1
	cmp.l %d1,%d4
	jgt .L2089
	addq.l #1,%d4
	move.b (%a0,%d0.l),%d1
	and.l #255,%d1
	cmp.l %d4,%d1
	jgt .L2089
	tst.b %d5
	jeq .L2089
	moveq #127,%d1
	cmp.l %d6,%d1
	jne .L2090
.L2089:
	move.b (%a0,%d0.l),%d1
	and.l #255,%d1
	cmp.l %d6,%d1
	jeq .L2090
	move.b %d5,(%a0,%d0.l)
	move.l panel_fader_gen,%d1
	addq.l #1,%d1
	move.l %d1,panel_fader_gen
.L2090:
	move.l rt_ticks,%a1
	lea fader_logged,%a2
	moveq #19,%d4
	move.b (%a0,%d0.l),%d1
	cmp.l adc_rounds.l,%d4
	jcs .L2091
	move.b (%a0,%d0.l),%d1
	move.b %d1,(%a2,%d0.l)
.L2084:
	lea gpio1_out_modify,%a2
	moveq #7,%d0
	cmp.l %d2,%d0
	jne .L2094
	moveq #4,%d1
	cmp.l %d3,%d1
	jne .L2095
	addq.l #1,adc_rounds
.L2095:
	moveq #5,%d4
	addq.l #1,%d3
	move.l #288,%d5
	rems.l %d4,%d0:%d3
	move.l %d0,adc_state
	move.l %d0,%d4
	addq.l #4,%d4
	move.w -2147482622,%d3
	and.l #-769,%d3
	move.w %d3,%d1
	btst %d4,%d5
	jeq .L2096
	move.l %d3,%d1
	bset #8,%d1
.L2097:
	moveq #19,%d3
	bset #7,%d1
	move.w %d1,-2147482622
	moveq #2,%d1
	cmp.l %d0,%d1
	slt %d0
	extb.l %d0
	lsl.l %d3,%d0
	neg.l %d0
	move.l %d0,-(%sp)
	move.l #524288,-(%sp)
	jsr (%a2)
	addq.l #8,%sp
.L2094:
	moveq #7,%d4
	addq.l #1,%d2
	moveq #18,%d5
	moveq #11,%d3
	and.l %d4,%d2
	moveq #12,%d4
	move.l %d2,%d0
	move.l %d2,%d1
	lsl.l %d5,%d0
	lsl.l %d3,%d1
	move.l %d2,row
	and.l #4096,%d1
	and.l #262144,%d0
	lsl.l %d4,%d2
	or.l %d1,%d0
	and.l #16384,%d2
	or.l %d2,%d0
	move.l %d0,-(%sp)
	move.l #282624,-(%sp)
	jsr (%a2)
	addq.l #8,%sp
	move.w 1073742156,%d0
	move.w %d0,row_t
	jra .L2069
.L2085:
	asr.l #2,%d5
	add.l %d5,%d1
	jra .L2086
.L2112:
	clr.l %d4
	jra .L2087
.L2113:
	moveq #127,%d4
	moveq #127,%d5
	jra .L2088
.L2091:
	clr.l %d5
	move.b (%a2,%d0.l),%d4
	and.l #255,%d1
	move.b %d4,%d5
	sub.l %d5,%d1
	add.l #11,%d1
	moveq #22,%d5
	cmp.l %d1,%d5
	jcc .L2084
	lea fader_log_t,%a3
	move.l %a1,%d1
	sub.l (%a3,%d0.l*4),%d1
	cmp.l #150,%d1
	jls .L2084
	move.l fader_log_on,%d1
	tst.l %d1
	jeq .L2093
	lea fader_lg_from,%a4
	move.b (%a0,%d0.l),%d1
	move.b %d4,(%a4,%d0.l)
	lea fader_lg_to,%a4
	move.b %d1,(%a4,%d0.l)
	moveq #1,%d1
	move.l fader_lg,%d4
	lsl.l %d0,%d1
	or.l %d4,%d1
	move.l %d1,fader_lg
.L2093:
	move.l %a1,(%a3,%d0.l*4)
	move.b (%a0,%d0.l),%d1
	move.l %d0,fader_last
	move.b %d1,(%a2,%d0.l)
	move.l %a1,fader_last_t
	jra .L2084
.L2096:
	moveq #2,%d5
	cmp.l %d0,%d5
	jne .L2097
	move.l %d3,%d1
	bset #9,%d1
	jra .L2097
.L2101:
	cmp.l pwr+4.l,%d0
	jeq .L2103
	move.l %d0,pwr+4
	jra .L2160
.L2103:
	move.l pwr+8,%a0
	addq.l #2,%a0
	moveq #39,%d5
	move.l %a0,pwr+8
	cmp.l %a0,%d5
	jge .L2102
	move.l %d0,pwr
	clr.l pwr+8
	tst.l %d1
	jeq .L2114
	moveq #1,%d0
.L2104:
	clr.l -(%sp)
	pea 31.w
	move.l %d0,-(%sp)
	jsr (post.lto_priv.0)
	lea (12,%sp),%sp
	jra .L2102
.L2114:
	moveq #2,%d0
	jra .L2104
.L2105:
	cmp.l foot+4.l,%d0
	jeq .L2107
	move.l %d0,foot+4
	jra .L2161
.L2107:
	move.l foot+8,%d1
	addq.l #2,%d1
	moveq #39,%d3
	move.l %d1,foot+8
	cmp.l %d1,%d3
	jge .L2106
	move.l %d0,foot
	clr.l foot+8
	tst.l %d2
	jeq .L2115
	moveq #1,%d0
.L2108:
	clr.l -(%sp)
	pea 33.w
	move.l %d0,-(%sp)
	jsr (post.lto_priv.0)
	lea (12,%sp),%sp
	jra .L2106
.L2115:
	moveq #2,%d0
	jra .L2108
.L2110:
	clr.l %d0
	moveq #1,%d4
	move.b %d4,evs+9
	jra .L2111
.L2116:
	clr.l %d0
	jra .L2059
	.size	panel_tick, .-panel_tick
	.section	.rodata.sd_init.str1.1,"aMS",@progbits,1
.LC99:
	.string	"SD: FMCFG %08x INT %08x"
.LC100:
	.string	"SD: %s %u sect"
.LC101:
	.string	"sdh: HS not available %d, 17.5 MHz"
.LC102:
	.string	"sdh: High Speed, 35 MHz"
	.section	.text.sd_init,"ax",@progbits
	.align	2
	.globl	sd_init
	.type	sd_init, @function
sd_init:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	tst.l (mtx.lto_priv.1)
	jne .L2163
	clr.l -(%sp)
	clr.l -(%sp)
	jsr rt_sem_init
	addq.l #8,%sp
	move.l %a0,(mtx.lto_priv.1)
.L2163:
	jsr (lock.lto_priv.0)
	move.l -2147482500,%d1
	lea klog,%a2
	move.l -2147482528,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC99
	jsr (%a2)
	jsr sdh_init
	lea (12,%sp),%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2164
	lea sdh+8,%a0
	move.l (%a0),sd+4
	lea sdh+20,%a0
	move.l (%a0),sd+16
	pea 5.w
	pea sdh+31
	pea sd+21
	jsr memcpy
	lea sdh+28,%a0
	move.b (%a0),sd+20
	move.l sd+16,-(%sp)
	pea sd+21
	pea .LC100
	clr.b %d0
	move.b %d0,sd+26
	moveq #1,%d0
	move.l %d0,sd
	move.l %d0,sd+12
	move.l %d0,sd+8
	jsr (%a2)
	jsr sdh_high_speed
	lea (24,%sp),%sp
	tst.l %d0
	jeq .L2165
	move.l %d0,-(%sp)
	pea .LC101
	jsr (%a2)
	addq.l #8,%sp
.L2164:
	jsr (unlock.lto_priv.0)
	move.l %d2,%d0
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
.L2165:
	pea .LC102
	clr.b %d0
	move.b %d0,clk_div
	move.b %d0,wrm_div
	moveq #1,%d0
	move.l %d0,hs_on
	jsr (%a2)
	addq.l #4,%sp
	jra .L2164
	.size	sd_init, .-sd_init
	.section	.text.mount_volume,"ax",@progbits
	.align	2
	.type	mount_volume, @function
mount_volume:
	lea (-60,%sp),%sp
	movem.l #31996,(%sp)
	move.l 68(%sp),%a3
	move.l 72(%sp),%d2
	clr.l (%a3)
	move.l 64(%sp),-(%sp)
	jsr get_ldnumber
	addq.l #4,%sp
	addq.l #1,%d0
	tst.l %d0
	jeq .L2194
	move.l FatFs,%a2
	tst.l %a2
	jeq .L2195
	pea 5000.w
	clr.l %d0
	move.b 2(%a2),%d0
	lea ffmtx,%a0
	moveq #1,%d5
	move.l (%a0,%d0.l*4),-(%sp)
	jsr rt_sem_take
	addq.l #8,%sp
	cmp.l %d0,%d5
	jne .L2196
	move.l %a2,(%a3)
	move.b 1(%a2),%d0
	tst.b (%a2)
	jeq .L2168
	tst.b %d0
	jne .L2169
	move.b dstat,%d0
	btst #0,%d0
	jne .L2170
	and.l #255,%d2
	cmp.l %d2,%d5
	jcc .L2171
	move.w %d0,%ccr
	jne .L2171
	moveq #10,%d0
	jra .L2166
.L2169:
	clr.b (%a2)
.L2172:
	moveq #3,%d0
.L2166:
	movem.l (%sp),#31996
	lea (60,%sp),%sp
	rts
.L2170:
	clr.b (%a2)
.L2173:
	tst.l sd
	jne .L2174
	jsr sd_init
	tst.l %d0
	jeq .L2174
	moveq #3,%d0
	move.b %d0,dstat
	jra .L2172
.L2168:
	tst.b %d0
	jeq .L2173
	jra .L2172
.L2174:
	clr.l -(%sp)
	lea check_fs,%a4
	moveq #2,%d2
	clr.b %d1
	move.l %a2,-(%sp)
	move.b %d1,dstat
	jsr (%a4)
	addq.l #8,%sp
	cmp.l %d0,%d2
	jne .L2175
	move.l %a2,%d2
	lea (44,%sp),%a3
	move.l %a2,%d3
	add.l #506,%d2
	add.l #570,%d3
	move.l %a3,%a5
	lea ld_32,%a6
.L2176:
	move.l %d2,-(%sp)
	add.l #16,%d2
	jsr (%a6)
	addq.l #4,%sp
	move.l %d0,(%a5)+
	cmp.l %d2,%d3
	jne .L2176
	lea (60,%sp),%a6
.L2179:
	move.l (%a3)+,%d0
	tst.l %d0
	jeq .L2198
	move.l %d0,-(%sp)
	moveq #1,%d5
	move.l %a2,-(%sp)
	jsr (%a4)
	addq.l #8,%sp
	cmp.l %d0,%d5
	jcs .L2177
.L2182:
	clr.l %d0
	move.w 63(%a2),%d0
	subq.l #2,%d0
	tst.l %d0
	jne .L2183
	clr.l %d0
	clr.l %d3
	move.w 74(%a2),%d1
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	move.w %d0,%d3
	jne .L2184
	pea 88(%a2)
	jsr ld_32
	addq.l #4,%sp
	move.l %d0,%d3
.L2184:
	move.l 32(%a2),%a3
	move.b 68(%a2),%d0
	move.l %d3,28(%a2)
	move.w %d0,%a4
	move.b %d0,3(%a2)
	move.l %a4,%d0
	subq.l #1,%d0
	and.l #255,%d0
	lsr.l #1,%d0
	jne .L2183
	clr.l %d7
	move.b 65(%a2),%d7
	move.w %d7,10(%a2)
	tst.l %d7
	jeq .L2183
	move.l %d7,%d0
	subq.l #1,%d0
	and.l %d7,%d0
	tst.l %d0
	jne .L2183
	clr.l %d5
	move.w 69(%a2),%d6
	move.w %d6,%d5
	move.l %d6,%d0
	lsl.l #8,%d0
	lsr.l #8,%d5
	or.l %d0,%d5
	moveq #15,%d0
	and.l %d5,%d0
	move.w %d5,8(%a2)
	tst.w %d0
	jne .L2183
	clr.l %d1
	move.w 71(%a2),%d0
	move.w %d0,%d1
	lsl.l #8,%d0
	lsr.l #8,%d1
	or.l %d0,%d1
	clr.l %d0
	move.w %d1,%d0
	jne .L2185
	pea 84(%a2)
	jsr ld_32
	addq.l #4,%sp
.L2185:
	clr.l %d1
	move.w 66(%a2),%d4
	move.w %d4,%d1
	move.l %d4,%d2
	lsl.l #8,%d2
	lsr.l #8,%d1
	or.l %d2,%d1
	move.l %d1,%a0
	tst.w %d4
	jeq .L2183
	clr.l %d2
	move.w %a4,%d1
	move.b %d1,%d2
	muls.l %d3,%d2
	clr.l %d1
	move.w %a0,%d1
	move.l %d2,%a1
	clr.l %d2
	move.w %d5,%d2
	lsr.l #4,%d2
	move.l %d2,%a0
	add.l %d1,%a0
	add.l %a1,%a0
	cmp.l %d0,%a0
	jhi .L2183
	sub.l %a0,%d0
	move.l %d0,%d4
	divu.l %d7,%d4
	cmp.l %d0,%d7
	jhi .L2183
	cmp.l #268435445,%d4
	jhi .L2183
	cmp.l #65525,%d4
	jhi .L2199
	cmp.l #4085,%d4
	jhi .L2200
	moveq #1,%d2
.L2186:
	move.l %d1,%d0
	addq.l #2,%d4
	add.l %a3,%d0
	add.l %a3,%a0
	moveq #3,%d1
	move.l %d4,24(%a2)
	move.l %a3,36(%a2)
	move.l %d0,40(%a2)
	move.l %a0,48(%a2)
	cmp.l %d2,%d1
	jne .L2187
	clr.l %d0
	move.w 94(%a2),%d1
	move.w %d1,%d0
	lsl.l #8,%d1
	lsr.l #8,%d0
	or.l %d1,%d0
	or.l %d0,%d5
	tst.w %d5
	jne .L2183
	pea 96(%a2)
	jsr ld_32
	addq.l #4,%sp
	move.l %d4,%d1
	lsl.l #2,%d1
.L2188:
	move.l %d0,44(%a2)
	add.l #511,%d1
	moveq #9,%d0
	lsr.l %d0,%d1
	cmp.l %d1,%d3
	jcs .L2183
	moveq #-1,%d1
	moveq #3,%d0
	moveq #-128,%d5
	move.l %d1,20(%a2)
	move.b %d5,5(%a2)
	move.l %d1,16(%a2)
	cmp.l %d2,%d0
	jne .L2191
	clr.l %d0
	move.w 100(%a2),%d0
	cmp.l #256,%d0
	jne .L2191
	pea 1(%a3)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	tst.l %d0
	jne .L2191
	lea ld_32,%a3
	clr.b %d1
	move.b %d1,5(%a2)
	pea 52(%a2)
	jsr (%a3)
	addq.l #4,%sp
	cmp.l #1096897106,%d0
	jne .L2191
	pea 536(%a2)
	jsr (%a3)
	addq.l #4,%sp
	cmp.l #1631679090,%d0
	jne .L2191
	pea 560(%a2)
	jsr (%a3)
	addq.l #4,%sp
	cmp.l #-1437270016,%d0
	jne .L2191
	pea 540(%a2)
	jsr (%a3)
	addq.l #4,%sp
	move.l %d0,20(%a2)
	pea 544(%a2)
	jsr (%a3)
	addq.l #4,%sp
	move.l %d0,16(%a2)
.L2191:
	move.w Fsid,%d0
	move.b %d2,(%a2)
	addq.l #1,%d0
	move.w %d0,Fsid
	move.w %d0,6(%a2)
.L2171:
	clr.l %d0
	jra .L2166
.L2198:
	moveq #3,%d0
.L2177:
	cmp.l %a3,%a6
	jne .L2179
	subq.l #4,%d0
	tst.l %d0
	jne .L2183
	jra .L2193
.L2175:
	moveq #4,%d1
	cmp.l %d0,%d1
	jne .L2181
.L2193:
	moveq #1,%d0
	jra .L2166
.L2181:
	lsr.l #1,%d0
	jeq .L2182
.L2183:
	moveq #13,%d0
	jra .L2166
.L2199:
	moveq #3,%d2
	jra .L2186
.L2200:
	moveq #2,%d2
	jra .L2186
.L2187:
	tst.w %d6
	jeq .L2183
	move.l %d4,%d1
	add.l %a1,%d0
	moveq #2,%d5
	add.l %d1,%d1
	cmp.l %d2,%d5
	jeq .L2188
	add.l %d4,%d1
	moveq #1,%d5
	lsr.l #1,%d1
	and.l %d5,%d4
	add.l %d4,%d1
	jra .L2188
.L2194:
	moveq #11,%d0
	jra .L2166
.L2195:
	moveq #12,%d0
	jra .L2166
.L2196:
	moveq #15,%d0
	jra .L2166
	.size	mount_volume, .-mount_volume
	.section	.text.f_open,"ax",@progbits
	.align	2
	.type	f_open, @function
f_open:
	link.w %fp,#-88
	movem.l #15484,(%sp)
	move.l 16(%fp),%d5
	move.l 8(%fp),%a2
	move.b %d5,%d4
	tst.l %a2
	jeq .L2239
	clr.l %d6
	move.b %d5,%d6
	move.l %d6,-(%sp)
	pea -52(%fp)
	pea 12(%fp)
	jsr mount_volume
	move.l -52(%fp),%a3
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2240
	move.l %a3,(%a2)
	pea 512.w
	move.l %a3,-48(%fp)
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%d3
	tst.l %a0
	jne .L2225
	pea 17.w
	moveq #17,%d2
	move.l %a3,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
.L2222:
	move.l %d2,%d0
	movem.l -88(%fp),#15484
	unlk %fp
	rts
.L2225:
	move.l %a0,12(%a3)
	move.l 12(%fp),-(%sp)
	lea (-48,%fp),%a4
	move.l %a4,-(%sp)
	jsr follow_path
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2226
	tst.b -5(%fp)
	jlt .L2241
	moveq #17,%d1
	move.b -42(%fp),%d0
	and.l %d1,%d0
	tst.b %d0
	jne .L2242
	moveq #10,%d1
	cmp.l %d6,%d1
	jeq .L2229
	moveq #50,%d4
	jra .L2230
.L2226:
	moveq #4,%d0
	cmp.l %d2,%d0
	jne .L2227
	move.l %a4,-(%sp)
	jsr dir_register
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2227
	moveq #8,%d4
	or.l %d5,%d4
.L2229:
	move.l -20(%fp),%a0
	move.l #8540,%d0
	move.l %d0,14(%a0)
	move.l -20(%fp),%a0
	move.l %d0,22(%a0)
	move.l -20(%fp),%a5
	move.l %a5,-(%sp)
	move.b (%a3),-(%sp)
	subq.l #3,%sp
	jsr (ld_clust.isra.0)
	addq.l #8,%sp
	move.l %d0,%d5
	moveq #32,%d1
	move.b %d1,11(%a5)
	clr.l -(%sp)
	move.l -20(%fp),-(%sp)
	move.l %a3,-(%sp)
	jsr st_clust
	move.l -20(%fp),%a0
	lea (12,%sp),%sp
	moveq #1,%d0
	clr.l 28(%a0)
	move.b %d0,4(%a3)
	tst.l %d5
	jne .L2231
.L2232:
	moveq #64,%d1
	or.l %d1,%d4
.L2230:
	move.l -20(%fp),%a4
	move.l %a2,%d5
	add.l #44,%d5
	move.l 32(%a3),32(%a2)
	move.l %a4,36(%a2)
	move.l %a4,-(%sp)
	move.b (%a3),-(%sp)
	subq.l #3,%sp
	jsr (ld_clust.isra.0)
	addq.l #8,%sp
	move.l %d0,8(%a2)
	pea 28(%a4)
	jsr ld_32
	move.w 6(%a3),4(%a2)
	move.l %d0,12(%a2)
	clr.b %d0
	clr.l 40(%a2)
	move.b %d4,16(%a2)
	clr.l 28(%a2)
	move.b %d0,17(%a2)
	clr.l 20(%a2)
	move.l #512,(%sp)
	clr.l -(%sp)
	move.l %d5,-(%sp)
	jsr memset
	lea (12,%sp),%sp
	btst #5,%d4
	jne .L2233
.L2234:
	clr.l %d2
	jra .L2227
.L2231:
	move.l 32(%a3),%d6
	move.l %d5,-(%sp)
	move.l %a4,-(%sp)
	jsr (remove_chain.constprop.0)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2227
	move.l %d6,-(%sp)
	subq.l #1,%d5
	move.l %a3,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	move.l %d5,16(%a3)
	tst.l %d0
	jeq .L2232
.L2227:
	move.l %d3,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
	tst.l %d2
	jeq .L2238
.L2224:
	clr.l (%a2)
.L2238:
	move.l %d2,-(%sp)
	move.l %a3,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	jra .L2222
.L2233:
	move.l 12(%a2),%d4
	tst.l %d4
	jeq .L2234
	clr.l %d2
	moveq #9,%d1
	lea (get_fat.isra.0),%a4
	move.w 10(%a3),%d2
	move.l 8(%a2),%d0
	lsl.l %d1,%d2
	move.l %d4,20(%a2)
.L2235:
	cmp.l %d2,%d4
	jhi .L2237
	clr.l %d2
.L2236:
	move.l %d0,24(%a2)
	tst.l %d2
	jne .L2227
	move.l %d4,%d1
	and.l #511,%d1
	tst.l %d1
	jeq .L2234
	move.l %d0,-(%sp)
	move.l %a3,-(%sp)
	jsr clst2sect
	addq.l #8,%sp
	tst.l %d0
	jeq .L2246
	moveq #9,%d1
	lsr.l %d1,%d4
	add.l %d4,%d0
	move.l %d0,28(%a2)
	move.l %d0,-(%sp)
	clr.l %d0
	move.l %d5,-(%sp)
	move.b 1(%a3),%d0
	move.l %d0,-(%sp)
	jsr (disk_read.constprop.0)
	lea (12,%sp),%sp
	tst.l %d0
	sne %d0
	extb.l %d0
	move.l %d0,%d2
	neg.l %d2
	jra .L2227
.L2237:
	move.l %d0,-(%sp)
	move.l (%a2),-(%sp)
	sub.l %d2,%d4
	jsr (%a4)
	addq.l #8,%sp
	moveq #1,%d1
	cmp.l %d0,%d1
	jcc .L2244
	moveq #-1,%d1
	cmp.l %d0,%d1
	jne .L2235
	moveq #1,%d2
	jra .L2236
.L2244:
	moveq #2,%d2
	jra .L2236
.L2241:
	moveq #6,%d2
	jra .L2227
.L2242:
	moveq #7,%d2
	jra .L2227
.L2246:
	moveq #2,%d2
	jra .L2227
.L2240:
	move.l %d0,%d2
	jra .L2224
.L2239:
	moveq #9,%d2
	jra .L2222
	.size	f_open, .-f_open
	.section	.text.f_mount.constprop.0,"ax",@progbits
	.align	2
	.type	f_mount.constprop.0, @function
f_mount.constprop.0:
	link.w %fp,#-8
	move.l #.LC4,%d0
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	pea -4(%fp)
	move.b 15(%fp),%d2
	move.l %d0,-8(%fp)
	move.l %d0,-4(%fp)
	jsr get_ldnumber
	addq.l #4,%sp
	addq.l #1,%d0
	tst.l %d0
	jeq .L2265
	move.l FatFs,%a2
	tst.l %a2
	jeq .L2262
	move.l ffmtx,%a0
	clr.l FatFs
	tst.l %a0
	jeq .L2263
	tst.b 10(%a0)
	jeq .L2263
	move.l %a0,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
.L2263:
	clr.b (%a2)
	clr.l ffmtx
.L2262:
	move.l 8(%fp),%a2
	tst.l %a2
	jeq .L2264
	clr.w %d0
	move.w %d0,1(%a2)
	clr.l -(%sp)
	clr.l -(%sp)
	jsr rt_sem_init
	addq.l #8,%sp
	move.l %a0,ffmtx
	tst.l %a0
	jeq .L2266
	move.l %a2,FatFs
	clr.b (%a2)
.L2264:
	tst.b %d2
	jeq .L2267
	clr.l -(%sp)
	pea 8(%fp)
	pea -8(%fp)
	jsr mount_volume
	move.l %d0,%d2
	move.l %d0,-(%sp)
	move.l 8(%fp),-(%sp)
	jsr unlock_volume
	lea (20,%sp),%sp
.L2260:
	move.l %d2,%d0
	move.l -16(%fp),%d2
	move.l -12(%fp),%a2
	unlk %fp
	rts
.L2265:
	moveq #11,%d2
	jra .L2260
.L2266:
	moveq #2,%d2
	jra .L2260
.L2267:
	clr.l %d2
	jra .L2260
	.size	f_mount.constprop.0, .-f_mount.constprop.0
	.section	.text.f_unlink.isra.0,"ax",@progbits
	.align	2
	.type	f_unlink.isra.0, @function
f_unlink.isra.0:
	link.w %fp,#-152
	movem.l #15612,(%sp)
	pea 2.w
	pea -100(%fp)
	pea 8(%fp)
	jsr mount_volume
	move.l -100(%fp),%a2
	move.l %d0,%d2
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2278
	pea 512.w
	move.l %a2,-96(%fp)
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%d6
	tst.l %a0
	jne .L2279
	pea 17.w
.L2324:
	move.l %a2,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	movem.l -152(%fp),#15612
	unlk %fp
	rts
.L2279:
	move.l %a0,12(%a2)
	move.l 8(%fp),-(%sp)
	move.l %fp,%d7
	add.l #-96,%d7
	move.l %d7,-(%sp)
	jsr follow_path
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2281
	moveq #-96,%d1
	move.b -53(%fp),%d0
	and.l %d1,%d0
	tst.b %d0
	jne .L2302
	move.b -90(%fp),%d2
	btst #0,%d2
	jeq .L2282
.L2288:
	moveq #7,%d2
.L2281:
	move.l %d6,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
.L2278:
	move.l %d2,-(%sp)
	jra .L2324
.L2282:
	move.l -68(%fp),-(%sp)
	move.b (%a2),-(%sp)
	subq.l #3,%sp
	jsr (ld_clust.isra.0)
	addq.l #8,%sp
	move.l %d0,-112(%fp)
	btst #4,%d2
	jne .L2283
.L2286:
	move.l %d7,-(%sp)
	jsr dir_remove
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2281
	tst.l -112(%fp)
	jne .L2300
.L2301:
	move.l %a2,-(%sp)
	jsr sync_fs
	addq.l #4,%sp
	move.l %d0,%d2
	jra .L2281
.L2283:
	clr.l -(%sp)
	move.l -112(%fp),%d4
	pea -48(%fp)
	move.l %d4,-40(%fp)
	move.l %a2,-48(%fp)
	clr.l -24(%fp)
	jsr dir_sdi
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2281
	move.l -48(%fp),%a3
	moveq #4,%d2
	st %d5
	st %d3
	move.l -24(%fp),%a5
	move.b %d5,-101(%fp)
	move.l %a3,-108(%fp)
.L2285:
	tst.l %a5
	jne .L2299
	tst.l %d2
	jeq .L2288
	jra .L2286
.L2299:
	move.l %a5,-(%sp)
	move.l %a3,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2281
	move.l -20(%fp),%a1
	move.b (%a1),%d4
	jeq .L2286
	moveq #63,%d1
	move.b 11(%a1),%d0
	and.l %d1,%d0
	clr.l %d1
	move.b %d4,%d1
	move.b %d0,-42(%fp)
	cmp.l #229,%d1
	jeq .L2307
	moveq #46,%d5
	cmp.l %d1,%d5
	jeq .L2307
	clr.l %d5
	move.b %d0,%d5
	move.l %d5,%a0
	moveq #31,%d5
	and.l %d5,%d0
	subq.l #8,%d0
	tst.l %d0
	jeq .L2307
	moveq #15,%d0
	cmp.l %a0,%d0
	jne .L2288
	btst #6,%d4
	jeq .L2289
	moveq #-65,%d3
	move.b 13(%a1),%d5
	and.l %d4,%d3
	move.l -32(%fp),-4(%fp)
	move.b %d5,-101(%fp)
.L2290:
	tst.w 26(%a1)
	jne .L2307
	moveq #-65,%d0
	moveq #13,%d4
	move.l #LfnOfs,%d5
	and.l %d0,%d1
	moveq #1,%d0
	move.l 12(%a3),%a0
	subq.l #1,%d1
	muls.l %d4,%d1
.L2295:
	move.l %d5,%a4
	clr.l %d4
	move.b (%a4,%d2.l),%d4
	move.w (%a1,%d4.l),%d4
	tst.w %d0
	jeq .L2292
	cmp.l #255,%d1
	jhi .L2307
	clr.l %d0
	move.w %d4,%d0
	lsl.l #8,%d4
	lsr.l #8,%d0
	or.l %d0,%d4
	move.w %d4,%d0
	move.w %d4,(%a0,%d1.l*2)
	addq.l #1,%d1
.L2293:
	addq.l #1,%d2
	moveq #13,%d4
	cmp.l %d2,%d4
	jne .L2295
	move.b (%a1),%d2
	btst #6,%d2
	jeq .L2296
	tst.w %d0
	jeq .L2296
	cmp.l #255,%d1
	jhi .L2307
	clr.w %d5
	move.w %d5,(%a0,%d1.l*2)
.L2296:
	subq.l #1,%d3
.L2287:
	clr.l -(%sp)
	move.l -108(%fp),%a4
	pea -48(%fp)
	move.l %a5,-24(%fp)
	move.l %a4,-48(%fp)
	jsr dir_next
	move.l -48(%fp),%d1
	move.l %d0,%d2
	addq.l #8,%sp
	move.l -24(%fp),%a5
	move.l %d1,-108(%fp)
	tst.l %d0
	jeq .L2285
	moveq #4,%d4
	cmp.l %d0,%d4
	jne .L2281
	jra .L2286
.L2289:
	clr.l %d0
	move.b %d3,%d0
	cmp.l %d1,%d0
	jne .L2307
	clr.l %d4
	clr.l %d0
	move.b 13(%a1),%d4
	move.b -101(%fp),%d0
	cmp.l %d4,%d0
	jeq .L2290
.L2307:
	st %d3
	jra .L2287
.L2292:
	and.l #65535,%d4
	cmp.l #65535,%d4
	jeq .L2293
	jra .L2307
.L2300:
	move.l -112(%fp),-(%sp)
	move.l %d7,-(%sp)
	jsr (remove_chain.constprop.0)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2281
	jra .L2301
.L2302:
	moveq #6,%d2
	jra .L2281
	.size	f_unlink.isra.0, .-f_unlink.isra.0
	.section	.text.sd_release,"ax",@progbits
	.align	2
	.globl	sd_release
	.type	sd_release, @function
sd_release:
	jsr (lock.lto_priv.0)
	moveq #-1,%d0
	move.l #-2147482528,%a0
	clr.l sd
	clr.l -2147482524
	clr.l -2147482520
	move.l %d0,-2147482500
	move.l (%a0),%d0
	and.l #-196609,%d0
	bset #16,%d0
	move.l %d0,(%a0)
	clr.l sdh
	jra (unlock.lto_priv.0)
	.size	sd_release, .-sd_release
	.section	.text.usb_cable,"ax",@progbits
	.align	2
	.globl	usb_cable
	.type	usb_cable, @function
usb_cable:
	move.l -2147483648,%d0
	moveq #12,%d1
	lsr.l %d1,%d0
	moveq #1,%d1
	and.l %d1,%d0
	rts
	.size	usb_cable, .-usb_cable
	.section	.rodata.fs_mount.str1.1,"aMS",@progbits,1
.LC103:
	.string	"MBR: sin firma (%02x %02x)"
.LC104:
	.string	"FAT"
.LC105:
	.string	"MBR: sector 0 es FAT (sin particiones)"
.LC106:
	.string	"P%d tipo %02x %u+%u"
.LC107:
	.string	"FS: %s @%u, %u KB/clu"
.LC108:
	.string	"SD: escritura solo en %u..%u"
.LC109:
	.string	"FS: mount failed: %s"
	.section	.text.fs_mount,"ax",@progbits
	.align	2
	.globl	fs_mount
	.type	fs_mount, @function
fs_mount:
	lea (-24,%sp),%sp
	movem.l #3132,(%sp)
	pea 1.w
	pea fatfs
	jsr (f_mount.constprop.0)
	addq.l #8,%sp
	move.l %d0,%d3
	tst.l %d0
	seq %d0
	extb.l %d0
	neg.l %d0
	move.l %d0,mounted
	tst.b dstat.l
	jne .L2329
	pea (s0.0)
	pea 1.w
	clr.l -(%sp)
	jsr sd_read
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2329
	clr.l %d0
	clr.l %d1
	move.b s0.0+510,%d0
	move.b s0.0+511,%d1
	moveq #85,%d2
	cmp.l %d0,%d2
	jne .L2331
	cmp.l #170,%d1
	jeq .L2332
.L2331:
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC103
	jsr klog
	lea (12,%sp),%sp
.L2329:
	lea klog,%a2
	tst.l mounted
	jeq .L2338
	clr.l %d1
	clr.l %d4
	moveq #4,%d5
	move.w fatfs+10,%d1
	move.l fatfs+24,%d2
	subq.l #2,%d2
	muls.l %d1,%d2
	lsr.l #1,%d1
	move.b fatfs,%d0
	add.l fatfs+48,%d2
	move.b %d0,%d4
	move.l fatfs+36,%a0
	cmp.l %d4,%d5
	jcc .L2339
	clr.b %d0
.L2339:
	move.l %d1,-(%sp)
	and.l #255,%d0
	move.l %a0,-(%sp)
	lea (t.1),%a0
	move.l (%a0,%d0.l*4),-(%sp)
	pea .LC107
	jsr (%a2)
	move.l fatfs+36,%d0
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	pea .LC108
	move.l %d0,wr_lo
	move.l %d2,wr_hi
	jsr (%a2)
	lea (28,%sp),%sp
.L2327:
	move.l %d3,%d0
	movem.l (%sp),#3132
	lea (24,%sp),%sp
	rts
.L2332:
	pea 3.w
	lea memcmp,%a2
	pea .LC104
	pea s0.0+54
	jsr (%a2)
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2333
	pea 3.w
	pea .LC104
	pea s0.0+82
	jsr (%a2)
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2334
.L2333:
	pea .LC105
	jsr klog
	addq.l #4,%sp
	jra .L2329
.L2334:
	lea s0.0+450,%a2
	moveq #1,%d4
	lea klog,%a3
.L2337:
	clr.l %d1
	clr.l %d0
	move.b 5(%a2),%d1
	move.b 6(%a2),%d0
	moveq #24,%d5
	clr.l %d2
	move.b 9(%a2),%d2
	swap %d0
	clr.w %d0
	lsl.l #8,%d1
	lsl.l #8,%d2
	or.l %d0,%d1
	clr.l %d0
	move.b 4(%a2),%d0
	or.l %d0,%d1
	move.b 7(%a2),%d0
	lsl.l %d5,%d0
	or.l %d0,%d1
	clr.l %d0
	move.b 10(%a2),%d0
	swap %d0
	clr.w %d0
	or.l %d0,%d2
	clr.l %d0
	move.b 8(%a2),%d0
	or.l %d0,%d2
	move.b 11(%a2),%d0
	lsl.l %d5,%d0
	or.l %d0,%d2
	move.b (%a2),%d0
	jne .L2335
	move.l %d1,%d5
	or.l %d2,%d5
	jeq .L2336
.L2335:
	move.l %d2,-(%sp)
	and.l #255,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l %d4,-(%sp)
	pea .LC106
	jsr (%a3)
	lea (20,%sp),%sp
.L2336:
	addq.l #1,%d4
	lea (16,%a2),%a2
	moveq #5,%d0
	cmp.l %d4,%d0
	jne .L2337
	jra .L2329
.L2338:
	clr.l -(%sp)
	clr.l -(%sp)
	pea .LC108
	clr.l wr_lo
	clr.l wr_hi
	jsr (%a2)
	lea fr_names,%a0
	move.l (%a0,%d3.l*4),-(%sp)
	pea .LC109
	jsr (%a2)
	lea (20,%sp),%sp
	jra .L2327
	.size	fs_mount, .-fs_mount
	.section	.rodata.usb_off.str1.1,"aMS",@progbits,1
.LC110:
	.string	"USB: tarjeta -> kernel"
	.section	.text.usb_off,"ax",@progbits
	.align	2
	.type	usb_off, @function
usb_off:
	move.l %a3,-(%sp)
	lea gpio1_out_modify,%a3
	move.l %a2,-(%sp)
	pea 128.w
	lea delay_ms,%a2
	clr.l -(%sp)
	jsr (%a3)
	pea 2.w
	jsr (%a2)
	clr.l -(%sp)
	pea 64.w
	jsr (%a3)
	pea 50.w
	jsr (%a2)
	pea .LC110
	clr.l on
	jsr klog
	jsr sd_init
	lea (28,%sp),%sp
	tst.l %d0
	jne .L2348
	move.l (%sp)+,%a2
	move.l (%sp)+,%a3
	jra fs_mount
.L2348:
	move.l (%sp)+,%a2
	move.l (%sp)+,%a3
	rts
	.size	usb_off, .-usb_off
	.section	.rodata.fs_unmount.str1.1,"aMS",@progbits,1
.LC111:
	.string	"FS: desmontada"
	.section	.text.fs_unmount,"ax",@progbits
	.align	2
	.globl	fs_unmount
	.type	fs_unmount, @function
fs_unmount:
	move.l %a2,-(%sp)
	lea klog,%a2
	tst.l mounted
	jeq .L2351
	pea .LC111
	jsr (%a2)
	clr.l -(%sp)
	clr.l -(%sp)
	jsr (f_mount.constprop.0)
	lea (12,%sp),%sp
	clr.l mounted
.L2351:
	clr.l -(%sp)
	clr.l -(%sp)
	pea .LC108
	clr.l wr_lo
	clr.l wr_hi
	jsr (%a2)
	lea (12,%sp),%sp
	move.l (%sp)+,%a2
	rts
	.size	fs_unmount, .-fs_unmount
	.section	.rodata.sys_shutdown.str1.1,"aMS",@progbits,1
.LC112:
	.string	"Shutting down..."
.LC113:
	.string	"apagando"
	.section	.text.sys_shutdown,"ax",@progbits
	.align	2
	.type	sys_shutdown, @function
sys_shutdown:
	tst.l on
	jeq .L2354
	jsr usb_off
	tst.l mounted
	jeq .L2354
	moveq #2,%d0
	move.l %d0,storage_state
.L2354:
	pea 3.w
	jsr (led_set.constprop.0)
	jsr gfx_clear
	pea .LC112
	pea 28.w
	pea 30.w
	jsr gfx_text
	jsr lcd_flush
	pea .LC113
	jsr klog
	clr.l (running.lto_priv.1)
	jsr fs_unmount
	pea 300.w
	jsr delay_ms
	jsr hw_power_off
	.size	sys_shutdown, .-sys_shutdown
	.section	.rodata.leave_kernel.str1.1,"aMS",@progbits,1
.LC114:
	.string	"reinicio"
	.section	.text.leave_kernel,"ax",@progbits
	.align	2
	.type	leave_kernel, @function
leave_kernel:
	move.l %a2,-(%sp)
	move.l %d2,-(%sp)
	tst.l on
	jeq .L2358
	jsr usb_off
	tst.l mounted
	jeq .L2358
	moveq #2,%d0
	move.l %d0,storage_state
.L2358:
	pea 3.w
	lea (leave_step.isra.0),%a2
	jsr (led_set.constprop.0)
	jsr (%a2)
	pea .LC114
	jsr klog
	clr.l (running.lto_priv.1)
	jsr (%a2)
	jsr fs_unmount
	jsr (%a2)
	move.l (mtx.lto_priv.1),%d0
	addq.l #8,%sp
	tst.l %d0
	jeq .L2362
	pea 1000.w
	move.l %d0,-(%sp)
	jsr rt_sem_take
	addq.l #8,%sp
	moveq #1,%d1
	cmp.l %d0,%d1
	seq %d2
	extb.l %d2
	neg.l %d2
.L2360:
	clr.l sd
	jsr (sdh_to_idle.isra.0)
	tst.l %d2
	jeq .L2361
	jsr (unlock.lto_priv.0)
.L2361:
	jsr (%a2)
	pea 300.w
	jsr delay_ms
	jsr (%a2)
	pea 500.w
	jsr (qspi_lock.isra.0)
	addq.l #8,%sp
	move.l (%sp)+,%d2
	move.l (%sp)+,%a2
	rts
.L2362:
	clr.l %d2
	jra .L2360
	.size	leave_kernel, .-leave_kernel
	.section	.rodata.fs_log_append.str1.1,"aMS",@progbits,1
.LC115:
	.string	"---- %s %s, %u lines logged ----\r\n"
	.section	.text.fs_log_append,"ax",@progbits
	.align	2
	.globl	fs_log_append
	.type	fs_log_append, @function
fs_log_append:
	lea (-584,%sp),%sp
	movem.l #3196,(%sp)
	tst.l mounted
	jeq .L2377
	pea 50.w
	move.l 592(%sp),-(%sp)
	move.l %sp,%d4
	add.l #36,%d4
	move.l total,%d3
	move.l %d4,-(%sp)
	jsr f_open
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2366
	cmp.l #200,%d3
	jls .L2369
	move.l #200,%d3
.L2369:
	move.l total,-(%sp)
	lea fput,%a2
	pea .LC57
	clr.l %d6
	pea .LC58
	move.l #200,%d5
	pea .LC115
	lea stamps,%a3
	move.l %d4,-(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d2
.L2370:
	cmp.l %d6,%d3
	jgt .L2372
.L2376:
	move.l %d4,-(%sp)
	jsr f_close
	addq.l #4,%sp
	tst.l %d2
	jne .L2373
.L2366:
	movem.l (%sp),#3196
	lea (584,%sp),%sp
	rts
.L2372:
	tst.l %d2
	jne .L2376
	move.l total,%d0
	cmp.l #200,%d0
	jcc .L2371
	move.l %d5,%d0
.L2371:
	add.l #-200,%d0
	add.l %d6,%d0
	move.l #200,%d2
	addq.l #1,%d6
	remu.l %d2,%d1:%d0
	move.l #1000,%d2
	move.l (%a3,%d1.l*4),%d0
	mulu.w #40,%d1
	add.l #lines,%d1
	move.l %d1,-(%sp)
	remu.l %d2,%d1:%d0
	divu.l %d2,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC10
	move.l %d4,-(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
	move.l %d0,%d2
	jra .L2370
.L2373:
	move.l %d2,%d0
	jra .L2366
.L2377:
	moveq #3,%d0
	jra .L2366
	.size	fs_log_append, .-fs_log_append
	.section	.rodata.sys_task.str1.1,"aMS",@progbits,1
.LC116:
	.string	"no scan"
.LC117:
	.string	"dma"
.LC118:
	.string	"null"
.LC119:
	.string	"NO"
.LC120:
	.string	"UART ERR"
.LC121:
	.string	"ERROR"
.LC122:
	.string	"%s / k%s"
.LC123:
	.string	"rt 2.4"
.LC124:
	.string	"Scheduler"
.LC125:
	.string	"Panel"
.LC126:
	.string	"DSP..."
.LC127:
	.string	"Audio"
.LC128:
	.string	"dsp: ocupado (tipo %d)"
.LC129:
	.string	"dsp propio: %u B err %d ack %d %ums latidos %u/500ms"
.LC130:
	.string	"audio s%d: out %u in %u"
.LC131:
	.string	"audio: dsp %s -> %s"
.LC132:
	.string	"audio"
.LC133:
	.string	"%s: IIS %04x %04x %04x %04x"
.LC134:
	.string	" EBU %08x DIN %08x"
.LC135:
	.string	" GLOB %04x IEN %08x"
.LC136:
	.string	" ISTAT %08x"
.LC137:
	.string	" DMA rt %08x cf %02x mp %02x"
.LC138:
	.string	" D0 %08x s%02x b%u"
.LC139:
	.string	" D1 %08x s%02x b%u"
.LC140:
	.string	" irq %u/%u und %u"
.LC141:
	.string	" err d%u t%u k%u"
.LC142:
	.string	"dspfx rt %uB %ums %s"
.LC143:
	.string	"dspfx snd irq%u st%u"
.LC144:
	.string	"dspfx lat %dfr %dms mute%d"
.LC145:
	.string	"dspfx runtime %s st%u rx%u"
.LC146:
	.string	"fx %.8s %uB %ums %s"
.LC147:
	.string	"%s dsp %s"
.LC148:
	.string	"..."
.LC149:
	.string	"SD"
.LC150:
	.string	"%s %d"
.LC151:
	.string	"%s %uMB"
.LC152:
	.string	"ok @%u"
.LC153:
	.string	"/AUDIO.LOG"
.LC154:
	.string	"AUDIO.LOG: %s"
.LC155:
	.string	"app start"
.LC156:
	.string	"app returned"
	.section	.text.sys_task,"ax",@progbits
	.align	2
	.type	sys_task, @function
sys_task:
	link.w %fp,#-120
	movem.l #15612,(%sp)
	jsr gfx_clear
	pea .LC57
	move.l %fp,%d6
	add.l #-48,%d6
	move.l #snprintf,%d4
	move.l %d4,%a0
	lea boot_line,%a3
	lea delay_ms,%a4
	moveq #10,%d2
	move.l appname,-(%sp)
	pea .LC122
	pea 24.w
	move.l %d6,-(%sp)
	jsr (%a0)
	move.l %d6,-(%sp)
	jsr ui_title
	pea .LC123
	pea .LC124
	pea 1.w
	jsr (%a3)
	lea (36,%sp),%sp
	pea 30.w
	jsr (%a4)
	move.l scans,%d1
	addq.l #4,%sp
	move.l #.LC116,%d0
	cmp.l %d1,%d2
	jcc .L2380
	move.l #.LC21,%d0
.L2380:
	move.l %d0,-(%sp)
	pea .LC125
	move.l #27536,%d3
	pea 2.w
	move.l #35216,%d5
	move.l #25488,%d2
	jsr (%a3)
	pea .LC126
	move.l #32912,%d7
	pea .LC127
	pea 5.w
	jsr (%a3)
	move.w #6108,%a0
	move.l #328364,%a1
	move.l #536870912,%d0
	move.l #16436,%d1
	move.l %d3,-2147483632
	move.l #33168,%d3
	move.l %d5,-2147483628
	move.l #327852,%d5
	move.l %d7,-2147483624
	move.l %d7,-2147483620
	move.w %a0,-2147483442
	moveq #32,%d7
	move.l %a1,-2147483600
	move.l %d0,-2147483608
	move.l %d1,-2147483616
	move.l %d2,-2147483632
	clr.b %d2
	move.l %d3,-2147483628
	move.l #dsp_own_end,%d3
	move.l %d5,-2147483600
	pea 100.w
	sub.l #dsp_own,%d3
	moveq #-35,%d5
	jsr (%a4)
	move.l -2147483452,%d0
	lea (28,%sp),%sp
	move.l %d0,dsp+24
	move.l -2147483456,%d0
	move.l %d0,dsp+28
	moveq #48,%d0
	moveq #16,%d1
	move.b %d7,1073742280
	move.b %d0,1073742280
	move.b %d1,1073742280
	moveq #19,%d7
	move.b %d2,1073742292
	moveq #7,%d0
	move.b %d5,1073742276
	move.l #4114,%d5
	move.b %d7,1073742272
	move.b %d0,1073742272
	move.b %d2,1073742296
	moveq #6,%d1
	moveq #5,%d2
	move.b %d1,1073742300
	move.b %d2,1073742280
	move.l %d5,-2147483456
	move.l rt_ticks,%d5
	move.l rt_ticks,%d1
.L2381:
	move.l -2147483648,%d0
	btst #1,%d0
	jeq .L2383
	moveq #2,%d7
	move.l %d7,-2147483456
	move.l rt_ticks,%d0
	sub.l %d1,%d0
	cmp.l #1000,%d0
	jls .L2381
	clr.l -(%sp)
	pea .LC128
	jsr klog
	addq.l #8,%sp
.L2382:
	clr.l %d7
	lea (put.lto_priv.1),%a2
	clr.b %d0
	clr.w %d2
	move.l %d3,-23(%fp)
	move.b %d0,-24(%fp)
.L2388:
	and.l #255,%d0
	move.l %d0,-(%sp)
	jsr (%a2)
	addq.l #4,%sp
	tst.l %d0
	jeq .L2385
.L2389:
	moveq #-1,%d0
.L2386:
	move.l rt_ticks,%d2
	lea dsp_poll_rx,%a2
	move.l %d0,dsp+4
.L2394:
	move.l -2147483456,%d0
	btst #12,%d0
	jeq .L2392
	move.w #4096,%a0
	moveq #1,%d0
	move.l %a0,-2147483456
.L2393:
	move.l rt_ticks,%d1
	sub.l %d5,%d1
	move.l %d1,dsp+20
	moveq #2,%d1
	move.b %d0,dsp+8
	move.l %d1,-2147483456
	move.l rt_ticks,%a0
	clr.l dsp+140
.L2396:
	move.l rt_ticks,%d1
	sub.l %a0,%d1
	cmp.l #499,%d1
	jls .L2397
	move.l dsp+4,%d1
	move.l dsp+140,%a0
	tst.l %d1
	jne .L2459
	tst.l %d0
	jeq .L2459
	tst.l %a0
	sne %d2
	extb.l %d2
	neg.l %d2
.L2398:
	move.l %a0,-(%sp)
	move.l dsp+20,-(%sp)
	lea klog,%a2
	move.l %d0,-(%sp)
	move.l %d1,-(%sp)
	move.l %d3,-(%sp)
	pea .LC129
	clr.l %d3
	move.l %d2,dsp
	jsr (%a2)
	pea 100.w
	jsr (%a4)
	clr.l -56(%fp)
	move.l -56(%fp),%d0
	jsr dma_start
	pea 20.w
	jsr (%a4)
	lea (28,%sp),%sp
	clr.l (%sp)
	pea 128.w
	jsr gpio_out_modify
	addq.l #8,%sp
.L2402:
	moveq #1,%d5
	cmp.l %d3,%d5
	jne .L2399
.L2498:
	jsr dma_out_kick
.L2400:
	pea 100.w
	move.l audio_irqs,%d5
	move.l audio_in_irqs,%d7
	jsr (%a4)
	move.l audio_in_irqs,%d1
	sub.l %d7,%d1
	move.l audio_irqs,%d0
	sub.l %d5,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l %d3,-(%sp)
	pea .LC130
	jsr (%a2)
	move.l audio_irqs,%d0
	lea (20,%sp),%sp
	sub.l %d5,%d0
	moveq #20,%d1
	cmp.l %d0,%d1
	jcs .L2401
	addq.l #1,%d3
	moveq #3,%d5
	cmp.l %d3,%d5
	jne .L2402
.L2401:
	moveq #3,%d7
	move.l #.LC118,%d1
	cmp.l %d3,%d7
	sne %d0
	extb.l %d0
	neg.l %d0
	move.l %d0,hw
	cmp.l %d3,%d7
	jeq .L2403
	move.l #.LC117,%d1
.L2403:
	moveq #1,%d3
	move.l #.LC21,%d0
	cmp.l %d2,%d3
	jeq .L2404
	move.l #.LC119,%d0
.L2404:
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC131
	jsr (%a2)
	move.l -2147483620,%a1
	move.l -2147483624,%a0
	move.l -2147483628,%d1
	move.l -2147483632,%d0
	move.w %a1,-(%sp)
	clr.w -(%sp)
	move.w %a0,-(%sp)
	clr.w -(%sp)
	move.w %d1,-(%sp)
	clr.w -(%sp)
	move.w %d0,-(%sp)
	clr.w -(%sp)
	pea .LC132
	pea .LC133
	jsr (%a2)
	move.l -2147483600,%d1
	lea (32,%sp),%sp
	move.l -2147483616,%d0
	move.l %d1,(%sp)
	move.l %d0,-(%sp)
	pea .LC134
	jsr (%a2)
	move.l -2147483500,%d1
	move.w -2147483442,%d0
	move.l %d1,-(%sp)
	move.w %d0,-(%sp)
	clr.w -(%sp)
	pea .LC135
	jsr (%a2)
	move.l -2147483496,%d0
	move.l %d0,-(%sp)
	pea .LC136
	jsr (%a2)
	lea (32,%sp),%sp
	move.b 1073741836,%d1
	move.b -2147483489,%d0
	move.l -2147483256,%a0
	and.l #255,%d1
	and.l #255,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l %a0,-(%sp)
	pea .LC137
	jsr (%a2)
	move.l b24,%d3
	lea (16,%sp),%sp
	move.l #1073742604,%a0
	tst.l %d3
	jeq .L2405
	move.l (%a0),%d0
	and.l #16777215,%d0
.L2406:
	move.b 1073742608,%d1
	move.l 1073742600,%a0
	and.l #255,%d1
	move.l %d0,-(%sp)
	move.l %d1,-(%sp)
	move.l %a0,-(%sp)
	pea .LC138
	jsr (%a2)
	lea (16,%sp),%sp
	move.l #1073742668,%a0
	tst.l %d3
	jeq .L2407
	move.l (%a0),%d0
	and.l #16777215,%d0
.L2408:
	move.b 1073742672,%d1
	move.l 1073742664,%a0
	and.l #255,%d1
	move.l %d0,-(%sp)
	move.l %d1,-(%sp)
	move.l %a0,-(%sp)
	pea .LC139
	jsr (%a2)
	move.l audio_underruns,%a0
	move.l audio_in_irqs,%d1
	move.l %a0,-(%sp)
	move.l audio_irqs,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC140
	jsr (%a2)
	move.l audio_kicks,%a0
	lea (28,%sp),%sp
	move.l audio_txerr,%d1
	move.l %a0,(%sp)
	move.l audio_dmaerr,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC141
	jsr (%a2)
	pea 6.w
	pea 768.w
	pea audio_stack
	clr.l -(%sp)
	pea .LC132
	pea audio_task
	pea audio_tcb
	clr.l -52(%fp)
	move.l -52(%fp),%d0
	clr.l audio_underruns
	jsr rt_create
	lea (44,%sp),%sp
	move.l %a0,task
	tst.l hw
	jeq .L2409
	moveq #1,%d5
	cmp.l %d2,%d5
	jne .L2409
	move.l %d5,klog_uart_off
	move.l #dsp_fxrt_end,%d2
	sub.l #dsp_fxrt,%d2
	tst.l q_on
	jne .L2411
	clr.l (q_w.lto_priv.1)
	move.l kernel_vbr,%a0
	clr.l (q_r.lto_priv.1)
	lea dspfx_uart_isr,%a1
	clr.b %d7
	moveq #-108,%d0
	move.b %d7,1073742292
	move.l %a1,116(%a0)
	move.l #1073741892,%a0
	move.b %d0,1073741904
	move.l (%a0),%d0
	bclr #12,%d0
	move.l %d0,(%a0)
	move.l %d5,q_on
.L2411:
	move.b 1073742276,%d0
	btst #0,%d0
	jne .L2412
	move.l %d2,-21(%fp)
	lea dsp_fxrt,%a0
	moveq #76,%d3
	move.w #-23206,%d1
	move.l #7385088,%d5
	move.b %d3,-22(%fp)
	clr.w %d0
	move.w %d1,-24(%fp)
	move.l %d5,-17(%fp)
	clr.l %d1
.L2413:
	cmp.l %d2,%d1
	jne .L2414
	pea 11.w
	lea tx,%a5
	pea -24(%fp)
	move.l #tx_done,%d3
	move.l rt_ticks,%d5
	move.w %d0,-61(%fp)
	jsr (%a5)
	addq.l #8,%sp
	tst.l %d0
	jeq .L2415
.L2417:
	move.l #.LC120,%d0
.L2416:
	move.l rt_ticks,%d1
	sub.l %d5,%d1
	lea dspfx_mode,%a5
	move.l %d0,-(%sp)
	move.l %d1,-(%sp)
	move.l %d2,-(%sp)
	pea .LC142
	jsr (%a2)
	move.l audio_send_storm,%d1
	move.l audio_send_irqs,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC143
	jsr (%a2)
	pea 20.w
	jsr (%a4)
	lea (32,%sp),%sp
	pea 300.w
	jsr audio_fx_calibrate
	pea 1.w
	move.l %d0,%d2
	moveq #1,%d0
	move.l %d0,dspfx
	jsr (%a5)
	move.l %d3,%a0
	jsr (%a0)
	pea 5.w
	jsr (%a4)
	pea 150.w
	jsr audio_fx_calibrate
	lea (16,%sp),%sp
	move.l %d2,%d1
	not.l %d1
	lea dspfx,%a1
	and.l %d0,%d1
	move.l %d2,dspfx+16
	add.l %d1,%d1
	subx.l %d1,%d1
	neg.l %d1
	move.l %d1,(%a1)
	tst.l %d2
	jle .L2462
	move.l #1000,%d1
	muls.l %d2,%d1
	move.l #44100,%d7
	add.l #22050,%d1
	divs.l %d7,%d1
.L2418:
	move.l %d0,-(%sp)
	move.l %d1,-(%sp)
	move.l %d2,-(%sp)
	pea .LC144
	jsr (%a2)
	move.l dspfx+948,%a0
	lea (16,%sp),%sp
	move.l #.LC119,%d0
	move.l dspfx+944,%d1
	tst.l dspfx
	jeq .L2419
	move.l #.LC21,%d0
.L2419:
	move.l %a0,-(%sp)
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC145
	jsr (%a2)
	lea (16,%sp),%sp
	tst.l dspfx
	jne .L2420
	clr.l ret_gain
.L2409:
	move.l #.LC119,%d1
	tst.l dsp
	jeq .L2446
	move.l #.LC21,%d1
.L2446:
	move.l #.LC118,%d0
	tst.l hw
	jeq .L2447
	move.l #.LC117,%d0
.L2447:
	move.l %d1,-(%sp)
	move.l %d4,%a0
	move.l %fp,%d2
	add.l #-24,%d2
	move.l %d0,-(%sp)
	pea .LC147
	pea 24.w
	move.l %d6,-(%sp)
	jsr (%a0)
	move.l %d6,-(%sp)
	pea .LC127
	pea 5.w
	jsr (%a3)
	lea (28,%sp),%sp
	move.l #.LC148,(%sp)
	pea .LC149
	pea 3.w
	jsr (%a3)
	jsr sd_init
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2448
	move.l sdh+12,%d1
	tst.l %d1
	jne .L2449
	move.l #.LC89,%d1
.L2449:
	move.l %d0,-(%sp)
	move.l %d4,%a1
	move.l %d1,-(%sp)
	pea .LC150
	pea 24.w
	move.l %d2,-(%sp)
	jsr (%a1)
	move.l %d2,-(%sp)
	pea .LC149
	pea 3.w
	jsr (%a3)
	move.l storage_gen,%d0
	addq.l #1,%d0
	lea (32,%sp),%sp
	clr.l storage_state
	move.l %d0,storage_gen
.L2453:
	moveq #2,%d0
	cmp.l storage_state.l,%d0
	jne .L2454
	pea .LC153
	moveq #19,%d2
	jsr fs_log_append
	addq.l #4,%sp
	move.l #.LC89,%d1
	cmp.l %d0,%d2
	jlt .L2455
	lea fr_names,%a0
	move.l (%a0,%d0.l*4),%d1
.L2455:
	move.l %d1,-(%sp)
	pea .LC154
	jsr (%a2)
	addq.l #8,%sp
.L2454:
	moveq #13,%d3
	moveq #1,%d5
	moveq #1,%d7
	move.l -2147483472,%d0
	lsr.l %d3,%d0
	pea .LC155
	and.l %d5,%d0
	eor.l %d0,%d7
	move.l %d7,power_seen_up
	jsr (%a2)
	move.l app_entry,%a0
	jsr (%a0)
	pea .LC156
	jsr panic
.L2383:
	move.w #512,%a0
	move.l %a0,-2147483456
	jra .L2382
.L2385:
	addq.l #1,%d7
	moveq #5,%d1
	cmp.l %d7,%d1
	jeq .L2457
	clr.l %d1
	move.b -24(%fp,%d7.l),%d0
	move.b %d0,%d1
	add.l %d2,%d1
	move.w %d1,%d2
	jra .L2388
.L2390:
	clr.l %d0
	move.b (%a5,%d7.l),%d0
	add.l %d0,%d2
	move.l %d0,-(%sp)
	jsr (%a2)
	addq.l #4,%sp
	tst.l %d0
	jne .L2389
	addq.l #1,%d7
.L2387:
	cmp.l %d3,%d7
	jne .L2390
	move.l %d2,%d0
	lsr.l #8,%d0
	and.l #255,%d0
	move.l %d0,-(%sp)
	jsr (%a2)
	addq.l #4,%sp
	tst.l %d0
	jne .L2389
	move.l %d2,%d7
	and.l #255,%d7
	move.l %d7,-(%sp)
	jsr (%a2)
	addq.l #4,%sp
	tst.l %d0
	jne .L2389
.L2391:
	move.b 1073742276,%d1
	move.w %d1,%ccr
	jpl .L2391
	jra .L2386
.L2457:
	clr.l %d7
	lea dsp_own,%a5
	jra .L2387
.L2392:
	jsr (%a2)
	move.l rt_ticks,%d0
	sub.l %d2,%d0
	cmp.l #1499,%d0
	jls .L2394
	clr.l %d0
	jra .L2393
.L2397:
	move.l -2147483456,%d1
	btst #1,%d1
	jeq .L2396
	moveq #2,%d2
	addq.l #1,dsp+140
	move.l %d2,-2147483456
	jra .L2396
.L2459:
	clr.l %d2
	jra .L2398
.L2399:
	moveq #2,%d7
	cmp.l %d3,%d7
	jne .L2400
	move.l #34960,%a0
	move.l #32912,%a1
	move.l %a0,-2147483628
	move.l %a1,-2147483628
	clr.l -2147483532
	jra .L2498
.L2405:
	move.w (%a0),%d0
	and.l #65535,%d0
	jra .L2406
.L2407:
	move.w (%a0),%d0
	and.l #65535,%d0
	jra .L2408
.L2412:
	move.b 1073742284,%d0
	jra .L2411
.L2414:
	clr.l %d3
	move.b (%a0,%d1.l),%d3
	addq.l #1,%d1
	add.l %d3,%d0
	jra .L2413
.L2415:
	move.l %d2,-(%sp)
	pea dsp_fxrt
	jsr (%a5)
	addq.l #8,%sp
	tst.l %d0
	jne .L2417
	pea 2.w
	pea -61(%fp)
	jsr (%a5)
	addq.l #8,%sp
	tst.l %d0
	jne .L2417
	move.l %d3,%a0
	jsr (%a0)
	tst.l %d0
	jne .L2417
	move.l #.LC21,%d0
	jra .L2416
.L2462:
	clr.l %d1
	jra .L2418
.L2420:
	clr.l -(%sp)
	lea dspfx_info,%a4
	jsr (%a5)
	clr.l -(%sp)
	jsr (%a4)
	addq.l #8,%sp
	move.l %a0,%a5
	tst.l %a0
	jeq .L2409
	tst.l dspfx
	jeq .L2409
	move.l 36(%a0),%d0
	move.l #fx_reverb_end,%d1
	sub.l #fx_reverb,%d1
	move.l #cmd.lto_priv.1,%d5
	move.l %d1,-72(%fp)
	clr.l ret_gain
	cmp.l dspfx+8.l,%d0
	jle .L2422
	pea 1.w
	move.l %d5,%a0
	pea -59(%fp)
	pea 3.w
	move.b %d0,-59(%fp)
	and.l #255,%d0
	move.l %d0,dspfx+8
	jsr (%a0)
	move.l %d3,%a1
	jsr (%a1)
	pea 15.w
	jsr delay_ms
	lea (16,%sp),%sp
.L2422:
	move.l %d5,%a0
	move.l -72(%fp),-(%sp)
	pea fx_reverb
	pea 1.w
	move.l rt_ticks,%d2
	jsr (%a0)
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2464
	move.l %d3,%a1
	jsr (%a1)
	move.l %d0,%d7
.L2423:
	move.l rt_ticks,%d0
	pea 15.w
	sub.l %d2,%d0
	move.l -72(%fp),%d1
	move.l %d0,dspfx+956
	move.l %d1,dspfx+960
	jsr delay_ms
	addq.l #4,%sp
	tst.l %d7
	jne .L2424
	clr.l %d0
	move.b 35(%a5),%d0
	moveq #1,%d2
	lsr.l #4,%d0
	and.l %d2,%d0
	clr.l dspfx+4
.L2425:
	clr.l -(%sp)
	move.l %d0,send_mux
	jsr defaults
	pea 64.w
	pea dspfx+84
	pea dspfx+20
	jsr memcpy
	lea (16,%sp),%sp
	tst.l %d7
	jeq .L2426
.L2431:
	move.l dspfx+12,%d0
	cmp.l #128,%d0
	jlt .L2427
	moveq #127,%d0
.L2428:
	move.l dspfx,%d1
	move.l %d0,dspfx+12
	tst.l %d1
	jne .L2429
.L2430:
	move.l %d1,ret_gain
	move.l #.LC21,%d0
	tst.l %d7
	jeq .L2445
	move.l #.LC121,%d0
.L2445:
	move.l %d0,-(%sp)
	move.l dspfx+956,-(%sp)
	move.l -72(%fp),-(%sp)
	pea 8(%a5)
	pea .LC146
	jsr (%a2)
	lea (20,%sp),%sp
	jra .L2409
.L2464:
	moveq #-1,%d7
	jra .L2423
.L2424:
	moveq #-1,%d3
	clr.l %d0
	move.l %d3,dspfx+4
	jra .L2425
.L2427:
	tst.l %d0
	jge .L2428
	clr.l %d0
	jra .L2428
.L2426:
	move.l dspfx+4,-(%sp)
	jsr (%a4)
	addq.l #4,%sp
	move.l %a0,-68(%fp)
	tst.l %a0
	jeq .L2431
	tst.l dspfx
	jeq .L2431
	clr.l %d2
.L2432:
	move.l -68(%fp),%a1
	cmp.l 28(%a1),%d2
	jcc .L2431
	move.l dspfx+4,%d3
	move.l %d3,-(%sp)
	jsr dspfx_info
	addq.l #4,%sp
	move.l %a0,%a4
	tst.l %a0
	jeq .L2433
	tst.l %d2
	jlt .L2433
	move.l 28(%a0),%a1
	cmp.l %d2,%a1
	jle .L2433
	move.l %d3,%d0
	move.l %d2,%a0
	lsl.l #5,%d0
	lea 42(%a0,%d0.l),%a0
	move.l %a0,%d0
	lea dspfx,%a0
	move.w (%a0,%d0.l*2),%a0
	moveq #20,%d0
	muls.l %d2,%d0
	move.l %a0,-80(%fp)
	move.b 55(%a4,%d0.l),%d1
	btst #0,%d1
	jeq .L2434
	moveq #11,%d1
	cmp.l %d3,%d1
	jlt .L2435
	lea (55,%a4),%a0
	clr.l %d5
.L2441:
	lea (20,%a0),%a0
	move.b -20(%a0),%d1
	btst #1,%d1
	jeq .L2436
	moveq #11,%d1
	cmp.l %d3,%d1
	jcs .L2435
	moveq #32,%d1
	cmp.l %d5,%d1
	jeq .L2435
	move.l %d3,-(%sp)
	lsl.l #5,%d3
	move.l %d0,-76(%fp)
	jsr defaults
	move.l -76(%fp),%d0
	move.l %d5,%a1
	addq.l #4,%sp
	lea 42(%a1,%d3.l),%a0
	lea dspfx,%a1
	moveq #11,%d3
	move.w (%a1,%a0.l*2),%a0
	move.l %a0,%d1
	subq.l #1,%d1
	cmp.l %d1,%d3
	jcs .L2440
	lea sync_q24,%a1
	clr.l %d1
	move.b (%a1,%a0.l),%d1
	moveq #120,%d5
	mulu.w #2500,%d1
	move.w 48(%a4,%d0.l),%a0
	divu.l %d5,%d1
	cmp.l %d1,%a0
	jle .L2438
	move.l %a0,%d1
.L2438:
	move.w 50(%a4,%d0.l),%a0
	cmp.l %d1,%a0
	jge .L2439
	move.l %a0,%d1
.L2439:
	tst.l %d1
	jgt .L2465
.L2440:
	move.b 55(%a4,%d0.l),%d0
	btst #0,%d0
	jeq .L2434
.L2435:
	move.l dspfx+16,%d0
	tst.l %d0
	jle .L2466
	move.l #1000,%d1
	muls.l %d1,%d0
	move.l #44100,%d3
	add.l #22050,%d0
	divs.l %d3,%d0
.L2442:
	sub.l %d0,-80(%fp)
	tst.l -80(%fp)
	jgt .L2434
	move.w #1,%a0
	move.l %a0,-80(%fp)
.L2434:
	pea 3.w
	pea -59(%fp)
	pea 2.w
	move.b %d2,-59(%fp)
	move.w -78(%fp),-58(%fp)
	jsr (cmd.lto_priv.1)
	lea (12,%sp),%sp
.L2433:
	addq.l #1,%d2
	jra .L2432
.L2436:
	addq.l #1,%d5
	cmp.l %a1,%d5
	jne .L2441
	jra .L2440
.L2465:
	move.l %d1,-80(%fp)
	jra .L2440
.L2466:
	clr.l %d0
	jra .L2442
.L2429:
	tst.l dspfx+4
	jlt .L2467
	move.w %d0,%d1
	muls.w #258,%d1
	jra .L2430
.L2467:
	clr.l %d1
	jra .L2430
.L2448:
	moveq #1,%d0
	moveq #11,%d1
	move.l %d4,%a0
	move.l %d0,storage_state
	move.l sd+16,%d0
	lsr.l %d1,%d0
	move.l %d0,-(%sp)
	pea sd+21
	pea .LC151
	pea 24.w
	move.l %d2,-(%sp)
	jsr (%a0)
	move.l %d2,-(%sp)
	pea .LC149
	pea 3.w
	jsr (%a3)
	lea (28,%sp),%sp
	move.l #.LC148,(%sp)
	pea .LC104
	pea 4.w
	jsr (%a3)
	jsr fs_mount
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2451
	lea fr_names,%a0
	move.l (%a0,%d0.l*4),-(%sp)
	pea .LC104
	pea 4.w
	jsr (%a3)
	move.l storage_gen,%d0
	addq.l #1,%d0
	lea (12,%sp),%sp
	move.l %d0,storage_gen
	jra .L2453
.L2451:
	moveq #2,%d0
	move.l %d0,storage_state
	move.l storage_gen,%d0
	addq.l #1,%d0
	move.l %d0,storage_gen
	tst.l mounted
	jeq .L2471
	move.l fatfs+36,%d0
.L2452:
	move.l %d0,-(%sp)
	pea .LC152
	move.l %d4,%a0
	pea 24.w
	move.l %d2,-(%sp)
	jsr (%a0)
	move.l %d2,-(%sp)
	pea .LC104
	pea 4.w
	jsr (%a3)
	lea (28,%sp),%sp
	jra .L2453
.L2471:
	clr.l %d0
	jra .L2452
	.size	sys_task, .-sys_task
	.section	.rodata.pool_alloc.str1.1,"aMS",@progbits,1
.LC157:
	.string	"pool corrupt @%08x"
	.section	.text.pool_alloc,"ax",@progbits
	.align	2
	.globl	pool_alloc
	.type	pool_alloc, @function
pool_alloc:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%d2
	tst.l %d2
	jeq .L2511
	moveq #-16,%d0
	add.l #15,%d2
	and.l %d0,%d2
	jsr (lock.lto_priv.1)
	move.l top,%d1
	add.l #16,%d2
	move.l #65536,%a0
.L2501:
	cmp.l %a0,%d1
	jhi .L2509
	clr.l %d2
	jra .L2508
.L2509:
	move.l #1347374924,%d3
	cmp.l 12(%a0),%d3
	jeq .L2502
	move.l %a0,-(%sp)
	pea .LC157
	jsr panic
.L2502:
	move.l (%a0),%d0
	tst.l 8(%a0)
	jne .L2503
	cmp.l %d2,%d0
	jcc .L2504
.L2503:
	add.l %d0,%a0
	jra .L2501
.L2504:
	sub.l %d2,%d0
	moveq #79,%d3
	cmp.l %d0,%d3
	jcc .L2506
	lea (%a0,%d2.l),%a1
	move.l %d0,(%a1)
	move.l #1347374924,%d0
	move.l %d2,4(%a1)
	move.l %d0,12(%a1)
	clr.l 8(%a1)
	move.l %d2,(%a0)
	move.l (%a1),%d0
	add.l %d0,%a1
	cmp.l %a1,%d1
	jls .L2506
	move.l %d0,4(%a1)
.L2506:
	moveq #1,%d3
	move.l %a0,%d2
	add.l #16,%d2
	move.l %d3,8(%a0)
.L2508:
	move.l (mtx.lto_priv.2),%d0
	tst.l %d0
	jeq .L2499
	move.l %d0,-(%sp)
	jsr rt_sem_give
	addq.l #4,%sp
.L2499:
	move.l %d2,%a0
	move.l %d2,%d0
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
.L2511:
	clr.l %d2
	jra .L2499
	.size	pool_alloc, .-pool_alloc
	.section	.text.pool_largest,"ax",@progbits
	.align	2
	.globl	pool_largest
	.type	pool_largest, @function
pool_largest:
	pea 1.w
	jsr walk
	addq.l #4,%sp
	rts
	.size	pool_largest, .-pool_largest
	.section	.sram.text
	.align	2
	.globl	dma_in_irq
	.type	dma_in_irq, @function
dma_in_irq:
	move.l i_head,%d0
	addq.l #1,%d0
	move.l %d2,-(%sp)
	moveq #1,%d2
	move.b 1073742672,%d1
	clr.l 1073742664
	move.b %d2,1073742672
	moveq #112,%d2
	and.l %d2,%d1
	tst.b %d1
	jeq .L2517
	move.l audio_dmaerr,%d1
	addq.l #1,%d1
	move.l %d1,audio_dmaerr
.L2517:
	moveq #7,%d1
	moveq #9,%d2
	move.l %d0,i_head
	and.l %d1,%d0
	lsl.l %d2,%d0
	add.l #in_blk,%d0
	move.l %d0,1073742660
	tst.l b24
	jeq .L2518
	move.l #512,%d0
	move.l %d0,1073742668
.L2519:
	move.l #-536346624,%d2
	move.l %d2,1073742664
	move.l audio_in_irqs,%d0
	addq.l #1,%d0
	move.l (%sp)+,%d2
	move.l %d0,audio_in_irqs
	rts
.L2518:
	move.w #512,%d1
	move.w %d1,1073742668
	jra .L2519
	.size	dma_in_irq, .-dma_in_irq
	.section	.text.send_irq,"ax",@progbits
	.align	2
	.globl	send_irq
	.type	send_irq, @function
send_irq:
	move.l s_rd,%d1
	lea (-12,%sp),%sp
	move.l %d1,%a0
	move.l %d1,%a1
	addq.l #1,%a0
	addq.l #5,%a1
	movem.l #1036,(%sp)
	move.l s_wr,%d3
	lea send_ring,%a2
.L2526:
	move.l %d3,%d0
	sub.l %a0,%d0
	cmp.l #2047,%d0
	jhi .L2524
	move.l %a0,%d0
	subq.l #1,%d0
	and.l #2047,%d0
	move.l (%a2,%d0.l*4),%d0
.L2525:
	move.l %d0,%d2
	asr.l #2,%d2
	addq.l #1,%a0
	and.l #-16384,%d2
	swap %d0
	clr.w %d0
	move.l %d2,-2147483596
	asr.l #2,%d0
	move.l %d0,-2147483580
	cmp.l %a0,%a1
	jne .L2526
	move.l %d1,%d0
	addq.l #4,%d0
	move.l %d0,s_rd
	move.b audio_send_bench,%d0
	jeq .L2527
	add.l #2048,%d1
	move.l %d1,s_wr
.L2527:
	move.l audio_send_irqs,%d0
	addq.l #1,%d0
	movem.l (%sp),#1036
	move.l %d0,audio_send_irqs
	lea (12,%sp),%sp
	rts
.L2524:
	move.l audio_send_under,%d0
	addq.l #1,%d0
	move.l %d0,audio_send_under
	clr.l %d0
	jra .L2525
	.size	send_irq, .-send_irq
	.section	.sram.text
	.align	2
	.type	send_isr_old, @function
send_isr_old:
	lea (-16,%sp),%sp
	movem.l #771,(%sp)
	jsr send_irq
	movem.l (%sp),#771
	lea (16,%sp),%sp
	rte
	.size	send_isr_old, .-send_isr_old
	.section	.text.input_irq,"ax",@progbits
	.align	2
	.globl	input_irq
	.type	input_irq, @function
input_irq:
	move.l ain_w,%d1
	lea (-24,%sp),%sp
	move.l -2147483496,%d0
	movem.l #252,(%sp)
	btst #0,%d0
	jeq .L2534
	move.l %d1,%d7
	move.l #-2147483596,%a1
	move.l (%a1),%d4
	move.l #-2147483564,%a0
	move.l (%a0),%d3
	move.l (%a1),%d2
	lsl.l #2,%d4
	move.l (%a0),%d0
	lsl.l #2,%d3
	move.l (%a1),%d6
	clr.w %d3
	swap %d3
	and.l #-65536,%d4
	lsl.l #2,%d2
	lsl.l #2,%d0
	move.l (%a0),%d5
	lea ain_ring,%a0
	or.l %d3,%d4
	clr.w %d0
	swap %d0
	move.l %d1,%d3
	addq.l #1,%d3
	and.l #2047,%d7
	and.l #-65536,%d2
	and.l #2047,%d3
	move.l %d4,(%a0,%d7.l*4)
	or.l %d0,%d2
	move.l %d1,%d0
	addq.l #2,%d0
	addq.l #3,%d1
	move.l %d2,(%a0,%d3.l*4)
	move.l %d6,%d3
	move.l %d5,%d2
	lsl.l #2,%d3
	lsl.l #2,%d2
	and.l #2047,%d0
	and.l #-65536,%d3
	clr.w %d2
	swap %d2
	or.l %d2,%d3
	move.l ain_bits,%d2
	move.l %d3,(%a0,%d0.l*4)
	move.l %d6,%d0
	or.l %d5,%d0
	or.l %d2,%d0
	move.l %d5,%d2
	move.l %d0,ain_bits
	move.l %d6,%d0
	add.l %d2,%d2
	add.l %d0,%d0
	move.l ain_frm,%d3
	eor.l %d6,%d0
	eor.l %d5,%d2
	and.l %d2,%d0
	and.l %d3,%d0
	move.l %d0,ain_frm
	move.l %d1,ain_w
.L2534:
	move.l audio_input_irqs,%d0
	addq.l #1,%d0
	movem.l (%sp),#252
	move.l %d0,audio_input_irqs
	lea (24,%sp),%sp
	rts
	.size	input_irq, .-input_irq
	.section	.sram.text
	.align	2
	.type	input_isr_old, @function
input_isr_old:
	lea (-16,%sp),%sp
	movem.l #771,(%sp)
	jsr input_irq
	movem.l (%sp),#771
	lea (16,%sp),%sp
	rte
	.size	input_isr_old, .-input_isr_old
	.section	.text.sys_storage_ok,"ax",@progbits
	.align	2
	.globl	sys_storage_ok
	.type	sys_storage_ok, @function
sys_storage_ok:
	moveq #2,%d1
	cmp.l storage_state.l,%d1
	seq %d0
	extb.l %d0
	neg.l %d0
	rts
	.size	sys_storage_ok, .-sys_storage_ok
	.section	.rodata.sys_get_event.str1.1,"aMS",@progbits,1
.LC158:
	.string	"codec: collapse, output muted"
.LC159:
	.string	"codec: collapse over, set again %d"
.LC160:
	.string	"codec: collapse over, %u: left as it is"
.LC161:
	.string	"codec: probe asked %d"
.LC162:
	.string	"codec: alive, %ums"
.LC163:
	.string	"codec: zeros in, set again %d"
.LC164:
	.string	"codec: zeros in, off and on %d"
.LC165:
	.string	"codec: dead %08x %08x"
.LC166:
	.string	"Turn the unit off?"
.LC167:
	.string	"Power off"
.LC168:
	.string	"pot %02u: %3u->%3u"
	.section	.text.sys_get_event,"ax",@progbits
	.align	2
	.globl	sys_get_event
	.type	sys_get_event, @function
sys_get_event:
	lea (-56,%sp),%sp
	movem.l #31996,(%sp)
	move.l 60(%sp),%a4
	move.l 64(%sp),%d4
	move.l rt_ticks,%d7
.L2541:
	move.l rt_ticks,%a5
	move.l %a5,%d1
	sub.l %d7,%d1
	move.l rt_ticks,%d3
	move.l in_fn,%d0
	move.l %d1,48(%sp)
	tst.l %d0
	jne .L2542
	clr.b %d5
	move.b %d5,on.12
.L2543:
	cmp.l 48(%sp),%d4
	jhi .L2566
	moveq #-1,%d1
	cmp.l %d4,%d1
	jne .L2567
.L2593:
	moveq #100,%d0
	jra .L2569
.L2542:
	move.l ain_frm,%d0
	tst.l %d0
	jlt .L2544
	move.l audio_input_frm,%d0
	addq.l #1,%d0
	moveq #-1,%d6
	move.l %d0,audio_input_frm
	move.l %d6,ain_frm
.L2544:
	move.l -2147483496,%d0
	btst #11,%d0
	jeq .L2545
	move.l audio_input_resync,%d0
	addq.l #1,%d0
	move.w #2048,%a0
	move.l %d0,audio_input_resync
	move.l %a0,-2147483496
.L2545:
	move.l in_twins,%d1
	move.l %d3,%d2
	sub.l t_win.10,%d2
	lea (rw.8),%a0
	lea (tw.7),%a1
	moveq #99,%d5
	move.l in_rails,%d0
	cmp.l %d2,%d5
	jcc .L2546
	clr.l %d2
	move.b (k.9),%d2
	moveq #3,%d6
	addq.l #1,%d2
	remu.l %d6,%d5:%d2
	move.l %d3,t_win.10
	move.b %d5,(k.9)
	clr.l (%a0,%d5.l*4)
	clr.l (%a1,%d5.l*4)
.L2546:
	move.l (t_seen.6),%d6
	move.l (r_seen.5),%d5
	cmp.l %d1,%d6
	jne .L2547
	cmp.l %d0,%d5
	jeq .L2548
.L2547:
	move.l %d3,(t_last.4)
.L2548:
	clr.l %d2
	move.b (k.9),%d2
	move.l %d1,%a2
	sub.l %d6,%a2
	move.l %a2,%d6
	add.l %d6,(%a1,%d2.l*4)
	move.l %d0,%d6
	sub.l %d5,%d6
	add.l %d6,(%a0,%d2.l*4)
	move.l %d1,audio_input_twins
	move.l %d1,(t_seen.6)
	move.l %d0,(r_seen.5)
	move.l %d0,audio_input_rails
	tst.b (on.3).l
	jne .L2549
	move.l (%a1),%d0
	add.l 4(%a1),%d0
	moveq #39,%d1
	add.l tw.7+8,%d0
	cmp.l %d0,%d1
	jcc .L2550
	move.l (%a0),%d0
	add.l 4(%a0),%d0
	moveq #5,%d5
	add.l rw.8+8,%d0
	cmp.l %d0,%d5
	jcc .L2550
	pea 128.w
	pea 128.w
	moveq #1,%d6
	jsr gpio_out_modify
	pea .LC158
	jsr klog
	lea (12,%sp),%sp
	move.b %d6,(on.3)
.L2549:
	sub.l (t_last.4),%d3
	cmp.l #499,%d3
	jls .L2587
	lea klog,%a2
	moveq #4,%d1
	clr.b %d0
	move.b %d0,(on.3)
	move.l audio_codec_collapses,%d0
	addq.l #1,%d0
	move.l %d0,audio_codec_collapses
	move.l audio_codec_collapses,%d0
	cmp.l %d0,%d1
	jcs .L2551
	pea 2.w
	jsr codec_probe
	move.l audio_codec_sets,%d1
	addq.l #1,%d1
	move.l %d0,-(%sp)
	pea .LC159
	move.l %d1,audio_codec_sets
	jsr (%a2)
	lea (12,%sp),%sp
.L2552:
	clr.l -(%sp)
	pea 128.w
	jsr gpio_out_modify
	addq.l #8,%sp
	clr.l ain_bits
.L2587:
	move.l rt_ticks,%d0
	moveq #1,%d5
	move.l %d0,t0.11
	move.b %d5,on.12
.L2619:
	clr.l ain_bits
	jra .L2543
.L2551:
	move.l audio_codec_collapses,%d0
	move.l %d0,-(%sp)
	pea .LC160
	jsr (%a2)
	addq.l #8,%sp
	jra .L2552
.L2617:
	tst.b on.12.l
	jeq .L2553
	move.b audio_input_dead,%d0
	jeq .L2554
	move.l %d3,%d0
	sub.l t0.11,%d0
	cmp.l #499,%d0
	jls .L2619
.L2554:
	move.l ain_bits,%d2
	and.l #1073740800,%d2
	tst.l %d2
	jeq .L2555
	move.b audio_input_dead,%d0
	jeq .L2556
	move.l %d3,%d1
	sub.l t0.11,%d1
	move.l %d1,-(%sp)
	pea .LC162
	jsr klog
	addq.l #8,%sp
.L2556:
	clr.b %d5
	move.b %d5,audio_input_dead
.L2553:
	clr.l ain_bits
	moveq #1,%d6
	move.l %d3,t0.11
	move.b %d6,on.12
	jra .L2543
.L2555:
	sub.l t0.11,%d3
	cmp.l #999,%d3
	jls .L2543
	moveq #2,%d1
	move.b audio_input_dead,%d0
	and.l #255,%d0
	cmp.l %d0,%d1
	jcs .L2543
	move.b audio_input_dead,%d0
	jne .L2557
	pea 1.w
	jsr codec_probe
	move.l audio_codec_sets,%d1
	addq.l #1,%d1
	move.l %d0,-(%sp)
	pea .LC163
	move.l %d1,audio_codec_sets
	jsr klog
.L2618:
	lea (12,%sp),%sp
	jra .L2558
.L2557:
	move.b audio_input_dead,%d0
	and.l #255,%d0
	lsr.l #1,%d0
	jne .L2559
	pea 128.w
	lea gpio_out_modify,%a3
	pea 128.w
	clr.l %d5
	clr.l %d6
	lea (codec_write.constprop.0),%a2
	jsr (%a3)
	addq.l #8,%sp
	move.l %sp,%d3
	lea CODEC_DOWN,%a6
	add.l #52,%d3
.L2561:
	clr.l %d0
	move.b (%a6),%d0
	move.w %d0,52(%sp)
	move.b 1(%a6),%d0
	move.w %d0,54(%sp)
	moveq #8,%d0
	cmp.l %d5,%d0
	jne .L2560
	pea 750.w
	jsr delay_ms
	addq.l #4,%sp
.L2560:
	addq.l #1,%d5
	move.l %d3,-(%sp)
	jsr (%a2)
	addq.l #2,%a6
	addq.l #4,%sp
	moveq #11,%d1
	or.l %d0,%d6
	cmp.l %d5,%d1
	jne .L2561
	pea (rst.2)
	jsr (%a2)
	pea 10.w
	move.l %d0,%d5
	lea delay_ms,%a6
	or.l %d6,%d5
	jsr (%a6)
	move.l #CODEC_UP,%d6
	addq.l #8,%sp
.L2563:
	move.l %d6,%a0
	clr.l %d0
	move.b (%a0),%d0
	move.w %d0,52(%sp)
	move.b 1(%a0),%d0
	move.w %d0,54(%sp)
	moveq #22,%d0
	cmp.l %d2,%d0
	jne .L2562
	pea 450.w
	jsr (%a6)
	addq.l #4,%sp
.L2562:
	addq.l #1,%d2
	addq.l #2,%d6
	move.l %d3,-(%sp)
	jsr (%a2)
	addq.l #4,%sp
	moveq #25,%d1
	or.l %d0,%d5
	cmp.l %d2,%d1
	jne .L2563
	move.b in_mode,%d2
	jmi .L2564
	extb.l %d2
	move.l %d2,%a6
	moveq #4,%d1
	move.b in_mode+1,%d0
	move.b %d0,%d6
	extb.l %d6
	cmp.l %d2,%d1
	jcs .L2592
	and.l #255,%d0
	cmp.l %d0,%d1
	jcs .L2592
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d2
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l #-2147483636,%a0
	move.l (%a0),%d0
	or.l #147456,%d0
	move.l %d0,(%a0)
	move.l #-2147483640,%a0
	move.l (%a0),%d0
	or.l #147456,%d0
	move.l %d0,(%a0)
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
	moveq #1,%d0
	moveq #14,%d1
	cmp.l %a6,%d0
	sge %d2
	cmp.l %d6,%d0
	sge %d0
	extb.l %d2
	neg.l %d2
	extb.l %d0
	neg.l %d0
	lsl.l %d1,%d2
	moveq #17,%d1
	lsl.l %d1,%d0
	or.l %d0,%d2
	move.l %d2,-(%sp)
	move.l #147456,-(%sp)
	jsr (%a3)
	move.l #5701649,%a0
	move.l %a0,60(%sp)
	move.l %d3,-(%sp)
	jsr (%a2)
	move.l %d0,%d2
	moveq #90,%d0
	swap %d0
	move.l %d0,64(%sp)
	move.l %d3,-(%sp)
	jsr (%a2)
	lea (gain.1),%a0
	or.l %d0,%d2
	clr.l %d0
	move.b (%a0,%a6.l),%d0
	moveq #79,%d1
	move.w %d0,70(%sp)
	move.w %d1,68(%sp)
	move.l %d3,-(%sp)
	move.l %a0,64(%sp)
	jsr (%a2)
	move.l 64(%sp),%a0
	or.l %d0,%d2
	moveq #80,%d0
	move.w %d0,72(%sp)
	clr.l %d0
	move.b (%a0,%d6.l),%d0
	move.w %d0,74(%sp)
	move.l %d3,-(%sp)
	jsr (%a2)
	lea (24,%sp),%sp
	or.l %d0,%d2
	jeq .L2565
	moveq #-2,%d2
.L2565:
	or.l %d2,%d5
.L2564:
	clr.l -(%sp)
	pea 128.w
	jsr (%a3)
	move.l audio_codec_sets,%d0
	addq.l #1,%d0
	move.l %d5,-(%sp)
	pea .LC164
	move.l %d0,audio_codec_sets
	jsr klog
	lea (16,%sp),%sp
.L2558:
	move.b audio_input_dead,%d0
	addq.l #1,%d0
	move.b %d0,audio_input_dead
	clr.l ain_bits
	move.l rt_ticks,%d0
	move.l %d0,t0.11
	jra .L2543
.L2592:
	moveq #-1,%d2
	jra .L2565
.L2559:
	move.l -2147483632,%d1
	move.l -2147483600,%d0
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	pea .LC165
	jsr klog
	jra .L2618
.L2566:
	moveq #-1,%d5
	cmp.l %d4,%d5
	jeq .L2593
	move.l %d7,%d0
	sub.l %a5,%d0
	add.l %d4,%d0
	moveq #100,%d6
	cmp.l %d0,%d6
	jcs .L2593
.L2569:
	move.l power_down_at,%a0
	tst.l %a0
	jeq .L2571
	move.l rt_ticks,%d1
	sub.l %a0,%d1
	cmp.l #1500,%d1
	jls .L2571
	tst.l power_asking
	jne .L2571
	clr.l -(%sp)
	pea .LC166
	moveq #1,%d0
	pea .LC167
	clr.l power_down_at
	move.l %d0,power_asking
	jsr ui_confirm
	lea (12,%sp),%sp
	clr.l power_asking
	tst.l %d0
	jeq .L2572
	jsr sys_shutdown
.L2572:
	moveq #-1,%d1
	cmp.l %d4,%d1
	jeq .L2541
.L2567:
	clr.l %d0
.L2540:
	movem.l (%sp),#31996
	lea (56,%sp),%sp
	rts
.L2571:
	move.l rt_ticks,%d1
	tst.l %d0
	jne .L2574
	moveq #1,%d0
.L2574:
	move.l %d0,%d2
	add.l %d1,%d2
	lea klog,%a2
.L2584:
	move.l ev_r,%d3
	move.l fader_lg,%d0
	tst.l %d0
	jne .L2575
.L2581:
	move.l ev_w,%d0
	cmp.l %d3,%d0
	jeq .L2615
	moveq #31,%d0
	lea evbuf,%a0
	and.l %d3,%d0
	move.l (%a0,%d0.l*4),(%a4)
	clr.l %d0
	move.b 1(%a4),%d0
	addq.l #1,%d3
	moveq #31,%d1
	move.l %d3,ev_r
	cmp.l %d0,%d1
	jeq .L2582
.L2594:
	moveq #1,%d0
	jra .L2540
.L2575:
#APP
| 113 "../drum_machine/kernel/src/panel.c" 1
	move.w %sr,%d0
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	move.l fader_lg,%d6
	clr.l fader_lg
#APP
| 116 "../drum_machine/kernel/src/panel.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	clr.l %d5
.L2578:
	tst.l %d6
	jeq .L2581
	btst #0,%d6
	jeq .L2579
	lea fader_lg_to,%a0
	clr.l %d0
	move.b (%a0,%d5.l),%d0
	lea fader_lg_from,%a0
	move.l %d0,-(%sp)
	move.b (%a0,%d5.l),%d0
	move.l %d0,-(%sp)
	move.l %d5,-(%sp)
	pea .LC168
	jsr (%a2)
	lea (16,%sp),%sp
.L2579:
	addq.l #1,%d5
	lsr.l #1,%d6
	jra .L2578
.L2615:
	move.l rt_ticks,%d1
	move.l %d2,%d0
	sub.l %d1,%d0
	tst.l %d0
	jle .L2541
	move.l %d0,-(%sp)
	pea evs
	jsr rt_sem_take
	addq.l #8,%sp
	jra .L2584
.L2582:
	clr.l %d0
	move.b (%a4),%d0
	moveq #4,%d5
	cmp.l %d0,%d5
	jeq .L2594
	moveq #2,%d6
	cmp.l %d0,%d6
	jne .L2585
	moveq #1,%d0
	clr.l power_down_at
	move.l %d0,power_seen_up
	jra .L2541
.L2585:
	subq.l #1,%d0
	tst.l %d0
	jne .L2541
	tst.l power_seen_up
	jeq .L2541
	move.l rt_ticks,%d0
	moveq #1,%d5
	or.l %d0,%d5
	move.l %d5,power_down_at
	jra .L2541
.L2550:
	move.b probe_rq,%d0
	jeq .L2617
	pea 3.w
	clr.b %d6
	move.b %d6,probe_rq
	jsr codec_probe
	move.l %d0,-(%sp)
	pea .LC161
	jsr klog
	move.l rt_ticks,%d0
	lea (12,%sp),%sp
	move.l %d0,t0.11
	moveq #1,%d0
	clr.l ain_bits
	move.b %d0,on.12
	jra .L2543
	.size	sys_get_event, .-sys_get_event
	.section	.rodata.ui_confirm.str1.1,"aMS",@progbits,1
.LC169:
	.string	"YES"
	.section	.text.ui_confirm,"ax",@progbits
	.align	2
	.type	ui_confirm, @function
ui_confirm:
	lea (-20,%sp),%sp
	movem.l #1052,(%sp)
	move.l 32(%sp),%d3
	lea gfx_printf,%a2
	jsr gfx_clear
	move.l 24(%sp),-(%sp)
	jsr ui_title
	move.l 32(%sp),-(%sp)
	pea .LC98
	pea 2.w
	clr.l -(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
	tst.l %d3
	jeq .L2621
	move.l %d3,-(%sp)
	pea .LC98
	pea 3.w
	clr.l -(%sp)
	jsr (%a2)
	lea (16,%sp),%sp
.L2621:
	lea sys_get_event,%a2
	pea .LC169
	pea .LC4
	pea .LC4
	pea .LC119
	jsr gfx_softkeys
	jsr lcd_flush
	lea (16,%sp),%sp
	move.l %sp,%d3
	add.l #16,%d3
.L2630:
	move.b %d2,17(%sp)
	pea 1000.w
	move.l %d3,-(%sp)
	jsr (%a2)
	move.b 25(%sp),%d2
	addq.l #8,%sp
	tst.l %d0
	jeq .L2630
	clr.l %d1
	move.b 16(%sp),%d1
	subq.l #1,%d1
	tst.l %d1
	jne .L2630
	clr.l %d1
	move.b %d2,%d1
	subq.l #3,%d1
	tst.l %d1
	jeq .L2620
	tst.b %d2
	jeq .L2624
	move.l %d2,%d0
	add.l #-14,%d0
	and.l #255,%d0
	lsr.l #1,%d0
	jne .L2630
.L2624:
	clr.l %d0
.L2620:
	movem.l (%sp),#1052
	lea (20,%sp),%sp
	rts
	.size	ui_confirm, .-ui_confirm
	.section	.rodata.sys_menu.str1.1,"aMS",@progbits,1
.LC170:
	.string	"FAT ok, free %uMB"
.LC171:
	.string	"FAT ok (F3: free)"
.LC172:
	.string	"connected"
.LC173:
	.string	"Log"
.LC174:
	.string	"System %s"
.LC175:
	.string	" %s"
.LC176:
	.string	"%s"
.LC177:
	.string	"PICK"
.LC178:
	.string	"\002"
.LC179:
	.string	"\001"
.LC180:
	.string	"BACK"
.LC181:
	.string	"Status"
.LC182:
	.string	"Uptime %u:%02u:%02u"
.LC183:
	.string	"Heap %uK Pool %u/%uK"
.LC184:
	.string	"SD %s %uMB"
.LC185:
	.string	"SD: not detected"
.LC186:
	.string	"FAT: not mounted"
.LC187:
	.string	"Audio %s %uHz"
.LC188:
	.string	"FREE"
.LC189:
	.string	"Calculating..."
.LC190:
	.string	"USB: tarjeta -> PC"
.LC191:
	.string	"USB: tarjeta a la PC"
.LC192:
	.string	"USB mode"
.LC193:
	.string	"The card is on"
.LC194:
	.string	"the PC (FAT part)."
.LC195:
	.string	"Eject it on the PC"
.LC196:
	.string	"before leaving."
.LC197:
	.string	"Cable: %s"
.LC198:
	.string	"EXIT"
.LC199:
	.string	"Returning..."
.LC200:
	.string	"USB: vuelta %d"
.LC201:
	.string	"%.20s"
.LC202:
	.string	"SAVE"
.LC203:
	.string	"/KERNEL.LOG"
.LC204:
	.string	"guardar KERNEL.LOG: %s"
.LC205:
	.string	"KERNEL.LOG: %s"
.LC206:
	.string	"to the card's list"
.LC207:
	.string	"Closes this one, back"
.LC208:
	.string	"Programs"
.LC209:
	.string	"MODE (.101 in UTILITY)"
.LC210:
	.string	"Restarts in UPDATE"
.LC211:
	.string	"Update mode"
.LC212:
	.string	"TASCAM firmware"
.LC213:
	.string	"Boots the normal"
.LC214:
	.string	"Restart"
	.section	.text.sys_menu,"ax",@progbits
	.align	2
	.globl	sys_menu
	.type	sys_menu, @function
sys_menu:
	link.w %fp,#-136
	movem.l #15612,(%sp)
	pea .LC57
	clr.l %d3
	pea .LC174
	pea 24.w
	pea -24(%fp)
	jsr snprintf
	lea (16,%sp),%sp
.L2635:
	lea menu_items,%a0
	clr.l %d4
	clr.l %d0
	lea (ids.2),%a2
	move.l boot_by,%a1
.L2639:
	clr.l %d5
	moveq #11,%d6
	move.b 4(%a0),%d1
	move.b %d1,%d5
	cmp.l %d5,%d6
	jne .L2637
	cmp.l #1279545905,%a1
	jne .L2638
.L2637:
	lea (items.3),%a3
	move.l (%a0),(%a3,%d4.l*4)
	move.b %d1,(%a2,%d4.l)
	addq.l #1,%d4
.L2638:
	addq.l #1,%d0
	addq.l #8,%a0
	moveq #7,%d1
	cmp.l %d0,%d1
	jne .L2639
	move.l %d3,-(%sp)
	moveq #6,%d5
	pea -64(%fp)
	lea ui_list_move,%a2
	lea gfx_clear,%a3
	lea ui_title,%a4
	move.l %d5,-52(%fp)
	move.l %d4,-56(%fp)
	clr.l -64(%fp)
	clr.l -60(%fp)
	jsr (%a2)
	move.l -64(%fp),%d3
	addq.l #8,%sp
	move.l -60(%fp),%d5
.L2640:
	jsr (%a3)
	pea -24(%fp)
	move.l %d5,%d7
	clr.l %d6
	lea snprintf,%a5
	jsr (%a4)
	addq.l #4,%sp
.L2641:
	cmp.l %d4,%d7
	jge .L2645
	lea (items.3),%a0
	addq.l #1,%d6
	move.l (%a0,%d7.l*4),-(%sp)
	pea .LC175
	pea 22.w
	pea -48(%fp)
	clr.b %d0
	move.b %d0,-48(%fp)
	jsr (%a5)
	pea -48(%fp)
	pea .LC176
	clr.b %d0
	move.l %d6,-(%sp)
	move.b %d0,-27(%fp)
	clr.l -(%sp)
	jsr gfx_printf
	lea (32,%sp),%sp
	cmp.l %d7,%d3
	jne .L2642
	move.l %d6,-(%sp)
	jsr gfx_line_inv
	addq.l #4,%sp
.L2642:
	addq.l #1,%d7
	moveq #6,%d1
	cmp.l %d6,%d1
	jne .L2641
.L2645:
	pea .LC177
	lea gfx_softkeys,%a5
	pea .LC178
	move.l %fp,%d6
	pea .LC179
	add.l #-68,%d6
	pea .LC180
	jsr (%a5)
	lea sys_get_event,%a5
	jsr lcd_flush
	lea (16,%sp),%sp
.L2643:
	pea 1000.w
	move.b -81(%fp),%d1
	move.l %d6,-(%sp)
	move.b %d1,-67(%fp)
	jsr (%a5)
	addq.l #8,%sp
	move.l %d0,%a0
	move.b -67(%fp),%d1
	move.b %d1,-81(%fp)
	tst.l %d0
	jeq .L2643
	clr.l %d1
	moveq #4,%d6
	move.b -68(%fp),%d0
	move.b %d0,%d1
	cmp.l %d1,%d6
	jne .L2646
	move.w -66(%fp),%a0
	tst.l %a0
	jeq .L2640
.L2647:
	move.l %d3,-64(%fp)
	move.l %d5,-60(%fp)
	move.l %a0,-(%sp)
.L2776:
	pea -64(%fp)
	jsr (%a2)
	move.l -64(%fp),%d3
	addq.l #8,%sp
	move.l -60(%fp),%d5
	jra .L2640
.L2646:
	and.l #253,%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2640
	clr.l %d0
	move.b -81(%fp),%d0
	moveq #18,%d6
	cmp.l %d0,%d6
	jeq .L2719
	moveq #19,%d6
	cmp.l %d0,%d6
	jeq .L2647
	moveq #1,%d6
	cmp.l %d0,%d6
	jne .L2775
	pea -1.w
	move.l %d3,-64(%fp)
	move.l %d5,-60(%fp)
	jra .L2776
.L2719:
	move.w #-1,%a0
	jra .L2647
.L2775:
	moveq #2,%d6
	cmp.l %d0,%d6
	jeq .L2650
	subq.l #1,%d1
	tst.l %d1
	jne .L2640
	moveq #3,%d1
	cmp.l %d0,%d1
	jeq .L2652
	moveq #16,%d6
	cmp.l %d0,%d6
	jne .L2653
.L2652:
	tst.l %d4
	jeq .L2634
	tst.l %d3
	jge .L2773
.L2634:
	movem.l -136(%fp),#15612
	unlk %fp
	rts
.L2650:
	pea 1.w
	move.l %d3,-64(%fp)
	move.l %d5,-60(%fp)
	jra .L2776
.L2653:
	tst.b -81(%fp)
	jeq .L2634
	move.b -81(%fp),%d0
	add.l #-14,%d0
	and.l #255,%d0
	lsr.l #1,%d0
	jne .L2640
	jra .L2634
.L2773:
	lea (ids.2),%a0
	clr.l %d0
	move.b (%a0,%d3.l),%d0
	moveq #14,%d5
	cmp.l %d0,%d5
	jcs .L2635
	add.l %d0,%d0
	move.w .L2659(%pc,%d0.l),%d0
	ext.l %d0
	jmp %pc@(2,%d0:l)
	.balignw 2,0x284c
.L2659:
	.word .L2666-.L2659
	.word .L2720-.L2659
	.word .L2635-.L2659
	.word .L2664-.L2659
	.word .L2635-.L2659
	.word .L2635-.L2659
	.word .L2635-.L2659
	.word .L2635-.L2659
	.word .L2663-.L2659
	.word .L2635-.L2659
	.word .L2635-.L2659
	.word .L2662-.L2659
	.word .L2661-.L2659
	.word .L2660-.L2659
	.word .L2658-.L2659
.L2666:
	jsr 0.w
	jra .L2635
.L2720:
	moveq #-1,%d4
	lea gfx_printf,%a2
.L2665:
	move.l rt_ticks,%d5
	move.l #1000,%d1
	move.l %d5,%d6
	divu.l %d1,%d6
	jsr gfx_clear
	pea .LC181
	jsr ui_title
	moveq #60,%d1
	remu.l %d1,%d0:%d6
	divu.l %d1,%d6
	move.l %d0,-(%sp)
	remu.l %d1,%d0:%d6
	move.l #3600000,%d6
	move.l %d0,-(%sp)
	divu.l %d6,%d5
	move.l %d5,-(%sp)
	pea .LC182
	pea 1.w
	clr.l -(%sp)
	jsr (%a2)
	move.l top,%d5
	add.l #-65536,%d5
	sub.l gap,%d5
	moveq #10,%d0
	lsr.l %d0,%d5
	clr.l -(%sp)
	jsr walk
	lea (28,%sp),%sp
	moveq #10,%d1
	lsr.l %d1,%d0
	move.l %d5,(%sp)
	move.l %d0,-(%sp)
	move.l free_b,%d0
	lsr.l %d1,%d0
	move.l %d0,-(%sp)
	pea .LC183
	pea 2.w
	clr.l -(%sp)
	jsr (%a2)
	lea (24,%sp),%sp
	tst.l sd
	jeq .L2667
	move.l sd+16,%d0
	moveq #11,%d5
	lsr.l %d5,%d0
	move.l %d0,-(%sp)
	pea sd+21
	pea .LC184
	pea 3.w
	clr.l -(%sp)
	jsr (%a2)
	lea (20,%sp),%sp
.L2668:
	moveq #2,%d6
	cmp.l storage_state.l,%d6
	jne .L2669
	moveq #-1,%d0
	cmp.l %d4,%d0
	jeq .L2721
	move.l #.LC170,%d0
.L2670:
	move.l %d4,-(%sp)
	move.l %d0,-(%sp)
	pea 4.w
	clr.l -(%sp)
	jsr (%a2)
	lea (16,%sp),%sp
.L2671:
	move.l #.LC118,%d0
	tst.l hw
	jeq .L2672
	move.l #.LC117,%d0
.L2672:
	lea lcd_flush,%a3
	move.l #44100,-(%sp)
	move.l %d0,-(%sp)
	pea .LC187
	pea 5.w
	clr.l -(%sp)
	jsr (%a2)
	pea .LC4
	pea .LC188
	pea .LC4
	pea .LC180
	jsr gfx_softkeys
	lea (36,%sp),%sp
	jsr (%a3)
	pea 300.w
	pea -48(%fp)
	move.b -77(%fp),%d1
	move.b %d1,-47(%fp)
	jsr sys_get_event
	addq.l #8,%sp
	move.b -47(%fp),%d5
	move.b %d5,-77(%fp)
	tst.l %d0
	jeq .L2665
	clr.l %d0
	move.b -48(%fp),%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2665
	moveq #-5,%d1
	move.b %d5,%d0
	and.l %d1,%d0
	tst.b %d0
	jeq .L2635
	clr.l %d0
	move.b %d5,%d0
	moveq #14,%d5
	cmp.l %d0,%d5
	jeq .L2635
	moveq #2,%d6
	cmp.l %d0,%d6
	jne .L2665
	cmp.l storage_state.l,%d6
	jne .L2665
	pea .LC189
	jsr ui_title
	jsr (%a3)
	lea .LC4,%a0
	clr.l -(%sp)
	pea -64(%fp)
	pea -72(%fp)
	move.l %a0,-72(%fp)
	jsr mount_volume
	move.l -64(%fp),%a5
	move.l %d0,%d5
	lea (16,%sp),%sp
	tst.l %d0
	jne .L2676
	move.l 24(%a5),%d6
	move.l %d6,%d0
	subq.l #2,%d0
	move.l 20(%a5),%d2
	cmp.l %d2,%d0
	jcc .L2723
	clr.l %d0
	move.b (%a5),%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2677
	clr.l %d2
	moveq #2,%d6
	lea (get_fat.isra.0),%a3
.L2681:
	move.l %d6,-(%sp)
	move.l %a5,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
	moveq #-1,%d1
	cmp.l %d0,%d1
	jeq .L2678
	moveq #1,%d1
	cmp.l %d0,%d1
	jeq .L2724
	tst.l %d0
	jne .L2680
	addq.l #1,%d2
.L2680:
	addq.l #1,%d6
	cmp.l 24(%a5),%d6
	jcs .L2681
.L2682:
	moveq #1,%d6
	move.b 5(%a5),%d0
	move.l %d2,20(%a5)
	or.l %d6,%d0
	move.b %d0,5(%a5)
.L2723:
	move.l %a5,-92(%fp)
.L2676:
	move.l %d5,-(%sp)
	move.l %a5,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	tst.l %d5
	jne .L2665
	move.l -92(%fp),%a3
	clr.l %d4
	moveq #11,%d0
	move.w 10(%a3),%d4
	muls.l %d2,%d4
	lsr.l %d0,%d4
	jra .L2665
.L2667:
	pea .LC185
	pea 3.w
	clr.l -(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	jra .L2668
.L2721:
	move.l #.LC171,%d0
	jra .L2670
.L2669:
	pea .LC186
	pea 4.w
	clr.l -(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	jra .L2671
.L2677:
	move.l 40(%a5),%a3
	clr.l %d7
	clr.l %d2
	lea (52,%a5),%a4
.L2688:
	tst.l %d7
	jne .L2683
	move.l %a3,-(%sp)
	lea (1,%a3),%a0
	move.l %a5,-(%sp)
	move.l %a0,-92(%fp)
	jsr move_window
	addq.l #8,%sp
	tst.l %d0
	jne .L2678
	move.l -92(%fp),%a3
.L2683:
	clr.l %d0
	move.b (%a5),%d0
	subq.l #2,%d0
	tst.l %d0
	jne .L2684
	tst.w 52(%a5,%d7.l)
	jne .L2685
	addq.l #1,%d2
.L2685:
	addq.l #2,%d7
.L2686:
	subq.l #1,%d6
	and.l #511,%d7
	tst.l %d6
	jne .L2688
	jra .L2682
.L2684:
	pea (%a4,%d7.l)
	jsr ld_32
	addq.l #4,%sp
	and.l #268435455,%d0
	tst.l %d0
	jne .L2687
	addq.l #1,%d2
.L2687:
	addq.l #4,%d7
	jra .L2686
.L2664:
	clr.l (running.lto_priv.1)
	lea gpio1_out_modify,%a2
	jsr fs_unmount
	lea ui_title,%a5
	lea gfx_printf,%a3
	move.l #usb_cable,%d4
	move.l #.LC172,%d5
	jsr sd_release
	pea 64.w
	clr.l -(%sp)
	jsr (%a2)
	pea 120.w
	jsr delay_ms
	clr.l -(%sp)
	pea 128.w
	jsr (%a2)
	pea .LC190
	moveq #1,%d1
	lea klog,%a2
	move.l %d1,on
	jsr (%a2)
	move.l storage_gen,%d0
	addq.l #1,%d0
	pea .LC191
	clr.l storage_state
	move.l %d0,storage_gen
	jsr (%a2)
	lea (28,%sp),%sp
.L2760:
	jsr gfx_clear
	pea .LC192
	jsr (%a5)
	pea .LC193
	pea 1.w
	clr.l -(%sp)
	jsr (%a3)
	pea .LC194
	pea 2.w
	clr.l -(%sp)
	jsr (%a3)
	pea .LC195
	pea 4.w
	clr.l -(%sp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l #.LC196,(%sp)
	pea 5.w
	clr.l -(%sp)
	jsr (%a3)
	move.l %d4,%a0
	jsr (%a0)
	lea (12,%sp),%sp
	move.l #.LC119,%d1
	tst.l %d0
	jeq .L2690
	move.l %d5,%d1
.L2690:
	move.l %d1,-(%sp)
	pea .LC197
	lea lcd_flush,%a4
	pea 6.w
	clr.l -(%sp)
	jsr (%a3)
	pea .LC198
	pea .LC4
	pea .LC4
	pea .LC198
	jsr gfx_softkeys
	lea (32,%sp),%sp
	jsr (%a4)
	pea 300.w
	pea -48(%fp)
	move.b -73(%fp),%d1
	move.b %d1,-47(%fp)
	jsr sys_get_event
	addq.l #8,%sp
	move.b -47(%fp),%d6
	move.b %d6,-73(%fp)
	tst.l %d0
	jeq .L2760
	clr.l %d0
	move.b -48(%fp),%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2760
	clr.l %d0
	move.b %d6,%d0
	moveq #14,%d6
	cmp.l %d0,%d6
	jcs .L2760
	move.l #-16410,%d1
	btst %d0,%d1
	jne .L2760
	pea .LC199
	jsr ui_title
	jsr (%a4)
	jsr usb_off
	addq.l #4,%sp
	tst.l %d0
	jeq .L2726
	tst.l sd
	sne %d1
	extb.l %d1
	neg.l %d1
.L2692:
	move.l %d1,storage_state
	move.l storage_gen,%d1
	move.l %d0,-(%sp)
	addq.l #1,%d1
	pea .LC200
	move.l %d1,storage_gen
	jsr (%a2)
	addq.l #8,%sp
	jra .L2635
.L2726:
	moveq #2,%d1
	jra .L2692
.L2663:
	pea 22.w
	moveq #-1,%d4
	move.w #200,%a3
	clr.l -(%sp)
	pea -48(%fp)
	jsr memset
	lea (12,%sp),%sp
.L2693:
	move.l total,%d7
	move.l %d7,%d6
	cmp.l #200,%d7
	jls .L2694
	move.l %a3,%d6
.L2694:
	tst.l %d4
	jlt .L2695
	move.l %d6,%d0
	subq.l #2,%d0
	cmp.l %d4,%d0
	jgt .L2727
.L2695:
	move.l %d6,%d5
	subq.l #3,%d5
.L2696:
	tst.l %d5
	jge .L2697
	clr.l %d5
.L2697:
	jsr gfx_clear
	move.l #.LC173,%d0
	tst.b -48(%fp)
	jeq .L2698
	move.l %fp,%d0
	add.l #-48,%d0
.L2698:
	move.l %d0,-(%sp)
	move.w #1,%a5
	jsr ui_title
	addq.l #4,%sp
	lea gfx_printf,%a4
	move.l %d5,-96(%fp)
.L2699:
	cmp.l -96(%fp),%d6
	jle .L2705
	move.l %d7,%d0
	cmp.l #200,%d7
	jcc .L2700
	move.l %a3,%d0
.L2700:
	move.l -96(%fp),%a0
	add.l #-200,%d0
	add.l %d0,%a0
	move.l %a0,%d0
	move.l #200,%d1
	remu.l %d1,%d5:%d0
	move.w %d5,%d1
	mulu.w #40,%d1
	move.l %d1,%a2
	add.l #lines,%a2
	move.l %a2,-(%sp)
	pea .LC98
	move.l %a5,-(%sp)
	clr.l -(%sp)
	jsr (%a4)
	move.l %a2,-(%sp)
	jsr strlen
	lea (20,%sp),%sp
	moveq #21,%d1
	cmp.l %d0,%d1
	jcc .L2701
	pea 21(%a2)
	pea .LC201
	pea 1(%a5)
	pea 1.w
	jsr (%a4)
	lea (16,%sp),%sp
.L2701:
	addq.l #1,-96(%fp)
	addq.l #2,%a5
	moveq #7,%d5
	cmp.l %a5,%d5
	jne .L2699
.L2705:
	pea .LC202
	pea .LC4
	pea .LC4
	pea .LC180
	jsr gfx_softkeys
	jsr lcd_flush
	pea 500.w
	pea -64(%fp)
	move.b -85(%fp),%d1
	move.b %d1,-63(%fp)
	jsr sys_get_event
	lea (24,%sp),%sp
	move.l %d0,%a0
	move.b -63(%fp),%d5
	move.b %d5,-85(%fp)
	tst.l %d0
	jeq .L2693
	clr.l %d1
	moveq #4,%d5
	move.b -64(%fp),%d0
	move.b %d0,%d1
	cmp.l %d1,%d5
	jne .L2706
	move.w -62(%fp),%a0
	tst.l %a0
	jeq .L2693
.L2707:
	subq.l #3,%d6
	tst.l %d4
	jge .L2709
	move.l %d6,%d4
.L2709:
	add.l %a0,%d4
	tst.l %d4
	jge .L2710
	clr.l %d4
.L2710:
	cmp.l %d6,%d4
	jlt .L2708
	moveq #-1,%d4
	jra .L2708
.L2727:
	move.l %d4,%d5
	jra .L2696
.L2706:
	and.l #253,%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2693
	clr.l %d0
	move.b -85(%fp),%d0
	moveq #18,%d5
	cmp.l %d0,%d5
	jeq .L2729
	moveq #19,%d5
	cmp.l %d0,%d5
	jeq .L2707
.L2708:
	subq.l #1,%d1
	tst.l %d1
	jne .L2693
	moveq #-5,%d1
	move.b -85(%fp),%d0
	and.l %d1,%d0
	tst.b %d0
	jeq .L2635
	clr.l %d0
	move.b -85(%fp),%d0
	moveq #14,%d5
	cmp.l %d0,%d5
	jeq .L2635
	subq.l #3,%d0
	tst.l %d0
	jne .L2693
	pea .LC203
	move.l #.LC89,%d5
	jsr fs_log_append
	addq.l #4,%sp
	moveq #19,%d1
	cmp.l %d0,%d1
	jlt .L2714
	lea fr_names,%a0
	move.l (%a0,%d0.l*4),%d5
.L2714:
	move.l %d5,-(%sp)
	pea .LC204
	jsr klog
	move.l %d5,-(%sp)
	pea .LC205
	pea 22.w
	pea -48(%fp)
	jsr snprintf
	lea (24,%sp),%sp
	jra .L2693
.L2729:
	move.w #-1,%a0
	jra .L2707
.L2662:
	pea .LC206
	pea .LC207
	pea .LC208
	jsr ui_confirm
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2635
	jsr leave_kernel
	pea 2.w
.L2777:
	jsr hw_reboot_stock
.L2661:
	pea .LC209
	pea .LC210
	pea .LC211
	jsr ui_confirm
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2635
	jsr leave_kernel
	pea 1.w
	jra .L2777
.L2660:
	pea .LC212
	pea .LC213
	pea .LC214
	jsr ui_confirm
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2635
	jsr leave_kernel
	clr.l -(%sp)
	jra .L2777
.L2658:
	clr.l -(%sp)
	pea .LC166
	pea .LC167
	jsr ui_confirm
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L2635
	jsr sys_shutdown
.L2678:
	moveq #1,%d5
	jra .L2723
.L2724:
	moveq #2,%d5
	jra .L2723
	.size	sys_menu, .-sys_menu
	.section	.text.kf_exists,"ax",@progbits
	.align	2
	.globl	kf_exists
	.type	kf_exists, @function
kf_exists:
	link.w %fp,#-72
	movem.l #1084,(%sp)
	tst.l mounted
	jeq .L2780
	clr.l -(%sp)
	move.l %fp,%d5
	add.l #-48,%d5
	lea unlock_volume,%a2
	move.l %d5,-(%sp)
	pea -52(%fp)
	move.l 8(%fp),-52(%fp)
	jsr mount_volume
	lea (12,%sp),%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2781
	pea 512.w
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%d3
	move.l -48(%fp),%a0
	tst.l %d3
	jne .L2782
	pea 17.w
	move.l %a0,-(%sp)
	jsr (%a2)
	addq.l #8,%sp
.L2780:
	clr.l %d0
.L2778:
	movem.l -72(%fp),#1084
	unlk %fp
	rts
.L2782:
	move.l %d3,12(%a0)
	move.l -52(%fp),-(%sp)
	move.l %d5,-(%sp)
	jsr follow_path
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2784
	tst.b -5(%fp)
	jlt .L2786
	tst.l -24(%fp)
	jeq .L2784
	move.l -20(%fp),%a0
	moveq #63,%d0
	move.b 11(%a0),%d4
	and.l %d0,%d4
.L2784:
	move.l %d3,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
.L2781:
	move.l %d2,-(%sp)
	move.l -48(%fp),-(%sp)
	jsr (%a2)
	addq.l #8,%sp
	tst.l %d2
	jne .L2780
	btst #4,%d4
	jeq .L2788
	moveq #2,%d0
	jra .L2778
.L2786:
	moveq #6,%d2
	jra .L2784
.L2788:
	moveq #1,%d0
	jra .L2778
	.size	kf_exists, .-kf_exists
	.section	.text.kf_mkdirs,"ax",@progbits
	.align	2
	.globl	kf_mkdirs
	.type	kf_mkdirs, @function
kf_mkdirs:
	lea (-372,%sp),%sp
	movem.l #31996,(%sp)
	move.l 376(%sp),%d2
	move.l %d2,-(%sp)
	jsr strlen
	addq.l #4,%sp
	move.l %d0,%a4
	tst.l mounted
	jeq .L2807
	cmp.l #255,%d0
	jhi .L2808
	pea 1(%a4)
	lea memcpy,%a6
	moveq #1,%d4
	move.l %d2,-(%sp)
	lea (124,%sp),%a3
	move.l %a3,-(%sp)
	jsr (%a6)
	lea (12,%sp),%sp
.L2794:
	cmp.l %d4,%a4
	jcc .L2806
	clr.l %d0
	jra .L2792
.L2806:
	moveq #47,%d1
	move.b 1(%a3),%d5
	move.b %d5,%d0
	extb.l %d0
	cmp.l %d0,%d1
	jeq .L2795
	tst.b %d5
	jne .L2796
.L2795:
	lea (116,%sp),%a0
	clr.b %d0
	move.l %a0,44(%sp)
	move.b %d0,1(%a3)
	pea 2.w
	pea 52(%sp)
	pea 52(%sp)
	jsr mount_volume
	move.l 60(%sp),%a2
	move.l %d0,%d3
	lea (12,%sp),%sp
	tst.l %d0
	jne .L2797
	move.l %a2,68(%sp)
	pea 512.w
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%d2
	tst.l %a0
	jne .L2798
	pea 17.w
	moveq #17,%d3
	move.l %a2,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
.L2799:
	move.l %d3,%d0
	neg.l %d0
.L2792:
	movem.l (%sp),#31996
	lea (372,%sp),%sp
	rts
.L2798:
	move.l %a0,12(%a2)
	move.l 44(%sp),-(%sp)
	pea 72(%sp)
	jsr follow_path
	addq.l #8,%sp
	move.l %d0,%d3
	tst.l %d0
	jne .L2800
	moveq #-96,%d1
	move.b 111(%sp),%d0
	and.l %d1,%d0
	tst.b %d0
	jeq .L2809
	moveq #6,%d3
.L2801:
	move.l %d2,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
.L2797:
	move.l %d3,-(%sp)
	move.l %a2,-(%sp)
	jsr unlock_volume
	addq.l #8,%sp
	moveq #-9,%d0
	and.l %d3,%d0
	tst.l %d0
	jne .L2799
	move.b %d5,1(%a3)
.L2796:
	addq.l #1,%d4
	addq.l #1,%a3
	jra .L2794
.L2800:
	moveq #4,%d0
	cmp.l %d3,%d0
	jne .L2801
	move.l %a2,52(%sp)
	clr.l -(%sp)
	move.l %sp,%d7
	add.l #56,%d7
	move.l %d7,-(%sp)
	jsr create_chain
	addq.l #8,%sp
	move.l %d0,%d6
	tst.l %d0
	jeq .L2810
	moveq #1,%d1
	cmp.l %d0,%d1
	jeq .L2811
	moveq #-1,%d0
	cmp.l %d6,%d0
	jne .L2803
.L2804:
	moveq #1,%d3
.L2802:
	move.l %d6,-(%sp)
	move.l %d7,-(%sp)
	jsr (remove_chain.constprop.0)
	addq.l #8,%sp
	jra .L2801
.L2803:
	move.l %d6,-(%sp)
	move.l %a2,-(%sp)
	jsr dir_clear
	addq.l #8,%sp
	tst.l %d0
	jne .L2804
	pea 11.w
	move.l %a2,%d3
	pea 32.w
	add.l #52,%d3
	lea st_clust,%a5
	move.l %d3,-(%sp)
	jsr memset
	moveq #46,%d1
	move.b %d1,52(%a2)
	move.l #8540,%d1
	moveq #16,%d0
	move.l %d1,74(%a2)
	move.b %d0,63(%a2)
	move.l %d6,-(%sp)
	move.l %d3,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	pea 32.w
	move.l %d3,-(%sp)
	add.l #32,%d3
	move.l %d3,-(%sp)
	jsr (%a6)
	lea (36,%sp),%sp
	moveq #46,%d0
	move.b %d0,85(%a2)
	move.l 76(%sp),-(%sp)
	move.l %d3,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	moveq #1,%d1
	move.b %d1,4(%a2)
	pea 80(%sp)
	jsr dir_register
	lea (16,%sp),%sp
	move.l %d0,%d3
	tst.l %d0
	jne .L2802
	move.l 96(%sp),%a0
	move.l #8540,%d0
	move.l %d0,14(%a0)
	move.l 96(%sp),%a0
	move.l %d0,22(%a0)
	move.l %d6,-(%sp)
	move.l 100(%sp),-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	move.l 108(%sp),%a0
	moveq #16,%d1
	moveq #1,%d0
	move.b %d1,11(%a0)
	move.b %d0,4(%a2)
	move.l %a2,-(%sp)
	jsr sync_fs
	lea (16,%sp),%sp
	move.l %d0,%d3
	jra .L2801
.L2810:
	moveq #7,%d3
	jra .L2802
.L2811:
	moveq #2,%d3
	jra .L2802
.L2809:
	moveq #8,%d3
	jra .L2801
.L2807:
	moveq #-1,%d0
	jra .L2792
.L2808:
	moveq #-6,%d0
	jra .L2792
	.size	kf_mkdirs, .-kf_mkdirs
	.section	.rodata.kf_write.str1.1,"aMS",@progbits,1
.LC215:
	.string	"%s.TMP"
	.section	.text.kf_write,"ax",@progbits
	.align	2
	.globl	kf_write
	.type	kf_write, @function
kf_write:
	link.w %fp,#-992
	movem.l #15420,(%sp)
	move.l 8(%fp),%d5
	move.l 16(%fp),%a2
	clr.l -960(%fp)
	tst.l mounted
	jeq .L2830
	move.l %d5,-(%sp)
	pea .LC215
	move.l %fp,%d3
	pea 260.w
	add.l #-816,%d3
	move.l %fp,%d2
	add.l #-556,%d2
	move.l %d3,-(%sp)
	jsr snprintf
	pea 10.w
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	jsr f_open
	lea (28,%sp),%sp
	tst.l %d0
	jeq .L2817
.L2836:
	neg.l %d0
	jra .L2815
.L2817:
	pea -960(%fp)
	move.l %a2,-(%sp)
	move.l 12(%fp),-(%sp)
	move.l %d2,-(%sp)
	jsr f_write
	move.l %d0,%d4
	move.l %d2,-(%sp)
	jsr f_close
	lea (20,%sp),%sp
	lea (f_unlink.isra.0),%a0
	move.l %d0,%d2
	tst.l %d4
	jne .L2831
	cmp.l -960(%fp),%a2
	jne .L2832
	tst.l %d0
	jeq .L2819
.L2818:
	move.l %d3,-(%sp)
	jsr (%a0)
	addq.l #4,%sp
	move.l %d2,%d0
	neg.l %d0
.L2815:
	movem.l -992(%fp),#15420
	unlk %fp
	rts
.L2831:
	move.l %d4,%d2
	jra .L2818
.L2832:
	moveq #7,%d2
	jra .L2818
.L2819:
	move.l %d5,-(%sp)
	lea unlock_volume,%a3
	jsr (%a0)
	pea -952(%fp)
	move.l %d3,-956(%fp)
	move.l %d5,-952(%fp)
	jsr get_ldnumber
	pea 2.w
	pea -948(%fp)
	pea -956(%fp)
	jsr mount_volume
	move.l -948(%fp),%a2
	move.l %d0,%d2
	lea (20,%sp),%sp
	tst.l %d0
	jne .L2820
	pea 512.w
	move.l %a2,-912(%fp)
	jsr pvPortMalloc
	addq.l #4,%sp
	move.l %a0,%d3
	tst.l %a0
	jne .L2821
	pea 17.w
	moveq #17,%d2
	move.l %a2,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
.L2822:
	move.l %d2,%d0
	jra .L2836
.L2821:
	move.l %a0,12(%a2)
	move.l -956(%fp),-(%sp)
	move.l %fp,%d4
	add.l #-912,%d4
	move.l #follow_path,%d5
	move.l %d5,%a0
	move.l %d4,-(%sp)
	jsr (%a0)
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2823
	moveq #-96,%d1
	move.b -869(%fp),%d0
	and.l %d1,%d0
	tst.b %d0
	jne .L2833
	pea 32.w
	lea memcpy,%a5
	lea (-864,%fp),%a4
	move.l -884(%fp),-(%sp)
	pea -944(%fp)
	jsr (%a5)
	pea 48.w
	move.l %d4,-(%sp)
	move.l %a4,-(%sp)
	jsr (%a5)
	move.l -952(%fp),-(%sp)
	move.l %d5,%a0
	move.l %a4,-(%sp)
	jsr (%a0)
	lea (32,%sp),%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2824
	move.l -904(%fp),%d0
	cmp.l -856(%fp),%d0
	jne .L2834
	move.l -896(%fp),%d1
	cmp.l -848(%fp),%d1
	jeq .L2825
.L2834:
	moveq #8,%d2
	jra .L2823
.L2824:
	moveq #4,%d0
	cmp.l %d2,%d0
	jne .L2823
.L2825:
	move.l %a4,-(%sp)
	jsr dir_register
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2823
	pea 19.w
	pea -931(%fp)
	move.l -836(%fp),%a4
	pea 13(%a4)
	jsr (%a5)
	lea (12,%sp),%sp
	move.b -933(%fp),%d0
	btst #4,%d0
	jne .L2826
	moveq #32,%d1
	or.l %d1,%d0
.L2826:
	move.b %d0,11(%a4)
	moveq #1,%d0
	move.b %d0,4(%a2)
	move.b 11(%a4),%d0
	btst #4,%d0
	jeq .L2828
	move.l -856(%fp),%d1
	cmp.l -904(%fp),%d1
	jeq .L2828
	move.l %a4,-(%sp)
	move.b (%a2),-(%sp)
	subq.l #3,%sp
	jsr (ld_clust.isra.0)
	addq.l #4,%sp
	move.l %d0,(%sp)
	move.l %a2,-(%sp)
	jsr clst2sect
	addq.l #8,%sp
	tst.l %d0
	jeq .L2835
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr move_window
	addq.l #8,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2823
	clr.l %d0
	move.b 85(%a2),%d0
	moveq #46,%d1
	cmp.l %d0,%d1
	jne .L2828
	move.l -856(%fp),-(%sp)
	pea 84(%a2)
	move.l %a2,-(%sp)
	jsr st_clust
	lea (12,%sp),%sp
	moveq #1,%d0
	move.b %d0,4(%a2)
.L2828:
	move.l %d4,-(%sp)
	jsr dir_remove
	addq.l #4,%sp
	move.l %d0,%d2
	tst.l %d0
	jne .L2823
	move.l %a2,-(%sp)
	jsr sync_fs
	addq.l #4,%sp
	move.l %d0,%d2
.L2823:
	move.l %d3,-(%sp)
	jsr vPortFree
	addq.l #4,%sp
.L2820:
	move.l %d2,-(%sp)
	move.l %a2,-(%sp)
	jsr (%a3)
	addq.l #8,%sp
	jra .L2822
.L2833:
	moveq #6,%d2
	jra .L2823
.L2835:
	moveq #2,%d2
	jra .L2823
.L2830:
	moveq #-1,%d0
	jra .L2815
	.size	kf_write, .-kf_write
	.section	.text.rt_pick,"ax",@progbits
	.align	2
	.globl	rt_pick
	.type	rt_pick, @function
rt_pick:
	lea (-12,%sp),%sp
	move.l rt_ready,%d0
	movem.l #1036,(%sp)
	lea rt_tcb,%a2
.L2838:
	tst.l %d0
	jeq .L2837
	move.l %d0,%d2
	neg.l %d2
	move.l #3941,%d1
	moveq #12,%d3
	and.l %d0,%d2
	muls.l %d2,%d1
	lsr.l %d3,%d1
	moveq #15,%d3
	and.l %d3,%d1
	move.l (%a2,%d1.l*4),%a0
	moveq #16,%d1
.L2841:
	move.l 4(%a0),%a1
	tst.l %a1
	jeq .L2839
	move.l (%a1),%a0
	tst.l %a0
	jeq .L2840
	subq.l #1,%d1
	tst.l %d1
	jne .L2841
.L2840:
	eor.l %d2,%d0
	jra .L2838
.L2839:
	move.l rt_ready,%d1
	and.l 8(%a0),%d1
	tst.l %d1
	jeq .L2840
	move.l %a0,%d0
.L2837:
	movem.l (%sp),#1036
	lea (12,%sp),%sp
	rts
	.size	rt_pick, .-rt_pick
	.section	.text.rt_sem_take_slow,"ax",@progbits
	.align	2
	.globl	rt_sem_take_slow
	.type	rt_sem_take_slow, @function
rt_sem_take_slow:
	lea (-16,%sp),%sp
	movem.l #3084,(%sp)
	move.l 20(%sp),%a3
	move.l 24(%sp),%d0
	move.l rt_cur,%a2
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d2
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	tst.b 8(%a3)
	jne .L2850
	move.l (%a3),%d1
	tst.l %d1
	jne .L2851
	move.l %a2,(%a3)
.L2852:
	cmp.l (%a3),%a2
	seq %d0
	extb.l %d0
	neg.l %d0
.L2853:
#APP
| 57 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
	movem.l (%sp),#3084
	lea (16,%sp),%sp
	rts
.L2851:
	tst.l %d0
	jeq .L2852
	tst.l %a2
	jeq .L2852
	cmp.l %d1,%a2
	jeq .L2852
	move.l %a3,%d1
	addq.l #4,%d1
	move.l %d1,20(%a2)
	move.l 8(%a2),%d1
	move.l %a3,4(%a2)
	or.l %d1,4(%a3)
	move.l %d0,-(%sp)
	move.l %a2,-(%sp)
	jsr rt_sleep_on
#APP
| 129 "../drum_machine/kernel/rtos/rtos.h" 1
	trap #14
| 0 "" 2
#NO_APP
	addq.l #8,%sp
	jra .L2852
.L2850:
	tst.b 9(%a3)
	jeq .L2854
	clr.b %d0
	move.b %d0,9(%a3)
	moveq #1,%d0
	jra .L2853
.L2854:
	tst.l %d0
	jeq .L2856
	tst.l %a2
	jeq .L2856
	move.l rt_ready,%d3
	clr.b %d1
	move.b %d1,26(%a2)
	move.l %a3,%d1
	addq.l #4,%d1
	move.l %d1,20(%a2)
	move.l 8(%a2),%d1
	or.l %d1,4(%a3)
	move.l 8(%a2),%d1
	not.l %d1
	move.l %d0,-(%sp)
	and.l %d3,%d1
	move.l %a2,-(%sp)
	move.l %d1,rt_ready
	jsr rt_sleep_on
#APP
| 129 "../drum_machine/kernel/rtos/rtos.h" 1
	trap #14
| 0 "" 2
#NO_APP
	clr.l %d0
	move.b 26(%a2),%d0
	addq.l #8,%sp
	jra .L2853
.L2856:
	clr.l %d0
	jra .L2853
	.size	rt_sem_take_slow, .-rt_sem_take_slow
	.section	.text.rt_sem_give_slow,"ax",@progbits
	.align	2
	.globl	rt_sem_give_slow
	.type	rt_sem_give_slow, @function
rt_sem_give_slow:
	move.l %d3,-(%sp)
	move.l %d2,-(%sp)
	move.l 12(%sp),%a0
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d3
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	move.b 8(%a0),%d1
	jne .L2864
	move.l rt_cur,%d0
	cmp.l (%a0),%d0
	jne .L2870
.L2864:
	move.l 4(%a0),%d2
	tst.l %d2
	jeq .L2866
	move.l %d2,%d0
	neg.l %d0
	lea rt_tcb,%a1
	and.l %d2,%d0
	move.l #3941,%d2
	muls.l %d2,%d0
	moveq #12,%d2
	lsr.l %d2,%d0
	moveq #15,%d2
	and.l %d2,%d0
	move.l (%a1,%d0.l*4),%a1
	tst.b %d1
	jne .L2867
	move.l %a1,(%a0)
.L2867:
	moveq #1,%d0
	move.b %d0,26(%a1)
	move.l %a1,-(%sp)
	jsr rt_unwait
	jsr rt_check
	addq.l #4,%sp
.L2868:
	moveq #1,%d0
.L2865:
#APP
| 57 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %d3,%sr
| 0 "" 2
#NO_APP
	move.l (%sp)+,%d2
	move.l (%sp)+,%d3
	rts
.L2866:
	tst.b %d1
	jne .L2869
	clr.l (%a0)
	jra .L2868
.L2869:
	moveq #1,%d2
	move.b %d2,9(%a0)
	jra .L2868
.L2870:
	clr.l %d0
	jra .L2865
	.size	rt_sem_give_slow, .-rt_sem_give_slow
	.section	.rodata.sddec_run.str1.1,"aMS",@progbits,1
.LC216:
	.string	"GPIO1 bit 6 = 1 (stock USB ON, first step)"
.LC217:
	.string	"GPIO1 bit 7 = 0 (the card handed to the USB chip)"
.LC218:
	.string	" (CSD)"
.LC219:
	.string	" (CID: manufacturer, OEM, name, rev, serial, date)"
.LC220:
	.string	"SET_BUS_WIDTH"
.LC221:
	.string	"A"
.LC222:
	.string	"CRC_ON_OFF (SPI)"
.LC223:
	.string	" "
.LC224:
	.string	"SEND_SCR"
.LC225:
	.string	"SET_CLR_CARD_DETECT"
.LC226:
	.string	"SD_SEND_OP_COND"
.LC227:
	.string	"SET_WR_BLK_ERASE_COUNT"
.LC228:
	.string	"SEND_NUM_WR_BLOCKS"
.LC229:
	.string	"SD_STATUS"
.LC230:
	.string	"GO_IDLE_STATE"
.LC231:
	.string	"SEND_OP_COND (MMC)"
.LC232:
	.string	"ALL_SEND_CID"
.LC233:
	.string	"SEND_RELATIVE_ADDR"
.LC234:
	.string	"IO_SEND_OP_COND (SDIO)"
.LC235:
	.string	"SWITCH_FUNC"
.LC236:
	.string	"SELECT_CARD"
.LC237:
	.string	"SEND_IF_COND"
.LC238:
	.string	"SEND_CSD"
.LC239:
	.string	"SEND_CID"
.LC240:
	.string	"VOLTAGE_SWITCH"
.LC241:
	.string	"STOP_TRANSMISSION"
.LC242:
	.string	"SEND_STATUS"
.LC243:
	.string	"GO_INACTIVE_STATE"
.LC244:
	.string	"SET_BLOCKLEN"
.LC245:
	.string	"READ_SINGLE_BLOCK"
.LC246:
	.string	"READ_MULTIPLE_BLOCK"
.LC247:
	.string	"SET_BLOCK_COUNT"
.LC248:
	.string	"WRITE_BLOCK"
.LC249:
	.string	"WRITE_MULTIPLE_BLOCK"
.LC250:
	.string	"APP_CMD"
.LC251:
	.string	"READ_OCR (SPI)"
.LC252:
	.string	"R3 OCR"
.LC253:
	.string	"R7"
.LC254:
	.string	"R6"
.LC255:
	.string	"R1"
.LC256:
	.string	"(none)"
.LC257:
	.string	"capture: %u records, %u clock edges seen, %u loop passes, %u ms, %u passes/ms (one sample every %u ns)"
.LC258:
	.string	"%8u us  -- %s"
.LC259:
	.string	"%8u us  %4u kHz      <- R2 %08x %08x %08x %08x%s"
.LC260:
	.string	"%8u us            (an ACMD after CMD55 lost to the sampling)"
.LC261:
	.string	" A?"
.LC262:
	.string	"%8u us  %4u kHz  -> %sCMD%-2u arg %08x  %s"
.LC263:
	.string	"%s%s%u"
.LC264:
	.string	"%8u us  %4u kHz      <- %s %08x"
.LC265:
	.string	"%8u us  -- %u frames in a row with a bad CRC: the clock is past the sampling, listing stops (counted on)"
.LC266:
	.string	"frames: %u good, %u bad CRC, %u stray (a good CRC no command waited for: noise) (%u total)"
.LC267:
	.string	"commands in order: %s"
.LC268:
	.string	"first clock edge at %u us; %u edges before the card was handed, %u after"
.LC269:
	.string	"no clock edge at all: the CPU does not see the bus the USB chip drives (a switch between them), or the chip did not start the card"
.LC270:
	.string	"clock periods %-40s %u"
.LC271:
	.string	"DAT0 start bits (high -> low at an edge): %u, the first at %u us"
	.section	.text.sddec_run,"ax",@progbits
	.align	2
	.globl	sddec_run
	.type	sddec_run, @function
sddec_run:
	link.w %fp,#-912
	move.l 16(%fp),-780(%fp)
	move.l 20(%fp),-776(%fp)
	movem.l #15612,(%sp)
	pea 32.w
	move.l #8750,%d4
	clr.l -(%sp)
	pea -768(%fp)
	jsr memset
	move.l 8(%fp),%a0
	lea (12,%sp),%sp
	clr.b %d0
	move.l 16(%a0),%d2
	move.l %d2,%d1
	move.b %d0,-400(%fp)
	move.l 12(%a0),%d0
	divu.l %d4,%d1
	cmp.l #8749,%d2
	jls .L2952
	move.l %d0,%d3
	divu.l %d1,%d3
	cmp.l %d1,%d0
	jcs .L2953
	move.l #1000000,%d2
	divu.l %d3,%d2
.L2872:
	move.l %d2,-(%sp)
	move.l 8(%fp),%a0
	moveq #15,%d4
	moveq #-1,%d2
	moveq #-1,%d7
	clr.l %d6
	clr.l %d5
	sub.l %a2,%a2
	move.w #255,%a5
	move.l %d3,-(%sp)
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l 8(%a0),-(%sp)
	move.l 4(%a0),-(%sp)
	pea .LC257
	pea 200.w
	pea -600(%fp)
	jsr snprintf
	lea (36,%sp),%sp
	pea -600(%fp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	addq.l #8,%sp
	moveq #-1,%d1
	move.l %d1,-828(%fp)
	moveq #1,%d1
	move.l %d4,-840(%fp)
	clr.l %d4
	clr.l -824(%fp)
	clr.l -796(%fp)
	move.l %d2,-788(%fp)
	clr.l -800(%fp)
	move.l %d7,-832(%fp)
	clr.l -804(%fp)
	move.l %d1,-868(%fp)
	clr.l -848(%fp)
	clr.l -844(%fp)
	clr.l -808(%fp)
	clr.l -816(%fp)
	clr.l -820(%fp)
	clr.l -812(%fp)
	clr.l -852(%fp)
	clr.l -856(%fp)
	clr.l -860(%fp)
	clr.l -864(%fp)
	clr.l -836(%fp)
.L2873:
	move.l -836(%fp),%d1
	move.l 8(%fp),%a0
	cmp.l 4(%a0),%d1
	jcs .L2944
	move.l -800(%fp),-(%sp)
	lea snprintf,%a3
	move.l %fp,%d4
	move.l -808(%fp),%d2
	sub.l -848(%fp),%d2
	add.l #-780,%d4
	lea line,%a2
	move.l -848(%fp),-(%sp)
	move.l %d2,-(%sp)
	move.l -816(%fp),-(%sp)
	move.l %fp,%d2
	pea .LC266
	add.l #-600,%d2
	pea 200.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d2,-(%sp)
	move.l %d3,-772(%fp)
	move.l %d4,-(%sp)
	jsr (%a2)
	lea (36,%sp),%sp
	move.l #.LC256,%d0
	tst.l %d6
	jeq .L2945
	move.l %fp,%d0
	add.l #-400,%d0
.L2945:
	move.l %d0,-(%sp)
	pea .LC267
	moveq #-1,%d7
	pea 200.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d2,-(%sp)
	move.l %d4,-(%sp)
	jsr (%a2)
	lea (24,%sp),%sp
	cmp.l -828(%fp),%d7
	jeq .L2946
	move.l 8(%fp),%a0
	move.l 8(%a0),%d5
	sub.l -824(%fp),%d5
	move.l -828(%fp),-(%sp)
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #4,%sp
	move.l %d5,(%sp)
	move.l -824(%fp),-(%sp)
	move.l %d0,-(%sp)
	pea .LC268
	pea 200.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d2,-(%sp)
	move.l %d4,-(%sp)
	jsr (%a2)
	lea (32,%sp),%sp
.L2947:
	clr.l %d5
	lea (-768,%fp),%a5
	lea (HN.0),%a4
.L2949:
	move.l (%a5,%d5.l),%d0
	tst.l %d0
	jeq .L2948
	move.l %d0,-(%sp)
	move.l (%a4,%d5.l),-(%sp)
	pea .LC270
	pea 200.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d2,-(%sp)
	move.l %d3,-772(%fp)
	move.l %d4,-(%sp)
	jsr (%a2)
	lea (28,%sp),%sp
.L2948:
	addq.l #4,%d5
	moveq #32,%d0
	cmp.l %d5,%d0
	jne .L2949
	moveq #-1,%d1
	cmp.l -832(%fp),%d1
	jeq .L2995
	move.l -832(%fp),-(%sp)
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #8,%sp
.L2951:
	move.l %d0,-(%sp)
	move.l -804(%fp),-(%sp)
	pea .LC271
	pea 200.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d2,-(%sp)
	move.l %d3,-772(%fp)
	move.l %d4,-(%sp)
	jsr (%a2)
	move.l -816(%fp),%d0
	lea (28,%sp),%sp
	movem.l -912(%fp),#15612
	unlk %fp
	rts
.L2952:
	clr.l %d3
.L2953:
	clr.l %d2
	jra .L2872
.L2944:
	move.l -836(%fp),%d1
	move.l 12(%fp),%a0
	move.w (%a0,%d1.l*2),%d0
	jpl .L2874
	move.l %d0,%d2
	and.l #32767,%d2
	move.l %d2,%a3
	tst.l %d2
	jne .L2875
	move.l -796(%fp),%d2
	lea .LC216,%a4
	addq.l #1,%d2
	tst.l -796(%fp)
	jeq .L2876
	move.l -864(%fp),%d7
	lea .LC217,%a4
	move.l %d7,-788(%fp)
.L2876:
	move.l -864(%fp),-(%sp)
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #4,%sp
	move.l %a4,(%sp)
	move.l %d0,-(%sp)
	pea .LC258
	pea 200.w
	pea -600(%fp)
	jsr snprintf
	pea -600(%fp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	lea (28,%sp),%sp
	move.l %d2,-796(%fp)
.L2875:
	move.l -840(%fp),%d1
	move.l %a3,%d0
	add.l %d0,-864(%fp)
	move.l %d4,%d0
	move.l %d1,-792(%fp)
.L2877:
	move.l -792(%fp),%d2
	addq.l #1,-836(%fp)
	move.l %d0,%d4
	move.l %d2,-840(%fp)
	jra .L2873
.L2874:
	clr.l %d1
	moveq #15,%d2
	moveq #1,%d7
	move.w %d0,%d1
	and.l %d0,%d2
	and.l %d0,%d7
	lsr.l #4,%d1
	add.l %d1,-864(%fp)
	move.l %d7,%a1
	move.w %d7,%a0
	move.l %d2,-792(%fp)
	moveq #-1,%d2
	cmp.l -828(%fp),%d2
	jne .L2878
	move.l -864(%fp),%d7
	move.l %d7,-828(%fp)
.L2878:
	moveq #-1,%d2
	cmp.l -788(%fp),%d2
	jne .L2879
	addq.l #1,-824(%fp)
.L2879:
	tst.l %d1
	jeq .L2880
	move.l %d3,%d2
	divu.l %d1,%d2
	moveq #99,%d7
	cmp.l %d2,%d7
	jcc .L2956
	cmp.l #199,%d2
	jls .L2957
	cmp.l #299,%d2
	jls .L2958
	cmp.l #449,%d2
	jls .L2959
	cmp.l #999,%d2
	jls .L2960
	cmp.l #1999,%d2
	jls .L2961
	cmp.l #3999,%d2
	jhi .L2962
	moveq #6,%d2
.L2881:
	lsl.l #2,%d2
	lea (%fp,%d2.l),%a3
	addq.l #1,-768(%a3)
.L2880:
	btst #1,%d0
	jne .L2882
	move.l -840(%fp),%d2
	btst #1,%d2
	jeq .L2882
	addq.l #1,-804(%fp)
	moveq #-1,%d7
	cmp.l -832(%fp),%d7
	jne .L2882
	move.l -864(%fp),%d2
	move.l %d2,-832(%fp)
.L2882:
	tst.l %d4
	jne .L2964
	move.w %a0,%d7
	jne .L2993
	move.l -864(%fp),%d7
	clr.l %d2
	clr.l -852(%fp)
	move.l %d7,-856(%fp)
.L2883:
	add.l %d1,-852(%fp)
	move.l %d2,%d1
	lea (%fp,%d4.l),%a3
	move.l %d4,%d0
	addq.l #1,%d1
	addq.l #1,%d0
	subq.l #1,%d4
	move.w %a1,%d7
	move.l %d1,-812(%fp)
	move.b %d7,-736(%a3)
	tst.l %d4
	jne .L2884
	move.w %a0,%d1
	jne .L2966
	move.l #136,%d2
	moveq #2,%d4
	move.l %d2,-860(%fp)
	cmp.l %a5,%d4
	jeq .L2877
	moveq #9,%d1
	cmp.l %a5,%d1
	jeq .L2877
	moveq #10,%d2
	cmp.l %a5,%d2
	jeq .L2877
	moveq #48,%d1
	move.l %d1,-860(%fp)
	jra .L2877
.L2956:
	clr.l %d2
	jra .L2881
.L2957:
	moveq #1,%d2
	jra .L2881
.L2958:
	moveq #2,%d2
	jra .L2881
.L2959:
	moveq #3,%d2
	jra .L2881
.L2960:
	moveq #4,%d2
	jra .L2881
.L2961:
	moveq #5,%d2
	jra .L2881
.L2962:
	moveq #7,%d2
	jra .L2881
.L2964:
	move.l -812(%fp),%d2
	jra .L2883
.L2884:
	cmp.l -860(%fp),%d0
	jcs .L2877
	moveq #1,%d7
	cmp.l %d0,%d7
	jcc .L2877
	cmp.l -812(%fp),%d7
	jcc .L2971
	cmp.l -852(%fp),%d2
	jhi .L2971
	move.l -852(%fp),%d0
	divu.l %d2,%d0
	move.l %d3,%d2
	divu.l %d0,%d2
	move.l %d2,-840(%fp)
.L2885:
	addq.l #1,-800(%fp)
	move.l -860(%fp),%d4
	cmp.l #136,%d4
	jne .L2886
	clr.l %d0
	move.b -601(%fp),%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2973
	clr.l %d0
	lea (-728,%fp),%a0
	clr.b %d2
.L2889:
	move.l %d2,%d1
	clr.l %d4
	move.b %d2,%d4
	moveq #127,%d2
	clr.l %d7
	move.b (%a0,%d0.l),%d7
	lsr.l #6,%d4
	add.l %d1,%d1
	and.l %d2,%d1
	move.b %d1,%d2
	cmp.l %d4,%d7
	jeq .L2888
	moveq #9,%d2
	eor.l %d1,%d2
.L2888:
	addq.l #1,%d0
	moveq #120,%d4
	cmp.l %d0,%d4
	jne .L2889
	pea 7.w
	pea 128.w
	pea -736(%fp)
	and.l #255,%d2
	jsr field
	lea (12,%sp),%sp
	cmp.l %d2,%d0
	jne .L2973
	tst.l %a2
	jne .L2890
	addq.l #1,-848(%fp)
.L2887:
	addq.l #1,-808(%fp)
	moveq #24,%d4
	addq.l #1,-844(%fp)
	cmp.l -844(%fp),%d4
	jne .L2993
	tst.l -868(%fp)
	jeq .L2993
	move.l -856(%fp),-(%sp)
	move.l %fp,%d2
	add.l #-600,%d2
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #8,%sp
	pea 24.w
	move.l %d0,-(%sp)
	pea .LC265
	pea 200.w
	move.l %d2,-(%sp)
	jsr snprintf
	move.l %d2,-(%sp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	lea (28,%sp),%sp
	clr.l -868(%fp)
	jra .L2993
.L2971:
	clr.l -840(%fp)
	jra .L2885
.L2890:
	tst.l -868(%fp)
	jeq .L2975
	cmp.l #399,%d5
	jhi .L2975
	lea .LC219,%a4
	moveq #9,%d7
	cmp.l %a5,%d7
	jne .L2892
	lea .LC218,%a4
.L2892:
	pea 32.w
	move.l %fp,%d2
	pea 104.w
	add.l #-736,%d2
	lea field,%a2
	addq.l #1,%d5
	move.l %d2,-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	move.l %d0,%a3
	pea 32.w
	pea 72.w
	move.l %d2,-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	move.l %d0,%d7
	pea 32.w
	pea 40.w
	move.l %d2,-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	move.l %d0,%d4
	pea 32.w
	pea 8.w
	move.l %d2,-(%sp)
	jsr (%a2)
	lea (12,%sp),%sp
	move.l %d0,%d2
	move.l -856(%fp),-(%sp)
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #4,%sp
	move.l %a4,(%sp)
	move.l %a3,-(%sp)
	move.l %d7,-(%sp)
	move.l %d4,-(%sp)
	move.l %d2,-(%sp)
	move.l -840(%fp),-(%sp)
	move.l %fp,%d2
	add.l #-600,%d2
	move.l %d0,-(%sp)
	pea .LC259
	pea 200.w
	move.l %d2,-(%sp)
	jsr snprintf
	lea (36,%sp),%sp
	move.l %d2,(%sp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	addq.l #8,%sp
.L2975:
	clr.l %d4
	jra .L2891
.L2886:
	pea 6.w
	clr.l %d4
	pea 2.w
	move.b -735(%fp),%d4
	pea -736(%fp)
	jsr field
	lea (12,%sp),%sp
	move.l %d0,%d2
	pea 7.w
	pea 40.w
	pea -736(%fp)
	jsr field
	lea (12,%sp),%sp
	move.l %d0,-872(%fp)
	tst.l %d4
	jne .L2978
	moveq #63,%d0
	cmp.l %d2,%d0
	jne .L2978
	moveq #127,%d1
	cmp.l -872(%fp),%d1
	seq %d7
	extb.l %d7
	neg.l %d7
.L2893:
	clr.l %d0
	move.b -689(%fp),%d0
	subq.l #1,%d0
	tst.l %d0
	jne .L2887
	tst.l %d7
	jne .L2894
	sub.l %a0,%a0
	lea (-736,%fp),%a4
	clr.b %d1
.L2896:
	clr.l %d0
	move.b %d1,%d0
	move.l %d0,%a1
	moveq #127,%d0
	add.l %d1,%d1
	and.l %d1,%d0
	move.b %d0,%d1
	move.l %d0,-784(%fp)
	move.l %a1,%d0
	lsr.l #6,%d0
	move.l %d0,%a1
	clr.l %d0
	move.b (%a0,%a4.l),%d0
	move.l %d0,%a3
	cmp.l %a1,%a3
	jeq .L2895
	move.l -784(%fp),%d1
	moveq #9,%d0
	eor.l %d0,%d1
.L2895:
	addq.l #1,%a0
	moveq #40,%d0
	cmp.l %a0,%d0
	jne .L2896
	and.l #255,%d1
	cmp.l -872(%fp),%d1
	jne .L2887
.L2894:
	pea 32.w
	pea 8.w
	pea -736(%fp)
	jsr field
	lea (12,%sp),%sp
	move.l %d0,%a4
	tst.l %d4
	jne .L2897
	tst.l %a2
	jeq .L2898
	cmp.l #141,%a5
	seq %d0
	extb.l %d0
	neg.l %d0
	cmp.l %d0,%d7
	jeq .L2899
.L2898:
	addq.l #1,-848(%fp)
.L2973:
	sub.l %a2,%a2
	jra .L2887
.L2978:
	clr.l %d7
	jra .L2893
.L2899:
	tst.l -868(%fp)
	jne .L2900
.L2891:
	addq.l #1,-816(%fp)
	move.l %d4,%a2
	clr.l -844(%fp)
.L2993:
	clr.l %d0
	jra .L2877
.L2897:
	tst.l -820(%fp)
	jeq .L2901
	moveq #51,%d1
	cmp.l %d2,%d1
	jcs .L2902
	moveq #21,%d4
	cmp.l %d2,%d4
	jcs .L2903
	moveq #6,%d7
	cmp.l %d2,%d7
	jeq .L2904
	moveq #13,%d0
	cmp.l %d2,%d0
	jne .L2902
.L2904:
	move.l %d2,%a5
	lea (100,%a5),%a5
	move.w #1,%a3
	clr.l -820(%fp)
.L2905:
	tst.l %d2
	sne %d4
	extb.l %d4
	neg.l %d4
	tst.l -868(%fp)
	jeq .L2891
	cmp.l #399,%d5
	jhi .L2910
	tst.l %a3
	jeq .L2911
	moveq #23,%d7
	cmp.l %d2,%d7
	jeq .L2979
	jcs .L2913
	moveq #13,%d0
	cmp.l %d2,%d0
	jeq .L2980
	moveq #22,%d1
	cmp.l %d2,%d1
	jeq .L2981
	moveq #6,%d7
	cmp.l %d2,%d7
	jeq .L2982
.L3031:
	lea .LC89,%a2
.L3029:
	move.l #.LC221,%d7
.L2912:
	move.l -856(%fp),-(%sp)
	addq.l #1,%d5
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #4,%sp
	move.l %a2,(%sp)
	move.l %a4,-(%sp)
	move.l %d2,-(%sp)
	move.l %d7,-(%sp)
	move.l -840(%fp),-(%sp)
	move.l %fp,%d7
	add.l #-600,%d7
	move.l %d0,-(%sp)
	pea .LC262
	pea 200.w
	move.l %d7,-(%sp)
	jsr snprintf
	lea (32,%sp),%sp
	move.l %d7,(%sp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	addq.l #8,%sp
.L2910:
	move.l %d6,%d0
	add.l #12,%d0
	cmp.l #399,%d0
	jhi .L2891
	move.l #.LC4,%d0
	tst.l %a3
	jeq .L2939
	move.l #.LC221,%d0
.L2939:
	move.l #.LC4,%d1
	tst.l %d6
	jeq .L2940
	move.l #.LC223,%d1
.L2940:
	move.l %d2,-(%sp)
	lea (-400,%fp),%a0
	move.l %d0,-(%sp)
	move.l #400,%d0
	sub.l %d6,%d0
	move.l %d1,-(%sp)
	pea .LC263
	move.l %d0,-(%sp)
	pea (%a0,%d6.l)
	jsr snprintf
	lea (24,%sp),%sp
	tst.l %d0
	jle .L2891
	add.l %d0,%d6
	jra .L2891
.L2903:
	move.l %d2,%d0
	move.l #538443779,%d1
	add.l #-22,%d0
	btst %d0,%d1
	jne .L2904
.L2902:
	moveq #55,%d1
	clr.l %d4
	cmp.l %d2,%d1
	seq %d0
	tst.l %d2
	sne %d7
	extb.l %d0
	neg.l %d7
	neg.l %d0
	move.b %d7,%d4
	move.l %d0,-820(%fp)
	tst.l -868(%fp)
	jne .L2906
	move.l %d2,%a5
	jra .L2891
.L2906:
	cmp.l #399,%d5
	jhi .L2907
	move.l -856(%fp),-(%sp)
	lea (-600,%fp),%a2
	addq.l #1,%d5
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #4,%sp
	move.l %d0,(%sp)
	pea .LC260
	pea 200.w
	move.l %a2,-(%sp)
	jsr snprintf
	move.l %a2,-(%sp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	lea (24,%sp),%sp
.L2907:
	move.l %d6,%d0
	add.l #12,%d0
	cmp.l #399,%d0
	jhi .L2908
	pea .LC261
	move.l #400,%d7
	sub.l %d6,%d7
	lea (-400,%fp),%a0
	move.l %d7,-(%sp)
	pea (%a0,%d6.l)
	jsr snprintf
	lea (12,%sp),%sp
	tst.l %d0
	jle .L2909
	add.l %d0,%d6
.L2909:
	move.l %d2,%a5
	cmp.l #399,%d5
	jls .L2911
	sub.l %a3,%a3
	jra .L2910
.L2908:
	clr.l %d4
	move.b %d7,%d4
	jra .L2909
.L2901:
	moveq #55,%d1
	move.l %d2,%a5
	sub.l %a3,%a3
	cmp.l %d2,%d1
	seq %d0
	extb.l %d0
	neg.l %d0
	move.l %d0,-820(%fp)
	jra .L2905
.L2913:
	moveq #42,%d0
	cmp.l %d2,%d0
	jeq .L2983
	moveq #51,%d1
	cmp.l %d2,%d1
	jeq .L2984
	moveq #41,%d4
	cmp.l %d2,%d4
	jeq .L2985
	move.l -868(%fp),%d4
	jra .L3031
.L2911:
	moveq #59,%d7
	sub.l %a3,%a3
	cmp.l %d2,%d7
	jcs .L2914
	move.l %d2,%d0
	add.l %d0,%d0
	move.w .L2915(%pc,%d0.l),%d0
	ext.l %d0
	jmp %pc@(2,%d0:l)
	.balignw 2,0x284c
.L2915:
	.word .L2937-.L2915
	.word .L2936-.L2915
	.word .L2935-.L2915
	.word .L2934-.L2915
	.word .L2914-.L2915
	.word .L2933-.L2915
	.word .L2932-.L2915
	.word .L2931-.L2915
	.word .L2930-.L2915
	.word .L2929-.L2915
	.word .L2928-.L2915
	.word .L2927-.L2915
	.word .L2926-.L2915
	.word .L2925-.L2915
	.word .L2914-.L2915
	.word .L2924-.L2915
	.word .L2923-.L2915
	.word .L2922-.L2915
	.word .L2921-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2920-.L2915
	.word .L2919-.L2915
	.word .L2918-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2917-.L2915
	.word .L2914-.L2915
	.word .L2914-.L2915
	.word .L2916-.L2915
	.word .L2986-.L2915
.L2914:
	lea .LC89,%a2
.L3030:
	move.l #.LC223,%d7
	jra .L2912
.L2916:
	lea .LC251,%a2
	jra .L3030
.L2917:
	lea .LC250,%a2
	jra .L3030
.L2918:
	lea .LC249,%a2
	jra .L3030
.L2919:
	lea .LC248,%a2
	jra .L3030
.L2920:
	lea .LC247,%a2
	jra .L3030
.L2921:
	lea .LC246,%a2
	jra .L3030
.L2922:
	lea .LC245,%a2
	jra .L3030
.L2923:
	lea .LC244,%a2
	jra .L3030
.L2924:
	lea .LC243,%a2
	jra .L3030
.L2925:
	lea .LC242,%a2
	jra .L3030
.L2926:
	lea .LC241,%a2
	jra .L3030
.L2927:
	lea .LC240,%a2
	jra .L3030
.L2928:
	lea .LC239,%a2
	jra .L3030
.L2929:
	lea .LC238,%a2
	jra .L3030
.L2930:
	lea .LC237,%a2
	jra .L3030
.L2931:
	lea .LC236,%a2
	jra .L3030
.L2932:
	lea .LC235,%a2
	jra .L3030
.L2933:
	lea .LC234,%a2
	jra .L3030
.L2934:
	lea .LC233,%a2
	jra .L3030
.L2935:
	lea .LC232,%a2
	jra .L3030
.L2936:
	lea .LC231,%a2
	jra .L3030
.L2937:
	lea .LC230,%a2
	jra .L3030
.L2979:
	move.l -868(%fp),%d4
	lea .LC227,%a2
	jra .L3029
.L2980:
	move.l -868(%fp),%d4
	lea .LC229,%a2
	jra .L3029
.L2981:
	move.l -868(%fp),%d4
	lea .LC228,%a2
	jra .L3029
.L2982:
	move.l -868(%fp),%d4
	lea .LC220,%a2
	jra .L3029
.L2983:
	move.l -868(%fp),%d4
	lea .LC225,%a2
	jra .L3029
.L2984:
	move.l -868(%fp),%d4
	lea .LC224,%a2
	jra .L3029
.L2985:
	move.l -868(%fp),%d4
	lea .LC226,%a2
	jra .L3029
.L2986:
	lea .LC222,%a2
	jra .L3030
.L2900:
	cmp.l #399,%d5
	jhi .L2891
	lea .LC252,%a2
	tst.l %d7
	jne .L2942
	moveq #8,%d1
	cmp.l %d2,%d1
	jne .L2943
	lea .LC253,%a2
	cmp.l %a5,%d1
	jeq .L2942
.L2943:
	lea .LC255,%a2
	moveq #3,%d2
	cmp.l %a5,%d2
	jne .L2942
	lea .LC254,%a2
.L2942:
	move.l -856(%fp),-(%sp)
	move.l %fp,%d2
	add.l #-600,%d2
	addq.l #1,%d5
	move.l %d3,-(%sp)
	jsr (us_of.isra.0)
	addq.l #4,%sp
	move.l %a4,(%sp)
	move.l %a2,-(%sp)
	move.l -840(%fp),-(%sp)
	move.l %d0,-(%sp)
	pea .LC264
	pea 200.w
	move.l %d2,-(%sp)
	jsr snprintf
	move.l %d2,-(%sp)
	pea -780(%fp)
	move.l %d3,-772(%fp)
	jsr line
	lea (36,%sp),%sp
	jra .L2891
.L2966:
	moveq #48,%d7
	move.l %d7,-860(%fp)
	jra .L2877
.L2946:
	pea .LC269
	move.l %d4,-(%sp)
	jsr (%a2)
	addq.l #8,%sp
	jra .L2947
.L2995:
	clr.l %d0
	jra .L2951
	.size	sddec_run, .-sddec_run
	.section	.rodata.bench_run.str1.1,"aMS",@progbits,1
.LC272:
	.string	"# usbprobe calibration: PLLCR %08x, boot %u ms"
.LC273:
	.string	"uptime when the app starts (kernel boot, SD init, mount)"
.LC274:
	.string	"ms"
.LC275:
	.string	"boot_ms"
.LC276:
	.string	"memcpy/memset/memcmp against byte loops, offsets 0-15 x 0-15, lengths 0-80 (must be 0)"
.LC277:
	.string	"fails"
.LC278:
	.string	"libc_bad"
.LC279:
	.string	"1 timeout, 2 bus error, 4 SRAM1 copy differs, 8 SDRAM copy differs (must be 0)"
.LC280:
	.string	"flags"
.LC281:
	.string	"dma_bad"
.LC282:
	.string	"1000 SDRAM loads by the CPU, the DMA idle"
.LC283:
	.string	"cpu_sdram_idle_us"
.LC284:
	.string	"kernel dma_copy: 1 wait, 2/4/8 a copy differs, 16 tickets, 32 bus errors, 64 jobs (must be 0)"
.LC285:
	.string	"dmacopy_bad"
.LC286:
	.string	"the CPU queueing 4 copies (102 KB): what dma_copy costs the caller"
.LC287:
	.string	"dmacopy_queue_us"
.LC288:
	.string	"until all are in place (interrupts on, DMA_SHARE)"
.LC289:
	.string	"dmacopy_total_us"
.LC290:
	.string	"dma_copy_ex 96 KB SDRAM to SDRAM, DMA_FAST, to the end"
.LC291:
	.string	"dmacopy_fast_96k_us"
.LC292:
	.string	"1 wait, 8 the copy differs (must be 0)"
.LC293:
	.string	"dmacopy_fast_bad"
.LC294:
	.string	"the same while a DMA copies SDRAM to SDRAM by lines, BWC 000 (the DMA first)"
.LC295:
	.string	"cpu_sdram_dma_us"
.LC296:
	.string	"the same, BWC 001 (the core first: MPARK park on core)"
.LC297:
	.string	"cpu_sdram_dma_bwc1_us"
.LC298:
	.string	"the loop alone (move.l a2,a0; subq.l; bne.w): cycles a pass, the baseline"
.LC299:
	.string	"loop"
.LC300:
	.string	"add.l, 4 KB of code from SDRAM, warm (I-cache hits): cycles an instruction"
.LC301:
	.string	"blk4k"
.LC302:
	.string	"add.l, 16 KB of code from SDRAM (each 16-byte line misses): cycles an instruction"
.LC303:
	.string	"blk16k"
.LC304:
	.string	"the same, cycles a 16-byte line"
.LC305:
	.string	"blk16k_line"
.LC306:
	.string	"add.l, 512 bytes of code copied to SRAM0: cycles an instruction"
.LC307:
	.string	"blk_sram"
.LC308:
	.string	"_after"
.LC309:
	.string	"lcd_flush, every chunk changed: the CPU (compare, copy, queue)"
.LC310:
	.string	"lcd_flush_full_us"
.LC311:
	.string	"the same until the last byte is out (QSPI interrupt, 1960 us polled before)"
.LC312:
	.string	"lcd_frame_async_us"
.LC313:
	.string	"QSPI interrupts for that frame"
.LC314:
	.string	"irqs"
.LC315:
	.string	"lcd_frame_irqs"
.LC316:
	.string	"lcd_flush with nothing changed (the compare: 649 us before, a byte memcmp)"
.LC317:
	.string	"lcd_flush_same_us"
.LC318:
	.string	"TIMER0 counts a ms of cpu_us (8750 expected)"
.LC319:
	.string	"counts"
.LC320:
	.string	"tcn0_per_ms"
.LC321:
	.string	"that loop's passes a ms (cpu_us + TCN0 reads)"
.LC322:
	.string	"loops"
.LC323:
	.string	"poll_per_ms"
.LC324:
	.string	"audio DMA blocks x 128 frames a second of cpu_us (44100 expected)"
.LC325:
	.string	"Hz"
.LC326:
	.string	"audio_blk_hz"
.LC327:
	.string	"audio_frames a second (the render rate)"
.LC328:
	.string	"frames"
.LC329:
	.string	"audio_frames_s"
	.section	.text.bench_run,"ax",@progbits
	.align	2
	.globl	bench_run
	.type	bench_run, @function
bench_run:
	lea (-216,%sp),%sp
	moveq #-16,%d1
	move.l #sram_buf,%d0
	movem.l #31996,(%sp)
	move.l 220(%sp),%d2
	add.l #15,%d2
	move.l #-2147483644,%a0
	lea put_n,%a3
	and.l %d1,%d2
	move.l #1073742156,%d4
	move.l #-2147483648,%d7
	move.l %d0,96(%sp)
	move.l 228(%sp),%a2
	move.l %d0,100(%sp)
	move.l 224(%sp),%d3
	move.l %a0,116(%sp)
	move.l -2147483264,%d0
	move.l %d4,108(%sp)
	move.l %d2,104(%sp)
	move.l %d7,112(%sp)
	move.l %d3,-(%sp)
	move.l %d0,-(%sp)
	pea .LC272
	pea 96.w
	move.l %sp,%d4
	add.l #136,%d4
	move.l %d4,-(%sp)
	jsr snprintf
	move.l %d4,-(%sp)
	jsr (%a2)
	pea .LC273
	pea .LC274
	move.l %d3,-(%sp)
	pea .LC275
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (40,%sp),%sp
	move.l #.LC4,(%sp)
	move.l %a2,-(%sp)
	jsr sd_tests
	addq.l #8,%sp
	sub.l %a0,%a0
	moveq #11,%d0
.L3033:
	move.b %d0,(%a0,%d2.l)
	addq.l #1,%a0
	add.l #37,%d0
	cmp.l #256,%a0
	jne .L3033
	move.l %d2,%a1
	lea (640,%a1),%a1
	move.l %d2,%a5
	clr.l %d4
	lea (512,%a5),%a5
	clr.l 52(%sp)
	move.l %a1,48(%sp)
.L3034:
	clr.l %d5
	jra .L3055
.L3035:
	moveq #-91,%d0
	move.b #-91,(%a0)
	addq.l #1,%a0
	move.b %d0,-257(%a0)
	cmp.l 48(%sp),%a0
	jne .L3035
	move.l 52(%sp),%a6
	move.l %d2,%a3
	add.l %d2,%a6
	lea (256,%a3),%a3
	lea (%a3,%d5.l),%a4
	move.l %d3,-(%sp)
	move.l %a6,-(%sp)
	move.l %a4,-(%sp)
	jsr memcpy
	lea (12,%sp),%sp
	sub.l %a0,%a0
.L3036:
	cmp.l %a0,%d3
	jne .L3037
	move.l %d2,%d0
	add.l #384,%d0
	move.l %a3,%a0
.L3040:
	clr.l %d1
	move.b (%a0),%d1
	move.l %d1,%a1
	move.b 256(%a0),%d1
	cmp.l %a1,%d1
	jeq .L3038
	addq.l #1,%d4
.L3039:
	move.l %d3,-(%sp)
	move.l %a6,-(%sp)
	move.l %a4,-(%sp)
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3041
.L3044:
	addq.l #1,%d4
.L3042:
	move.l %d3,-(%sp)
	move.l %d3,-(%sp)
	move.l %a4,-(%sp)
	jsr memset
	lea (12,%sp),%sp
	move.l %d6,%a0
	clr.l %d1
	subq.l #1,%a0
.L3050:
	clr.l %d0
	move.b (%a3),%d0
	move.l %d0,%a4
	cmp.l %d5,%d1
	jcs .L3045
	cmp.l %d1,%d6
	jhi .L3105
.L3045:
	move.b 256(%a3),%d7
	move.w %d7,%a1
	tst.l %d3
	jeq .L3106
	cmp.l %a0,%d1
	seq %d0
	extb.l %d0
	neg.l %d0
	move.l %d0,%a6
.L3047:
	move.l %a1,%d7
	move.l %a6,%d0
	eor.l %d7,%d0
	move.b %d0,%d7
	clr.l %d0
	move.b %d7,%d0
.L3046:
	cmp.l %a4,%d0
	jeq .L3048
	addq.l #1,%d4
.L3049:
	addq.l #1,%d3
	addq.l #1,%d6
	moveq #81,%d0
	cmp.l %d3,%d0
	jeq .L3051
.L3053:
	move.l %a5,%a0
	jra .L3035
.L3037:
	lea (%a0,%a6.l),%a1
	move.l %a0,%d0
	add.l %d5,%d0
	addq.l #1,%a0
	move.b (%a1),(%a5,%d0.l)
	jra .L3036
.L3038:
	addq.l #1,%a0
	cmp.l %a0,%d0
	jne .L3040
	jra .L3039
.L3041:
	tst.l %d3
	jeq .L3042
	move.l %d2,%a0
	lea (255,%a0),%a0
	add.l %d6,%a0
	moveq #1,%d7
	move.b (%a0),%d0
	eor.l %d7,%d0
	move.b %d0,(%a0)
	move.l %d3,-(%sp)
	move.l %a6,-(%sp)
	move.l %a4,-(%sp)
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3044
	jra .L3042
.L3106:
	sub.l %a6,%a6
	jra .L3047
.L3105:
	move.l %d3,%d0
	jra .L3046
.L3048:
	addq.l #1,%d1
	addq.l #1,%a3
	cmp.l #128,%d1
	jne .L3050
	jra .L3049
.L3051:
	addq.l #1,%d5
	moveq #16,%d1
	cmp.l %d5,%d1
	jeq .L3052
.L3055:
	move.l %d5,%d6
	clr.l %d3
	jra .L3053
.L3052:
	addq.l #1,52(%sp)
	moveq #16,%d7
	cmp.l 52(%sp),%d7
	jne .L3034
	pea .LC276
	move.l %d2,%d7
	pea .LC277
	lea (L.3),%a3
	clr.l %d5
	add.l #16384,%d7
	lea memcpy,%a4
	move.l %d4,-(%sp)
	pea .LC278
	move.l %a2,-(%sp)
	jsr put_n
	lea (20,%sp),%sp
.L3056:
	moveq #-1,%d4
	clr.l %d3
.L3061:
	move.l 4(%a3),%a6
	moveq #2,%d0
	cmp.l %a6,%d0
	jne .L3057
	pea 2048.w
	move.l %d2,-(%sp)
	move.l %d7,-(%sp)
	jsr (%a4)
	lea (12,%sp),%sp
.L3057:
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d1
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l %d1,%a5
	move.w 1073742156,%d6
	and.l #65535,%d6
	tst.l %a6
	jne .L3058
	pea 1024.w
	move.l %d2,%a0
	add.l 8(%a3),%a0
	move.l %a0,-(%sp)
	move.l 12(%a3),%a0
	lea (8192,%a0),%a0
	pea (%a0,%d2.l)
	jsr (%a4)
.L3158:
	lea (12,%sp),%sp
.L3059:
	move.l %d6,-(%sp)
	jsr tcn_us
	move.l %a5,%d1
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
	addq.l #4,%sp
	cmp.l %d4,%d0
	jcc .L3060
	move.l %d0,%d4
.L3060:
	addq.l #1,%d3
	moveq #3,%d0
	cmp.l %d3,%d0
	jne .L3061
	move.l 16(%a3),-(%sp)
	addq.l #1,%d5
	pea .LC37
	lea (20,%a3),%a3
	move.l %d4,-(%sp)
	move.l -20(%a3),-(%sp)
	move.l %a2,-(%sp)
	jsr put_n
	lea (20,%sp),%sp
	moveq #5,%d1
	cmp.l %d5,%d1
	jne .L3056
	move.l %d2,%d3
	add.l #32768,%d3
	move.l %d2,%d4
	move.l %d2,%d1
	add.l #65536,%d4
	move.l %d3,%a4
	add.l #33792,%d1
	move.l %d3,%a0
	moveq #5,%d0
	clr.l 76(%sp)
.L3063:
	move.b %d0,(%a0)+
	add.l #13,%d0
	cmp.l %a0,%d1
	jne .L3063
	lea (D.2),%a3
	clr.l %d6
	lea (dma_run.constprop.0),%a6
	lea put_n,%a5
.L3064:
	moveq #3,%d1
	moveq #-1,%d5
	move.l %d1,48(%sp)
.L3072:
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d7
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	move.l 4(%a3),%d0
	move.l %d7,52(%sp)
	tst.l %d0
	jne .L3065
	pea 76(%sp)
	move.l 16(%a3),-(%sp)
	move.l 12(%a3),-(%sp)
	move.l 8(%a3),-(%sp)
	move.l %d3,-(%sp)
	pea dma_sram1
.L3160:
	jsr (%a6)
	lea (24,%sp),%sp
.L3066:
	move.l 52(%sp),%d7
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d7,%sr
| 0 "" 2
#NO_APP
	cmp.l %d5,%d0
	jcc .L3071
	move.l %d0,%d5
.L3071:
	subq.l #1,48(%sp)
	tst.l 48(%sp)
	jne .L3072
	move.l 4(%a3),%d0
	tst.l %d0
	jne .L3073
	pea 1024.w
	move.l %d3,-(%sp)
	pea dma_sram1
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3074
	moveq #4,%d0
	or.l %d0,76(%sp)
.L3074:
	move.l 20(%a3),-(%sp)
	addq.l #1,%d6
	pea .LC37
	lea (24,%a3),%a3
	move.l %d5,-(%sp)
	move.l -24(%a3),-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	lea (20,%sp),%sp
	moveq #12,%d0
	cmp.l %d6,%d0
	jne .L3064
	pea .LC279
	pea .LC280
	move.l 84(%sp),-(%sp)
	pea .LC281
	move.l %a2,-(%sp)
	jsr (%a5)
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d7
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	lea cpu_during,%a3
	move.l %d7,%a6
	move.l %d2,%d6
	add.l #262144,%d6
	move.l %d2,%d5
	add.l #131072,%d5
	clr.l -(%sp)
	clr.l -(%sp)
	clr.l -(%sp)
	clr.l -(%sp)
	move.l %d2,-(%sp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l %d0,%d7
	move.l %d6,(%sp)
	move.l %d5,-(%sp)
	clr.l -(%sp)
	pea 1.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d0,76(%sp)
	move.l %d6,-(%sp)
	move.l %d5,-(%sp)
	pea 1.w
	pea 1.w
	move.l %d2,-(%sp)
	jsr (%a3)
	move.l %d0,100(%sp)
	move.l %a6,%d0
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	lea (36,%sp),%sp
	move.l #.LC282,(%sp)
	pea .LC37
	move.l %d7,-(%sp)
	pea .LC283
	move.l %a2,-(%sp)
	jsr (%a5)
	lea dmac_err,%a0
	lea dma_copy_jobs,%a1
	clr.l %d0
	move.l (%a0),92(%sp)
	lea dma_sram1,%a0
	move.l (%a1),84(%sp)
	lea (20,%sp),%sp
.L3076:
	clr.b %d1
	move.b %d1,(%a0,%d0.l)
	addq.l #1,%d0
	cmp.l #2048,%d0
	jne .L3076
	move.l %d2,%d1
	add.l #36864,%d1
	moveq #1,%d0
.L3077:
	move.b %d0,(%a4)+
	addq.l #7,%d0
	cmp.l %d1,%a4
	jne .L3077
	lea cpu_us,%a5
	lea dma_copy_ex,%a4
	jsr (%a5)
	add.l #73728,%d2
	move.l %d0,%a6
	clr.l -(%sp)
	pea 2048.w
	move.l %d3,-(%sp)
	pea dma_sram1
	jsr (%a4)
	move.l %d0,%a3
	move.l %d0,96(%sp)
	clr.l -(%sp)
	pea 4092.w
	move.l %d3,-(%sp)
	move.l %d4,-(%sp)
	jsr (%a4)
	move.l %d0,116(%sp)
	lea (28,%sp),%sp
	clr.l (%sp)
	move.l #98304,-(%sp)
	move.l %d6,-(%sp)
	move.l %d5,-(%sp)
	jsr (%a4)
	move.l %d0,%d7
	move.l %d0,104(%sp)
	clr.l -(%sp)
	pea 100.w
	pea dma_sram1+1
	move.l %d2,-(%sp)
	clr.l %d2
	jsr (%a4)
	move.l %d0,84(%sp)
	move.l %d0,124(%sp)
	lea (32,%sp),%sp
	lea (80,%sp),%a4
	jsr (%a5)
	lea dma_copy_wait,%a5
	lea (96,%sp),%a0
	move.l %d0,68(%sp)
	move.l %a0,44(%sp)
.L3078:
	move.l (%a4)+,-(%sp)
	jsr (%a5)
	addq.l #4,%sp
	tst.l %d0
	sne %d0
	extb.l %d0
	neg.l %d0
	or.l %d0,%d2
	cmp.l 44(%sp),%a4
	jne .L3078
	lea cpu_us,%a4
	jsr (%a4)
	pea 2048.w
	move.l %d0,%a5
	move.l %d3,-(%sp)
	pea dma_sram1
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3079
	moveq #2,%d0
	or.l %d0,%d2
.L3079:
	pea 4092.w
	move.l %d3,-(%sp)
	move.l %d4,-(%sp)
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3080
	moveq #4,%d1
	or.l %d1,%d2
.L3080:
	move.l #98304,-(%sp)
	move.l #memcmp,%d3
	move.l %d6,-(%sp)
	move.l %d3,%a0
	move.l %d5,-(%sp)
	jsr (%a0)
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3081
	moveq #8,%d0
	or.l %d0,%d2
.L3081:
	tst.l 52(%sp)
	jne .L3082
	tst.l %a3
	jeq .L3082
	tst.l %d7
	jne .L3083
.L3082:
	moveq #16,%d1
	or.l %d1,%d2
.L3083:
	move.l dmac_err,%d0
	cmp.l 72(%sp),%d0
	jeq .L3084
	moveq #32,%d4
	or.l %d4,%d2
.L3084:
	move.l dma_copy_jobs,%d0
	sub.l 64(%sp),%d0
	subq.l #3,%d0
	tst.l %d0
	jeq .L3085
	moveq #64,%d0
	or.l %d0,%d2
.L3085:
	pea .LC284
	lea put_n,%a3
	pea .LC280
	sub.l %a6,%a5
	move.l %d2,-(%sp)
	pea .LC285
	move.l %a2,-(%sp)
	jsr (%a3)
	pea .LC286
	pea .LC37
	move.l 96(%sp),%d1
	sub.l %a6,%d1
	move.l %d1,-(%sp)
	pea .LC287
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l #.LC288,(%sp)
	pea .LC37
	move.l %a5,-(%sp)
	pea .LC289
	move.l %a2,-(%sp)
	jsr (%a3)
	jsr (%a4)
	pea 1.w
	move.l %d0,%d4
	move.l #98304,-(%sp)
	move.l %d6,-(%sp)
	move.l %d5,-(%sp)
	jsr dma_copy_ex
	lea (32,%sp),%sp
	move.l %d0,(%sp)
	jsr dma_copy_wait
	addq.l #4,%sp
	tst.l %d0
	sne %d2
	jsr (%a4)
	move.l %d3,%a0
	move.l %d0,%d7
	extb.l %d2
	neg.l %d2
	move.l #98304,-(%sp)
	move.l %d6,-(%sp)
	move.l %d5,-(%sp)
	jsr (%a0)
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3086
	moveq #8,%d0
	or.l %d0,%d2
.L3086:
	pea .LC290
	sub.l %d4,%d7
	pea .LC37
	move.l %d7,-(%sp)
	pea .LC291
	move.l %a2,-(%sp)
	jsr (%a3)
	pea .LC292
	pea .LC280
	move.l %d2,-(%sp)
	pea .LC293
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l #.LC294,(%sp)
	pea .LC37
	move.l 64(%sp),-(%sp)
	pea .LC295
	move.l %a2,-(%sp)
	jsr (%a3)
	pea .LC296
	pea .LC37
	move.l 88(%sp),-(%sp)
	pea .LC297
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (40,%sp),%sp
	move.l #bt_blk_sram_end,%d1
	sub.l #bt_blk_sram,%d1
	move.l %d1,-(%sp)
	pea bt_blk_sram
	pea sram_code
	jsr memcpy
#APP
| 11 "../drum_machine/kernel/src/cpu.c" 1
	move.w %sr,%d5
	move.w #0x2700,%sr
| 0 "" 2
#NO_APP
	lea (best_ticks.constprop.0),%a5
	lea BT+20,%a4
	moveq #1,%d3
	move.l #res.5,%d4
	clr.l -(%sp)
	pea bt_loop
	jsr (%a5)
	lea (20,%sp),%sp
	move.l %d0,%d2
.L3087:
	clr.l %d0
	move.b 6(%a4),%d0
	lea (16,%a4),%a4
	move.l 96(%sp,%d0.l*4),-(%sp)
	move.l -16(%a4),-(%sp)
	jsr (%a5)
	addq.l #8,%sp
	move.l %d4,%a0
	sub.l %d2,%d0
	move.l %d0,(%a0,%d3.l*4)
	addq.l #1,%d3
	moveq #55,%d0
	cmp.l %d3,%d0
	jne .L3087
	pea 8.w
	lea best_blk,%a4
	pea bt_blk4k
	move.l #bres.4,%d3
	jsr (%a4)
	move.l %d3,%a0
	move.l %d0,(%a0)
	pea 4.w
	pea bt_blk16k
	jsr (%a4)
	pea 64.w
	pea sram_code
	move.l %d0,bres.4+4
	jsr (%a4)
	move.l %d0,bres.4+8
#APP
| 18 "../drum_machine/kernel/src/cpu.c" 1
	move.w %d5,%sr
| 0 "" 2
#NO_APP
	pea 256.w
	lea dcyc,%a6
	lea put_dc,%a5
	lea BT+16,%a4
	move.l %d2,-(%sp)
	moveq #1,%d2
	jsr (%a6)
	addq.l #4,%sp
	move.l #.LC298,(%sp)
	move.l %d0,-(%sp)
	pea .LC299
	move.l %a2,-(%sp)
	jsr (%a5)
	lea (40,%sp),%sp
.L3088:
	clr.l %d0
	move.l %d4,%a1
	lea (16,%a4),%a4
	move.w -8(%a4),%d0
	move.l -4(%a4),%d5
	lsl.l #8,%d0
	move.l %d0,-(%sp)
	move.l (%a1,%d2.l*4),-(%sp)
	addq.l #1,%d2
	jsr (%a6)
	addq.l #4,%sp
	move.l %d5,(%sp)
	move.l %d0,-(%sp)
	move.l -16(%a4),-(%sp)
	move.l %a2,-(%sp)
	jsr (%a5)
	lea (16,%sp),%sp
	moveq #55,%d0
	cmp.l %d2,%d0
	jne .L3088
	pea 16384.w
	move.l %d3,%a0
	moveq #4,%d5
	moveq #-1,%d2
	moveq #-1,%d4
	move.l (%a0),-(%sp)
	jsr (%a6)
	addq.l #4,%sp
	move.l #.LC300,(%sp)
	move.l %d0,-(%sp)
	pea .LC301
	move.l %a2,-(%sp)
	jsr (%a5)
	move.l #32768,-(%sp)
	move.l bres.4+4,-(%sp)
	jsr (%a6)
	addq.l #4,%sp
	move.l #.LC302,(%sp)
	move.l %d0,-(%sp)
	pea .LC303
	move.l %a2,-(%sp)
	jsr (%a5)
	lea (32,%sp),%sp
	pea 4096.w
	move.l bres.4+4,-(%sp)
	jsr (%a6)
	addq.l #4,%sp
	move.l #.LC304,(%sp)
	move.l %d0,-(%sp)
	pea .LC305
	move.l %a2,-(%sp)
	jsr (%a5)
	pea 16384.w
	move.l bres.4+8,-(%sp)
	jsr (%a6)
	addq.l #4,%sp
	move.l #.LC306,(%sp)
	move.l %d0,-(%sp)
	pea .LC307
	move.l %a2,-(%sp)
	jsr (%a5)
	lea (28,%sp),%sp
	lea lcd_busy,%a5
	move.l #.LC308,(%sp)
	move.l %a2,-(%sp)
	jsr sd_tests
	addq.l #8,%sp
	lea lcd_flush,%a6
.L3100:
	move.l rt_ticks,%d3
.L3090:
	jsr (%a5)
	tst.l %d0
	jeq .L3091
	move.l rt_ticks,%d0
	moveq #99,%d1
	sub.l %d3,%d0
	cmp.l %d0,%d1
	jcc .L3092
.L3091:
	lea lcd_fb,%a0
	move.l #lcd_fb+1024,%d1
.L3093:
	move.b (%a0),%d0
	not.l %d0
	move.b %d0,(%a0)+
	cmp.l %d1,%a0
	jne .L3093
	move.l qspi_irqs,%d7
	lea cpu_us,%a4
	jsr (%a4)
	move.l %d0,%d3
	jsr (%a6)
	jsr (%a4)
	move.l %d0,52(%sp)
	jsr (%a4)
	move.l %d0,%d6
.L3098:
	jsr (%a5)
	tst.l %d0
	jne .L3094
.L3099:
	move.l 52(%sp),%d0
	sub.l %d3,%d0
	cmp.l %d4,%d0
	jcc .L3095
	move.l %d0,%d4
.L3095:
	jsr (%a4)
	sub.l %d3,%d0
	cmp.l %d0,%d2
	jls .L3097
	jsr (%a4)
	move.l %d0,%d2
	sub.l %d3,%d2
	move.l qspi_irqs,%d0
	sub.l %d7,%d0
	move.l %d0,48(%sp)
.L3097:
	subq.l #1,%d5
	tst.l %d5
	jne .L3100
	pea .LC309
	moveq #-1,%d3
	pea .LC37
	move.l %d4,-(%sp)
	pea .LC310
	move.l %a2,-(%sp)
	jsr (%a3)
	pea .LC311
	pea .LC37
	move.l %d2,-(%sp)
	pea .LC312
	moveq #4,%d2
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (36,%sp),%sp
	move.l #.LC313,(%sp)
	pea .LC314
	move.l 56(%sp),-(%sp)
	pea .LC315
	move.l %a2,-(%sp)
	jsr (%a3)
	lea (20,%sp),%sp
.L3102:
	jsr (%a4)
	move.l %d0,%d4
	jsr lcd_flush
	jsr (%a4)
	move.l %d0,%d1
	sub.l %d4,%d1
	cmp.l %d3,%d1
	jcc .L3101
	move.l %d1,%d3
.L3101:
	subq.l #1,%d2
	tst.l %d2
	jne .L3102
	pea .LC316
	pea .LC37
	move.l %d3,-(%sp)
	pea .LC317
	clr.l %d3
	move.l %a2,-(%sp)
	jsr (%a3)
	jsr (%a4)
	lea (20,%sp),%sp
	move.l %d0,%d4
	move.w 1073742156,%d5
.L3103:
	jsr (%a4)
	move.l %d0,%d1
	sub.l %d4,%d1
	cmp.l #49999,%d1
	jls .L3104
	pea .LC318
	moveq #50,%d4
	pea .LC319
	move.l #1000,%d7
	divu.l %d4,%d2
	move.l %d2,-(%sp)
	pea .LC320
	move.l %a2,-(%sp)
	jsr (%a3)
	pea .LC321
	pea .LC322
	divu.l %d4,%d3
	move.l %d3,-(%sp)
	pea .LC323
	move.l %a2,-(%sp)
	jsr (%a3)
	move.l audio_irqs,%d5
	lea (40,%sp),%sp
	move.l frames_total,%d2
	jsr (%a4)
	pea 1000.w
	move.l %d0,%d4
	jsr delay_ms
	jsr (%a4)
	move.l audio_irqs,%d1
	pea .LC324
	move.l frames_total,%d3
	sub.l %d2,%d3
	move.l %d0,%d2
	sub.l %d4,%d2
	pea .LC325
	divu.l %d7,%d2
	move.l %d1,%d0
	sub.l %d5,%d0
	move.l #128000,%d1
	muls.l %d1,%d0
	divu.l %d2,%d0
	move.l %d0,-(%sp)
	pea .LC326
	move.l %a2,-(%sp)
	jsr (%a3)
	pea .LC327
	move.l %d7,%d0
	muls.l %d3,%d0
	pea .LC328
	divu.l %d2,%d0
	move.l %d0,-(%sp)
	pea .LC329
	move.l %a2,-(%sp)
	jsr (%a3)
	movem.l 44(%sp),#31996
	lea (260,%sp),%sp
	rts
.L3058:
	moveq #1,%d0
	cmp.l %a6,%d0
	jne .L3059
	pea 1024.w
	move.l %d2,%d1
	move.l %d3,-(%sp)
	add.l 12(%a3),%d1
	move.l %d1,-(%sp)
	jsr memset
	jra .L3158
.L3065:
	moveq #1,%d1
	cmp.l %d0,%d1
	jne .L3067
	pea 76(%sp)
	move.l 16(%a3),-(%sp)
	move.l 12(%a3),-(%sp)
	move.l 8(%a3),-(%sp)
	pea dma_sram1
.L3161:
	move.l %d4,-(%sp)
	jra .L3160
.L3067:
	moveq #2,%d7
	cmp.l %d0,%d7
	jne .L3068
	pea 76(%sp)
	move.l 16(%a3),-(%sp)
	move.l 12(%a3),-(%sp)
	move.l 8(%a3),-(%sp)
	move.l %d3,-(%sp)
	jra .L3161
.L3068:
	subq.l #3,%d0
	move.w 1073742156,%d7
	and.l #65535,%d7
	tst.l %d0
	jne .L3069
	pea 1024.w
	move.l %d3,-(%sp)
	pea dma_sram1
.L3159:
	jsr memcpy
	addq.l #8,%sp
	move.l %d7,(%sp)
	jsr tcn_us
	addq.l #4,%sp
	jra .L3066
.L3069:
	pea 1024.w
	pea dma_sram1
	move.l %d4,-(%sp)
	jra .L3159
.L3073:
	subq.l #2,%d0
	tst.l %d0
	jne .L3074
	pea 1024.w
	move.l %d3,-(%sp)
	move.l %d4,-(%sp)
	jsr memcmp
	lea (12,%sp),%sp
	tst.l %d0
	jeq .L3074
	moveq #8,%d7
	or.l %d7,76(%sp)
	jra .L3074
.L3092:
	jsr (scheduler_running.lto_priv.2)
	tst.l %d0
	jeq .L3090
	pea 1.w
	jsr delay_ms
	addq.l #4,%sp
	jra .L3090
.L3094:
	jsr (%a4)
	sub.l %d6,%d0
	cmp.l #49999,%d0
	jls .L3098
	jra .L3099
.L3104:
	addq.l #1,%d3
	move.w 1073742156,%d1
	move.l %d1,%d0
	sub.l %d5,%d0
	and.l #65535,%d0
	move.w %d1,%d5
	add.l %d0,%d2
	jra .L3103
	.size	bench_run, .-bench_run
	.section	.rodata.rtbench_run.str1.1,"aMS",@progbits,1
.LC330:
	.string	"the input's interrupts a second (~14700 expected)"
.LC331:
	.string	"the input's interrupts a second: NONE (the emulator has no PDIR1)"
.LC332:
	.string	"new"
.LC333:
	.string	"1.59"
.LC334:
	.string	"1.60"
.LC335:
	.string	"sr"
.LC336:
	.string	"sd"
.LC337:
	.string	"SRAM1"
.LC338:
	.string	"the SDRAM"
.LC339:
	.string	"_cold"
.LC340:
	.string	"emptied before each"
.LC341:
	.string	"warm"
.LC342:
	.string	", the I-cache emptied before each"
.LC343:
	.string	"old"
.LC344:
	.string	"prb"
.LC345:
	.string	"prb_lo"
.LC346:
	.string	"ping_sd"
.LC347:
	.string	"pong_sd"
.LC348:
	.string	"ping_sr"
.LC349:
	.string	"pong_sr"
.LC350:
	.string	"# rtbench: a task could not be created"
.LC351:
	.string	"# RTBENCH: kernel %s (rt), the probe's windows %u ms, a cycle = 1/140 us"
.LC352:
	.string	"DMA0's interrupt (level 7, 344.5 a second), the probe's stack in the SDRAM"
.LC353:
	.string	"cyc"
.LC354:
	.string	"rt_dma0_cyc"
.LC355:
	.string	"the send's interrupts a second (11025 expected)"
.LC356:
	.string	"rt_send_hz"
.LC357:
	.string	"a level-6 interrupt (the send, DMA1), the 1.59 entry, on a stack in the SDRAM"
.LC358:
	.string	"rt_l6_old_sd"
.LC359:
	.string	"the same, the 1.60 entry (ISR6_ENTRY: onto the kernel's stack)"
.LC360:
	.string	"rt_l6_new_sd"
.LC361:
	.string	"the 1.59 entry, the interrupted stack in SRAM1"
.LC362:
	.string	"rt_l6_old_sr"
.LC363:
	.string	"the 1.60 entry, the interrupted stack in SRAM1"
.LC364:
	.string	"rt_l6_new_sr"
.LC365:
	.string	"(1.59 - 1.60 on a stack in the SDRAM) x the send's rate: the CPU 1.60 saves"
.LC366:
	.string	"rt_l6_gain"
.LC367:
	.string	"rt_in_hz"
.LC368:
	.string	"rt_in_%s_%s"
.LC369:
	.string	"the input's interrupt, the %s entry, the interrupted stack in %s"
.LC370:
	.string	"PDIR1 overruns since boot (the interrupt late)"
.LC371:
	.string	"n"
.LC372:
	.string	"rt_in_over"
.LC373:
	.string	"rt_tick_%s"
.LC374:
	.string	"the tick's interrupt (1 kHz: rt_tick, the jog; no timeout due), the interrupted stack in %s"
.LC375:
	.string	"ticks a second (1000 expected)"
.LC376:
	.string	"rt_tick_hz"
.LC377:
	.string	"rt_sw_%s%s"
.LC378:
	.string	"a task switch by notification (half a ping-pong round: give, take, the switch), stacks and control blocks in %s, the I-cache %s; least %u.%u"
.LC379:
	.string	"a yield back to the same task (TRAP #14, the save, the dispatch, the load)"
.LC380:
	.string	"rt_yld_self"
.LC381:
	.string	"a yield back to the same task, the I-cache emptied"
.LC382:
	.string	"rt_yld_self_c"
.LC383:
	.string	"a task woken by vTaskDelay(1) each tick (the wake-up, two switches, the call), its stack and control block in %s%s"
.LC384:
	.string	"the scheduler's CPU at the kernel's periodic load: 1000 ticks + 500 wake-ups of an SRAM task a second"
.LC385:
	.string	"rt_sched_pct"
.LC386:
	.string	"the same, the task woken in the SDRAM (a heap task)"
.LC387:
	.string	"rt_sched_pct_sd"
.LC388:
	.string	"the panel's scan, a pass every 2 ticks (panel_tick in the tick: keys, a pot, the LEDs; 2.0: a task)"
.LC389:
	.string	"rt_panel"
.LC390:
	.string	"taskENTER_CRITICAL + taskEXIT_CRITICAL (inline: a move to SR, a count)"
.LC391:
	.string	"rt_crit"
.LC392:
	.string	"the same, the I-cache emptied before each"
.LC393:
	.string	"rt_crit_cold"
.LC394:
	.string	"vTaskSuspendAll + xTaskResumeAll (the heap's lock)"
.LC395:
	.string	"rt_lock_pair"
.LC396:
	.string	"xTaskNotifyGive to itself + ulTaskNotifyTake(0): two calls, no switch"
.LC397:
	.string	"rt_api_pair"
.LC398:
	.string	"rt_api_pair_c"
.LC399:
	.string	"rt_rest_%s"
.LC400:
	.string	"the CPU the kernel takes at rest (audio, panel, tick, interrupts), the %s entry; longest away %u us; window %u us of %u"
.LC401:
	.string	"the kernel's stack's deepest use (the tick and the panel's scan, the idle loop, the level-6 handlers, the interrupts on them), of 384 (4 the magic)"
.LC402:
	.string	"B"
.LC403:
	.string	"rt_kstack_depth"
.LC404:
	.string	"the audio output's underruns since boot (the masked windows)"
.LC405:
	.string	"rt_underruns"
.LC406:
	.string	"(2.1) the heap's most used since boot, of 1024 (to size it: the rest to the sample pool)"
.LC407:
	.string	"KB"
.LC408:
	.string	"heap_peak"
.LC409:
	.string	"(2.1) the sample pool: 0x10000-0x5F0000 and the SDRAM above the kernel"
.LC410:
	.string	"pool_kb"
	.section	.text.rtbench_run,"ax",@progbits
	.align	2
	.globl	rtbench_run
	.type	rtbench_run, @function
rtbench_run:
	lea (-240,%sp),%sp
	lea (244,%sp),%a0
	move.l (%a0),out
	move.l rt_cur,%d0
	movem.l #31996,(%sp)
	pea 7.w
	lea rt_create,%a2
	pea 256.w
	clr.l -(%sp)
	clr.l -(%sp)
	pea .LC344
	pea probe_task
	pea tcb_pr
	move.l %d0,waiter
	jsr (%a2)
	pea 1.w
	move.l %a0,%d7
	pea 256.w
	clr.l -(%sp)
	clr.l -(%sp)
	pea .LC345
	pea probe_task
	pea tcb_pr+120
	jsr (%a2)
	move.l %a0,112(%sp)
	lea (56,%sp),%sp
	pea 5.w
	pea 256.w
	clr.l -(%sp)
	pea yj
	pea .LC346
	pea ping_task
	clr.l -(%sp)
	jsr (%a2)
	lea yt,%a1
	move.l %a0,(%a1)
	pea 4.w
	pea 256.w
	clr.l -(%sp)
	move.l %a1,-(%sp)
	pea .LC347
	pea pong_task
	clr.l -(%sp)
	jsr (%a2)
	lea (56,%sp),%sp
	pea 5.w
	pea 256.w
	pea stk_sr
	pea yj+32
	pea .LC348
	pea ping_task
	pea tcb_sr
	move.l %a0,pt2
	jsr (%a2)
	pea 4.w
	pea 256.w
	pea stk_sr+1024
	pea yt+4
	pea .LC349
	pea pong_task
	pea tcb_sr+120
	move.l %a0,yt+4
	jsr (%a2)
	move.l out,%a2
	lea (56,%sp),%sp
	move.l %a0,pt2+4
	tst.l %d7
	jeq .L3163
	tst.l 56(%sp)
	jeq .L3163
	tst.l yt
	jeq .L3163
	tst.l yt+4
	jeq .L3163
	tst.l pt2
	jeq .L3163
	tst.l %a0
	jne .L3164
.L3163:
	move.l %a2,%a0
	lea .LC350,%a1
	movem.l (%sp),#31996
	move.l %a1,244(%sp)
	lea (240,%sp),%sp
	jmp (%a0)
.L3164:
	pea 250.w
	move.l #200,%d2
	pea .LC57
	lea delay_ms,%a3
	pea .LC351
	pea 120.w
	pea 136(%sp)
	jsr snprintf
	pea 140(%sp)
	jsr (%a2)
	lea (24,%sp),%sp
	lea lcd_busy,%a2
.L3165:
	jsr (%a2)
	tst.l %d0
	jeq .L3168
	pea 1.w
	subq.l #1,%d2
	jsr (%a3)
	addq.l #4,%sp
	tst.l %d2
	jne .L3165
.L3168:
	clr.b %d0
	move.b %d0,panel_on
#APP
| 65 "rtbench.c" 1
	move.w %sr,%d1
| 0 "" 2
#NO_APP
	move.l %d1,%d0
	and.l #-1793,%d0
	or.l #1536,%d0
#APP
| 67 "rtbench.c" 1
	move.w %d0,%sr
| 0 "" 2
#NO_APP
	moveq #1,%d0
	lea rt_kstack,%a0
.L3166:
	moveq #96,%d3
	move.l #-559038737,%d2
	eor.l %d0,%d2
	move.l %d2,(%a0,%d0.l*4)
	addq.l #1,%d0
	cmp.l %d0,%d3
	jne .L3166
#APP
| 70 "rtbench.c" 1
	move.w %d1,%sr
| 0 "" 2
#NO_APP
	pea 20.w
	move.l #run,%d3
	lea (w5.6),%a4
	clr.l %d2
	move.l %d3,%a5
	move.l #cyc_s,%d5
	moveq #1,%d4
	move.b %d4,audio_send_bench
	jsr rt_delay
	move.l #vec_set,%d4
	lea (84,%sp),%a0
	lea (w6.7),%a6
	move.l %d4,%a3
	move.l %a0,68(%sp)
	addq.l #4,%sp
.L3170:
	move.l %d2,-(%sp)
	move.l %d3,%a1
	lea (24,%a4),%a2
	move.l #2187500,-(%sp)
	pea 6.w
	move.l %a6,-(%sp)
	move.l %d7,-(%sp)
	jsr (%a1)
	move.l %d4,%a0
	clr.l -(%sp)
	jsr (%a0)
	move.l %d3,%a1
	move.l %d2,-(%sp)
	move.l #2187500,-(%sp)
	pea 5.w
	move.l %a4,-(%sp)
	move.l %d7,-(%sp)
	jsr (%a1)
	lea (44,%sp),%sp
	move.l %d4,%a0
	pea 1.w
	jsr (%a0)
	move.l %d3,%a1
	move.l %d2,-(%sp)
	move.l #2187500,-(%sp)
	pea 5.w
	pea 52(%a4)
	move.l %d7,-(%sp)
	jsr (%a1)
	move.l %d4,%a0
	clr.l -(%sp)
	jsr (%a0)
	pea 12(%a6)
	move.l %d5,%a1
	jsr (%a1)
	move.l %d0,92(%sp)
	move.l 96(%sp),%d1
	lea (32,%sp),%sp
	move.l %d1,52(%sp)
	clr.l 48(%sp)
.L3169:
	pea -12(%a2)
	move.l %d5,%a0
	lea (52,%a2),%a2
	jsr (%a0)
	move.l -44(%a2),%d1
	add.l -40(%a2),%d1
	move.l %d0,%a0
	move.l #8750,%d0
	muls.l %d1,%d0
	move.l #1000,%d1
	move.l %d0,48(%sp)
	move.l -52(%a2),%d0
	divu.l %d1,%d0
	move.l 48(%sp),%d1
	divu.l %d0,%d1
	moveq #2,%d6
	move.l %d1,(%sp)
	move.l 64(%sp),-(%sp)
	move.l %a0,-(%sp)
	jsr per10
	lea (12,%sp),%sp
	moveq #1,%d1
	move.l 52(%sp),%a0
	addq.l #4,52(%sp)
	move.l %d0,(%a0)+
	move.l 48(%sp),%d0
	addq.l #1,%d0
	move.l %d1,48(%sp)
	cmp.l %d0,%d6
	jne .L3169
	addq.l #8,64(%sp)
	move.l %d2,%d0
	addq.l #1,%d0
	lea (52,%a6),%a6
	lea (104,%a4),%a4
	moveq #1,%d2
	cmp.l %d0,%d6
	jne .L3170
	move.l w6.7+40,%d1
	move.l #8750,%d2
	muls.l %d2,%d1
	move.l #1000,%d3
	pea w6.7+12
	move.l %d5,%a0
	lea (put.lto_priv.2),%a4
	lea put_i,%a2
	clr.b %d0
	move.b %d0,audio_send_bench
	move.l w6.7+24,%d0
	divu.l %d3,%d0
	move.l %d1,%d2
	divu.l %d0,%d2
	jsr (%a0)
	move.l %d2,(%sp)
	clr.l -(%sp)
	move.l %d0,-(%sp)
	jsr per10
	addq.l #8,%sp
	move.l #.LC352,(%sp)
	pea .LC353
	move.l %d0,-(%sp)
	pea .LC354
	jsr (%a4)
	move.l w5.6+32,%d0
	move.l #8750,%d1
	muls.l %d1,%d0
	pea .LC355
	move.l w5.6+24,%d1
	pea .LC325
	divu.l %d3,%d1
	divu.l %d1,%d0
	move.l %d0,-(%sp)
	pea .LC356
	jsr (%a2)
	move.l 116(%sp),%d2
	lea (28,%sp),%sp
	move.l #.LC357,(%sp)
	pea .LC353
	move.l %d2,-(%sp)
	pea .LC358
	jsr (%a4)
	move.l 96(%sp),%d3
	pea .LC359
	pea .LC353
	move.l %d3,-(%sp)
	pea .LC360
	jsr (%a4)
	lea (28,%sp),%sp
	move.l #.LC361,(%sp)
	pea .LC353
	move.l 100(%sp),-(%sp)
	pea .LC362
	jsr (%a4)
	pea .LC363
	pea .LC353
	move.l 112(%sp),-(%sp)
	pea .LC364
	jsr (%a4)
	lea (32,%sp),%sp
	cmp.l %d2,%d3
	jcc .L3207
	sub.l %d3,%d2
.L3171:
	move.l w5.6+32,%d0
	move.l #8750,%d3
	muls.l %d3,%d0
	move.l #1000,%d4
	pea .LC365
	move.l #1400000,%d5
	pea .LC8
	move.l #-2147483500,%a4
	moveq #-2,%d6
	move.l w5.6+24,%d1
	divu.l %d4,%d1
	divu.l %d1,%d0
	muls.l %d2,%d0
	divu.l %d5,%d0
	move.l %d0,-(%sp)
	pea .LC366
	jsr (put.lto_priv.2)
	move.l (%a4),%d0
	lea (16,%sp),%sp
	and.l %d6,%d0
	move.l kernel_vbr,%a6
	move.l %d0,(%a4)
	clr.l in_fn
	tst.l hw
	jeq .L3172
	pea 380.w
	moveq #-16,%d3
	moveq #6,%d4
	move.l #328108,%d5
	move.l #327852,%d6
	clr.l -(%sp)
	pea in_h
	moveq #64,%d2
	jsr memset
	moveq #-1,%d0
	move.l #audio_input_isr,%d1
	move.l #-2147483328,%a0
	move.l %d0,ain_frm
	move.l ain_w,%d0
	clr.l in_odd
	move.l %d0,in_r
	move.l %d1,256(%a6)
	clr.l in_ctx
	move.b %d2,-2147483285
	move.l (%a0),%d0
	and.l %d3,%d0
	or.l %d4,%d0
	move.l %d0,(%a0)
	move.w #6144,%a0
	move.l %d5,-2147483600
	move.l %d6,-2147483600
	move.l %a0,-2147483496
	lea in_null,%a1
	moveq #1,%d1
	lea (12,%sp),%sp
	move.l %a1,in_fn
	move.l (%a4),%d0
	or.l %d1,%d0
	move.l %d0,(%a4)
.L3172:
	pea 30.w
	moveq #-2,%d2
	move.l #8750,%d3
	move.l #1000,%d4
	jsr delay_ms
	clr.l -(%sp)
	jsr (%a3)
	clr.l -(%sp)
	move.l #2187500,-(%sp)
	pea 5.w
	pea (w5i.5)
	move.l %d7,-(%sp)
	jsr (%a5)
	pea 1.w
	jsr (%a3)
	lea (28,%sp),%sp
	clr.l (%sp)
	move.l #2187500,-(%sp)
	pea 5.w
	pea w5i.5+52
	move.l %d7,-(%sp)
	jsr (%a5)
	clr.l -(%sp)
	jsr (%a3)
	pea 1.w
	move.l #2187500,-(%sp)
	pea 5.w
	pea w5i.5+104
	move.l %d7,-(%sp)
	jsr (%a5)
	lea (44,%sp),%sp
	pea 1.w
	jsr (%a3)
	pea 1.w
	move.l #2187500,-(%sp)
	pea 5.w
	pea w5i.5+156
	move.l %d7,-(%sp)
	jsr (%a5)
	clr.l -(%sp)
	jsr (%a3)
	lea (28,%sp),%sp
	move.l #-2147483500,%a0
	move.l (%a0),%d0
	and.l %d2,%d0
	move.l %d0,(%a0)
	move.l w5i.5+44,%d0
	muls.l %d3,%d0
	lea .LC331,%a0
	move.l w5i.5+24,%d1
	divu.l %d4,%d1
	clr.l in_fn
	move.l %d0,%d2
	divu.l %d1,%d2
	cmp.l %d1,%d0
	jcs .L3173
	lea .LC330,%a0
.L3173:
	move.l %a0,-(%sp)
	pea .LC325
	clr.l %d4
	clr.l %d5
	move.l %d2,-(%sp)
	pea .LC367
	jsr (%a2)
	lea (16,%sp),%sp
	move.l %sp,%d6
	add.l #96,%d6
	lea snprintf,%a6
	lea cyc_s,%a2
.L3174:
	tst.l %d5
	jeq .L3178
	lea .LC335,%a3
	lea .LC337,%a4
.L3181:
	move.l %d4,%d2
	add.l #12,%d2
	move.l #.LC332,%d0
	lea .LC333,%a5
	clr.l 48(%sp)
	jra .L3176
.L3207:
	clr.l %d2
	jra .L3171
.L3210:
	moveq #1,%d3
	move.l %d3,48(%sp)
.L3176:
	move.l %a3,-(%sp)
	move.l %d0,-(%sp)
	pea .LC368
	pea 24.w
	move.l %d6,-(%sp)
	jsr (%a6)
	lea (20,%sp),%sp
	move.l #.LC334,%d0
	tst.l 48(%sp)
	jeq .L3175
	move.l %a5,%d0
.L3175:
	move.l %a4,-(%sp)
	move.l #1000,%d3
	move.l %d0,-(%sp)
	pea .LC369
	pea 120.w
	pea 136(%sp)
	jsr (%a6)
	lea w5i.5+32,%a0
	move.l #8750,%d1
	move.l (%a0,%d2.l),%d0
	lea w5i.5+12,%a0
	muls.l %d1,%d0
	move.l %d0,%a1
	move.l (%a0,%d2.l),%d0
	lea (w5.6),%a0
	pea (%a0,%d2.l)
	divu.l %d3,%d0
	move.l %a1,%d3
	divu.l %d0,%d3
	jsr (%a2)
	move.l %d2,%a1
	add.l #w5i.5,%a1
	add.l #52,%d2
	move.l %a1,(%sp)
	move.l %d0,76(%sp)
	jsr (%a2)
	move.l %d3,(%sp)
	move.l 76(%sp),-(%sp)
	move.l %d0,-(%sp)
	jsr per10
	lea (12,%sp),%sp
	pea 140(%sp)
	pea .LC353
	move.l %d0,-(%sp)
	move.l %d6,-(%sp)
	jsr (put.lto_priv.2)
	lea (36,%sp),%sp
	move.l #.LC343,%d0
	moveq #1,%d1
	cmp.l 48(%sp),%d1
	jne .L3210
	add.l #104,%d4
	tst.l %d5
	jne .L3177
	moveq #1,%d5
	jra .L3174
.L3178:
	lea .LC336,%a3
	lea .LC338,%a4
	jra .L3181
.L3177:
	pea .LC370
	lea (w3.4),%a4
	pea .LC371
	lea (w2.3),%a3
	clr.l %d2
	lea run,%a5
	move.l #.LC335,%d6
	move.l audio_input_over,%d0
	move.l %d0,-(%sp)
	pea .LC372
	jsr put_i
	lea (16,%sp),%sp
	move.l %sp,%d5
	add.l #96,%d5
.L3184:
	move.l %d2,-(%sp)
	move.l #2187500,-(%sp)
	pea 3.w
	move.l %a4,-(%sp)
	move.l %d7,-(%sp)
	jsr (%a5)
	move.l %d2,-(%sp)
	move.l #2187500,-(%sp)
	pea 2.w
	move.l %a3,-(%sp)
	move.l %d7,-(%sp)
	jsr (%a5)
	lea (40,%sp),%sp
	move.l #.LC336,%d0
	tst.l %d2
	jeq .L3182
	move.l %d6,%d0
.L3182:
	move.l %d0,-(%sp)
	pea .LC373
	pea 24.w
	move.l %d5,-(%sp)
	jsr (%a6)
	lea (16,%sp),%sp
	move.l #.LC338,%d0
	tst.l %d2
	jeq .L3183
	move.l #.LC337,%d0
.L3183:
	move.l %d0,-(%sp)
	pea .LC374
	move.l #8750,%d4
	pea 120.w
	pea 132(%sp)
	jsr (%a6)
	move.l 48(%a3),%d3
	muls.l %d4,%d3
	move.l #1000,%d4
	move.l 24(%a3),%d0
	pea 12(%a4)
	lea (52,%a4),%a4
	divu.l %d4,%d0
	divu.l %d0,%d3
	jsr (%a2)
	addq.l #4,%sp
	move.l %d0,%d4
	pea 12(%a3)
	lea (52,%a3),%a3
	jsr (%a2)
	move.l %d3,(%sp)
	move.l %d4,-(%sp)
	move.l %d0,-(%sp)
	jsr per10
	lea (12,%sp),%sp
	pea 136(%sp)
	pea .LC353
	move.l %d0,-(%sp)
	move.l %d5,-(%sp)
	jsr (put.lto_priv.2)
	lea (32,%sp),%sp
	tst.l %d2
	jeq .L3213
	move.l w2.3+48,%d0
	pea .LC375
	move.l #8750,%d5
	move.l #1000,%d6
	muls.l %d5,%d0
	pea .LC325
	move.l w2.3+24,%d1
	divu.l %d6,%d1
	divu.l %d1,%d0
	move.l %d0,-(%sp)
	pea .LC376
	jsr put_i
	move.l task,%a0
	lea (16,%sp),%sp
	tst.l %a0
	jeq .L3185
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d2
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	moveq #2,%d1
	move.b 24(%a0),%d0
	or.l %d1,%d0
	move.l rt_ready,%d1
	move.b %d0,24(%a0)
	move.l 8(%a0),%d0
	not.l %d0
	and.l %d1,%d0
	move.l %d0,rt_ready
	move.l rt_cur,%d0
	cmp.l %a0,%d0
	jne .L3186
#APP
| 129 "../drum_machine/kernel/rtos/rtos.h" 1
	trap #14
| 0 "" 2
#NO_APP
.L3186:
#APP
| 57 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
.L3185:
	tst.l hw
	jeq .L3187
	moveq #-9,%d2
	move.l #-2147483500,%a0
	move.l (%a0),%d0
	and.l %d2,%d0
	moveq #1,%d3
	move.l %d0,(%a0)
	move.l #1073741892,%a0
	move.l (%a0),%d0
	or.l #49152,%d0
	move.l %d0,(%a0)
	clr.l 1073742600
	clr.l 1073742664
	move.b %d3,1073742608
	move.b %d3,1073742672
.L3187:
	move.l %sp,%d6
	lea yj,%a3
	clr.l %d2
	lea yt,%a4
	add.l #96,%d6
	lea pt2,%a5
.L3188:
	tst.l %d2
	jeq .L3193
	lea .LC335,%a1
	lea .LC337,%a0
	move.l %a1,52(%sp)
.L3245:
	move.l %d2,%d0
	move.l %sp,%d5
	clr.l %d3
	add.l #120,%d5
	lsl.l #5,%d0
	move.l %a0,60(%sp)
	move.l %d0,%a1
	add.l #yj+24,%a1
	move.l %a1,64(%sp)
	jra .L3191
.L3213:
	moveq #1,%d2
	jra .L3184
.L3216:
	moveq #1,%d3
.L3191:
	move.l 64(%sp),%a1
	lea (%a5,%d2.l*4),%a0
	move.l #1000,(%a3)
	move.l (%a0),20(%a3)
	move.l %d3,12(%a3)
	clr.l 16(%a3)
	clr.l (%a1)
	move.l (%a4,%d2.l*4),-(%sp)
	jsr rt_notify_give
	pea -1.w
	pea 1.w
	jsr rt_notify_take
	move.l 4(%a3),%d4
	move.l #160,%d0
	muls.l %d0,%d4
	move.l #2000,%d1
	lea (12,%sp),%sp
	divu.l %d1,%d4
	move.l 8(%a3),%d7
	move.l #160,%d0
	muls.l %d0,%d7
	move.l #.LC4,%d0
	lsr.l #1,%d7
	tst.l %d3
	jeq .L3189
	move.l #.LC339,%d0
.L3189:
	move.l %d0,-(%sp)
	move.l 56(%sp),-(%sp)
	pea .LC377
	pea 24.w
	move.l %d6,-(%sp)
	jsr (%a6)
	lea (20,%sp),%sp
	moveq #10,%d0
	remu.l %d0,%d1:%d7
	divu.l %d0,%d7
	move.l #.LC341,%d0
	tst.l %d3
	jeq .L3190
	move.l #.LC340,%d0
.L3190:
	move.l %d1,-(%sp)
	move.l %d7,-(%sp)
	move.l %d0,-(%sp)
	move.l 72(%sp),-(%sp)
	pea .LC378
	pea 120.w
	move.l %d5,-(%sp)
	jsr (%a6)
	move.l %d5,-(%sp)
	pea .LC353
	move.l %d4,-(%sp)
	move.l #put.lto_priv.2,%d4
	move.l %d4,%a0
	move.l %d6,-(%sp)
	jsr (%a0)
	lea (44,%sp),%sp
	tst.l %d3
	jeq .L3216
	lea (32,%a3),%a3
	tst.l %d2
	jne .L3192
	moveq #1,%d2
	jra .L3188
.L3193:
	lea .LC336,%a1
	lea .LC338,%a0
	move.l %a1,52(%sp)
	jra .L3245
.L3192:
	move.l (%a5),yj+20
	moveq #1,%d1
	move.l #1000,%d0
	move.l (%a4),-(%sp)
	move.l #rt_notify_give,%d2
	move.l %d2,%a0
	lea rt_notify_take,%a3
	move.l #1000,%d3
	move.l %d1,yj+16
	move.l #cyc_s,%d7
	move.l %d0,yj
	clr.l yj+12
	clr.l yj+24
	jsr (%a0)
	pea -1.w
	pea 1.w
	jsr (%a3)
	move.l yj+4,%d0
	move.l #160,%d1
	pea .LC379
	muls.l %d1,%d0
	pea .LC353
	move.l %d4,%a0
	divu.l %d3,%d0
	move.l %d0,-(%sp)
	pea .LC380
	jsr (%a0)
	move.l (%a5),yj+20
	moveq #1,%d0
	move.l %d2,%a0
	move.l (%a4),-(%sp)
	lea (nm3.1),%a4
	move.l %d3,yj
	move.l %d0,yj+12
	move.l %d0,yj+16
	clr.l yj+24
	jsr (%a0)
	lea (32,%sp),%sp
	pea -1.w
	pea 1.w
	jsr (%a3)
	move.l yj+4,%d0
	move.l #160,%d1
	pea .LC381
	muls.l %d1,%d0
	pea .LC353
	move.l %d4,%a0
	clr.l %d4
	divu.l %d3,%d0
	move.l %d0,-(%sp)
	pea .LC382
	jsr (%a0)
	move.l w2.3+48,%d3
	move.l #8750,%d0
	muls.l %d0,%d3
	move.l #1000,%d1
	pea w3.4+12
	move.l w2.3+24,%d0
	divu.l %d1,%d0
	divu.l %d0,%d3
	jsr (%a2)
	move.l %d0,%d2
	move.l #w2.3+12,(%sp)
	jsr (%a2)
	move.l %d3,(%sp)
	move.l %d2,-(%sp)
	move.l %d0,-(%sp)
	jsr per10
	lea (12,%sp),%sp
	move.l %d0,%d2
	clr.l -(%sp)
	move.l #2187500,-(%sp)
	clr.l -(%sp)
	pea (wk.2)
	move.l 96(%sp),-(%sp)
	jsr run
	lea (40,%sp),%sp
	move.l #wk.2+12,(%sp)
	jsr (%a2)
	addq.l #4,%sp
	move.l %sp,%d3
	move.l %d0,%d5
	lea wk.2+76,%a2
	lea (68,%sp),%a5
	add.l #120,%d3
.L3198:
	moveq #2,%d6
	cmp.l %d4,%d6
	seq %d0
	extb.l %d0
	neg.l %d0
	move.l %d0,%d1
	lsl.l #5,%d1
	move.l %d1,%a0
	add.l #yj,%a0
	lea (24,%a0),%a3
	moveq #1,%d1
	move.l %a0,%d6
	add.l #28,%d6
	move.l %d6,%a1
	move.l %d1,(%a3)
	moveq #1,%d1
	cmp.l %d4,%d1
	seq %d1
	clr.l (%a1)
	extb.l %d1
	neg.l %d1
	move.l %d1,12(%a0)
	lea yt,%a0
	move.l (%a0,%d0.l*4),-(%sp)
	jsr rt_notify_give
	clr.l -(%sp)
	move.l #2187500,-(%sp)
	clr.l -(%sp)
	pea -24(%a2)
	move.l 76(%sp),-(%sp)
	jsr run
	move.l %d6,%a0
	moveq #1,%d6
	move.l %d6,(%a0)
	pea -1.w
	move.l #1000,%d6
	pea 1.w
	jsr rt_notify_take
	move.l 24(%a2),%d0
	move.l #8750,%d1
	muls.l %d1,%d0
	lea (32,%sp),%sp
	move.l %d7,%a0
	move.l %d0,%a1
	move.l (%a2),%d0
	clr.l (%a3)
	pea -12(%a2)
	divu.l %d6,%d0
	move.l %a1,%d6
	divu.l %d0,%d6
	jsr (%a0)
	move.l %d6,(%sp)
	move.l %d5,-(%sp)
	move.l %d0,-(%sp)
	jsr per10
	lea (12,%sp),%sp
	move.l %d0,%d6
	move.l %d0,(%a5)+
	moveq #1,%d0
	cmp.l %d4,%d0
	jeq .L3217
	moveq #2,%d1
	cmp.l %d4,%d1
	jne .L3218
	move.l #.LC4,%d1
	move.l #.LC337,%d0
.L3197:
	move.l %d1,-(%sp)
	lea (put.lto_priv.2),%a3
	addq.l #1,%d4
	lea (52,%a2),%a2
	move.l %d0,-(%sp)
	pea .LC383
	pea 120.w
	move.l %d3,-(%sp)
	jsr (%a6)
	move.l %d3,-(%sp)
	pea .LC353
	move.l %d6,-(%sp)
	move.l (%a4)+,-(%sp)
	moveq #3,%d6
	jsr (%a3)
	lea (36,%sp),%sp
	cmp.l %d4,%d6
	jne .L3198
	pea .LC384
	move.l #140,%d4
	lea (put2.constprop.0),%a2
	move.l 80(%sp),%d0
	lsr.l #1,%d0
	add.l %d2,%d0
	divu.l %d4,%d0
	moveq #1,%d6
	move.l %d0,-(%sp)
	pea .LC385
	jsr (%a2)
	pea .LC386
	move.l 84(%sp),%d0
	lsr.l #1,%d0
	add.l %d0,%d2
	divu.l %d4,%d2
	move.l #1000,%d4
	move.l %d2,-(%sp)
	pea .LC387
	move.l #8750,%d2
	jsr (%a2)
	move.b %d6,panel_on
	clr.l -(%sp)
	move.l #2187500,-(%sp)
	clr.l -(%sp)
	pea (wk.2)
	move.l 96(%sp),-(%sp)
	jsr run
	move.l wk.2+48,%d1
	muls.l %d2,%d1
	lea (40,%sp),%sp
	move.l %d7,%a0
	clr.b %d0
	move.l #wk.2+12,(%sp)
	move.b %d0,panel_on
	move.l wk.2+24,%d0
	divu.l %d4,%d0
	move.l %d1,%d2
	divu.l %d0,%d2
	jsr (%a0)
	move.l %d2,(%sp)
	move.l %d5,-(%sp)
	move.l %d0,-(%sp)
	jsr per10
	addq.l #8,%sp
	move.l #.LC388,(%sp)
	pea .LC353
	add.l %d0,%d0
	move.l %d0,-(%sp)
	pea .LC389
	jsr (%a3)
	lea (16,%sp),%sp
	tst.l hw
	jeq .L3199
	jsr dma_start
.L3199:
	move.l audio_irqs,%d0
	move.l %d0,wd_irqs
	move.l rt_ticks,%d0
	move.l task,%a0
	move.l %d0,wd_t0
	tst.l %a0
	jeq .L3200
#APP
| 52 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %sr,%d2
	move.w #0x2400,%sr
| 0 "" 2
#NO_APP
	move.b 24(%a0),%d0
	btst #1,%d0
	jeq .L3201
	moveq #-3,%d1
	and.l %d1,%d0
	move.b %d0,24(%a0)
	move.l %a0,-(%sp)
	jsr rt_unwait
	jsr rt_check
	addq.l #4,%sp
.L3201:
#APP
| 57 "../drum_machine/kernel/rtos/rt.c" 1
	move.w %d2,%sr
| 0 "" 2
#NO_APP
.L3200:
	lea crit10,%a2
	lea cpu_us,%a4
	lea vec_set,%a5
	clr.l -(%sp)
	pea 1.w
	moveq #1,%d2
	move.b %d2,panel_on
	jsr (%a2)
	pea .LC390
	clr.l %d2
	pea .LC353
	move.l %d0,-(%sp)
	pea .LC391
	jsr (put.lto_priv.2)
	pea 1.w
	pea 1.w
	jsr (%a2)
	lea (28,%sp),%sp
	move.l #.LC392,(%sp)
	pea .LC353
	move.l %d0,-(%sp)
	pea .LC393
	jsr (put.lto_priv.2)
	clr.l -(%sp)
	pea 2.w
	jsr (%a2)
	pea .LC394
	pea .LC353
	move.l %d0,-(%sp)
	pea .LC395
	jsr (put.lto_priv.2)
	lea (36,%sp),%sp
	clr.l (%sp)
	pea 3.w
	jsr (%a2)
	pea .LC396
	pea .LC353
	move.l %d0,-(%sp)
	pea .LC397
	jsr (put.lto_priv.2)
	pea 1.w
	pea 3.w
	jsr (%a2)
	lea (28,%sp),%sp
	lea (wr.0),%a2
	move.l #.LC392,(%sp)
	pea .LC353
	move.l %d0,-(%sp)
	pea .LC398
	jsr (put.lto_priv.2)
	lea (16,%sp),%sp
	move.l %sp,%d6
	add.l #96,%d6
.L3204:
	jsr (%a4)
	move.l %d0,%d5
	move.l %d2,-(%sp)
	jsr (%a5)
	clr.l -(%sp)
	move.l #8750000,-(%sp)
	clr.l -(%sp)
	move.l %a2,-(%sp)
	move.l 76(%sp),-(%sp)
	jsr run
	jsr (%a4)
	sub.l %d5,%d0
	move.l %d0,76(%sp)
	lea (24,%sp),%sp
	move.l #.LC332,%d0
	tst.l %d2
	jeq .L3202
	move.l #.LC343,%d0
.L3202:
	move.l %d0,-(%sp)
	pea .LC399
	moveq #35,%d4
	pea 24.w
	move.l %d6,-(%sp)
	jsr (%a6)
	move.l 24(%a2),%d0
	move.l %d0,%d1
	lea (16,%sp),%sp
	lea .LC334,%a0
	move.l 20(%a2),%d0
	lsl.l #2,%d1
	lsl.l #2,%d0
	divu.l %d4,%d1
	divu.l %d4,%d0
	tst.l %d2
	jeq .L3203
	lea .LC333,%a0
.L3203:
	move.l 52(%sp),-(%sp)
	move.l #140000,%d4
	move.l %d1,-(%sp)
	move.l %d0,-(%sp)
	move.l %a0,-(%sp)
	pea .LC400
	pea 120.w
	move.l %d3,-(%sp)
	jsr (%a6)
	pea 12(%a2)
	move.l %d7,%a0
	lea (52,%a2),%a2
	jsr (%a0)
	move.l %d3,(%sp)
	pea .LC8
	divu.l %d4,%d0
	move.l %d0,-(%sp)
	move.l %d6,-(%sp)
	jsr (%a3)
	lea (44,%sp),%sp
	tst.l %d2
	jeq .L3221
	clr.l -(%sp)
	jsr vec_set
	addq.l #4,%sp
	lea rt_kstack,%a0
.L3206:
	move.l 48(%sp),%d0
	move.l 48(%sp),%d5
	eor.l #-559038737,%d0
	cmp.l (%a0,%d5.l*4),%d0
	jne .L3205
	addq.l #1,%d5
	moveq #96,%d6
	move.l %d5,48(%sp)
	cmp.l %d5,%d6
	jne .L3206
.L3205:
	pea .LC401
	moveq #96,%d0
	pea .LC402
	sub.l 56(%sp),%d0
	lea put_i,%a2
	moveq #10,%d2
	lsl.l #2,%d0
	and.l #262140,%d0
	move.l %d0,-(%sp)
	pea .LC403
	jsr (%a2)
	pea .LC404
	pea .LC328
	move.l audio_underruns,%d0
	move.l %d0,-(%sp)
	pea .LC405
	jsr (%a2)
	lea (28,%sp),%sp
	moveq #10,%d1
	moveq #16,%d0
	swap %d0
	move.l #.LC406,(%sp)
	pea .LC407
	sub.l min_b,%d0
	lsr.l %d1,%d0
	move.l %d0,-(%sp)
	pea .LC408
	jsr (%a2)
	pea .LC409
	pea .LC407
	move.l top,%d0
	add.l #-65536,%d0
	sub.l gap,%d0
	lsr.l %d2,%d0
	move.l %d0,-(%sp)
	pea .LC410
	jsr (%a2)
	movem.l 32(%sp),#31996
	lea (272,%sp),%sp
	rts
.L3217:
	move.l #.LC342,%d1
.L3246:
	move.l #.LC338,%d0
	jra .L3197
.L3218:
	move.l #.LC4,%d1
	jra .L3246
.L3221:
	moveq #1,%d2
	jra .L3204
	.size	rtbench_run, .-rtbench_run
	.section	.bss.sdram_word.0,"aw",@nobits
	.align	4
	.type	sdram_word.0, @object
	.size	sdram_word.0, 4
sdram_word.0:
	.zero	4
	.section	.bss.load_pct,"aw",@nobits
	.align	4
	.type	load_pct, @object
	.size	load_pct, 4
load_pct:
	.zero	4
	.section	.bss.overruns,"aw",@nobits
	.align	4
	.type	overruns, @object
	.size	overruns, 4
overruns:
	.zero	4
	.section	.bss.audio_render_max_us,"aw",@nobits
	.align	4
	.type	audio_render_max_us, @object
	.size	audio_render_max_us, 4
audio_render_max_us:
	.zero	4
	.section	.bss.audio_render_sum_us,"aw",@nobits
	.align	4
	.type	audio_render_sum_us, @object
	.size	audio_render_sum_us, 4
audio_render_sum_us:
	.zero	4
	.section	.bss.audio_render_n,"aw",@nobits
	.align	4
	.type	audio_render_n, @object
	.size	audio_render_n, 4
audio_render_n:
	.zero	4
	.section	.bss.audio_in_peak,"aw",@nobits
	.align	4
	.type	audio_in_peak, @object
	.size	audio_in_peak, 16
audio_in_peak:
	.zero	16
	.section	.data.cap_pos,"aw"
	.align	4
	.type	cap_pos, @object
	.size	cap_pos, 4
cap_pos:
	.long	8192
	.section	.data.cap_ipos,"aw"
	.align	4
	.type	cap_ipos, @object
	.size	cap_ipos, 4
cap_ipos:
	.long	8192
	.section	.bss.tap_w,"aw",@nobits
	.align	4
	.type	tap_w, @object
	.size	tap_w, 4
tap_w:
	.zero	4
	.section	.sram.data.c25,"aw"
	.align	4
	.type	send_sv, @object
	.size	send_sv, 24
send_sv:
	.zero	24
	.section	.sram.data.c30,"aw"
	.align	4
	.type	ain_sv, @object
	.size	ain_sv, 32
ain_sv:
	.zero	32
	.section	.bss.panel_led_gen,"aw",@nobits
	.align	4
	.type	panel_led_gen, @object
	.size	panel_led_gen, 4
panel_led_gen:
	.zero	4
	.section	.bss.led_mode,"aw",@nobits
	.type	led_mode, @object
	.size	led_mode, 14
led_mode:
	.zero	14
	.section	.bss.wr.0,"aw",@nobits
	.align	4
	.type	wr.0, @object
	.size	wr.0, 104
wr.0:
	.zero	104
	.section	.rodata.str1.1,"aMS",@progbits,1
.LC411:
	.string	"rt_wake_sd"
.LC412:
	.string	"rt_wake_sd_c"
.LC413:
	.string	"rt_wake_sr"
	.section	.rodata.nm3.1,"a"
	.align	4
	.type	nm3.1, @object
	.size	nm3.1, 12
nm3.1:
	.long	.LC411
	.long	.LC412
	.long	.LC413
	.section	.bss.wk.2,"aw",@nobits
	.align	4
	.type	wk.2, @object
	.size	wk.2, 208
wk.2:
	.zero	208
	.section	.bss.w2.3,"aw",@nobits
	.align	4
	.type	w2.3, @object
	.size	w2.3, 104
w2.3:
	.zero	104
	.section	.bss.w3.4,"aw",@nobits
	.align	4
	.type	w3.4, @object
	.size	w3.4, 104
w3.4:
	.zero	104
	.section	.bss.w5i.5,"aw",@nobits
	.align	4
	.type	w5i.5, @object
	.size	w5i.5, 208
w5i.5:
	.zero	208
	.section	.bss.w5.6,"aw",@nobits
	.align	4
	.type	w5.6, @object
	.size	w5.6, 208
w5.6:
	.zero	208
	.section	.bss.w6.7,"aw",@nobits
	.align	4
	.type	w6.7, @object
	.size	w6.7, 104
w6.7:
	.zero	104
	.section	.sram1.bss.c1,"aw"
	.align	16
	.type	stk_sr, @object
	.size	stk_sr, 2048
stk_sr:
	.zero	2048
	.section	.sram1.bss.c2,"aw"
	.align	16
	.type	tcb_sr, @object
	.size	tcb_sr, 240
tcb_sr:
	.zero	240
	.section	.bss.pt2,"aw",@nobits
	.align	4
	.type	pt2, @object
	.size	pt2, 8
pt2:
	.zero	8
	.section	.bss.yt,"aw",@nobits
	.align	4
	.type	yt, @object
	.size	yt, 8
yt:
	.zero	8
	.section	.bss.yj,"aw",@nobits
	.align	4
	.type	yj, @object
	.size	yj, 64
yj:
	.zero	64
	.section	.sram1.bss.c3,"aw"
	.align	16
	.type	tcb_pr, @object
	.size	tcb_pr, 240
tcb_pr:
	.zero	240
	.section	.bss.out,"aw",@nobits
	.align	4
	.type	out, @object
	.size	out, 4
out:
	.zero	4
	.section	.sram1.bss.c0,"aw"
	.align	16
	.type	stk_probe, @object
	.size	stk_probe, 1024
stk_probe:
	.zero	1024
	.section	.bss.waiter,"aw",@nobits
	.align	4
	.type	waiter, @object
	.size	waiter, 4
waiter:
	.zero	4
	.section	.bss.cur.lto_priv.1,"aw",@nobits
	.align	4
	.type	cur.lto_priv.1, @object
	.size	cur.lto_priv.1, 4
cur.lto_priv.1:
	.zero	4
	.section	.rodata.str1.1
.LC414:
	.string	"memcpy_1k_us"
.LC415:
	.string	"memcpy 1 KB SDRAM to SDRAM, both on a line (byte loop before 1.57 aligned: longs)"
.LC416:
	.string	"memcpy_1k_a4_us"
.LC417:
	.string	"memcpy 1 KB, both long-aligned, off the line"
.LC418:
	.string	"memcpy_1k_odd_us"
.LC419:
	.string	"memcpy 1 KB, source odd, destination even (bytes)"
.LC420:
	.string	"memset_1k_us"
.LC421:
	.string	"memset 1 KB SDRAM, long-aligned"
.LC422:
	.string	"memcmp_1k_us"
.LC423:
	.string	"memcmp of 1 KB equal, SDRAM, long-aligned"
	.section	.rodata.L.3,"a"
	.align	4
	.type	L.3, @object
	.size	L.3, 100
L.3:
	.long	.LC414
	.long	0
	.long	0
	.long	0
	.long	.LC415
	.long	.LC416
	.long	0
	.long	4
	.long	8
	.long	.LC417
	.long	.LC418
	.long	0
	.long	1
	.long	2
	.long	.LC419
	.long	.LC420
	.long	1
	.long	0
	.long	4
	.long	.LC421
	.long	.LC422
	.long	2
	.long	0
	.long	0
	.long	.LC423
	.section	.sram1.bss,"aw"
	.align	16
	.type	dma_sram1, @object
	.size	dma_sram1, 2048
dma_sram1:
	.zero	2048
	.section	.rodata.str1.1
.LC424:
	.string	"dma_rd_l_us"
.LC425:
	.string	"DMA 1 KB SDRAM to SRAM1, long transfers"
.LC426:
	.string	"dma_rd_line_us"
.LC427:
	.string	"DMA 1 KB SDRAM to SRAM1, line transfers (16 B)"
.LC428:
	.string	"dma_rd_ls_us"
.LC429:
	.string	"DMA 1 KB SDRAM to SRAM1, source lines, destination longs"
.LC430:
	.string	"dma_wr_l_us"
.LC431:
	.string	"DMA 1 KB SRAM1 to SDRAM, long transfers"
.LC432:
	.string	"dma_wr_line_us"
.LC433:
	.string	"DMA 1 KB SRAM1 to SDRAM, line transfers"
.LC434:
	.string	"dma_cp_l_us"
.LC435:
	.string	"DMA 1 KB SDRAM to SDRAM, long transfers"
.LC436:
	.string	"dma_cp_line_us"
.LC437:
	.string	"DMA 1 KB SDRAM to SDRAM, line transfers"
.LC438:
	.string	"dma_rd_line_bwc1_us"
.LC439:
	.string	"DMA 1 KB SDRAM to SRAM1, lines, BWC 001 (yields to the core: dma_copy's)"
.LC440:
	.string	"dma_cp_line_bwc1_us"
.LC441:
	.string	"DMA 1 KB SDRAM to SDRAM, lines, BWC 001"
.LC442:
	.string	"dma_cp_l_bwc1_us"
.LC443:
	.string	"DMA 1 KB SDRAM to SDRAM, longs, BWC 001"
.LC444:
	.string	"cpu_rd_us"
.LC445:
	.string	"memcpy 1 KB SDRAM to SRAM1 (the CPU, movem lines)"
.LC446:
	.string	"cpu_wr_us"
.LC447:
	.string	"memcpy 1 KB SRAM1 to SDRAM (the CPU, movem lines)"
	.section	.rodata.D.2,"a"
	.align	4
	.type	D.2, @object
	.size	D.2, 288
D.2:
	.long	.LC424
	.long	0
	.long	0
	.long	0
	.long	0
	.long	.LC425
	.long	.LC426
	.long	0
	.long	3
	.long	3
	.long	0
	.long	.LC427
	.long	.LC428
	.long	0
	.long	3
	.long	0
	.long	0
	.long	.LC429
	.long	.LC430
	.long	1
	.long	0
	.long	0
	.long	0
	.long	.LC431
	.long	.LC432
	.long	1
	.long	3
	.long	3
	.long	0
	.long	.LC433
	.long	.LC434
	.long	2
	.long	0
	.long	0
	.long	0
	.long	.LC435
	.long	.LC436
	.long	2
	.long	3
	.long	3
	.long	0
	.long	.LC437
	.long	.LC438
	.long	0
	.long	3
	.long	3
	.long	1
	.long	.LC439
	.long	.LC440
	.long	2
	.long	3
	.long	3
	.long	1
	.long	.LC441
	.long	.LC442
	.long	2
	.long	0
	.long	0
	.long	1
	.long	.LC443
	.long	.LC444
	.long	3
	.long	0
	.long	0
	.long	0
	.long	.LC445
	.long	.LC446
	.long	4
	.long	0
	.long	0
	.long	0
	.long	.LC447
	.section	.bss.bres.4,"aw",@nobits
	.align	4
	.type	bres.4, @object
	.size	bres.4, 12
bres.4:
	.zero	12
	.section	.bss.res.5,"aw",@nobits
	.align	4
	.type	res.5, @object
	.size	res.5, 220
res.5:
	.zero	220
	.section	.rodata.str1.1
.LC448:
	.string	"tpf"
.LC449:
	.string	"tpf (the 1-cycle filler)"
.LC450:
	.string	"nop"
.LC451:
	.string	"nop (waits for the pipeline)"
.LC452:
	.string	"add"
.LC453:
	.string	"add.l Dn,Dn"
.LC454:
	.string	"addi"
.LC455:
	.string	"addi.l #imm32,Dn (6 bytes)"
.LC456:
	.string	"lsl"
.LC457:
	.string	"lsl.l Dn,Dn"
.LC458:
	.string	"mulw"
.LC459:
	.string	"mulu.w Dn,Dn"
.LC460:
	.string	"mull"
.LC461:
	.string	"muls.l Dn,Dn"
.LC462:
	.string	"divw"
.LC463:
	.string	"divu.w Dn,Dn"
.LC464:
	.string	"divl"
.LC465:
	.string	"divu.l Dn,Dn"
.LC466:
	.string	"reml"
.LC467:
	.string	"remu.l Dn,Dw:Dx"
.LC468:
	.string	"bra"
.LC469:
	.string	"bra.s taken (forward) + the tpf it skips is not run"
.LC470:
	.string	"bne_nt"
.LC471:
	.string	"bne.w forward, not taken (predicted)"
.LC472:
	.string	"beq_t"
.LC473:
	.string	"beq.w forward, taken (mispredicted)"
.LC474:
	.string	"bsr"
.LC475:
	.string	"bsr.w + rts"
.LC476:
	.string	"jsr"
.LC477:
	.string	"jsr (An) + rts"
.LC478:
	.string	"macl"
.LC479:
	.string	"mac.l (EMAC) back to back"
.LC480:
	.string	"macw"
.LC481:
	.string	"mac.w back to back"
.LC482:
	.string	"mac_ld_sram"
.LC483:
	.string	"mac.l with a load, SRAM"
.LC484:
	.string	"mac_ld_sdram"
.LC485:
	.string	"mac.l with a load, SDRAM"
.LC486:
	.string	"mac_movclr"
.LC487:
	.string	"mac.l then movclr.l (the pair)"
.LC488:
	.string	"mac_movacc"
.LC489:
	.string	"mac.l then move.l acc0 (the pair)"
.LC490:
	.string	"mac4_movclr"
.LC491:
	.string	"4 mac.l then movclr.l (one group)"
.LC492:
	.string	"rd_sram_l"
.LC493:
	.string	"load long, SRAM0"
.LC494:
	.string	"rd_sram_w"
.LC495:
	.string	"load word, SRAM0"
.LC496:
	.string	"rd_sram_dep"
.LC497:
	.string	"load long SRAM0 + add using it (the pair)"
.LC498:
	.string	"rd_sdram_l"
.LC499:
	.string	"load long, SDRAM, same address"
.LC500:
	.string	"rd_sdram_w"
.LC501:
	.string	"load word, SDRAM"
.LC502:
	.string	"rd_sdram_b"
.LC503:
	.string	"load byte, SDRAM"
.LC504:
	.string	"rd_sdram_seq"
.LC505:
	.string	"load long, SDRAM, sequential"
.LC506:
	.string	"rd_sdram_dep"
.LC507:
	.string	"load long SDRAM + add using it (the pair)"
.LC508:
	.string	"rd_sdram_s1k"
.LC509:
	.string	"load long SDRAM, 1 KB stride (+ lea)"
.LC510:
	.string	"rd_sdram_s4k"
.LC511:
	.string	"load long SDRAM, 4 KB stride (+ lea)"
.LC512:
	.string	"lea"
.LC513:
	.string	"lea d16(An),An (for the strides)"
.LC514:
	.string	"movem_sram"
.LC515:
	.string	"movem.l of 4 longs, SRAM0"
.LC516:
	.string	"movem_sdram"
.LC517:
	.string	"movem.l of 4 longs, SDRAM"
.LC518:
	.string	"movem_sdram_mis"
.LC519:
	.string	"movem.l of 4 longs, SDRAM, across a 16-byte line"
.LC520:
	.string	"movem_sdram_12"
.LC521:
	.string	"movem.l of 12 longs, SDRAM, from a line (3 lines)"
.LC522:
	.string	"movem_sdram_12m4"
.LC523:
	.string	"movem.l of 12 longs, SDRAM, from 4 mod 16 (2 whole lines inside)"
.LC524:
	.string	"movem_sdram_wr"
.LC525:
	.string	"movem.l of 4 longs to SDRAM, on a line"
.LC526:
	.string	"movem_sdram_wr_mis"
.LC527:
	.string	"movem.l of 4 longs to SDRAM, across a line"
.LC528:
	.string	"cp_sdram_l"
.LC529:
	.string	"copy a long SDRAM to SDRAM, move.l (An)+,(An)+"
.LC530:
	.string	"cp_sdram_movem"
.LC531:
	.string	"copy 4 longs SDRAM to SDRAM by movem, on lines"
.LC532:
	.string	"wr_sram_l"
.LC533:
	.string	"store long, SRAM0, back to back"
.LC534:
	.string	"wr_sdram_l"
.LC535:
	.string	"store long, SDRAM, back to back"
.LC536:
	.string	"wr_sdram_seq"
.LC537:
	.string	"store long, SDRAM, sequential"
.LC538:
	.string	"wr_sdram_w"
.LC539:
	.string	"store word, SDRAM"
.LC540:
	.string	"wr_sdram_sp4"
.LC541:
	.string	"store long SDRAM + 4 adds (the group: the write buffer)"
.LC542:
	.string	"wr_sdram_sp16"
.LC543:
	.string	"store long SDRAM + 16 adds (the group)"
.LC544:
	.string	"wr_rd_sdram"
.LC545:
	.string	"store then load SDRAM (the pair)"
.LC546:
	.string	"rmw_sdram"
.LC547:
	.string	"add.l Dn,(An) SDRAM"
.LC548:
	.string	"rmw_sram"
.LC549:
	.string	"add.l Dn,(An) SRAM0"
.LC550:
	.string	"rd_mbar_w"
.LC551:
	.string	"read word, MBAR (TCN0)"
.LC552:
	.string	"rd_mbar2_l"
.LC553:
	.string	"read long, MBAR2 (GPIO_READ)"
.LC554:
	.string	"wr_mbar2_l"
.LC555:
	.string	"write long, MBAR2 (GPIO_OUT, its own value)"
	.section	.rodata.BT,"a"
	.align	4
	.type	BT, @object
	.size	BT, 880
BT:
	.long	.LC299
	.long	bt_loop
	.word	0
	.byte	0
	.zero	1
	.long	.LC298
	.long	.LC448
	.long	bt_tpf
	.word	64
	.byte	0
	.zero	1
	.long	.LC449
	.long	.LC450
	.long	bt_nop
	.word	64
	.byte	0
	.zero	1
	.long	.LC451
	.long	.LC452
	.long	bt_add
	.word	64
	.byte	0
	.zero	1
	.long	.LC453
	.long	.LC454
	.long	bt_addi
	.word	64
	.byte	0
	.zero	1
	.long	.LC455
	.long	.LC456
	.long	bt_lsl
	.word	64
	.byte	0
	.zero	1
	.long	.LC457
	.long	.LC458
	.long	bt_mulw
	.word	64
	.byte	0
	.zero	1
	.long	.LC459
	.long	.LC460
	.long	bt_mull
	.word	64
	.byte	0
	.zero	1
	.long	.LC461
	.long	.LC462
	.long	bt_divw
	.word	64
	.byte	0
	.zero	1
	.long	.LC463
	.long	.LC464
	.long	bt_divl
	.word	64
	.byte	0
	.zero	1
	.long	.LC465
	.long	.LC466
	.long	bt_reml
	.word	64
	.byte	0
	.zero	1
	.long	.LC467
	.long	.LC468
	.long	bt_bra
	.word	64
	.byte	0
	.zero	1
	.long	.LC469
	.long	.LC470
	.long	bt_bne_nt
	.word	64
	.byte	0
	.zero	1
	.long	.LC471
	.long	.LC472
	.long	bt_beq_t
	.word	64
	.byte	0
	.zero	1
	.long	.LC473
	.long	.LC474
	.long	bt_bsr
	.word	64
	.byte	0
	.zero	1
	.long	.LC475
	.long	.LC476
	.long	bt_jsr
	.word	64
	.byte	0
	.zero	1
	.long	.LC477
	.long	.LC478
	.long	bt_macl
	.word	64
	.byte	0
	.zero	1
	.long	.LC479
	.long	.LC480
	.long	bt_macw
	.word	64
	.byte	0
	.zero	1
	.long	.LC481
	.long	.LC482
	.long	bt_mac_ld_sram
	.word	64
	.byte	1
	.zero	1
	.long	.LC483
	.long	.LC484
	.long	bt_mac_ld_sdram
	.word	64
	.byte	2
	.zero	1
	.long	.LC485
	.long	.LC486
	.long	bt_mac_movclr
	.word	32
	.byte	0
	.zero	1
	.long	.LC487
	.long	.LC488
	.long	bt_mac_movacc
	.word	32
	.byte	0
	.zero	1
	.long	.LC489
	.long	.LC490
	.long	bt_mac4_movclr
	.word	16
	.byte	0
	.zero	1
	.long	.LC491
	.long	.LC492
	.long	bt_rd_sram_l
	.word	64
	.byte	1
	.zero	1
	.long	.LC493
	.long	.LC494
	.long	bt_rd_sram_w
	.word	64
	.byte	1
	.zero	1
	.long	.LC495
	.long	.LC496
	.long	bt_rd_sram_dep
	.word	64
	.byte	1
	.zero	1
	.long	.LC497
	.long	.LC498
	.long	bt_rd_sdram_l
	.word	64
	.byte	2
	.zero	1
	.long	.LC499
	.long	.LC500
	.long	bt_rd_sdram_w
	.word	64
	.byte	2
	.zero	1
	.long	.LC501
	.long	.LC502
	.long	bt_rd_sdram_b
	.word	64
	.byte	2
	.zero	1
	.long	.LC503
	.long	.LC504
	.long	bt_rd_sdram_seq
	.word	64
	.byte	2
	.zero	1
	.long	.LC505
	.long	.LC506
	.long	bt_rd_sdram_dep
	.word	64
	.byte	2
	.zero	1
	.long	.LC507
	.long	.LC508
	.long	bt_rd_sdram_s1k
	.word	64
	.byte	2
	.zero	1
	.long	.LC509
	.long	.LC510
	.long	bt_rd_sdram_s4k
	.word	32
	.byte	2
	.zero	1
	.long	.LC511
	.long	.LC512
	.long	bt_lea
	.word	64
	.byte	0
	.zero	1
	.long	.LC513
	.long	.LC514
	.long	bt_movem_sram
	.word	32
	.byte	1
	.zero	1
	.long	.LC515
	.long	.LC516
	.long	bt_movem_sdram
	.word	32
	.byte	2
	.zero	1
	.long	.LC517
	.long	.LC518
	.long	bt_movem_sdram_mis
	.word	32
	.byte	2
	.zero	1
	.long	.LC519
	.long	.LC520
	.long	bt_movem_sdram_12
	.word	16
	.byte	2
	.zero	1
	.long	.LC521
	.long	.LC522
	.long	bt_movem_sdram_12m4
	.word	16
	.byte	2
	.zero	1
	.long	.LC523
	.long	.LC524
	.long	bt_movem_sdram_wr
	.word	32
	.byte	2
	.zero	1
	.long	.LC525
	.long	.LC526
	.long	bt_movem_sdram_wr_mis
	.word	32
	.byte	2
	.zero	1
	.long	.LC527
	.long	.LC528
	.long	bt_cp_sdram_l
	.word	64
	.byte	2
	.zero	1
	.long	.LC529
	.long	.LC530
	.long	bt_cp_sdram_movem
	.word	16
	.byte	2
	.zero	1
	.long	.LC531
	.long	.LC532
	.long	bt_wr_sram_l
	.word	64
	.byte	1
	.zero	1
	.long	.LC533
	.long	.LC534
	.long	bt_wr_sdram_l
	.word	64
	.byte	2
	.zero	1
	.long	.LC535
	.long	.LC536
	.long	bt_wr_sdram_seq
	.word	64
	.byte	2
	.zero	1
	.long	.LC537
	.long	.LC538
	.long	bt_wr_sdram_w
	.word	64
	.byte	2
	.zero	1
	.long	.LC539
	.long	.LC540
	.long	bt_wr_sdram_sp4
	.word	32
	.byte	2
	.zero	1
	.long	.LC541
	.long	.LC542
	.long	bt_wr_sdram_sp16
	.word	16
	.byte	2
	.zero	1
	.long	.LC543
	.long	.LC544
	.long	bt_wr_rd_sdram
	.word	32
	.byte	2
	.zero	1
	.long	.LC545
	.long	.LC546
	.long	bt_rmw_sdram
	.word	64
	.byte	2
	.zero	1
	.long	.LC547
	.long	.LC548
	.long	bt_rmw_sram
	.word	64
	.byte	1
	.zero	1
	.long	.LC549
	.long	.LC550
	.long	bt_rd_mbar_w
	.word	64
	.byte	3
	.zero	1
	.long	.LC551
	.long	.LC552
	.long	bt_rd_mbar2_l
	.word	64
	.byte	4
	.zero	1
	.long	.LC553
	.long	.LC554
	.long	bt_wr_mbar2_l
	.word	64
	.byte	5
	.zero	1
	.long	.LC555
	.section	.sram.data.benchcode,"aw"
	.align	16
	.type	sram_code, @object
	.size	sram_code, 1200
sram_code:
	.zero	1200
	.section	.sram.data.bench,"aw"
	.align	16
	.type	sram_buf, @object
	.size	sram_buf, 2048
sram_buf:
	.zero	2048
	.section	.rodata.REP.0,"a"
	.align	2
	.type	REP.0, @object
	.size	REP.0, 6
REP.0:
	.word	32
	.word	8
	.word	4
	.section	.bss.sdb,"aw",@nobits
	.align	16
	.type	sdb, @object
	.size	sdb, 32768
sdb:
	.zero	32768
	.section	.rodata.NB.1,"a"
	.align	2
	.type	NB.1, @object
	.size	NB.1, 6
NB.1:
	.word	1
	.word	8
	.word	64
	.section	.rodata.str1.1
.LC556:
	.string	"< 100 kHz"
.LC557:
	.string	"100-200 kHz"
.LC558:
	.string	"200-300 kHz"
.LC559:
	.string	"300-450 kHz"
.LC560:
	.string	"450 kHz-1 MHz"
.LC561:
	.string	"1-2 MHz"
.LC562:
	.string	"2-4 MHz"
.LC563:
	.string	">= 4 MHz (past the sampling: aliased)"
	.section	.rodata.HN.0,"a"
	.align	4
	.type	HN.0, @object
	.size	HN.0, 32
HN.0:
	.long	.LC556
	.long	.LC557
	.long	.LC558
	.long	.LC559
	.long	.LC560
	.long	.LC561
	.long	.LC562
	.long	.LC563
	.section	.rodata.cvt2.0,"a"
	.align	2
	.type	cvt2.0, @object
	.size	cvt2.0, 188
cvt2.0:
	.word	7549
	.word	1
	.word	11363
	.word	7680
	.word	406
	.word	7840
	.word	346
	.word	7936
	.word	1544
	.word	7952
	.word	1542
	.word	7968
	.word	1544
	.word	7984
	.word	1544
	.word	8000
	.word	1542
	.word	8017
	.word	7
	.word	8025
	.word	8018
	.word	8027
	.word	8020
	.word	8029
	.word	8022
	.word	8031
	.word	8032
	.word	1544
	.word	8048
	.word	14
	.word	8122
	.word	8123
	.word	8136
	.word	8137
	.word	8138
	.word	8139
	.word	8154
	.word	8155
	.word	8184
	.word	8185
	.word	8170
	.word	8171
	.word	8186
	.word	8187
	.word	8064
	.word	1544
	.word	8080
	.word	1544
	.word	8096
	.word	1544
	.word	8112
	.word	4
	.word	8120
	.word	8121
	.word	8114
	.word	8124
	.word	8140
	.word	1
	.word	8131
	.word	8144
	.word	1538
	.word	8160
	.word	1538
	.word	8165
	.word	1
	.word	8172
	.word	8179
	.word	1
	.word	8188
	.word	8526
	.word	1
	.word	8498
	.word	8560
	.word	528
	.word	8580
	.word	1
	.word	8579
	.word	9424
	.word	1306
	.word	11312
	.word	1071
	.word	11360
	.word	258
	.word	11367
	.word	262
	.word	11381
	.word	258
	.word	11392
	.word	356
	.word	11520
	.word	2086
	.word	-191
	.word	794
	.word	0
	.section	.rodata.cvt1.1,"a"
	.align	2
	.type	cvt1.1, @object
	.size	cvt1.1, 498
cvt1.1:
	.word	97
	.word	794
	.word	224
	.word	791
	.word	248
	.word	775
	.word	255
	.word	1
	.word	376
	.word	256
	.word	304
	.word	306
	.word	262
	.word	313
	.word	272
	.word	330
	.word	302
	.word	377
	.word	262
	.word	384
	.word	77
	.word	579
	.word	385
	.word	386
	.word	386
	.word	388
	.word	388
	.word	390
	.word	391
	.word	391
	.word	393
	.word	394
	.word	395
	.word	395
	.word	397
	.word	398
	.word	399
	.word	400
	.word	401
	.word	401
	.word	403
	.word	404
	.word	502
	.word	406
	.word	407
	.word	408
	.word	408
	.word	573
	.word	411
	.word	412
	.word	413
	.word	544
	.word	415
	.word	416
	.word	416
	.word	418
	.word	418
	.word	420
	.word	420
	.word	422
	.word	423
	.word	423
	.word	425
	.word	426
	.word	427
	.word	428
	.word	428
	.word	430
	.word	431
	.word	431
	.word	433
	.word	434
	.word	435
	.word	435
	.word	437
	.word	437
	.word	439
	.word	440
	.word	440
	.word	442
	.word	443
	.word	444
	.word	444
	.word	446
	.word	503
	.word	448
	.word	449
	.word	450
	.word	451
	.word	452
	.word	453
	.word	452
	.word	455
	.word	456
	.word	455
	.word	458
	.word	459
	.word	458
	.word	461
	.word	272
	.word	477
	.word	1
	.word	398
	.word	478
	.word	274
	.word	499
	.word	3
	.word	497
	.word	500
	.word	500
	.word	504
	.word	296
	.word	546
	.word	274
	.word	570
	.word	9
	.word	11365
	.word	571
	.word	571
	.word	573
	.word	11366
	.word	575
	.word	576
	.word	577
	.word	577
	.word	582
	.word	266
	.word	595
	.word	64
	.word	385
	.word	390
	.word	597
	.word	393
	.word	394
	.word	600
	.word	399
	.word	602
	.word	400
	.word	604
	.word	605
	.word	606
	.word	607
	.word	403
	.word	609
	.word	610
	.word	404
	.word	612
	.word	613
	.word	614
	.word	615
	.word	407
	.word	406
	.word	618
	.word	11362
	.word	620
	.word	621
	.word	622
	.word	412
	.word	624
	.word	625
	.word	413
	.word	627
	.word	628
	.word	415
	.word	630
	.word	631
	.word	632
	.word	633
	.word	634
	.word	635
	.word	636
	.word	11364
	.word	638
	.word	639
	.word	422
	.word	641
	.word	642
	.word	425
	.word	644
	.word	645
	.word	646
	.word	647
	.word	430
	.word	580
	.word	433
	.word	434
	.word	581
	.word	653
	.word	654
	.word	655
	.word	656
	.word	657
	.word	439
	.word	891
	.word	3
	.word	1021
	.word	1022
	.word	1023
	.word	940
	.word	4
	.word	902
	.word	904
	.word	905
	.word	906
	.word	945
	.word	785
	.word	962
	.word	2
	.word	931
	.word	931
	.word	964
	.word	776
	.word	972
	.word	3
	.word	908
	.word	910
	.word	911
	.word	984
	.word	280
	.word	1010
	.word	10
	.word	1017
	.word	1011
	.word	1012
	.word	1013
	.word	1014
	.word	1015
	.word	1015
	.word	1017
	.word	1018
	.word	1018
	.word	1072
	.word	800
	.word	1104
	.word	1808
	.word	1120
	.word	290
	.word	1162
	.word	310
	.word	1217
	.word	270
	.word	1231
	.word	1
	.word	1216
	.word	1232
	.word	324
	.word	1377
	.word	1062
	.word	0
	.section	.bss.Fsid,"aw",@nobits
	.align	2
	.type	Fsid, @object
	.size	Fsid, 2
Fsid:
	.zero	2
	.section	.bss.FatFs,"aw",@nobits
	.align	4
	.type	FatFs, @object
	.size	FatFs, 4
FatFs:
	.zero	4
	.section	.rodata.uc850,"a"
	.align	2
	.type	uc850, @object
	.size	uc850, 256
uc850:
	.word	199
	.word	252
	.word	233
	.word	226
	.word	228
	.word	224
	.word	229
	.word	231
	.word	234
	.word	235
	.word	232
	.word	239
	.word	238
	.word	236
	.word	196
	.word	197
	.word	201
	.word	230
	.word	198
	.word	244
	.word	246
	.word	242
	.word	251
	.word	249
	.word	255
	.word	214
	.word	220
	.word	248
	.word	163
	.word	216
	.word	215
	.word	402
	.word	225
	.word	237
	.word	243
	.word	250
	.word	241
	.word	209
	.word	170
	.word	186
	.word	191
	.word	174
	.word	172
	.word	189
	.word	188
	.word	161
	.word	171
	.word	187
	.word	9617
	.word	9618
	.word	9619
	.word	9474
	.word	9508
	.word	193
	.word	194
	.word	192
	.word	169
	.word	9571
	.word	9553
	.word	9559
	.word	9565
	.word	162
	.word	165
	.word	9488
	.word	9492
	.word	9524
	.word	9516
	.word	9500
	.word	9472
	.word	9532
	.word	227
	.word	195
	.word	9562
	.word	9556
	.word	9577
	.word	9574
	.word	9568
	.word	9552
	.word	9580
	.word	164
	.word	240
	.word	208
	.word	202
	.word	203
	.word	200
	.word	305
	.word	205
	.word	206
	.word	207
	.word	9496
	.word	9484
	.word	9608
	.word	9604
	.word	166
	.word	204
	.word	9600
	.word	211
	.word	223
	.word	212
	.word	210
	.word	245
	.word	213
	.word	181
	.word	254
	.word	222
	.word	218
	.word	219
	.word	217
	.word	253
	.word	221
	.word	175
	.word	180
	.word	173
	.word	177
	.word	8215
	.word	190
	.word	182
	.word	167
	.word	247
	.word	184
	.word	176
	.word	168
	.word	183
	.word	185
	.word	179
	.word	178
	.word	9632
	.word	160
	.section	.rodata.ExCvt,"a"
	.type	ExCvt, @object
	.size	ExCvt, 128
ExCvt:
	.ascii	"CUEAAAACEEEIIIAAE\222\222OOOUUYOUO\234O\236\237AIOU\245\245\246"
	.ascii	"\247\250\251\252\253\254\255\256\257\260\261\262\263\264AAA\270"
	.ascii	"\271\272\273\274\275\276\277\300\301\302\303\304\305AA\310\311"
	.ascii	"\312\313\314\315\316\317\321\321EEEIIII\331\332\333\334\335I"
	.ascii	"\337O\341OOOO\346\350\350UUUYY\356\357\360\361\362\363\364\365"
	.ascii	"\366\367\370\371\372\373\374\375\376\377"
	.section	.rodata.LfnOfs,"a"
	.type	LfnOfs, @object
	.size	LfnOfs, 13
LfnOfs:
	.ascii	"\001\003\005\007\t\016\020\022\024\026\030\034\036"
	.section	.bss.ffmtx,"aw",@nobits
	.align	4
	.type	ffmtx, @object
	.size	ffmtx, 8
ffmtx:
	.zero	8
	.section	.bss.ucHeap,"aw",@nobits
	.align	16
	.type	ucHeap, @object
	.size	ucHeap, 1048576
ucHeap:
	.zero	1048576
	.section	.data.min_b,"aw"
	.align	4
	.type	min_b, @object
	.size	min_b, 4
min_b:
	.long	1048576
	.section	.bss.head,"aw",@nobits
	.align	16
	.type	head, @object
	.size	head, 16
head:
	.zero	16
	.section	.bss.tail,"aw",@nobits
	.align	4
	.type	tail, @object
	.size	tail, 4
tail:
	.zero	4
	.section	.bss.rt_used,"aw",@nobits
	.align	4
	.type	rt_used, @object
	.size	rt_used, 4
rt_used:
	.zero	4
	.section	.rodata.sync_q24,"a"
	.type	sync_q24, @object
	.size	sync_q24, 13
sync_q24:
	.string	""
	.ascii	"`0$\030\020\022\f\b\t\006\004\003"
	.section	.bss.task,"aw",@nobits
	.align	4
	.type	task, @object
	.size	task, 4
task:
	.zero	4
	.section	.sram.data.c17,"aw"
	.align	4
	.type	audio_stack, @object
	.size	audio_stack, 3072
audio_stack:
	.zero	3072
	.section	.bss.audio_tcb,"aw",@nobits
	.align	4
	.type	audio_tcb, @object
	.size	audio_tcb, 120
audio_tcb:
	.zero	120
	.section	.bss.free_b,"aw",@nobits
	.align	4
	.type	free_b, @object
	.size	free_b, 4
free_b:
	.zero	4
	.section	.bss.storage_gen,"aw",@nobits
	.align	4
	.type	storage_gen, @object
	.size	storage_gen, 4
storage_gen:
	.zero	4
	.section	.bss.ids.2,"aw",@nobits
	.type	ids.2, @object
	.size	ids.2, 11
ids.2:
	.zero	11
	.section	.bss.items.3,"aw",@nobits
	.align	4
	.type	items.3, @object
	.size	items.3, 44
items.3:
	.zero	44
	.section	.rodata.str1.1
.LC564:
	.string	"Programs (SD)"
.LC565:
	.string	"Update mode (TASCAM)"
.LC566:
	.string	"Restart (TASCAM)"
	.section	.rodata.menu_items,"a"
	.align	4
	.type	menu_items, @object
	.size	menu_items, 56
menu_items:
	.long	.LC181
	.byte	1
	.zero	3
	.long	.LC192
	.byte	3
	.zero	3
	.long	.LC564
	.byte	11
	.zero	3
	.long	.LC173
	.byte	8
	.zero	3
	.long	.LC565
	.byte	12
	.zero	3
	.long	.LC566
	.byte	13
	.zero	3
	.long	.LC167
	.byte	14
	.zero	3
	.section	.bss.audio_codec_collapses,"aw",@nobits
	.align	4
	.type	audio_codec_collapses, @object
	.size	audio_codec_collapses, 4
audio_codec_collapses:
	.zero	4
	.section	.bss.on.3,"aw",@nobits
	.type	on.3, @object
	.size	on.3, 1
on.3:
	.zero	1
	.section	.bss.audio_input_rails,"aw",@nobits
	.align	4
	.type	audio_input_rails, @object
	.size	audio_input_rails, 4
audio_input_rails:
	.zero	4
	.section	.bss.audio_input_twins,"aw",@nobits
	.align	4
	.type	audio_input_twins, @object
	.size	audio_input_twins, 4
audio_input_twins:
	.zero	4
	.section	.bss.t_last.4,"aw",@nobits
	.align	4
	.type	t_last.4, @object
	.size	t_last.4, 4
t_last.4:
	.zero	4
	.section	.bss.r_seen.5,"aw",@nobits
	.align	4
	.type	r_seen.5, @object
	.size	r_seen.5, 4
r_seen.5:
	.zero	4
	.section	.bss.t_seen.6,"aw",@nobits
	.align	4
	.type	t_seen.6, @object
	.size	t_seen.6, 4
t_seen.6:
	.zero	4
	.section	.bss.tw.7,"aw",@nobits
	.align	4
	.type	tw.7, @object
	.size	tw.7, 12
tw.7:
	.zero	12
	.section	.bss.rw.8,"aw",@nobits
	.align	4
	.type	rw.8, @object
	.size	rw.8, 12
rw.8:
	.zero	12
	.section	.bss.k.9,"aw",@nobits
	.type	k.9, @object
	.size	k.9, 1
k.9:
	.zero	1
	.section	.bss.t_win.10,"aw",@nobits
	.align	4
	.type	t_win.10, @object
	.size	t_win.10, 4
t_win.10:
	.zero	4
	.section	.rodata.CODEC_UP,"a"
	.type	CODEC_UP, @object
	.size	CODEC_UP, 50
CODEC_UP:
	.ascii	"@3"
	.ascii	"A3"
	.ascii	"Bs"
	.ascii	"Cs"
	.ascii	"D?"
	.ascii	"E?"
	.string	"F"
	.ascii	"K\200"
	.string	"Q"
	.ascii	"}\034"
	.string	"Z"
	.ascii	"I\340"
	.ascii	"V\001"
	.ascii	"H\003"
	.ascii	"X\021"
	.ascii	"I\374"
	.ascii	"L\003"
	.ascii	"J\001"
	.ascii	"R?"
	.ascii	"W\021"
	.ascii	"O\f"
	.ascii	"P\f"
	.ascii	"I\377"
	.ascii	"Yw"
	.ascii	"J\003"
	.section	.rodata.rst.2,"a"
	.align	2
	.type	rst.2, @object
	.size	rst.2, 4
rst.2:
	.word	85
	.word	128
	.section	.bss.audio_codec_sets,"aw",@nobits
	.align	4
	.type	audio_codec_sets, @object
	.size	audio_codec_sets, 4
audio_codec_sets:
	.zero	4
	.section	.bss.audio_input_dead,"aw",@nobits
	.type	audio_input_dead, @object
	.size	audio_input_dead, 1
audio_input_dead:
	.zero	1
	.section	.bss.probe_rq,"aw",@nobits
	.type	probe_rq, @object
	.size	probe_rq, 1
probe_rq:
	.zero	1
	.section	.bss.t0.11,"aw",@nobits
	.align	4
	.type	t0.11, @object
	.size	t0.11, 4
t0.11:
	.zero	4
	.section	.bss.audio_input_resync,"aw",@nobits
	.align	4
	.type	audio_input_resync, @object
	.size	audio_input_resync, 4
audio_input_resync:
	.zero	4
	.section	.bss.audio_input_frm,"aw",@nobits
	.align	4
	.type	audio_input_frm, @object
	.size	audio_input_frm, 4
audio_input_frm:
	.zero	4
	.section	.bss.on.12,"aw",@nobits
	.type	on.12, @object
	.size	on.12, 1
on.12:
	.zero	1
	.section	.bss.power_seen_up,"aw",@nobits
	.align	4
	.type	power_seen_up, @object
	.size	power_seen_up, 4
power_seen_up:
	.zero	4
	.section	.bss.power_asking,"aw",@nobits
	.align	4
	.type	power_asking, @object
	.size	power_asking, 4
power_asking:
	.zero	4
	.section	.bss.power_down_at,"aw",@nobits
	.align	4
	.type	power_down_at, @object
	.size	power_down_at, 4
power_down_at:
	.zero	4
	.section	.bss.storage_state,"aw",@nobits
	.align	4
	.type	storage_state, @object
	.size	storage_state, 4
storage_state:
	.zero	4
	.section	.data.dspfx,"aw"
	.align	4
	.type	dspfx, @object
	.size	dspfx, 964
dspfx:
	.zero	4
	.long	-1
	.long	1
	.long	100
	.long	-1
	.zero	944
	.section	.rodata.mods,"a"
	.align	4
	.type	mods, @object
	.size	mods, 96
mods:
	.long	fx_reverb
	.long	fx_reverb_end
	.long	fx_delay
	.long	fx_delay_end
	.long	fx_revdly
	.long	fx_revdly_end
	.long	fx_granular
	.long	fx_granular_end
	.long	fx_resonator
	.long	fx_resonator_end
	.long	fx_tapestop
	.long	fx_tapestop_end
	.zero	48
	.section	.bss.q_on,"aw",@nobits
	.align	4
	.type	q_on, @object
	.size	q_on, 4
q_on:
	.zero	4
	.section	.bss.txq,"aw",@nobits
	.type	txq, @object
	.size	txq, 512
txq:
	.zero	512
	.section	.bss.q_w.lto_priv.1,"aw",@nobits
	.align	4
	.type	q_w.lto_priv.1, @object
	.size	q_w.lto_priv.1, 4
q_w.lto_priv.1:
	.zero	4
	.section	.bss.q_r.lto_priv.1,"aw",@nobits
	.align	4
	.type	q_r.lto_priv.1, @object
	.size	q_r.lto_priv.1, 4
q_r.lto_priv.1:
	.zero	4
	.section	.bss.dsp,"aw",@nobits
	.align	4
	.type	dsp, @object
	.size	dsp, 144
dsp:
	.zero	144
	.section	.bss.in_ctx,"aw",@nobits
	.align	4
	.type	in_ctx, @object
	.size	in_ctx, 4
in_ctx:
	.zero	4
	.section	.bss.in_lr,"aw",@nobits
	.align	4
	.type	in_lr, @object
	.size	in_lr, 512
in_lr:
	.zero	512
	.section	.bss.in_pk,"aw",@nobits
	.align	4
	.type	in_pk, @object
	.size	in_pk, 256
in_pk:
	.zero	256
	.section	.bss.in_h,"aw",@nobits
	.align	4
	.type	in_h, @object
	.size	in_h, 380
in_h:
	.zero	380
	.section	.bss.in_odd,"aw",@nobits
	.align	4
	.type	in_odd, @object
	.size	in_odd, 4
in_odd:
	.zero	4
	.section	.bss.in_rails,"aw",@nobits
	.align	4
	.type	in_rails, @object
	.size	in_rails, 4
in_rails:
	.zero	4
	.section	.bss.in_twins,"aw",@nobits
	.align	4
	.type	in_twins, @object
	.size	in_twins, 4
in_twins:
	.zero	4
	.section	.bss.audio_input_lost,"aw",@nobits
	.align	4
	.type	audio_input_lost, @object
	.size	audio_input_lost, 4
audio_input_lost:
	.zero	4
	.section	.bss.audio_input_over,"aw",@nobits
	.align	4
	.type	audio_input_over, @object
	.size	audio_input_over, 4
audio_input_over:
	.zero	4
	.section	.bss.in_r,"aw",@nobits
	.align	4
	.type	in_r, @object
	.size	in_r, 4
in_r:
	.zero	4
	.section	.bss.audio_ret_resync,"aw",@nobits
	.align	4
	.type	audio_ret_resync, @object
	.size	audio_ret_resync, 4
audio_ret_resync:
	.zero	4
	.section	.bss.r_idx,"aw",@nobits
	.align	4
	.type	r_idx, @object
	.size	r_idx, 4
r_idx:
	.zero	4
	.section	.bss.r_on,"aw",@nobits
	.align	4
	.type	r_on, @object
	.size	r_on, 4
r_on:
	.zero	4
	.section	.bss.audio_kicks,"aw",@nobits
	.align	4
	.type	audio_kicks, @object
	.size	audio_kicks, 4
audio_kicks:
	.zero	4
	.section	.bss.wd_t0,"aw",@nobits
	.align	4
	.type	wd_t0, @object
	.size	wd_t0, 4
wd_t0:
	.zero	4
	.section	.bss.wd_irqs,"aw",@nobits
	.align	4
	.type	wd_irqs, @object
	.size	wd_irqs, 4
wd_irqs:
	.zero	4
	.section	.bss.trash.0,"aw",@nobits
	.align	4
	.type	trash.0, @object
	.size	trash.0, 256
trash.0:
	.zero	256
	.section	.bss.audio_send_unov,"aw",@nobits
	.align	4
	.type	audio_send_unov, @object
	.size	audio_send_unov, 4
audio_send_unov:
	.zero	4
	.section	.bss.audio_txerr,"aw",@nobits
	.align	4
	.type	audio_txerr, @object
	.size	audio_txerr, 4
audio_txerr:
	.zero	4
	.section	.bss.audio_overloads,"aw",@nobits
	.align	4
	.type	audio_overloads, @object
	.size	audio_overloads, 4
audio_overloads:
	.zero	4
	.section	.bss.in_fn,"aw",@nobits
	.align	4
	.type	in_fn, @object
	.size	in_fn, 4
in_fn:
	.zero	4
	.section	.bss.hw,"aw",@nobits
	.align	4
	.type	hw, @object
	.size	hw, 4
hw:
	.zero	4
	.section	.bss.post.lto_priv.1,"aw",@nobits
	.align	4
	.type	post.lto_priv.1, @object
	.size	post.lto_priv.1, 4
post.lto_priv.1:
	.zero	4
	.section	.bss.audio_ret_quiet,"aw",@nobits
	.align	4
	.type	audio_ret_quiet, @object
	.size	audio_ret_quiet, 4
audio_ret_quiet:
	.zero	4
	.section	.bss.calib_g,"aw",@nobits
	.align	4
	.type	calib_g, @object
	.size	calib_g, 4
calib_g:
	.zero	4
	.section	.bss.audio_send_drop,"aw",@nobits
	.align	4
	.type	audio_send_drop, @object
	.size	audio_send_drop, 4
audio_send_drop:
	.zero	4
	.section	.bss.calib_f0,"aw",@nobits
	.align	4
	.type	calib_f0, @object
	.size	calib_f0, 4
calib_f0:
	.zero	4
	.section	.bss.ret_gain,"aw",@nobits
	.align	4
	.type	ret_gain, @object
	.size	ret_gain, 4
ret_gain:
	.zero	4
	.section	.bss.calib,"aw",@nobits
	.align	4
	.type	calib, @object
	.size	calib, 4
calib:
	.zero	4
	.section	.sram1hi.bss.c4,"aw"
	.align	4
	.type	sbuf, @object
	.size	sbuf, 512
sbuf:
	.zero	512
	.section	.bss.running.lto_priv.1,"aw",@nobits
	.align	4
	.type	running.lto_priv.1, @object
	.size	running.lto_priv.1, 4
running.lto_priv.1:
	.zero	4
	.section	.sram1hi.bss.c7,"aw"
	.align	4
	.type	audio_aux, @object
	.size	audio_aux, 256
audio_aux:
	.zero	256
	.section	.bss.frames_total,"aw",@nobits
	.align	4
	.type	frames_total, @object
	.size	frames_total, 4
frames_total:
	.zero	4
	.section	.sram.data.c6,"aw"
	.align	4
	.type	o_zrun, @object
	.size	o_zrun, 4
o_zrun:
	.zero	4
	.section	.sram.data.c16,"aw"
	.align	4
	.type	fill_buf, @object
	.size	fill_buf, 512
fill_buf:
	.zero	512
	.section	.rodata.gain.1,"a"
	.type	gain.1, @object
	.size	gain.1, 5
gain.1:
	.ascii	"\f\026\f\026 "
	.section	.data.in_mode,"aw"
	.type	in_mode, @object
	.size	in_mode, 2
in_mode:
	.ascii	"\377\377"
	.section	.bss.in_meter,"aw",@nobits
	.type	in_meter, @object
	.size	in_meter, 1
in_meter:
	.zero	1
	.section	.bss.m_pk,"aw",@nobits
	.align	4
	.type	m_pk, @object
	.size	m_pk, 8
m_pk:
	.zero	8
	.section	.bss.m_sum,"aw",@nobits
	.align	4
	.type	m_sum, @object
	.size	m_sum, 8
m_sum:
	.zero	8
	.section	.bss.m_n,"aw",@nobits
	.align	4
	.type	m_n, @object
	.size	m_n, 4
m_n:
	.zero	4
	.section	.bss.audio_probe_row,"aw",@nobits
	.align	2
	.type	audio_probe_row, @object
	.size	audio_probe_row, 192
audio_probe_row:
	.zero	192
	.section	.bss.audio_probe_n,"aw",@nobits
	.align	4
	.type	audio_probe_n, @object
	.size	audio_probe_n, 4
audio_probe_n:
	.zero	4
	.section	.sram.data.c27,"aw"
	.align	4
	.type	audio_input_irqs, @object
	.size	audio_input_irqs, 4
audio_input_irqs:
	.zero	4
	.section	.sram.data.c29,"aw"
	.align	4
	.type	ain_frm, @object
	.size	ain_frm, 4
ain_frm:
	.zero	4
	.section	.sram.data.c28,"aw"
	.align	4
	.type	ain_bits, @object
	.size	ain_bits, 4
ain_bits:
	.zero	4
	.section	.bss.a16.ain_ring,"aw",@nobits
	.align	16
	.type	ain_ring, @object
	.size	ain_ring, 8192
ain_ring:
	.zero	8192
	.section	.sram.data.c26,"aw"
	.align	4
	.type	ain_w, @object
	.size	ain_w, 4
ain_w:
	.zero	4
	.section	.bss.audio_send_bench,"aw",@nobits
	.type	audio_send_bench, @object
	.size	audio_send_bench, 1
audio_send_bench:
	.zero	1
	.section	.sram.data.c15,"aw"
	.align	4
	.type	audio_send_under, @object
	.size	audio_send_under, 4
audio_send_under:
	.zero	4
	.section	.sram.data.c8,"aw"
	.align	4
	.type	s_wr, @object
	.size	s_wr, 4
s_wr:
	.zero	4
	.section	.sram.data.c24,"aw"
	.align	4
	.type	audio_in_irqs, @object
	.size	audio_in_irqs, 4
audio_in_irqs:
	.zero	4
	.section	.sram1.bss.c2
	.align	16
	.type	in_blk, @object
	.size	in_blk, 4096
in_blk:
	.zero	4096
	.section	.sram.data.c20,"aw"
	.align	4
	.type	i_head, @object
	.size	i_head, 4
i_head:
	.zero	4
	.section	.sram.data.c13,"aw"
	.align	4
	.type	audio_send_storm, @object
	.size	audio_send_storm, 4
audio_send_storm:
	.zero	4
	.section	.sram.data.c12,"aw"
	.align	4
	.type	send_irqs_blk, @object
	.size	send_irqs_blk, 4
send_irqs_blk:
	.zero	4
	.section	.sram.data.c14,"aw"
	.align	4
	.type	audio_send_irqs, @object
	.size	audio_send_irqs, 4
audio_send_irqs:
	.zero	4
	.section	.sram.data.c21,"aw"
	.align	4
	.type	audio_irqs, @object
	.size	audio_irqs, 4
audio_irqs:
	.zero	4
	.section	.sram1.bss.c1
	.align	16
	.type	silence, @object
	.size	silence, 512
silence:
	.zero	512
	.section	.bss.b24,"aw",@nobits
	.align	4
	.type	b24, @object
	.size	b24, 4
b24:
	.zero	4
	.section	.sram.data.c22,"aw"
	.align	4
	.type	audio_underruns, @object
	.size	audio_underruns, 4
audio_underruns:
	.zero	4
	.section	.sram.data.c11,"aw"
	.align	4
	.type	audio_send_resync, @object
	.size	audio_send_resync, 4
audio_send_resync:
	.zero	4
	.section	.bss.send_park,"aw",@nobits
	.type	send_park, @object
	.size	send_park, 1
send_park:
	.zero	1
	.section	.sram1.bss.c0
	.align	16
	.type	out_blk, @object
	.size	out_blk, 4096
out_blk:
	.zero	4096
	.section	.sram.data.c9,"aw"
	.align	4
	.type	s_rd, @object
	.size	s_rd, 4
s_rd:
	.zero	4
	.section	.sram.data.c10,"aw"
	.align	4
	.type	fr_base, @object
	.size	fr_base, 4
fr_base:
	.zero	4
	.section	.sram.data.c18,"aw"
	.align	4
	.type	o_head, @object
	.size	o_head, 4
o_head:
	.zero	4
	.section	.sram.data.c23,"aw"
	.align	4
	.type	audio_dmaerr, @object
	.size	audio_dmaerr, 4
audio_dmaerr:
	.zero	4
	.section	.sram.data.c19,"aw"
	.align	4
	.type	o_tail, @object
	.size	o_tail, 4
o_tail:
	.zero	4
	.section	.sram1hi.bss.c3,"aw"
	.align	4
	.type	send_ring, @object
	.size	send_ring, 8192
send_ring:
	.zero	8192
	.section	.sram.data.c5,"aw"
	.align	4
	.type	s_zrun, @object
	.size	s_zrun, 4
s_zrun:
	.zero	4
	.section	.bss.s_zmux,"aw",@nobits
	.type	s_zmux, @object
	.size	s_zmux, 1
s_zmux:
	.zero	1
	.section	.bss.send_mux,"aw",@nobits
	.align	4
	.type	send_mux, @object
	.size	send_mux, 4
send_mux:
	.zero	4
	.section	.bss.s0.0,"aw",@nobits
	.align	4
	.type	s0.0, @object
	.size	s0.0, 512
s0.0:
	.zero	512
	.section	.rodata.str1.1
.LC567:
	.string	"OK"
.LC568:
	.string	"DISK_ERR"
.LC569:
	.string	"INT_ERR"
.LC570:
	.string	"NOT_READY"
.LC571:
	.string	"NO_FILE"
.LC572:
	.string	"NO_PATH"
.LC573:
	.string	"INVALID_NAME"
.LC574:
	.string	"DENIED"
.LC575:
	.string	"EXIST"
.LC576:
	.string	"INVALID_OBJECT"
.LC577:
	.string	"WRITE_PROTECTED"
.LC578:
	.string	"INVALID_DRIVE"
.LC579:
	.string	"NOT_ENABLED"
.LC580:
	.string	"NO_FILESYSTEM"
.LC581:
	.string	"MKFS_ABORTED"
.LC582:
	.string	"TIMEOUT"
.LC583:
	.string	"LOCKED"
.LC584:
	.string	"NOT_ENOUGH_CORE"
.LC585:
	.string	"TOO_MANY_OPEN"
.LC586:
	.string	"INVALID_PARAM"
	.section	.rodata.fr_names,"a"
	.align	4
	.type	fr_names, @object
	.size	fr_names, 80
fr_names:
	.long	.LC567
	.long	.LC568
	.long	.LC569
	.long	.LC570
	.long	.LC571
	.long	.LC572
	.long	.LC573
	.long	.LC574
	.long	.LC575
	.long	.LC576
	.long	.LC577
	.long	.LC578
	.long	.LC579
	.long	.LC580
	.long	.LC581
	.long	.LC582
	.long	.LC583
	.long	.LC584
	.long	.LC585
	.long	.LC586
	.section	.rodata.str1.1
.LC587:
	.string	"FAT12"
.LC588:
	.string	"FAT16"
.LC589:
	.string	"FAT32"
.LC590:
	.string	"exFAT"
	.section	.rodata.t.1,"a"
	.align	4
	.type	t.1, @object
	.size	t.1, 20
t.1:
	.long	.LC89
	.long	.LC587
	.long	.LC588
	.long	.LC589
	.long	.LC590
	.section	.bss.mounted,"aw",@nobits
	.align	4
	.type	mounted, @object
	.size	mounted, 4
mounted:
	.zero	4
	.section	.bss.fatfs,"aw",@nobits
	.align	4
	.type	fatfs, @object
	.size	fatfs, 564
fatfs:
	.zero	564
	.section	.bss.n_writes,"aw",@nobits
	.align	4
	.type	n_writes, @object
	.size	n_writes, 4
n_writes:
	.zero	4
	.section	.bss.wr_hi,"aw",@nobits
	.align	4
	.type	wr_hi, @object
	.size	wr_hi, 4
wr_hi:
	.zero	4
	.section	.bss.wr_lo,"aw",@nobits
	.align	4
	.type	wr_lo, @object
	.size	wr_lo, 4
wr_lo:
	.zero	4
	.section	.data.dstat,"aw"
	.type	dstat, @object
	.size	dstat, 1
dstat:
	.byte	1
	.section	.bss.on,"aw",@nobits
	.align	4
	.type	on, @object
	.size	on, 4
on:
	.zero	4
	.section	.data.wr_multi,"aw"
	.align	4
	.type	wr_multi, @object
	.size	wr_multi, 4
wr_multi:
	.long	1
	.section	.bss.wr_pre_logged,"aw",@nobits
	.align	4
	.type	wr_pre_logged, @object
	.size	wr_pre_logged, 4
wr_pre_logged:
	.zero	4
	.section	.data.wr_pre,"aw"
	.align	4
	.type	wr_pre, @object
	.size	wr_pre, 4
wr_pre:
	.long	1
	.section	.bss.sdh_ws,"aw",@nobits
	.align	4
	.type	sdh_ws, @object
	.size	sdh_ws, 40
sdh_ws:
	.zero	40
	.section	.bss.sdh_rs,"aw",@nobits
	.align	4
	.type	sdh_rs, @object
	.size	sdh_rs, 8
sdh_rs:
	.zero	8
	.section	.data.rx_fall,"aw"
	.align	4
	.type	rx_fall, @object
	.size	rx_fall, 4
rx_fall:
	.long	1
	.section	.data.rd_multi,"aw"
	.align	4
	.type	rd_multi, @object
	.size	rd_multi, 4
rd_multi:
	.long	1
	.section	.bss.n_reads,"aw",@nobits
	.align	4
	.type	n_reads, @object
	.size	n_reads, 4
n_reads:
	.zero	4
	.section	.bss.hs_on,"aw",@nobits
	.align	4
	.type	hs_on, @object
	.size	hs_on, 4
hs_on:
	.zero	4
	.section	.data.wrm_div,"aw"
	.type	wrm_div, @object
	.size	wrm_div, 1
wrm_div:
	.byte	1
	.section	.data.clk_div,"aw"
	.type	clk_div, @object
	.size	clk_div, 1
clk_div:
	.byte	1
	.section	.bss.sd,"aw",@nobits
	.align	4
	.type	sd, @object
	.size	sd, 28
sd:
	.zero	28
	.section	.bss.sdh,"aw",@nobits
	.align	4
	.type	sdh, @object
	.size	sdh, 60
sdh:
	.zero	60
	.section	.bss.mtx.lto_priv.1,"aw",@nobits
	.align	4
	.type	mtx.lto_priv.1, @object
	.size	mtx.lto_priv.1, 4
mtx.lto_priv.1:
	.zero	4
	.section	.bss.jog_posted,"aw",@nobits
	.align	4
	.type	jog_posted, @object
	.size	jog_posted, 4
jog_posted:
	.zero	4
	.globl	panel_jog_cnt
	.section	.bss.panel_jog_cnt,"aw",@nobits
	.align	4
	.type	panel_jog_cnt, @object
	.size	panel_jog_cnt, 4
panel_jog_cnt:
	.zero	4
	.section	.bss.led_fast,"aw",@nobits
	.align	2
	.type	led_fast, @object
	.size	led_fast, 2
led_fast:
	.zero	2
	.section	.bss.led_slow,"aw",@nobits
	.align	2
	.type	led_slow, @object
	.size	led_slow, 2
led_slow:
	.zero	2
	.section	.data.led_named,"aw"
	.align	4
	.type	led_named, @object
	.size	led_named, 4
led_named:
	.long	1
	.section	.bss.led_on,"aw",@nobits
	.align	2
	.type	led_on, @object
	.size	led_on, 2
led_on:
	.zero	2
	.section	.data.sent.1,"aw"
	.align	2
	.type	sent.1, @object
	.size	sent.1, 2
sent.1:
	.word	-1
	.section	.bss.led_mask,"aw",@nobits
	.align	2
	.type	led_mask, @object
	.size	led_mask, 2
led_mask:
	.zero	2
	.section	.rodata.keymap,"a"
	.type	keymap, @object
	.size	keymap, 32
keymap:
	.string	""
	.ascii	"\b\017\027"
	.ascii	"\001\t\020\030"
	.ascii	"\002\013\021\031"
	.ascii	"\003\n\022\032"
	.ascii	"\004\f\023\033"
	.ascii	"\005\r\024\034"
	.ascii	"\006\016\025\035"
	.ascii	"\007\"\026\036"
	.section	.bss.keys_stable,"aw",@nobits
	.align	4
	.type	keys_stable, @object
	.size	keys_stable, 4
keys_stable:
	.zero	4
	.section	.bss.keys_prev,"aw",@nobits
	.align	4
	.type	keys_prev, @object
	.size	keys_prev, 4
keys_prev:
	.zero	4
	.section	.bss.fader_last_t,"aw",@nobits
	.align	4
	.type	fader_last_t, @object
	.size	fader_last_t, 4
fader_last_t:
	.zero	4
	.section	.data.fader_last,"aw"
	.align	4
	.type	fader_last, @object
	.size	fader_last, 4
fader_last:
	.long	-1
	.section	.bss.fader_lg,"aw",@nobits
	.align	4
	.type	fader_lg, @object
	.size	fader_lg, 4
fader_lg:
	.zero	4
	.section	.bss.fader_lg_to,"aw",@nobits
	.type	fader_lg_to, @object
	.size	fader_lg_to, 32
fader_lg_to:
	.zero	32
	.section	.bss.fader_lg_from,"aw",@nobits
	.type	fader_lg_from, @object
	.size	fader_lg_from, 32
fader_lg_from:
	.zero	32
	.section	.bss.fader_log_on,"aw",@nobits
	.align	4
	.type	fader_log_on, @object
	.size	fader_log_on, 4
fader_log_on:
	.zero	4
	.section	.bss.fader_log_t,"aw",@nobits
	.align	4
	.type	fader_log_t, @object
	.size	fader_log_t, 116
fader_log_t:
	.zero	116
	.section	.bss.adc_rounds,"aw",@nobits
	.align	4
	.type	adc_rounds, @object
	.size	adc_rounds, 4
adc_rounds:
	.zero	4
	.section	.bss.fader_logged,"aw",@nobits
	.type	fader_logged, @object
	.size	fader_logged, 29
fader_logged:
	.zero	29
	.section	.bss.panel_fader_gen,"aw",@nobits
	.align	4
	.type	panel_fader_gen, @object
	.size	panel_fader_gen, 4
panel_fader_gen:
	.zero	4
	.section	.bss.fader7,"aw",@nobits
	.type	fader7, @object
	.size	fader7, 29
fader7:
	.zero	29
	.section	.bss.fader_f,"aw",@nobits
	.align	2
	.type	fader_f, @object
	.size	fader_f, 58
fader_f:
	.zero	58
	.section	.bss.fader_raw,"aw",@nobits
	.align	2
	.type	fader_raw, @object
	.size	fader_raw, 58
fader_raw:
	.zero	58
	.section	.rodata.adcmap,"a"
	.type	adcmap, @object
	.size	adcmap, 40
adcmap:
	.ascii	"\004\005\006\007\b\t\n\013"
	.ascii	"\f\r\016\017\020\021\022\023"
	.ascii	"\034\035\035\035\035\035\035\035"
	.ascii	"\024\025\026\027\030\031\032\033"
	.string	"\002\001"
	.ascii	"\035\035\035\035\035"
	.section	.bss.rep_t,"aw",@nobits
	.align	4
	.type	rep_t, @object
	.size	rep_t, 4
rep_t:
	.zero	4
	.section	.data.rep_code,"aw"
	.type	rep_code, @object
	.size	rep_code, 1
rep_code:
	.byte	34
	.section	.bss.scans,"aw",@nobits
	.align	4
	.type	scans, @object
	.size	scans, 4
scans:
	.zero	4
	.section	.bss.adc_late,"aw",@nobits
	.align	4
	.type	adc_late, @object
	.size	adc_late, 4
adc_late:
	.zero	4
	.section	.bss.row_t,"aw",@nobits
	.align	2
	.type	row_t, @object
	.size	row_t, 2
row_t:
	.zero	2
	.section	.bss.dwell.2,"aw",@nobits
	.align	4
	.type	dwell.2, @object
	.size	dwell.2, 4
dwell.2:
	.zero	4
	.section	.bss.t.3,"aw",@nobits
	.align	4
	.type	t.3, @object
	.size	t.3, 4
t.3:
	.zero	4
	.section	.bss.ev_new,"aw",@nobits
	.type	ev_new, @object
	.size	ev_new, 1
ev_new:
	.zero	1
	.section	.bss.evbuf,"aw",@nobits
	.align	2
	.type	evbuf, @object
	.size	evbuf, 128
evbuf:
	.zero	128
	.section	.bss.ev_r,"aw",@nobits
	.align	4
	.type	ev_r, @object
	.size	ev_r, 4
ev_r:
	.zero	4
	.section	.bss.ev_w,"aw",@nobits
	.align	4
	.type	ev_w, @object
	.size	ev_w, 4
ev_w:
	.zero	4
	.section	.rodata.font5x7,"a"
	.type	font5x7, @object
	.size	font5x7, 475
font5x7:
	.string	""
	.string	""
	.string	""
	.string	""
	.string	""
	.string	""
	.string	""
	.string	"_"
	.string	""
	.string	""
	.string	"\007"
	.string	"\007"
	.ascii	"\024\177\024\177\024"
	.ascii	"$*\177*\022"
	.ascii	"#\023\bdb"
	.ascii	"6IU\"P"
	.string	""
	.string	"\005\003"
	.string	""
	.string	""
	.string	"\034\"A"
	.string	""
	.string	"A\"\034"
	.ascii	"\024\b>\b\024"
	.ascii	"\b\b>\b\b"
	.string	""
	.string	"P0"
	.string	""
	.ascii	"\b\b\b\b\b"
	.string	""
	.string	"``"
	.string	""
	.ascii	" \020\b\004\002"
	.ascii	">QIE>"
	.string	""
	.string	"B\177@"
	.ascii	"BaQIF"
	.ascii	"!AEK1"
	.ascii	"\030\024\022\177\020"
	.ascii	"'EEE9"
	.ascii	"<JII0"
	.ascii	"\001q\t\005\003"
	.ascii	"6III6"
	.ascii	"\006II)\036"
	.string	""
	.string	"66"
	.string	""
	.string	""
	.string	"V6"
	.string	""
	.string	"\b\024\"A"
	.ascii	"\024\024\024\024\024"
	.string	""
	.ascii	"A\"\024\b"
	.ascii	"\002\001Q\t\006"
	.ascii	"2IyA>"
	.ascii	"~\021\021\021~"
	.ascii	"\177III6"
	.ascii	">AAA\""
	.ascii	"\177AA\"\034"
	.ascii	"\177IIIA"
	.ascii	"\177\t\t\t\001"
	.ascii	">AIIz"
	.ascii	"\177\b\b\b\177"
	.string	""
	.string	"A\177A"
	.ascii	" @A?\001"
	.ascii	"\177\b\024\"A"
	.ascii	"\177@@@@"
	.ascii	"\177\002\f\002\177"
	.ascii	"\177\004\b\020\177"
	.ascii	">AAA>"
	.ascii	"\177\t\t\t\006"
	.ascii	">AQ!^"
	.ascii	"\177\t\031)F"
	.ascii	"FIII1"
	.ascii	"\001\001\177\001\001"
	.ascii	"?@@@?"
	.ascii	"\037 @ \037"
	.ascii	"?@8@?"
	.ascii	"c\024\b\024c"
	.ascii	"\007\bp\b\007"
	.ascii	"aQIEC"
	.string	""
	.string	"\177AA"
	.ascii	"\002\004\b\020 "
	.string	""
	.string	"AA\177"
	.ascii	"\004\002\001\002\004"
	.ascii	"@@@@@"
	.string	""
	.string	"\001\002\004"
	.ascii	" TTTx"
	.ascii	"\177HDD8"
	.ascii	"8DDD "
	.ascii	"8DDH\177"
	.ascii	"8TTT\030"
	.ascii	"\b~\t\001\002"
	.ascii	"\fRRR>"
	.ascii	"\177\b\004\004x"
	.string	""
	.string	"D}@"
	.string	" @D="
	.string	"\177\020(D"
	.string	""
	.string	"A\177@"
	.ascii	"|\004\030\004x"
	.ascii	"|\b\004\004x"
	.ascii	"8DDD8"
	.ascii	"|\024\024\024\b"
	.ascii	"\b\024\024\030|"
	.ascii	"|\b\004\004\b"
	.ascii	"HTTT "
	.ascii	"\004?D@ "
	.ascii	"<@@ |"
	.ascii	"\034 @ \034"
	.ascii	"<@0@<"
	.ascii	"D(\020(D"
	.ascii	"\fPPP<"
	.ascii	"DdTLD"
	.string	""
	.string	"\b6A"
	.string	""
	.string	""
	.string	"\177"
	.string	""
	.string	""
	.string	"A6\b"
	.ascii	"\b\004\b\020\b"
	.section	.rodata.extra5x7,"a"
	.type	extra5x7, @object
	.size	extra5x7, 10
extra5x7:
	.ascii	"\004\002\177\002\004"
	.ascii	"\020 \177 \020"
	.section	.bss.a16,"aw",@nobits
	.align	16
	.type	lcd_fb, @object
	.size	lcd_fb, 1024
lcd_fb:
	.zero	1024
	.section	.bss.st_flushes,"aw",@nobits
	.align	4
	.type	st_flushes, @object
	.size	st_flushes, 4
st_flushes:
	.zero	4
	.section	.bss.a16
	.align	16
	.type	shadow, @object
	.size	shadow, 1024
shadow:
	.zero	1024
	.section	.bss.st_chunks,"aw",@nobits
	.align	4
	.type	st_chunks, @object
	.size	st_chunks, 4
st_chunks:
	.zero	4
	.section	.bss.eng_hold,"aw",@nobits
	.type	eng_hold, @object
	.size	eng_hold, 1
eng_hold:
	.zero	1
	.section	.bss.qspi_irqs,"aw",@nobits
	.align	4
	.type	qspi_irqs, @object
	.size	qspi_irqs, 4
qspi_irqs:
	.zero	4
	.section	.bss.led_word,"aw",@nobits
	.align	4
	.type	led_word, @object
	.size	led_word, 4
led_word:
	.zero	4
	.section	.rodata.setup,"a"
	.align	2
	.type	setup, @object
	.size	setup, 24
setup:
	.word	-23804
	.word	257
	.word	32000
	.word	-31996
	.word	257
	.word	32000
	.word	-32764
	.word	5376
	.word	24064
	.word	-24540
	.word	5376
	.word	-9472
	.section	.bss.rt_names,"aw",@nobits
	.align	4
	.type	rt_names, @object
	.size	rt_names, 64
rt_names:
	.zero	64
	.section	.bss.dma_copy_jobs,"aw",@nobits
	.align	4
	.type	dma_copy_jobs, @object
	.size	dma_copy_jobs, 4
dma_copy_jobs:
	.zero	4
	.section	.bss.dma_copy_cpu,"aw",@nobits
	.align	4
	.type	dma_copy_cpu, @object
	.size	dma_copy_cpu, 4
dma_copy_cpu:
	.zero	4
	.section	.bss.dmac_err,"aw",@nobits
	.align	4
	.type	dmac_err, @object
	.size	dmac_err, 4
dmac_err:
	.zero	4
	.section	.bss.running.lto_priv.0,"aw",@nobits
	.align	4
	.type	running.lto_priv.0, @object
	.size	running.lto_priv.0, 4
running.lto_priv.0:
	.zero	4
	.section	.bss.q,"aw",@nobits
	.align	4
	.type	q, @object
	.size	q, 320
q:
	.zero	320
	.section	.bss.klog_uart_off,"aw",@nobits
	.align	4
	.type	klog_uart_off, @object
	.size	klog_uart_off, 4
klog_uart_off:
	.zero	4
	.section	.bss.stamps,"aw",@nobits
	.align	4
	.type	stamps, @object
	.size	stamps, 800
stamps:
	.zero	800
	.section	.bss.lines,"aw",@nobits
	.type	lines, @object
	.size	lines, 8000
lines:
	.zero	8000
	.section	.bss.total,"aw",@nobits
	.align	4
	.type	total, @object
	.size	total, 4
total:
	.zero	4
	.section	.bss.last.0,"aw",@nobits
	.align	4
	.type	last.0, @object
	.size	last.0, 4
last.0:
	.zero	4
	.section	.rodata.CODEC_DOWN,"a"
	.type	CODEC_DOWN, @object
	.size	CODEC_DOWN, 22
CODEC_DOWN:
	.ascii	"D\177"
	.ascii	"E\177"
	.ascii	"Q0"
	.ascii	"X\021"
	.ascii	"I\374"
	.string	"R"
	.string	"Z"
	.string	"J"
	.ascii	"I\340"
	.string	"H"
	.string	"I"
	.section	.rodata.off.0,"a"
	.type	off.0, @object
	.size	off.0, 3
off.0:
	.string	"\201"
	.ascii	"\256"
	.section	.data.cur.lto_priv.0,"aw"
	.align	4
	.type	cur.lto_priv.0, @object
	.size	cur.lto_priv.0, 4
cur.lto_priv.0:
	.long	-1
	.section	.bss.mtx.lto_priv.0,"aw",@nobits
	.align	4
	.type	mtx.lto_priv.0, @object
	.size	mtx.lto_priv.0, 4
mtx.lto_priv.0:
	.zero	4
	.section	.bss.q_r.lto_priv.0,"aw",@nobits
	.align	4
	.type	q_r.lto_priv.0, @object
	.size	q_r.lto_priv.0, 4
q_r.lto_priv.0:
	.zero	4
	.section	.bss.q_w.lto_priv.0,"aw",@nobits
	.align	4
	.type	q_w.lto_priv.0, @object
	.size	q_w.lto_priv.0, 4
q_w.lto_priv.0:
	.zero	4
	.section	.bss.t_issued,"aw",@nobits
	.align	4
	.type	t_issued, @object
	.size	t_issued, 4
t_issued:
	.zero	4
	.section	.bss.t_done,"aw",@nobits
	.align	4
	.type	t_done, @object
	.size	t_done, 4
t_done:
	.zero	4
	.section	.bss.dmac_on,"aw",@nobits
	.align	4
	.type	dmac_on, @object
	.size	dmac_on, 4
dmac_on:
	.zero	4
	.section	.rodata.init_seq,"a"
	.type	init_seq, @object
	.size	init_seq, 11
init_seq:
	.string	"\242\241\300$\201(/\370"
	.ascii	"\257@"
	.section	.bss.eng_start,"aw",@nobits
	.align	4
	.type	eng_start, @object
	.size	eng_start, 4
eng_start:
	.zero	4
	.section	.bss.eng_busy,"aw",@nobits
	.type	eng_busy, @object
	.size	eng_busy, 1
eng_busy:
	.zero	1
	.section	.bss.async_on,"aw",@nobits
	.align	4
	.type	async_on, @object
	.size	async_on, 4
async_on:
	.zero	4
	.section	.bss.dirty,"aw",@nobits
	.align	4
	.type	dirty, @object
	.size	dirty, 4
dirty:
	.zero	4
	.section	.data.e_data,"aw"
	.align	4
	.type	e_data, @object
	.size	e_data, 4
e_data:
	.long	-1
	.section	.data.e_col,"aw"
	.align	4
	.type	e_col, @object
	.size	e_col, 4
e_col:
	.long	-1
	.section	.bss.shadow_ok,"aw",@nobits
	.align	4
	.type	shadow_ok, @object
	.size	shadow_ok, 4
shadow_ok:
	.zero	4
	.section	.bss.adc_state,"aw",@nobits
	.align	4
	.type	adc_state, @object
	.size	adc_state, 4
adc_state:
	.zero	4
	.section	.bss.row,"aw",@nobits
	.align	4
	.type	row, @object
	.size	row, 4
row:
	.zero	4
	.section	.bss.foot,"aw",@nobits
	.align	4
	.type	foot, @object
	.size	foot, 12
foot:
	.zero	12
	.section	.bss.pwr,"aw",@nobits
	.align	4
	.type	pwr, @object
	.size	pwr, 12
pwr:
	.zero	12
	.globl	panel_jog_st
	.section	.bss.panel_jog_st,"aw",@nobits
	.align	4
	.type	panel_jog_st, @object
	.size	panel_jog_st, 12
panel_jog_st:
	.zero	12
	.section	.bss.evs,"aw",@nobits
	.align	4
	.type	evs, @object
	.size	evs, 12
evs:
	.zero	12
	.globl	panel_on
	.section	.bss.panel_on,"aw",@nobits
	.type	panel_on, @object
	.size	panel_on, 1
panel_on:
	.zero	1
	.section	.bss.mtx.lto_priv.2,"aw",@nobits
	.align	4
	.type	mtx.lto_priv.2, @object
	.size	mtx.lto_priv.2, 4
mtx.lto_priv.2:
	.zero	4
	.section	.bss.gap,"aw",@nobits
	.align	4
	.type	gap, @object
	.size	gap, 4
gap:
	.zero	4
	.section	.bss.top,"aw",@nobits
	.align	4
	.type	top, @object
	.size	top, 4
top:
	.zero	4
	.section	.bss.app_tcb,"aw",@nobits
	.align	4
	.type	app_tcb, @object
	.size	app_tcb, 120
app_tcb:
	.zero	120
	.section	.bss.app_entry,"aw",@nobits
	.align	4
	.type	app_entry, @object
	.size	app_entry, 4
app_entry:
	.zero	4
	.section	.data.appname,"aw"
	.align	4
	.type	appname, @object
	.size	appname, 4
appname:
	.long	.LC72
	.section	.bss.rt_started,"aw",@nobits
	.type	rt_started, @object
	.size	rt_started, 1
rt_started:
	.zero	1
	.globl	rt_kstack
	.section	.bss.rt_kstack,"aw",@nobits
	.align	16
	.type	rt_kstack, @object
	.size	rt_kstack, 384
rt_kstack:
	.zero	384
	.section	.bss.stock,"aw",@nobits
	.align	4
	.type	stock, @object
	.size	stock, 52
stock:
	.zero	52
	.section	.bss.boot_by,"aw",@nobits
	.align	4
	.type	boot_by, @object
	.size	boot_by, 4
boot_by:
	.zero	4
	.ident	"GCC: (Debian 14.2.0-19) 14.2.0"
	.section	.note.GNU-stack,"",@progbits
