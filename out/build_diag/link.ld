SECTIONS
{
  .o0 0x87bb : { KEEP(gapless_repeat__gapless.o(.at.0x87bb)) }
  .o1 0x882f : { KEEP(gapless_repeat__gapless.o(.at.0x882f)) }
  .o2 0x8845 : { KEEP(gapless_repeat__gapless.o(.at.0x8845)) }
  .o3 0x6fcc : { KEEP(gapless_repeat__gapless.o(.at.0x6fcc)) }
  .o4 0x707a : { KEEP(gapless_repeat__gapless.o(.at.0x707a)) }
  .o5 0x894a : { KEEP(gapless_repeat__gapless.o(.at.0x894a)) }
  .o6 0x100944 : { KEEP(gapless_repeat__gapless.o(.at.0x100944)) }
  .o7 0x56d4 : { KEEP(gapless_repeat__gapless.o(.at.0x56d4)) }
  .o8 0x324ae : { KEEP(gapless_repeat__gapless.o(.at.0x324ae)) }
  .o9 0x100ae8 : { KEEP(gapless_repeat__gapless.o(.at.0x100ae8)) }
  .o10 0x100b08 : { KEEP(gapless_repeat__gapless.o(.at.0x100b08)) }
  .o11 0x31788 : { KEEP(gapless_repeat__gapless.o(.at.0x31788)) }
  .o12 0x32484 : { KEEP(diag_loop__diag.o(.at.0x32484)) }
  .o13 0x30f3a : { KEEP(diag_loop__diag.o(.at.0x30f3a)) }
  .o14 0x710c : { KEEP(diag_loop__diag.o(.at.0x710c)) }
  .o15 0x10066c : { KEEP(diag_loop__diag.o(.at.0x10066c)) }
  .o16 0x4f2bc : { KEEP(diag_loop__diag.o(.bss.evs)) }
  .o17 0x4f63c : { KEEP(diag_loop__diag.o(.text.do_dump)) }
  .o18 0x50864 : { KEEP(diag_loop__diag.o(.text.compare_in)) }
  .o19 0x954b0 : { KEEP(diag_loop__diag.o(.text.diag_status)) }
  .o20 0xdc34 : { KEEP(diag_loop__diag.o(.bss.snaps)) }
  .o21 0x23e10 : { KEEP(diag_loop__diag.o(.text.ringsum)) }
  .o22 0x299a8 : { KEEP(diag_loop__diag.o(.text.log_ev)) }
  .o23 0x2a784 : { KEEP(gapless_repeat__gapless.o(.text)) }
  .o24 0x5764 : { KEEP(diag_loop__diag.o(.text.take_snap)) }
  .o25 0xbdc8 : { KEEP(diag_loop__diag.o(.text.open_log)) }
  .o26 0xe518 : { KEEP(diag_loop__diag.o(.text.cur_flags)) }
  .o27 0x57ee : { KEEP(diag_loop__diag.o(.text.diag_disk8)) }
  .o28 0x78b8 : { KEEP(diag_loop__diag.o(.text.diag_pre_cb)) }
  .o29 0x78d6 : { KEEP(diag_loop__diag.o(.text.diag_reloc_cb)) }
  .o30 0x8c04 : { KEEP(diag_loop__diag.o(.rodata.open_log.str1.1)) }
  .o31 0x95612 : { KEEP(diag_loop__diag.o(.bss.saved_drive)) }
  .o32 0x9561a : { KEEP(diag_loop__diag.o(.bss.seen_rel)) }
  .o33 0x5810 : { KEEP(diag_loop__diag.o(.bss.seen_pre)) }
  .o34 0x78ec : { KEEP(diag_loop__diag.o(.bss.nsnap)) }
  .o35 0x78f0 : { KEEP(diag_loop__diag.o(.bss.armed)) }
  .o36 0x78f4 : { KEEP(diag_loop__diag.o(.bss.last_pos)) }
  .o37 0x8c16 : { KEEP(diag_loop__diag.o(.bss.n_rel)) }
  .o38 0x8c1a : { KEEP(diag_loop__diag.o(.bss.last_pre)) }
  .o39 0x8c1e : { KEEP(diag_loop__diag.o(.bss.n_pre)) }
  .o40 0x8c22 : { KEEP(diag_loop__diag.o(.bss.n_tick)) }
  .o41 0x8c26 : { KEEP(diag_loop__diag.o(.bss.nev)) }
  .o42 0x9561e : { KEEP(diag_loop__diag.o(.bss.last_flags)) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) *(.debug*) gapless_repeat__gapless.o(.data) gapless_repeat__gapless.o(.bss) diag_loop__diag.o(.text) diag_loop__diag.o(.data) diag_loop__diag.o(.bss) }
}
FUN_0000f76c = 0xf76c;
FUN_00015780 = 0x15780;
FUN_0001a190 = 0x1a190;
FUN_0001a660 = 0x1a660;
FUN_0001aea8 = 0x1aea8;
FUN_0001b0a0 = 0x1b0a0;
FUN_0001b0ec = 0x1b0ec;
FUN_0001b13c = 0x1b13c;
FUN_0001b1ec = 0x1b1ec;
FUN_0002f170 = 0x2f170;
FUN_00030b30 = 0x30b30;
FUN_00030bc0 = 0x30bc0;
app_entry = 0xa720;
app_exit = 0x9566c;
dbg_printf = 0xbbc0;
song_ptr = 0x2fb110;
srv_loop_long = 0x2ebce4;
srv_loop_start = 0x2ebce8;
srv_position = 0x2ebc8c;
srv_read_next = 0x2ebc90;
srv_read_trigger = 0x2ebc88;
srv_repeat_clear = 0x323e8;
srv_repeat_end = 0x2ebd18;
srv_repeat_loop = 0x2ebd4a;
srv_repeat_set = 0x32428;
srv_repeat_start = 0x2ebcd8;
srv_status = 0x2ebc84;
tp_cmd = 0x2eb898;
tp_cmd_phase = 0x2eb8ac;
tp_locate = 0x2e45c;
tp_locate_busy = 0x2eb89c;
tp_locate_next = 0x2eb8a8;
tp_locate_next_flag = 0x2eb8a4;
tp_locate_ptr = 0x10093c;
tp_locate_target = 0x2eb8a0;
tp_locating_ptr = 0x1009e8;
tp_play = 0x2e768;
tp_play_ptr = 0x100944;
tp_play_punch = 0x2e7ec;
tp_play_punch_ptr = 0x100948;
tp_position = 0x2de54;
tp_position_ptr = 0x1009bc;
tp_repeat_clear = 0x2e384;
tp_repeat_clear_ptr = 0x100964;
tp_repeat_cont = 0x2e368;
tp_repeat_cont_ptr = 0x100968;
tp_repeat_set = 0x2e3c8;
tp_repeat_set_ptr = 0x100960;
tp_resume_play = 0x2eb8d2;
tp_state = 0x2eb894;
tp_state_machine = 0x2ea38;
tp_status = 0x2f170;
tp_status_ptr = 0x1009b8;
tp_stop = 0x2e8d0;
tp_stop_ptr = 0x100940;
tp_table = 0x100928;
ui_play_key = 0x8d5c;
ui_repeat_active = 0x20921c;
ui_repeat_on = 0x887c;
ui_repeat_tick = 0x6fbc;
ui_repeat_tick_skip = 0x7100;
ui_repeat_timer = 0x100004;
ui_set_interval = 0x879c;
ui_tp_state = 0x209204;
