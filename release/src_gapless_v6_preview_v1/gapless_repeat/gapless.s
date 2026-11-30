| gapless_repeat - seamless repeat for the DP-008EX (see patch.toml, FWKIT.md)
|
| Stock behaviour: the UI repeat tick (ui_repeat_tick) does STOP -> LOCATE IN
| -> wait interval -> PLAY whenever the position reaches OUT  => audible gap.
| The MTR disk server has a native loop (tp_repeat_set: pre-caches IN and
| wraps the read pointer without stopping; server mode 0x100 while armed)
| that the stock UI never uses.  With Repeat Int == 0 this patch uses it:
|
|  * PLAY (all callers, via the transport table) arms the loop first when
|    repeat is active and playback would start at IN / outside the loop
|    -> the very first pass is already seamless.
|  * server fix (v4): the loop cache and the streaming ring are the same RAM
|    (slot 9).  srv_repeat_set does not reset the read-ahead trigger, so if
|    the loop is armed near the start of playback the server keeps reading
|    audio past OUT into the ring and overwrites the cached IN -> garbage at
|    the first return (v2/v3 failure).  For loops that fit in the ring we
|    disable read-ahead (trigger = max): the whole loop plays from the cache.
|    Armed at OUT (v1) the stale trigger happened to be past OUT already.
|  * long loops (v5): in this configuration (tracks < 24) the firmware uses
|    slot 9 both as stream ring and as loop cache, so for loops longer than
|    the ring the cached IN is gone at the return.  The >=24 configuration
|    uses separate slots (2 / 5), which is what the native loop was designed
|    for.  Slot 11 of the buffer table is unused: make it the loop cache.
|    v5 put it at 0x5c0000-0x67ffff (unreferenced RAM) -> HANG on hardware.
|    Slot table addresses are 16-bit WORD addresses relative to 0x440000
|    (byte = 0x440000 + 2*(word-0x440000), FUN_00006404):
|      v5  words 0x5c0000.. = bytes 0x740000-0x8bffff, past the 8 MB SDRAM -> hang
|      v5b words 0x560000.. = bytes 0x680000-0x73ffff (record buffer) -> no hang,
|          but the first ~1.1 s of every pass was silent (playback DMA does not
|          see data there)
|      v5c split slot 9 (the playback ring, bytes 0x440000-0x67ffff): ring =
|          words 0x440000-0x4fffff (2.23 s), loop cache (slot 11) = words
|          0x500000-0x55ffff (1.11 s).  Same memory playback already uses.
|          On-device log (diag7): the cache holds the right IN audio (128/128
|          samples equal to the ring), but the first ~0.6 s of every pass was
|          silent: the DSP descriptor used the slot start 0x500000 as a BYTE
|          address while the disk wrote it at 0x440000+2*(0x500000-0x440000)
|          = 0x5c0000.
|  * v6 DSP fix: FUN_00031298 builds the DSP transfer descriptor from the raw
|    slot start; the firmware's own record path (FUN_000310fc) converts
|    word -> DSP units as  main_start + (slot_start - main_start) * b35.
|    Apply the same conversion (identity for the main ring, so normal
|    playback is unchanged).
|  * if PLAY was pressed mid-loop, the loop is armed at the first OUT
|    (one short gap, then seamless)  [hook B, v1 behaviour].
|  * while armed the stock end-of-loop logic is bypassed; the loop is
|    cleared when the transport stops, repeat is switched off or the
|    interval becomes non-zero (locate/rec are refused while armed).

| ------------------------------------------------------------------ part 1
| Repeat Int minimum 1.0 s -> 0.0 s
        .section .at.0x87bb,"a"
        .byte   0               | ui_set_interval: cmpi.l #0,d0
        .section .at.0x882f,"a"
        .byte   0               | jog handler: moveq #0,d2
        .section .at.0x8845,"a"
        .byte   0               | jog handler: moveq #0,d0

