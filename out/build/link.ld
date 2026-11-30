SECTIONS
{
  .o0 0xa0fc : { KEEP(audio_state__state.o(.at.0xa0fc)) }
  .o1 0xfa40 : { KEEP(audio_state__state.o(.at.0xfa40)) }
  .o2 0x95810 : { KEEP(audio_state__state.o(.text.add)) }
  .o3 0x95870 : { KEEP(audio_state__state.o(.text.state_tick)) }
  .o4 0x958d6 : { KEEP(audio_state__state.o(.rodata.state_dump.str1.1)) }
  .o5 0x95c8a : { KEEP(audio_state__state.o(.text.state_dump)) }
  .o6 0x9617e : { KEEP(audio_state__state.o(.bss.n)) }
  .o7 0x96182 : { KEEP(audio_state__state.o(.bss.rep)) }
  .o8 0x96d82 : { KEEP(audio_state__state.o(.bss.dumps)) }
  .o9 0x96d86 : { KEEP(audio_state__state.o(.bss.ticks)) }
  .o10 0x96d8c : { KEEP(audio_state__marker.o(.ext.last)) }
  .o11 0x56d4 : { KEEP(audio_state__state.o(.cave.state.boot)) }
  .o12 0x571e : { KEEP(audio_state__state.o(.cave.state.msg)) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) *(.debug*) audio_state__state.o(.text) audio_state__state.o(.data) audio_state__state.o(.bss) audio_state__marker.o(.text) audio_state__marker.o(.data) audio_state__marker.o(.bss) }
}
FUN_00006fbc = 0x6fbc;
FUN_0000f76c = 0xf76c;
FUN_0001a190 = 0x1a190;
FUN_0001a660 = 0x1a660;
FUN_0001aea8 = 0x1aea8;
FUN_0001b0a0 = 0x1b0a0;
FUN_0001b0ec = 0x1b0ec;
FUN_0001b13c = 0x1b13c;
FUN_0001b1ec = 0x1b1ec;
FUN_00091ffa = 0x91ffa;
app_entry = 0xa720;
app_exit = 0x9566c;
dbg_printf = 0xbbc0;
disk_addr_of = 0x6404;
disk_slot_registry = 0x205490;
disk_task_send = 0xf76c;
dsp_units_per_word = 0x100b35;
dsp_xfer_desc = 0x2ebd54;
loop_cache_slot = 0x2ebd10;
main_ring_slot = 0x100b28;
slot_table = 0x100a58;
song_ptr = 0x2fb110;
srv_build_rec_xfer = 0x310fc;
srv_build_xfer = 0x31298;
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
ui_fatal_error = 0x7d6b0;
ui_play_key = 0x8d5c;
ui_popup = 0x7d570;
ui_repeat_active = 0x20921c;
ui_repeat_on = 0x887c;
ui_repeat_tick = 0x6fbc;
ui_repeat_tick_skip = 0x7100;
ui_repeat_timer = 0x100004;
ui_set_interval = 0x879c;
ui_tp_state = 0x209204;
vfs_chdir = 0x1aea8;
vfs_chdrive = 0x1a660;
vfs_close = 0x1b0ec;
vfs_create = 0x1b1ec;
vfs_getdrive = 0x1a190;
vfs_mkdir = 0x1af1c;
vfs_open = 0x1b13c;
vfs_read = 0x1b054;
vfs_sync = 0x1b29c;
vfs_write = 0x1b0a0;
