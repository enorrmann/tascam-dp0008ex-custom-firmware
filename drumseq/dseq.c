/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments (SLOOP / Felucca, core/seq.c, core/drums.c)
 * Copyright (C) 2026 the DP-008EX port: this module, taken out of SLOOP
 *
 * drumseq (dseq.h): SLOOP's drum track, its sequencer only.  Each function says the one of SLOOP's core/seq.c
 * (or drums.c) it is; the code is that code with the drum track's branches kept, the song's and the track's
 * globals (song.g[G_BPM], trk[TRK_DRUM].p[P_SLEN], clk_beat, ...) read from dseq_t / dseq_pat_t / dseq_clock_t,
 * and trk_note_on / seq_out_* / click_on turned into dseq_io_t's calls.  host/ runs both on the same input.
 */
#include <string.h>
#include "dseq.h"

#define NSTEP DSEQ_NSTEP
#define NLOCK DSEQ_NLOCK
#define NROLL DSEQ_NROLL
#define SEQ_NONE DSEQ_NONE
#define LOCK_FREE DSEQ_LOCK_FREE
#define REC_LAT 512u             /* (seq.c) key to ear, in samples: the debounce and the output buffer */

static const uint8_t DIV_DEN[6] = {1, 2, 4, 8, 3, 6};    /* (core.h) divisions 0..5: beats = 1 / DEN */
#define NDIV_SHORT 6u
#define NDIV_STEP 9u
static const uint8_t DIV_BEATS[3] = {2, 4, 8};
static const uint8_t ROLL_DEN[5] = {2, 4, 8, 12, 16};    /* (seq.c) note repeat: hits a beat */

static int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ------------------------------------------------------------- io --- */
static void hit_out(dseq_t *d, uint32_t lane, uint32_t lvl, uint32_t kind)
{
    if (d->io.hit)
        d->io.hit(d->io.ctx, lane, dseq_lvl_vel(lvl, 100u), lvl, kind);
}
static void off_out(dseq_t *d, int32_t lane)             /* (seq.c seq_out_track_off / seq_out_off) */
{
    if (d->io.off)
        d->io.off(d->io.ctx, lane);
}
static void click_out(dseq_t *d, uint32_t accent)
{
    if (d->io.click)
        d->io.click(d->io.ctx, accent);
}

/* ----------------------------------------------------------- steps --- */
/* (drums.c dstep_*) a lane's bit, level, ratchet */
static int st_has(const dseq_step_t *s, uint32_t l) { return (s->on[(l >> 3) & 1u] >> (l & 7u)) & 1u; }
static uint32_t st_lvl(const dseq_step_t *s, uint32_t l) { return (s->lvl[(l >> 2) & 3u] >> ((l & 3u) * 2u)) & 3u; }
static uint32_t st_rat(const dseq_step_t *s, uint32_t l) { return (s->rat[(l >> 2) & 3u] >> ((l & 3u) * 2u)) & 3u; }
static uint32_t st_mask(const dseq_step_t *s) { return (uint32_t)s->on[0] | (uint32_t)s->on[1] << 8; }
static void st_set(dseq_step_t *s, uint32_t l, uint32_t lvl, uint32_t rat)
{
    uint32_t sh = (l & 3u) * 2u, b = (l >> 2) & 3u;
    s->on[(l >> 3) & 1u] |= (uint8_t)(1u << (l & 7u));
    s->lvl[b] = (uint8_t)((s->lvl[b] & ~(3u << sh)) | (lvl & 3u) << sh);
    s->rat[b] = (uint8_t)((s->rat[b] & ~(3u << sh)) | (rat & 3u) << sh);
}
static void st_clr(dseq_step_t *s, uint32_t l)
{
    uint32_t sh = (l & 3u) * 2u, b = (l >> 2) & 3u;
    s->on[(l >> 3) & 1u] &= (uint8_t)~(1u << (l & 7u));
    s->lvl[b] &= (uint8_t)~(3u << sh);
    s->rat[b] &= (uint8_t)~(3u << sh);
}

/* ------------------------------------------------------------ grid --- */
/* (core.h div_units) a step's length in clock units */
static uint32_t div_units(const dseq_t *d, uint32_t div)
{
    uint32_t bu = d->clk->beat_u;
    return div < NDIV_SHORT ? bu / DIV_DEN[div] : bu * DIV_BEATS[(div - NDIV_SHORT) % 3u];
}
/* (seq.c swing_units) units an odd step starts late */
static uint32_t swing_units(int32_t pct, uint32_t u) { return (uint32_t)clampi(pct, 0, 100) * u / 200u; }
/* (seq.c grid_swing) a position on a grid of steps u units long, odd steps sw late: the step, units into it, its length */
static uint32_t grid_swing(uint32_t abs, uint32_t frac, uint32_t u, uint32_t sw, uint32_t *into, uint32_t *len)
{
    if (abs & 1u) {
        if (frac < sw) {
            abs--;
            frac += u;
            *len = u + sw;
        } else {
            frac -= sw;
            *len = u - sw;
        }
    } else {
        *len = u + sw;
    }
    *into = frac;
    return abs;
}
/* (seq.c grid_den) the clock on a grid of den steps a beat */
static uint32_t grid_den(const dseq_t *d, uint32_t den, uint32_t sw, uint32_t *into, uint32_t *len)
{
    uint32_t u = d->clk->beat_u / den;
    return grid_swing(d->clk->beat * den + d->clk->pos / u, d->clk->pos % u, u, sw, into, len);
}
/* (seq.c grid_at) the clock on the grid of a division */
static uint32_t grid_at(const dseq_t *d, uint32_t div, uint32_t sw, uint32_t *into, uint32_t *len)
{
    uint32_t m;
    if (div < NDIV_SHORT)
        return grid_den(d, DIV_DEN[div], sw, into, len);
    m = DIV_BEATS[(div - NDIV_SHORT) % 3u];
    return grid_swing(d->clk->beat / m, (d->clk->beat % m) * d->clk->beat_u + d->clk->pos, d->clk->beat_u * m, sw, into, len);
}
static uint32_t swings(uint32_t div) { return div < 4u; }            /* (seq.c) not the triplets, not whole beats */
static uint32_t trk_div(const dseq_t *d) { return (uint32_t)d->pat->div % NDIV_STEP; }
static uint32_t trk_grid(const dseq_t *d, uint32_t *into, uint32_t *len)
{
    uint32_t div = trk_div(d);
    return grid_at(d, div, swings(div) ? swing_units((int32_t)d->pat->swing + (int32_t)d->clk->swing, div_units(d, div)) : 0u,
                   into, len);
}
static uint32_t trk_len(const dseq_t *d) { return d->pat->len > 0 ? (uint32_t)d->pat->len : 1u; }

