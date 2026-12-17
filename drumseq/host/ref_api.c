/* SPDX-License-Identifier: GPL-3.0-only
 * drumseq host check: the harness's access to SLOOP's state (included at the end of SLOOP's compilation unit,
 * out/ref_sloop.c: every static of core/ is in reach).  The drum track is selected; tracks 1..3 are empty. */
#include "ref_ops.h"

uint32_t ref_fs(void) { return FS; }
uint32_t ref_ctl(void) { return CTL; }
uint32_t ref_nparam(void) { return P_COUNT; }
int ref_lockable(uint32_t id) { return id < P_COUNT && p_lockable(id); }
int32_t ref_clamp(uint32_t id, int32_t v)
{
    const param_desc_t *d = lock_desc(TDRUM, id);
    return clamp(v, d->min, d->max);
}
int32_t ref_param(uint32_t id) { return TDRUM->p[id % P_COUNT]; }
uint32_t ref_key_of_lane(uint32_t lane) { return key_of_lane(lane); }

void ref_init(void)
{
    uint32_t i;
    _Static_assert(NSTEP == R_NSTEP && NLOCK == R_NLOCK && P_COUNT <= R_NPARAM, "ref_ops.h: SLOOP's sizes");
    sl_init();
    for (i = 0; i < NTRK; i++)
        steps_clear(&trk[i]);                    /* (an empty project: the free take can run) */
    song.sel = TRK_DRUM;
    song.g[G_MIDI] = 1;                          /* MIDI OUT = SEQ: what the sequencer plays goes out (watched) */
    song.g[G_DRCH] = 10;
    song.g[G_CLKOUT] = 0;
    song.g[G_SYNC] = 0;
    song.g[G_CLOCK] = 0;
    song.g[G_ROLL] = 1;
    song.g[G_BPM] = 120;
    song.g[G_SWING] = 0;
    TDRUM->p[P_SLEN] = 16;
    TDRUM->p[P_SDIV] = 2;
    TDRUM->p[P_SSWING] = 0;
    dyn_bit[0] = B_GHOST;                        /* (OCT- / OCT+: the pads have none on the DP-008EX) */
    dyn_bit[1] = B_HARD;
}

void ref_op(int op, int32_t a, int32_t b, int32_t c)
{
    track_t *t = TDRUM;
    uint32_t s = (uint32_t)a % NSTEP;
    switch (op) {
    case OP_PLAY: transport_req = 1; break;
    case OP_PLAY_EXT: transport_req = 3; break;
    case OP_STOP: transport_req = 2; break;
    case OP_STEP_SET: dstep_set(&TSQ(t)->dstep[s], (uint32_t)b & 15u, (uint32_t)c & 3u, ((uint32_t)c >> 2) & 3u); break;
    case OP_STEP_CLR: dstep_clr(&TSQ(t)->dstep[s], (uint32_t)b & 15u); break;
    case OP_STEP_TOGGLE: sl_dstep_toggle((int)s, b); break;
    case OP_MICRO: TSQ(t)->micro[s] = (int8_t)clamp(c, MICRO_MIN, MICRO_MAX); break;
    case OP_FILL: step_fill_set(t, s, (uint32_t)c); break;
    case OP_LOCK_SET: lock_set(t, s, (uint32_t)b, c); break;
    case OP_LOCK_DEL: lock_del(t, s, b < 0 ? P_COUNT : (uint32_t)b); break;
    case OP_PARAM: t->p[(uint32_t)b % P_COUNT] = (int16_t)ref_clamp((uint32_t)b % P_COUNT, c); break;
    case OP_LEN: t->p[P_SLEN] = (int16_t)c; break;
    case OP_DIV: t->p[P_SDIV] = (int16_t)c; break;
    case OP_SWING: t->p[P_SSWING] = (int16_t)c; break;
    case OP_GSWING: song.g[G_SWING] = (int16_t)c; break;
    case OP_BPM: song.g[G_BPM] = (int16_t)c; break;
    case OP_ROLL_RATE: song.g[G_ROLL] = (int16_t)c; break;
    case OP_CLICK: song.g[G_CLOCK] = (int16_t)c; break;
    case OP_QUANT_OFF: rec_quant_off = (uint8_t)c; break;
    case OP_REC_TEMPO: rec_tempo = (uint8_t)c; break;
    case OP_REC_COUNT: rec_count = (uint8_t)c; break;
    case OP_REC: song.rec = (uint8_t)(c ? 1u << TRK_DRUM : 0u); break;
    case OP_ARM: rec_wait = (uint8_t)c; break;
    case OP_FILL_HELD: fill_held = (uint8_t)c; break;
    case OP_FILL_ARM: fill_arm = 1; break;
    case OP_MUTE: drum_mute ^= (uint16_t)(1u << ((uint32_t)b & 15u)); break;
    case OP_UNDO: sl_undo(); break;
    case OP_CLEAR: sl_clear(TRK_DRUM); break;
    default: break;
    }
}

