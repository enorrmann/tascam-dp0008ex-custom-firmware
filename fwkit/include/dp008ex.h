/* dp008ex.h - known firmware API of the DP-008EX v1.01 b22 (fwkit).
 * Addresses come from targets/dp008ex_b22/symbols.txt (resolved at link
 * time); keep both in sync when you identify new functions.
 */
#ifndef DP008EX_H
#define DP008EX_H
#include "fw.h"

/* debug log over the UART (printf-like) */
extern void dbg_printf(const char *fmt, ...);

/* ---- transport (call these, not the server directly) ---- */
extern u32  tp_play(void);
extern u32  tp_play_punch(u32 mode, u32 flag);
extern u32  tp_stop(void);
extern u32  tp_locate(u32 pos);                  /* 2 = refused/busy */
extern u32  tp_position(void);                   /* samples */
extern u32  tp_repeat_set(u32 a, u32 b, u32 keep_looping); /* 0 ok, -1 too short, 2 busy */
extern u32  tp_repeat_clear(void);
extern void tp_repeat_cont(u32 flag);

extern volatile u32 tp_state;        /* low byte: 1 play 2 rec; &0x7f00 mode */
extern volatile u32 tp_cmd;          /* last command (1 play, 4 rep set ...) */
extern volatile u8  tp_locate_busy;
extern volatile u32 tp_locate_target;
extern volatile u32 tp_cmd_phase;    /* 0 = idle */
extern volatile u8  tp_resume_play;

#define TP_PLAYING()   ((tp_state & 0xff) == 1)
#define TP_RECORDING() ((tp_state & 0xff) == 2)
#define TP_MODE()      (tp_state & 0x7f00)
#define TP_MODE_REPEAT 0x100
#define TP_MODE_PUNCH  0x500

/* transport API function-pointer table (section 0x100000) */
extern u32 (*tp_play_ptr)(void);
extern u32 (*tp_stop_ptr)(void);

/* ---- MTR disk server state ---- */
extern volatile u32 srv_status;
extern volatile u32 srv_position;

/* ---- UI / song ---- */
extern volatile u32 ui_repeat_active;
extern volatile u32 ui_tp_state;
extern volatile s16 ui_repeat_timer;
extern u32 song_ptr;                 /* address of the current song struct */
#define SONG_REPEAT_INTERVAL() MEM16(song_ptr + 0x10)     /* tenths of s */
#define SONG_IN()              MEM32(song_ptr + 0x1498)
#define SONG_OUT()             MEM32(song_ptr + 0x149c)

#endif