/* ------------------------------------------------------------ undo --- */
/* (seq.c undo_mark) what the pattern was before this session's first change */
static void undo_mark(dseq_t *d, uint32_t sess)
{
    dseq_undo_t *u = d->undo;
    if (d->io.undo_mark) {
        d->io.undo_mark(d->io.ctx, sess);
        return;
    }
    if (!u || (u->valid && !u->undone && u->sess == sess))
        return;
    memcpy(u->step, d->pat->step, sizeof u->step);
    memcpy(u->micro, d->pat->micro, sizeof u->micro);
    u->len = d->pat->len;
    u->sess = sess;
    u->valid = 1;
    u->undone = 0;
}
#define UNDO_REC(d) (((d)->pass << 2) | 1u)       /* a recording pass */

/* ------------------------------------------------------- recording --- */
/* (seq.c rec_target) the step a hit played now goes into (as heard: rec_lat earlier): the one playing, or the next
 * one past the middle of it; *later: it has not played yet.  rec_m: how far off the grid, as a nudge */
static uint32_t rec_target(dseq_t *d, uint32_t *later)
{
    uint32_t into, slen, abs = trk_grid(d, &into, &slen), half = slen / 2u, lat = d->rec_lat * (uint32_t)d->clk->bpm;
    int32_t off = (int32_t)into - (int32_t)lat, m;
    if (into > half + (lat < half ? lat : half)) {
        abs++;
        off -= (int32_t)slen;
    }
    if (off < -(int32_t)slen)
        off = -(int32_t)slen;
    m = slen ? (off * 64 + (off >= 0 ? (int32_t)(slen / 2u) : -(int32_t)(slen / 2u))) / (int32_t)slen : 0;
    d->rec_m = (int8_t)(m < DSEQ_MICRO_MIN ? DSEQ_MICRO_MIN : m > DSEQ_MICRO_MAX ? DSEQ_MICRO_MAX : m);
    *later = abs != d->seq_abs;
    return abs;
}
/* (seq.c rec_micro_set) QUANT OFF: the time off the grid becomes the step's nudge, when the step held nothing */
static void rec_micro_set(dseq_t *d, uint32_t idx, int was_empty)
{
    if (d->quant_off && was_empty && idx < NSTEP)
        d->pat->micro[idx] = d->rec_m;
}
/* (seq.c rec_hit) live recording: lane, level, ratchet */
static void rec_hit(dseq_t *d, uint32_t lane, uint32_t lvl, uint32_t rat)
{
    uint32_t later, abs = rec_target(d, &later), idx = abs % trk_len(d);
    int was_empty = !(d->pat->step[idx % NSTEP].on[0] | d->pat->step[idx % NSTEP].on[1]);
    undo_mark(d, UNDO_REC(d));
    st_set(&d->pat->step[idx % NSTEP], lane, lvl, rat);
    if (!d->roll_rec)
        rec_micro_set(d, idx, was_empty);
    d->active = 1;
    if (later) {
        if (d->rskip_abs != abs)
            d->rskip_lanes = 0;
        d->rskip_abs = abs;
        d->rskip_lanes |= (uint16_t)(1u << lane);
    }
}