void ref_block(uint32_t notes, uint32_t buttons)
{
    fm1_in.notes = notes;
    fm1_in.buttons = buttons;
    events_block(CTL);
}

void ref_snap(snap_t *s)
{
    const trk_sq_t *q = TSQ(TDRUM);
    uint32_t i;
    memset(s, 0, sizeof *s);
    s->playing = song.playing;
    s->rec = (uint8_t)((song.rec >> TRK_DRUM) & 1u);
    s->rec_wait = rec_wait;
    s->ci_on = ci_on;
    s->take_on = ft_on;
    s->take_bars = ft_bars;
    ft_bars = 0;                                 /* (as the UI: sl_take_bars) */
    s->rec_go = rec_go;
    rec_go = 0;
    s->er_flash = er_flash;
    er_flash = 0;
    s->len = (uint8_t)TDRUM->p[P_SLEN];
    s->div = (uint8_t)TDRUM->p[P_SDIV];
    s->swing = (uint8_t)TDRUM->p[P_SSWING];
    s->gswing = (uint8_t)song.g[G_SWING];
    s->bpm = song.g[G_BPM];
    s->seq_idx = TDRUM->seq_idx;
    s->pass = TDRUM->pass;
    s->beat = clk_beat;
    s->pos = clk_pos;
    memcpy(s->step, q->dstep, sizeof s->step);
    memcpy(s->micro, q->micro, sizeof s->micro);
    memcpy(s->fill, q->fill, sizeof s->fill);
    for (i = 0; i < NLOCK; i++) {
        s->lock[4 * i] = q->lock[i].step;
        s->lock[4 * i + 1] = q->lock[i].param;
        s->lock[4 * i + 2] = (uint8_t)((uint16_t)q->lock[i].val & 0xFFu);
        s->lock[4 * i + 3] = (uint8_t)((uint16_t)q->lock[i].val >> 8);
    }
    for (i = 0; i < P_COUNT; i++)
        s->p[i] = ref_lockable(i) ? TDRUM->p[i] : 0;
}

/* drums.c's tables, for the helpers' check */
uint32_t ref_lvl_vel(uint32_t lvl, uint32_t vel) { return lvl_vel(lvl, vel); }
uint32_t ref_vel_lvl(uint32_t vel) { return vel_lvl(vel); }
uint32_t ref_lane_note(uint32_t lane) { return LANE_NOTE[lane % DRUM_LANES]; }
uint32_t ref_lane_of_note(uint32_t note) { return lane_of_note(note); }

/* SYNC: a MIDI clock drives the sequencer (mclk_on); this block it moved `units` (mclk_adv: the master's position
 * minus ours, no pulse interval to spread it) */
void ref_ext(int on, uint32_t units)
{
    song.g[G_SYNC] = (int16_t)(on ? 1 : 0);
    if (!on)
        return;
    mclk.alive = 1;
    mclk.last_ms = fm1_ms;
    mclk.have = 1;
    mclk.iv_ms = 0;
    mclk.done = 0;
    mclk.pos = units;
}
/* what the block moved by it (mclk_adv's catch-up cap: twice the tempo, the tempo a free take just set) */
uint32_t ref_ext_done(void) { return mclk.done; }
