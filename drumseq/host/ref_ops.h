/* SPDX-License-Identifier: GPL-3.0-only
 * drumseq host check: what the harness (dseqtest.c) and SLOOP's side (ref_api.c, inside SLOOP's compilation unit)
 * share: the edits done to both between blocks, and the state compared after each block. */
#ifndef REF_OPS_H
#define REF_OPS_H
#include <stdint.h>

enum {
    OP_PLAY, OP_PLAY_EXT, OP_STOP,
    OP_STEP_SET,                 /* a step, lane, lvl | rat << 2 */
    OP_STEP_CLR, OP_STEP_TOGGLE, /* a step, lane */
    OP_MICRO,                    /* a step, c nudge */
    OP_FILL,                     /* a step, c condition */
    OP_LOCK_SET,                 /* a step, b param, c value */
    OP_LOCK_DEL,                 /* a step, b param (-1: all of the step) */
    OP_PARAM,                    /* b param, c value: a knob turned (the host's parameter) */
    OP_LEN, OP_DIV, OP_SWING, OP_GSWING, OP_BPM, OP_ROLL_RATE, OP_CLICK,   /* c */
    OP_QUANT_OFF, OP_REC_TEMPO, OP_REC_COUNT, OP_REC, OP_ARM, OP_FILL_HELD, /* c 0 / 1 */
    OP_FILL_ARM, OP_MUTE,        /* (OP_MUTE: a lane toggled) */
    OP_UNDO, OP_CLEAR,
    OP_N
};

/* the keys and buttons of a block (SLOOP: fm1_in.notes, fm1_in.buttons) */
#define B_REC (1u << 0)          /* port/model.c SB_REC: closes a free take */
#define B_PLAY (1u << 1)         /* SB_PLAY: drops it */
#define B_ERASE (1u << 3)        /* SB_ERASE: the keys erase */
#define B_ROLL (1u << 4)         /* SB_ROLL: the keys roll */
#define B_GHOST (1u << 8)        /* (dyn_bit[0], set by ref_init: OCT-) */
#define B_HARD (1u << 9)         /* (dyn_bit[1]: OCT+) */

#define R_NSTEP 64
#define R_NLOCK 24
#define R_NPARAM 128
typedef struct {
    uint8_t playing, rec, rec_wait, ci_on, take_on, take_bars, rec_go, er_flash;
    uint8_t len, div, swing, gswing;
    int16_t bpm;
    uint16_t seq_idx;
    uint32_t pass, beat, pos;
    uint8_t step[R_NSTEP * 10];
    int8_t micro[R_NSTEP];
    uint8_t fill[R_NSTEP / 4];
    uint8_t lock[R_NLOCK * 4];   /* step, param, value (low, high) */
    int16_t p[R_NPARAM];         /* the drum track's lockable parameters (0 for the others) */
} snap_t;

/* SLOOP's side (ref_api.c) */
void ref_init(void);
uint32_t ref_fs(void);
uint32_t ref_ctl(void);
uint32_t ref_nparam(void);
int ref_lockable(uint32_t id);
int32_t ref_clamp(uint32_t id, int32_t v);
int32_t ref_param(uint32_t id);
void ref_op(int op, int32_t a, int32_t b, int32_t c);
void ref_block(uint32_t notes, uint32_t buttons);
void ref_ext(int on, uint32_t units);
uint32_t ref_ext_done(void);
void ref_snap(snap_t *s);
uint32_t ref_key_of_lane(uint32_t lane);
uint32_t ref_lvl_vel(uint32_t lvl, uint32_t vel);
uint32_t ref_vel_lvl(uint32_t vel);
uint32_t ref_lane_note(uint32_t lane);
uint32_t ref_lane_of_note(uint32_t note);
/* what it played, the harness keeps (dseqtest.c) */
void cap_ref_note(uint32_t note, uint32_t vel);
void cap_ref_midi(uint32_t ev);
void cap_ref_click(uint32_t accent);
#endif