/* ------------------------------------------------ parameter locks --- */
static int lockable(const dseq_t *d, uint32_t id) { return d->io.lockable ? d->io.lockable(d->io.ctx, id) : 1; }
static int32_t pget(const dseq_t *d, uint32_t id) { return d->io.param_get ? d->io.param_get(d->io.ctx, id) : 0; }
static int32_t pclamp(const dseq_t *d, uint32_t id, int32_t v) { return d->io.clamp ? d->io.clamp(d->io.ctx, id, v) : v; }
static void lock_write(dseq_t *d, uint32_t id, int32_t v)       /* (seq.c lock_write) */
{
    if (d->io.param_set)
        d->io.param_set(d->io.ctx, id, pclamp(d, id, v));
}
void dseq_locks_restore(dseq_t *d)                              /* (seq.c locks_restore) */
{
    uint32_t i;
    for (i = 0; i < d->lk_n && i < NLOCK; i++)
        if (pget(d, d->lk_param[i]) == d->lk_set[i])
            lock_write(d, d->lk_param[i], d->lk_base[i]);
    d->lk_n = 0;
}
static void locks_clear(dseq_t *d)                              /* (seq.c locks_clear) */
{
    uint32_t i;
    dseq_locks_restore(d);
    memset(d->pat->micro, 0, sizeof d->pat->micro);
    for (i = 0; i < NLOCK; i++) {
        d->pat->lock[i].step = LOCK_FREE;
        d->pat->lock[i].param = 0;
        d->pat->lock[i].val = 0;
    }
}
/* (seq.c lock_step) the sequencer enters step idx: its locks take hold, the last step's it does not share let go */
static void lock_step(dseq_t *d, uint32_t idx)
{
    dseq_pat_t *P = d->pat;
    uint32_t i, k, n = 0;
    for (i = 0; i < d->lk_n && i < NLOCK; i++) {
        uint32_t p = d->lk_param[i], has = 0;
        for (k = 0; k < NLOCK; k++)
            if (P->lock[k].step == idx && P->lock[k].param == p)
                has = 1;
        if (has) {
            d->lk_param[n] = (uint8_t)p;
            d->lk_base[n] = d->lk_base[i];
            d->lk_set[n] = d->lk_set[i];
            n++;
        } else if (pget(d, p) == d->lk_set[i]) {
            lock_write(d, p, d->lk_base[i]);
        }
    }
    d->lk_n = (uint8_t)n;
    for (k = 0; k < NLOCK; k++) {
        const dseq_lock_t *l = &P->lock[k];
        uint32_t p = l->param;
        if (l->step != idx || !lockable(d, p))
            continue;
        for (i = 0; i < d->lk_n && d->lk_param[i] != p; i++)
            ;
        if (i == d->lk_n) {
            if (i >= NLOCK)
                continue;
            d->lk_param[i] = (uint8_t)p;
            d->lk_base[i] = (int16_t)pget(d, p);
            d->lk_n++;
        } else if (pget(d, p) != d->lk_set[i]) {
            d->lk_base[i] = (int16_t)pget(d, p);       /* turned meanwhile: the new base */
        }
        lock_write(d, p, l->val);
        d->lk_set[i] = (int16_t)pget(d, p);
    }
}
int dseq_lock_find(const dseq_t *d, uint32_t step, uint32_t param)
{
    uint32_t k;
    for (k = 0; k < NLOCK; k++)
        if (d->pat->lock[k].step == step && d->pat->lock[k].param == param)
            return (int)k;
    return -1;
}
static int lock_find(const dseq_t *d, uint32_t step, uint32_t param)   /* (seq.c lock_find, make) */
{
    uint32_t k;
    int fr = -1;
    for (k = 0; k < NLOCK; k++) {
        if (d->pat->lock[k].step == step && d->pat->lock[k].param == param)
            return (int)k;
        if (fr < 0 && d->pat->lock[k].step == LOCK_FREE)
            fr = (int)k;
    }
    return fr;
}
int dseq_lock_set(dseq_t *d, uint32_t step, uint32_t param, int32_t v)   /* (seq.c lock_set) */
{
    int k;
    if (step >= NSTEP || param > 255u || !lockable(d, param) || (k = lock_find(d, step, param)) < 0)
        return 0;
    d->pat->lock[k].step = (uint8_t)step;
    d->pat->lock[k].param = (uint8_t)param;
    d->pat->lock[k].val = (int16_t)pclamp(d, param, v);
    return 1;
}
void dseq_lock_del(dseq_t *d, uint32_t step, uint32_t param)   /* (seq.c lock_del) */
{
    uint32_t k;
    for (k = 0; k < NLOCK; k++)
        if (d->pat->lock[k].step == step && (param == DSEQ_NONE || d->pat->lock[k].param == param))
            d->pat->lock[k].step = LOCK_FREE;
}
int dseq_step_locked(const dseq_t *d, uint32_t step)            /* (seq.c step_locked) */
{
    uint32_t k;
    if (step < NSTEP && d->pat->micro[step])
        return 1;
    for (k = 0; k < NLOCK; k++)
        if (d->pat->lock[k].step == step)
            return 1;
    return 0;
}

/* ------------------------------------------------------------ fills --- */
uint32_t dseq_fill(const dseq_t *d, uint32_t idx)              /* (seq.c step_fill) */
{
    idx %= NSTEP;
    return (uint32_t)(d->pat->fill[idx / 4u] >> (2u * (idx % 4u))) & 3u;
}
void dseq_fill_set(dseq_t *d, uint32_t idx, uint32_t v)        /* (seq.c step_fill_set) */
{
    uint32_t sh;
    idx %= NSTEP;
    sh = 2u * (idx % 4u);
    d->pat->fill[idx / 4u] = (uint8_t)((d->pat->fill[idx / 4u] & ~(3u << sh)) | (v & 3u) << sh);
}
static uint32_t step_plays(const dseq_t *d, uint32_t idx)      /* (seq.c step_plays) */
{
    uint32_t c = dseq_fill(d, idx);
    return c == DSEQ_FC_FILL ? d->fill_now : c == DSEQ_FC_NOFILL ? !d->fill_now : 1u;
}

/* (seq.c steps_clear) an empty pattern: no lane, no lock, no nudge, no condition */
static void steps_clear(dseq_t *d)
{
    memset(d->pat->step, 0, sizeof d->pat->step);
    locks_clear(d);
    memset(d->pat->fill, 0, sizeof d->pat->fill);
}
int dseq_empty(const dseq_t *d)                                 /* (seq.c track_empty) */
{
    uint32_t k;
    for (k = 0; k < NSTEP; k++)
        if (st_mask(&d->pat->step[k]))
            return 0;
    return 1;
}
static int project_empty(dseq_t *d) { return d->io.project_empty ? d->io.project_empty(d->io.ctx) : dseq_empty(d); }

/* ------------------------------------------------------- free take --- */
/* (seq.c ft_*) An empty project, armed: the first hit starts a free take.  Play freely, no tempo, no grid; REC on
 * the next downbeat closes the loop: its length sets the tempo (1, 2 or 4 bars, the nearest the tempo set; within
 * 3 % of it the tempo stays), the hits go to the nearest 1/16, and the loop plays.  Time in blocks (d->blk samples) */