| ------------------------------------------------------------------ hooks
| Hook A: start of the repeat block in ui_repeat_tick (a2 = 0x2079dc)
        .section .at.0x6fcc,"ax"
        lea     (0x1828,%a2),%a4
        bsr.w   gl_tick                 | Z=1 -> skip the stock repeat block
        beq.w   ui_repeat_tick_skip

| Hook B: where the tick called STOP at the loop end (a3 = tp_table)
        .section .at.0x707a,"ax"
        bsr.w   gl_arm
        nop

| Repeat-ON handler calls PLAY before it sets ui_repeat_active
        .section .at.0x894a,"ax"
        jsr     play_wrap_force
        nop

| Every other PLAY goes through the transport table
        .section .at.0x100944,"a"
        .long   play_wrap

| ------------------------------------------------------------------ code
| bsr.w needs +-32 KB from the hooks: keep these two in the cave at 0x56d4.
        .section .at.0x56d4,"ax"

| gl_tick: Z=1 -> skip stock block, Z=0 -> run it (like tst.l (0x1840,a2))
gl_tick:
        move.l  srv_status,%d0
        andi.l  #0x7f00,%d0
        cmpi.l  #0x100,%d0              | native loop armed?
        bne.s   .Lnotarmed
        tst.l   tp_cmd_phase            | transport command pending: wait
        bne.s   .Lskip
        move.l  tp_cmd,%d0
        beq.s   .Ldisarm                | 0 = stopped by the user
        subq.l  #1,%d0
        bne.s   .Lskip                  | not 'play': leave it alone
        tst.l   (0x1840,%a2)            | ui_repeat_active
        beq.s   .Ldisarm
        movea.l song_ptr,%a0
        tst.w   (0x10,%a0)              | Repeat Int still 0?
        beq.s   .Lskip
.Ldisarm:
        jsr     tp_repeat_clear
.Lskip:
        moveq   #0,%d0
        rts
.Lnotarmed:
        tst.l   (0x1840,%a2)
        rts

| gl_arm: at the loop end with Repeat Int 0 -> arm instead of STOP
gl_arm:
        movea.l song_ptr,%a0
        tst.w   (0x10,%a0)
        bne.s   .Lstop
        move.l  (%a4),%d0               | ui_tp_state
        andi.l  #0x7f00,%d0
        bne.s   .Lstop                  | punch or other special mode
        tst.l   tp_cmd_phase
        bne.s   .Lbail                  | command pending: try next tick
        pea     1                       | keep looping
        move.l  (0x149c,%a0),-(%sp)
        move.l  (0x1498,%a0),-(%sp)
        jsr     tp_repeat_set
        lea     (12,%sp),%sp
        tst.l   %d0
        bne.s   .Lstop                  | too short / busy: stock behaviour
.Lbail:
        move.l  #ui_repeat_tick_skip,(%sp)   | return past stop/locate/play
        rts
.Lstop:
        movea.l (0x18,%a3),%a0
        jmp     (%a0)                   | stock STOP, returns into the tick

| play_wrap: replaces tp_play in the transport table.
| play_wrap_force: same, without requiring ui_repeat_active (repeat-on key).
        .text
        .globl  play_wrap, play_wrap_force
play_wrap:
        tst.l   ui_repeat_active
        beq.w   .Lplay
play_wrap_force:
        move.l  tp_state,%d0
        andi.l  #0xffff,%d0             | stopped, no special mode
        bne.w   .Lplay
        movea.l song_ptr,%a0
        tst.w   (0x10,%a0)              | Repeat Int == 0 ?
        bne.w   .Lplay
        | start position: pending locate target, else current position
        tst.b   tp_locate_busy
        beq.s   .Lcur
        move.l  tp_locate_target,%d0
        tst.b   tp_locate_next_flag
        beq.s   .Lhavepos
        move.l  tp_locate_next,%d0
        bra.s   .Lhavepos