static uint32_t take_blocks(const dseq_t *d) { return 24u * d->clk->fs / (d->blk ? d->blk : 32u); }   /* 24 s */
static uint32_t ft_bpm10(const dseq_t *d, uint32_t T, uint32_t n)
{
    uint32_t den = T * (d->blk ? d->blk : 32u);
    return den ? (n * 2400u * d->clk->fs + den / 2u) / den : 0u;
}
static uint32_t ft_fit(const dseq_t *d, uint32_t T, uint32_t *bpm)
{
    static const uint8_t BARS[3] = {1, 2, 4};
    uint32_t i, best = 0, cur = (uint32_t)d->clk->bpm * 10u, err = 0xFFFFFFFFu;
    for (i = 0; i < 3u; i++) {
        uint32_t b = ft_bpm10(d, T, BARS[i]), e;
        if (b < 400u || b > 2400u)
            continue;
        e = b > cur ? b * 1000u / cur : cur * 1000u / b;
        if (e < err) {
            err = e;
            best = BARS[i];
            *bpm = (b + 5u) / 10u;
            if (e <= 1030u)
                *bpm = cur / 10u;
        }
    }
    return best;
}
static void take_start(dseq_t *d)
{
    d->take_on = 1;
    d->take_t = 0;
    d->take->n = 0;
    d->rec_wait = 0;
}
static void take_note_on(dseq_t *d, uint32_t lane, uint32_t lvl)
{
    dseq_take_t *k = d->take;
    if (k->n < DSEQ_TAKE_MAX && d->take_t < take_blocks(d)) {
        k->ev[k->n].t = (uint16_t)d->take_t;
        k->ev[k->n].lane = (uint8_t)lane;
        k->ev[k->n].lvl = (uint8_t)lvl;
        k->n++;
    }
}
static void seq_reset(dseq_t *d, uint32_t pos);
static void take_close(dseq_t *d)
{
    dseq_take_t *k = d->take;
    uint32_t T = d->take_t, bars, bpm = 0, len, i;
    d->take_on = 0;
    bars = k->n && T >= d->clk->fs / (d->blk ? d->blk : 32u) / 2u ? ft_fit(d, T, &bpm) : 0u;
    if (!bars) {
        d->take_bars = 0xFF;                         /* nothing played, or no tempo fits */
        return;
    }
    len = 16u * bars;
    undo_mark(d, dseq_undo_session(d));
    steps_clear(d);
    d->pat->len = (uint8_t)(len < NSTEP ? len : NSTEP);
    d->pat->div = DSEQ_DIV_16;
    len = trk_len(d);
    for (i = 0; i < k->n; i++) {                     /* the hits, to the nearest step */
        uint32_t idx = (k->ev[i].t * len * 2u + T) / (2u * T) % len;
        int was_empty = !(d->pat->step[idx].on[0] | d->pat->step[idx].on[1]);
        st_set(&d->pat->step[idx], k->ev[i].lane & 15u, k->ev[i].lvl & 3u, 0);
        if (d->quant_off && was_empty) {             /* QUANT OFF: its time off the grid, as the nudge */
            uint32_t u = (k->ev[i].t * len * 128u + T) / (2u * T);
            int32_t m = (int32_t)u - (int32_t)((k->ev[i].t * len * 2u + T) / (2u * T)) * 64;
            d->pat->micro[idx] = (int8_t)(m < DSEQ_MICRO_MIN ? DSEQ_MICRO_MIN : m > DSEQ_MICRO_MAX ? DSEQ_MICRO_MAX : m);
        }
    }
    d->active = 1;
    d->clk->bpm = (int16_t)bpm;
    d->take_bars = (uint8_t)bars;
    seq_reset(d, 0);                                 /* this is the downbeat: the loop plays */
}

/* ----------------------------------------------------------- erase --- */
static void erase_step(dseq_t *d, uint32_t idx)                 /* (seq.c erase_step) */
{
    dseq_step_t *s = &d->pat->step[idx % NSTEP];
    uint32_t l, m = st_mask(s) & d->er_lanes;
    for (l = 0; m; l++, m >>= 1)
        if (m & 1u) {
            st_clr(s, l);
            d->er_flash = 1;
        }
}
static void erase_now(dseq_t *d)                                /* (seq.c erase_now) a key just went down */
{
    uint32_t i, len = trk_len(d);
    undo_mark(d, d->er_sess);
    if (d->playing && d->seq_abs != SEQ_NONE) {
        erase_step(d, d->seq_idx % len);
    } else {
        for (i = 0; i < len; i++)
            erase_step(d, i);
    }
}
void dseq_erase_on(dseq_t *d, uint32_t lane)                   /* (seq.c key_down, LY_ERASE) */
{
    if (!d->er_lanes)
        d->er_sess = (d->undo_sess += 4u) | 2u;      /* a new erase: one undo */
    d->er_lanes |= (uint16_t)(1u << (lane & 15u));
    erase_now(d);
}
void dseq_erase_off(dseq_t *d, uint32_t lane) { d->er_lanes &= (uint16_t)~(1u << (lane & 15u)); }

/* ------------------------------------------------------- the input --- */
static void rec_begin(dseq_t *d)                                /* (seq.c rec_begin) */
{
    d->rec = 1;
    d->rec_wait = 0;
    d->rec_go = 1;
}
/* (seq.c arm_start) armed and stopped, a hit: an empty project starts a free take, else it is the downbeat */
static void arm_start(dseq_t *d)
{
    if (!d->rec_wait || d->playing || d->ci_on)
        return;
    if (project_empty(d) && !d->rec_tempo && d->take) {
        take_start(d);
    } else if (d->rec_count) {
        return;                                      /* COUNT: PLAY counts in; a hit only sounds */
    } else {
        seq_reset(d, 0);
        if (d->playing)
            rec_begin(d);
    }
}
/* (seq.c drum_input) a hit from a key, MIDI or a roll: rat its ratchet when recorded (rolls); rec: it may be recorded */
static void hit_in(dseq_t *d, uint32_t lane, uint32_t lvl, uint32_t rat, int rec, uint32_t kind)
{
    lane &= 15u;
    d->last_lane = (uint8_t)lane;
    arm_start(d);
    if (d->take_on && d->take)
        take_note_on(d, lane, lvl);
    if (rec && d->rec && d->playing)
        rec_hit(d, lane, lvl, rat);
    hit_out(d, lane, lvl, kind);
}
void dseq_hit(dseq_t *d, uint32_t lane, uint32_t lvl) { hit_in(d, lane, lvl & 3u, 0, 1, DSEQ_K_LIVE); }

/* ------------------------------------------------------------ rolls --- */
/* (seq.c roll_*) a key plays at roll_rate on the transport's grid (stopped: from the press) until it is up.
 * Recorded, a roll faster than the steps becomes ratchets (1/32 on 1/16 steps: x2, 32T: x3, 1/64: x4) */
static uint32_t roll_den(const dseq_t *d) { return ROLL_DEN[(uint32_t)clampi(d->roll_rate, 0, 4)]; }
static uint32_t roll_lanes(const dseq_t *d)
{
    uint32_t r, m = 0;
    for (r = 0; r < NROLL; r++)
        if (d->roll[r].on)
            m |= 1u << (d->roll[r].lane & 15u);
    return m;
}
static void roll_hit(dseq_t *d, uint32_t r)
{
    uint32_t u = d->clk->beat_u / roll_den(d), su = div_units(d, d->pat->div);
    uint32_t hits = su / u, rat = hits > 4u ? 3u : hits > 1u ? hits - 1u : 0u;
    uint32_t armed = d->rec && d->playing, later, abs = 0, rec = 0;
    if (armed) {                                     /* one recorded hit a step: the ratchet does the rest */
        abs = rec_target(d, &later);
        rec = abs != d->roll[r].rec_abs;
        d->roll[r].rec_abs = abs;
    }
    d->roll_rec = 1;
    hit_in(d, d->roll[r].lane, d->roll[r].lvl, rat, rec || !armed, DSEQ_K_ROLL);
    d->roll_rec = 0;
}
void dseq_roll_on(dseq_t *d, uint32_t key, uint32_t lane, uint32_t lvl)
{
    uint32_t r, den = roll_den(d), into, slen, abs;
    for (r = 0; r < NROLL && d->roll[r].on; r++)
        ;
    if (r == NROLL)
        return;
    d->roll[r].on = 1;
    d->roll[r].key = key;
    d->roll[r].lane = (uint8_t)(lane & 15u);
    d->roll[r].lvl = (uint8_t)(lvl & 3u);
    d->roll[r].rec_abs = SEQ_NONE;
    if (d->playing) {
        abs = grid_den(d, den, 0, &into, &slen);
        d->roll[r].last = abs;
        if (into * 4u >= slen * 3u)
            return;                                  /* the grid is just ahead: it starts there */
    } else {
        d->roll[r].last = 0;
    }
    roll_hit(d, r);
}
static void roll_end(dseq_t *d, uint32_t r)
{
    if (d->roll[r].on)
        off_out(d, (int32_t)(d->roll[r].lane & 15u));
    d->roll[r].on = 0;
}
void dseq_roll_off(dseq_t *d, uint32_t key)
{
    uint32_t r;
    for (r = 0; r < NROLL; r++)
        if (d->roll[r].on && d->roll[r].key == key)
            roll_end(d, r);
}
void dseq_rolls_off(dseq_t *d)
{
    uint32_t r;
    for (r = 0; r < NROLL; r++)
        if (d->roll[r].on)
            roll_end(d, r);
}
static void roll_block(dseq_t *d, uint32_t adv)
{
    uint32_t r, den = roll_den(d), u = d->clk->beat_u / den, into, slen;
    for (r = 0; r < NROLL; r++) {
        if (!d->roll[r].on)
            continue;
        if (d->playing) {
            uint32_t abs = grid_den(d, den, 0, &into, &slen);
            if (abs != d->roll[r].last) {
                d->roll[r].last = abs;
                roll_hit(d, r);
            }
        } else {
            d->roll[r].last += adv;
            if (d->roll[r].last >= u) {
                d->roll[r].last = d->roll[r].last - u < u ? d->roll[r].last - u : 0;
                roll_hit(d, r);
            }
        }
    }
}

/* -------------------------------------------------------- transport --- */
/* (seq.c seq_reset_tracks) from step 0, pos units into beat 0 */
static void seq_reset(dseq_t *d, uint32_t pos)
{
    uint32_t i;
    d->seq_abs = SEQ_NONE;
    d->seq_idx = 0;
    d->rskip_lanes = 0;
    d->rskip_abs = SEQ_NONE;
    for (i = 0; i < NROLL; i++)
        d->roll[i].last = SEQ_NONE - 1u;             /* (a roll held over the start: on the grid from here) */
    if (d->own_clock) {
        d->clk->beat = 0;
        d->clk->pos = pos;
    }
    d->fill_last_bar = SEQ_NONE;
    d->click_last = SEQ_NONE;
    d->ticks = 0;
    d->playing = 1;
}
static void seq_stop(dseq_t *d)                                 /* (seq.c seq_stop) */
{
    d->fill_held = 0;                                /* STOP ends a fill, held or armed */
    d->fill_arm = 0;
    d->fill_bar_on = 0;
    d->playing = 0;
    off_out(d, -1);                                  /* (seq_release: the step's hits end) */
    dseq_locks_restore(d);                           /* the parameters back to their base */
}

/* (seq.c drum_step) one step: each lane a hit (skip: lanes live recording played already; rolling; muted) */
static void drum_step(dseq_t *d, const dseq_step_t *s, uint32_t skip)
{
    uint32_t l, m = st_mask(s) & ~skip & ~roll_lanes(d) & ~(uint32_t)d->mute;
    off_out(d, -1);                                  /* the last step's hits end here */
    for (l = 0; m; l++, m >>= 1)
        if (m & 1u)
            hit_out(d, l, st_lvl(s, l), DSEQ_K_STEP);
}
/* (seq.c seq_ratchets) the further hits of the playing step's lanes, each at its share of the step */
static void seq_ratchets(dseq_t *d, uint32_t into, uint32_t slen)
{
    const dseq_step_t *s = &d->pat->step[d->seq_idx % NSTEP];
    uint32_t i, m = st_mask(s) & ~roll_lanes(d) & ~(uint32_t)d->mute;
    if (d->seq_skip)
        return;
    for (i = 0; m; i++, m >>= 1) {
        uint32_t hits = 1u + st_rat(s, i), h, done;
        if (!(m & 1u) || hits == 1u)
            continue;
        h = into * hits / slen;
        done = (d->rat_lanes >> (2u * i)) & 3u;
        if (h > done && h < hits) {
            d->rat_lanes = (d->rat_lanes & ~(3u << (2u * i))) | h << (2u * i);
            hit_out(d, i, st_lvl(s, i), DSEQ_K_RATCHET);
        }
    }
}
/* (seq.c micro_units) the nudge of grid step abs in units of a step slen long */
static int32_t micro_units(const dseq_t *d, uint32_t abs, uint32_t slen)
{
    int32_t m = d->pat->micro[abs % trk_len(d) % NSTEP];
    return (int32_t)(slen / 64u) * m;
}
/* (seq.c seq_tick) the steps fire in order, one a block at most, each at its nudged time: the step after the last
 * one played is due when the grid is in its own step past its nudge, or, nudged early, in the step before past
 * (length - |nudge|).  A step is never skipped or played twice, whatever its neighbours' nudges */