.Lcur:
        jsr     tp_position
.Lhavepos:
        movea.l song_ptr,%a0
        move.l  (0x1498,%a0),%d1        | d1 = min(IN, OUT)
        cmp.l   (0x149c,%a0),%d1
        bls.s   1f
        move.l  (0x149c,%a0),%d1
1:      cmp.l   %d1,%d0
        bls.s   .Larm                   | start <= IN: arm now
        move.l  (0x1498,%a0),%d1        | d1 = max(IN, OUT)
        cmp.l   (0x149c,%a0),%d1
        bcc.s   2f
        move.l  (0x149c,%a0),%d1
2:      cmp.l   %d1,%d0
        bcs.w   .Lplay                  | inside the loop: keep position
.Larm:
        pea     1
        move.l  (0x149c,%a0),-(%sp)
        move.l  (0x1498,%a0),-(%sp)
        jsr     tp_repeat_set           | also positions at IN
        lea     (12,%sp),%sp
        tst.l   %d0
        bne.w   .Lplay
        moveq   #1,%d0
        move.b  %d0,tp_resume_play      | state machine plays once armed
        moveq   #0,%d0
        rts
.Lplay:
        jmp     tp_play

| ------------------------------------------------------------------ server fix
| Epilogue of srv_repeat_set (server task): movem.l (-12,a6),d2-d3/a2
        .section .at.0x324ae,"ax"
        jsr     srv_arm_fix

        .text
srv_arm_fix:
        tst.b   srv_loop_long           | loop longer than the ring?
        bne.s   1f                      | yes: firmware re-reads IN each pass
        moveq   #-1,%d0
        move.l  %d0,srv_read_trigger    | no read-ahead: play from the cache
1:      movem.l (-12,%a6),%d2-%d3/%a2   | the instruction we replaced
        rts

| ------------------------------------------------------------------ v5: own loop cache
| slot 9 (playback ring): words 0x440000-0x55ffff -> 0x440000-0x4fffff
        .section .at.0x100ae8,"a"
        .long   8, 0x440000, 0x4fffff, 0xc0000
| slot 11 (loop cache): words 0x500000-0x55ffff, registered at server start
        .section .at.0x100b08,"a"
        .long   8, 0x500000, 0x55ffff, 0x60000
| FUN_0003176c, tracks < 24: loop cache slot (-> 0x2ebd10) 9 -> 11
        .section .at.0x31788,"ax"
        moveq   #11,%d2

| ------------------------------------------------------------------ v6: DSP address fix
| FUN_00031298 @0x313ba (a0 = &slot.start, d0 = unit):
|   move.l (8,a0),d5 / move.l (a0),d4 / divul d0,d5   -> jsr dsp_slot_fix ; nop ; nop
        .section .at.0x313ba,"ax"
        jsr     dsp_slot_fix
        nop
        nop

        .text
| out: d5 = size / unit (frames), d4 = slot start in DSP units
|      = main_start + (slot_start - main_start) * b35   (as FUN_000310fc)
| keeps d1 and a1 (used later by the caller); d0 is free after this point
dsp_slot_fix:
        move.l  (8,%a0),%d5
        .short  0x4c40, 0x5005          | the original divide: d5 = d5 / d0
        move.l  (%a0),%d4               | slot start (disk: word address)
        lea     (-8,%sp),%sp
        movem.l %d1/%a1,(%sp)
        move.l  0x100b28,%d1            | main slot index
        lsl.l   #4,%d1
        lea     0x100a5c,%a1            | slot table .start column
        move.l  (0,%a1,%d1.l),%d1       | main slot start
        sub.l   %d1,%d4
        moveq   #0,%d0
        move.b  0x100b35,%d0            | b35 (DSP units per word)
        muls.l  %d0,%d4
        add.l   %d1,%d4
        movem.l (%sp),%d1/%a1
        lea     (8,%sp),%sp
        rts