static void seq_tick(dseq_t *d)
{
    uint32_t len = trk_len(d), into, slen, abs, idx, nabs, fire = 0;
    int32_t rel;
    if (!d->playing)
        return;
    abs = trk_grid(d, &into, &slen);
    {
        uint32_t div = trk_div(d);
        if (d->seq_abs != SEQ_NONE && div != d->seq_den)
            d->seq_abs = abs;                        /* DIV changed: the next step of the new grid plays */
        d->seq_den = (uint8_t)div;
    }
    if (d->seq_abs == SEQ_NONE) {                    /* PLAY: the step the grid is in (nudged late: once there) */
        nabs = abs;
        fire = micro_units(d, nabs, slen) <= (int32_t)into;
    } else {
        int32_t mu;
        nabs = d->seq_abs + 1u;
        mu = micro_units(d, nabs, slen);
        if (abs == nabs)
            fire = mu <= (int32_t)into;
        else if (abs + 1u == nabs)
            fire = mu < 0 && (int32_t)slen + mu <= (int32_t)into;
        else if ((int32_t)(abs - nabs) > 0)
            fire = 1;                                /* the grid jumped ahead: catch up, a step a block */
    }
    if (fire) {
        d->seq_abs = nabs;
        idx = nabs % len;
        d->seq_idx = (uint16_t)idx;
        d->rat_lanes = 0;
        if (!idx)
            d->pass++;
        if (d->er_lanes)
            erase_step(d, idx);                      /* erase held: gone as it passes */
        d->seq_skip = (uint8_t)!step_plays(d, idx);
        if (d->seq_skip) {                           /* its fill condition fails: a rest with no lock */
            lock_step(d, NSTEP);
            d->rskip_lanes = 0;
            off_out(d, -1);
        } else {
            uint32_t skip = d->rskip_abs == nabs ? d->rskip_lanes : 0u;
            lock_step(d, idx);
            d->rskip_lanes = 0;
            drum_step(d, &d->pat->step[idx % NSTEP], skip);
        }
    }
    if (d->seq_abs == abs)
        rel = (int32_t)into - micro_units(d, abs, slen);
    else if (d->seq_abs == abs + 1u)
        rel = (int32_t)into - ((int32_t)slen + micro_units(d, abs + 1u, slen));
    else
        rel = (int32_t)into;
    if (d->seq_abs != SEQ_NONE)
        seq_ratchets(d, rel < 0 ? 0u : (uint32_t)rel, slen);
}
static void click_tick(dseq_t *d)                               /* (seq.c click_tick) */
{
    if (!d->playing || d->clk->beat == d->click_last)
        return;
    d->click_last = d->clk->beat;
    if (d->click_mode == DSEQ_CLICK_ON || (d->click_mode == DSEQ_CLICK_REC && d->rec))
        click_out(d, d->clk->beat % 4u == 0u);
}

/* -------------------------------------------------------- the block --- */
enum { RQ_NONE, RQ_PLAY, RQ_STOP, RQ_PLAY_EXT };
enum { TQ_CLOSE = 1, TQ_DROP = 2 };
/* (seq.c events_block, up to the keys) */
static void begin(dseq_t *d, uint32_t n, int ext, uint32_t units)
{
    uint32_t rq = d->req;
    d->blk = n;
    d->req = RQ_NONE;
    if (rq == RQ_PLAY || rq == RQ_PLAY_EXT) {
        uint32_t x = rq == RQ_PLAY_EXT;              /* a MIDI START: the master counts; cut a count-in short */
        if (x && d->ci_on)
            d->ci_on = 0;
        if (d->take_on) {
            take_close(d);
        } else if (d->ci_on) {
            d->ci_on = 0;                            /* PLAY again during the count-in: back to armed */
        } else if (!x && d->rec_wait && d->rec_count && !d->playing && !d->ext_clock &&
                   !(project_empty(d) && !d->rec_tempo && d->take)) {
            d->ci_on = 1;                            /* COUNT: one bar of clicks first */
            d->ci_u = 0;
            d->ci_beat = 0;
            click_out(d, 1);
        } else {
            seq_reset(d, 0);
            if (d->rec_wait && d->playing)
                rec_begin(d);
        }
    } else if (rq == RQ_STOP) {
        seq_stop(d);
        d->rec = 0;
        d->rec_wait = 0;
        if (d->take_on) {
            d->take_on = 0;
            d->take_bars = 0xFF;
        }
    }
    if (d->ci_on) {                                  /* the count-in: 4 beats at the tempo, then go */
        if (!d->rec_wait || d->playing) {
            d->ci_on = 0;
        } else {
            uint32_t b;
            d->ci_u += n * (uint32_t)d->clk->bpm;
            b = d->ci_u / d->clk->beat_u;
            if (b >= 4u) {
                d->ci_on = 0;
                seq_reset(d, 0);
                if (d->playing)
                    rec_begin(d);
            } else if (b != d->ci_beat) {
                d->ci_beat = (uint8_t)b;
                click_out(d, 0);
            }
        }
    }
    if (d->rec_wait && d->playing)
        rec_begin(d);
    d->adv = ext && d->playing ? units : n * (uint32_t)d->clk->bpm;
    {                                                /* (seq.c ft_block) the take's REC / PLAY */
        uint32_t tq = d->take_req;
        d->take_req = 0;
        if (d->take_on) {
            d->take_t++;
            if (tq & TQ_DROP) {
                d->take_on = 0;                      /* PLAY: dropped, nothing changes */
                d->take_bars = 0xFF;
            } else if ((tq & TQ_CLOSE) || d->take_t >= take_blocks(d)) {
                take_close(d);
            }
        }
    }
    if (d->playing && !(d->clk->beat & 3u) && (d->clk->beat >> 2) != d->fill_last_bar) {   /* a new bar */
        d->fill_last_bar = d->clk->beat >> 2;
        d->fill_bar_on = d->fill_arm;
        d->fill_arm = 0;
    }
    d->fill_now = (uint8_t)(d->fill_held || d->fill_bar_on);
}
void dseq_block_begin(dseq_t *d, uint32_t n) { begin(d, n, 0, 0); }
void dseq_block_begin_ext(dseq_t *d, uint32_t n, uint32_t units) { begin(d, n, d->ext_clock, units); }
/* (seq.c events_block, from seq_tick) */
void dseq_block_end(dseq_t *d)
{
    seq_tick(d);
    click_tick(d);
    roll_block(d, d->adv);
    if (d->playing) {
        d->ticks++;
        if (d->own_clock) {
            d->clk->pos += d->adv;
            while (d->clk->pos >= d->clk->beat_u) {
                d->clk->pos -= d->clk->beat_u;
                d->clk->beat++;
            }
        }
    }
}
void dseq_tick(dseq_t *d, uint32_t n)
{
    dseq_block_begin(d, n);
    dseq_block_end(d);
}

void dseq_play(dseq_t *d) { d->req = RQ_PLAY; }
void dseq_play_ext(dseq_t *d) { d->req = RQ_PLAY_EXT; }
void dseq_stop(dseq_t *d) { d->req = RQ_STOP; }
void dseq_record(dseq_t *d, int on) { d->rec = (uint8_t)(on != 0); }
void dseq_arm(dseq_t *d, int on) { d->rec_wait = (uint8_t)(on != 0); }
void dseq_take_close(dseq_t *d) { d->take_req |= TQ_CLOSE; }
void dseq_take_drop(dseq_t *d) { d->take_req |= TQ_DROP; }

/* ------------------------------------------------------- the pattern --- */
int dseq_step_has(const dseq_t *d, uint32_t s, uint32_t l) { return st_has(&d->pat->step[s % NSTEP], l & 15u); }
uint32_t dseq_step_mask(const dseq_t *d, uint32_t s) { return st_mask(&d->pat->step[s % NSTEP]); }
uint32_t dseq_step_lvl(const dseq_t *d, uint32_t s, uint32_t l) { return st_lvl(&d->pat->step[s % NSTEP], l & 15u); }
uint32_t dseq_step_rat(const dseq_t *d, uint32_t s, uint32_t l) { return st_rat(&d->pat->step[s % NSTEP], l & 15u); }
void dseq_step_set(dseq_t *d, uint32_t s, uint32_t l, uint32_t lvl, uint32_t rat) { st_set(&d->pat->step[s % NSTEP], l & 15u, lvl, rat); }
void dseq_step_clr(dseq_t *d, uint32_t s, uint32_t l) { st_clr(&d->pat->step[s % NSTEP], l & 15u); }
void dseq_step_toggle(dseq_t *d, uint32_t s, uint32_t l)       /* (api.c sl_dstep_toggle) */
{
    dseq_step_t *p = &d->pat->step[s % NSTEP];
    if (st_has(p, l & 15u))
        st_clr(p, l & 15u);
    else
        st_set(p, l & 15u, DSEQ_LV_NORM, 0);
}
int32_t dseq_micro(const dseq_t *d, uint32_t s) { return d->pat->micro[s % NSTEP]; }
void dseq_micro_set(dseq_t *d, uint32_t s, int32_t m) { d->pat->micro[s % NSTEP] = (int8_t)clampi(m, DSEQ_MICRO_MIN, DSEQ_MICRO_MAX); }
void dseq_set_len(dseq_t *d, uint32_t len) { d->pat->len = (uint8_t)(len < 1u ? 1u : len > NSTEP ? NSTEP : len); }
void dseq_set_div(dseq_t *d, uint32_t div) { d->pat->div = (uint8_t)(div < NDIV_STEP ? div : NDIV_STEP - 1u); }
void dseq_set_swing(dseq_t *d, uint32_t sw) { d->pat->swing = (uint8_t)(sw > 100u ? 100u : sw); }
void dseq_clear(dseq_t *d)                                      /* (api.c sl_clear: track_defaults_steps) */
{
    undo_mark(d, dseq_undo_session(d));
    steps_clear(d);
}

/* ------------------------------------------------------------- undo --- */
uint32_t dseq_undo_session(dseq_t *d) { return (d->undo_sess += 4u) | 3u; }
void dseq_undo_mark(dseq_t *d, uint32_t sess) { undo_mark(d, sess); }
int dseq_undo(dseq_t *d)                                        /* (api.c sl_undo) */
{
    dseq_undo_t *u = d->undo;
    uint32_t i;
    uint8_t len;
    if (!u || !u->valid)
        return 0;
    for (i = 0; i < NSTEP; i++) {
        dseq_step_t x = d->pat->step[i];
        int8_t m = d->pat->micro[i];
        d->pat->step[i] = u->step[i];
        u->step[i] = x;
        d->pat->micro[i] = u->micro[i];
        u->micro[i] = m;
    }
    len = d->pat->len;
    d->pat->len = u->len;
    u->len = len;
    u->undone = (uint8_t)!u->undone;
    return 1;
}

/* ----------------------------------------------------------- set up --- */
void dseq_clock_init(dseq_clock_t *c, uint32_t fs)
{
    memset(c, 0, sizeof *c);
    c->fs = fs;
    c->beat_u = fs * 60u;
    c->bpm = 90;
}
void dseq_pat_init(dseq_pat_t *p)
{
    uint32_t i;
    memset(p, 0, sizeof *p);
    for (i = 0; i < NLOCK; i++)
        p->lock[i].step = LOCK_FREE;
    p->len = 16;
    p->div = DSEQ_DIV_16;
}
void dseq_init(dseq_t *d, dseq_pat_t *pat, dseq_clock_t *clk, int own_clock, const dseq_io_t *io, dseq_undo_t *undo,
               dseq_take_t *take)
{
    memset(d, 0, sizeof *d);
    d->pat = pat;
    d->clk = clk;
    d->own_clock = (uint8_t)(own_clock != 0);
    if (io)
        d->io = *io;
    d->undo = undo;
    d->take = take;
    if (undo)
        memset(undo, 0, sizeof *undo);
    d->rec_lat = REC_LAT;
    d->roll_rate = DSEQ_ROLL_16;
    d->seq_abs = SEQ_NONE;
    d->rskip_abs = SEQ_NONE;
    d->fill_last_bar = SEQ_NONE;
    d->click_last = SEQ_NONE;
    d->undo_sess = 1;
}

/* ------------------------------------------------------ in bytes --- */
/* "DSQ1", steps, locks, LEN, DIV, SWING, 3 spare; the steps (10 bytes each), each step's nudge (6 bits) | its
 * condition << 6 (as SLOOP's projects), the locks (step, param, value low, high) */
void dseq_pack(const dseq_pat_t *p, uint8_t *b)
{
    uint32_t i;
    b[0] = 'D', b[1] = 'S', b[2] = 'Q', b[3] = '1';
    b[4] = (uint8_t)NSTEP, b[5] = (uint8_t)NLOCK, b[6] = p->len, b[7] = p->div, b[8] = p->swing;
    b[9] = b[10] = b[11] = 0;
    b += 12;
    for (i = 0; i < NSTEP; i++, b += 10)
        memcpy(b, &p->step[i], 10);
    for (i = 0; i < NSTEP; i++)
        *b++ = (uint8_t)(((uint32_t)p->micro[i] & 63u) | ((uint32_t)(p->fill[i / 4u] >> (2u * (i % 4u))) & 3u) << 6);
    for (i = 0; i < NLOCK; i++, b += 4) {
        b[0] = p->lock[i].step, b[1] = p->lock[i].param;
        b[2] = (uint8_t)((uint16_t)p->lock[i].val & 0xFFu), b[3] = (uint8_t)((uint16_t)p->lock[i].val >> 8);
    }
}
int dseq_unpack(dseq_pat_t *p, const uint8_t *b, uint32_t n)
{
    uint32_t ns, nl, i;
    const uint8_t *s, *m, *l;
    if (n < 12u || b[0] != 'D' || b[1] != 'S' || b[2] != 'Q' || b[3] != '1')
        return -1;
    ns = b[4], nl = b[5];
    if (!ns || ns % 4u || n < 12u + ns * 11u + nl * 4u)
        return -1;
    s = b + 12, m = s + ns * 10u, l = m + ns;
    dseq_pat_init(p);
    p->len = (uint8_t)(b[6] < 1u ? 1u : b[6] > NSTEP ? NSTEP : b[6]);
    p->div = (uint8_t)(b[7] < NDIV_STEP ? b[7] : DSEQ_DIV_16);
    p->swing = (uint8_t)(b[8] > 100u ? 100u : b[8]);
    for (i = 0; i < ns && i < NSTEP; i++) {
        int32_t mi = m[i] & 63;
        memcpy(&p->step[i], s + i * 10u, 10);
        p->micro[i] = (int8_t)(mi >= 32 ? mi - 64 : mi);
        p->fill[i / 4u] |= (uint8_t)((m[i] >> 6) << (2u * (i % 4u)));
    }
    for (i = 0; i < nl && i < NLOCK; i++) {
        p->lock[i].step = l[4u * i] < NSTEP ? l[4u * i] : LOCK_FREE;
        p->lock[i].param = l[4u * i + 1u];
        p->lock[i].val = (int16_t)(uint16_t)(l[4u * i + 2u] | l[4u * i + 3u] << 8);
    }
    return 0;
}

/* ---------------------------------------------------------- helpers --- */
uint32_t dseq_lvl_vel(uint32_t lvl, uint32_t vel)              /* (drums.c lvl_vel) */
{
    static const uint8_t V[4] = {0, 42, 72, 127};
    return lvl & 3u ? V[lvl & 3u] : vel;
}
uint32_t dseq_vel_lvl(uint32_t vel)                            /* (drums.c vel_lvl) */
{
    return vel < 56u ? DSEQ_LV_GHOST : vel < 88u ? DSEQ_LV_SOFT : vel < 116u ? DSEQ_LV_NORM : DSEQ_LV_HARD;
}
/* (drums.c LANE_NOTE, LANE_OF_GM) kick, kick 2, snare, clap, hat, open hat, pedal, rim, snare 2, low tom, hi tom,
 * crash, ride, shaker, conga, cowbell */
static const uint8_t LANE_NOTE[16] = {36, 35, 38, 39, 42, 46, 44, 37, 40, 43, 48, 49, 51, 70, 63, 56};
static const uint8_t LANE_OF_GM[81 - 35 + 1] = {
    /* 35 */ 1, 0, 7, 2, 3, 8, 9, 4, 9, 6,
    /* 45 */ 9, 5, 10, 10, 11, 10, 12, 11, 12, 13,
    /* 55 */ 11, 15, 11, 13, 12, 14, 14, 14, 14, 14,
    /* 65 */ 14, 14, 15, 15, 13, 13, 15, 15, 13, 13,
    /* 75 */ 7, 7, 7, 14, 14, 15, 15};
uint32_t dseq_gm_note(uint32_t lane) { return LANE_NOTE[lane & 15u]; }
uint32_t dseq_gm_lane(uint32_t note) { return note < 35u ? 0u : note > 81u ? 13u : LANE_OF_GM[note - 35u]; }
