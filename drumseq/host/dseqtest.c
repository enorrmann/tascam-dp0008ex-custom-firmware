/* SPDX-License-Identifier: GPL-3.0-only
 * drumseq host check: SLOOP's drum track (its own code: out/ref_sloop.c, sloop/port/sloop.c with three calls
 * watched, ref_hooks.h) and the module (../dseq.c) run the same session side by side, block by block (32 samples
 * at SLOOP's 22.05 kHz): the same edits between blocks, the same keys and buttons in each.  After every block they
 * must have played the same hits (GM note, velocity, in order), sent the same MIDI (note on / off: the sequencer's
 * MIDI OUT and the keys' echo), clicked the same, and hold the same state (transport, recording, the pattern, the
 * locks' parameters, the clock).  The first difference stops it, with the edits that led to it.
 *   ./dseqtest [seeds [blocks]]     (default 16 x 400000 blocks)
 * In order: the helpers (levels, velocities, GM notes) for every input; 163 free takes of every length (40 blocks to
 * the 24 s limit) at tempos swept over 40..240, each closed by REC and played 8 s; then the random sessions: PLAY /
 * STOP, steps, levels, ratchets, nudges, fills, locks, knobs, LEN, DIV, swing, tempo, the roll rate, the metronome,
 * recording (quantised or not), arming (free take, count-in), the keys played, rolled and erased, mutes, undo, clear,
 * the pattern packed and unpacked; every 4th session lock-heavy, every 4th (from 2) on an external clock (SYNC: a
 * MIDI clock at half to twice the tempo).  Each run in its own process (SLOOP's statics fresh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../dseq.h"
#include "ref_ops.h"

#define NKEY 27u
typedef struct { uint32_t blk, a, b; } ev_t;
#define EV_MAX 64u
static ev_t note_r[EV_MAX], note_m[EV_MAX], midi_r[EV_MAX], midi_m[EV_MAX], click_r[EV_MAX], click_m[EV_MAX];
static uint32_t nn_r, nn_m, nm_r, nm_m, nc_r, nc_m, blk;
static void push(ev_t *e, uint32_t *n, uint32_t a, uint32_t b)
{
    if (*n < EV_MAX) {
        e[*n].blk = blk, e[*n].a = a, e[*n].b = b;
        ++*n;
    }
}
static int midi_note_msg(uint32_t ev) { return (ev & 0xFu) == 8u || (ev & 0xFu) == 9u; }

/* ---- SLOOP's side: what it played */
void cap_ref_note(uint32_t note, uint32_t vel) { push(note_r, &nn_r, note, vel); }
void cap_ref_midi(uint32_t ev) { if (midi_note_msg(ev)) push(midi_r, &nm_r, ev, 0); }
void cap_ref_click(uint32_t accent) { push(click_r, &nc_r, accent, 0); }

/* ---- the module's side */
static dseq_t D;
static dseq_pat_t P;
static dseq_clock_t C;
static dseq_undo_t U;
static dseq_take_t T_;
static int16_t mp[R_NPARAM];                     /* the host's parameters (the drum track's p[]) */
static uint32_t cnt_kind[4], cnt_click, cnt_take[8], cnt_ci, cnt_lockw, cnt_undo, cnt_erase, cnt_skipfill, cnt_rec;

/* MIDI OUT as SLOOP sends what the sequencer plays (seq.c seq_out_*: a set of the notes on, a note ended once) */
#define DRCH 9u                                  /* (G_DRCH 10) */
static uint32_t mo_set[4], mo_ch;
static void midi_note(uint32_t ch, uint32_t note, uint32_t vel)
{
    if (ch > 15u)
        return;
    push(midi_m, &nm_m, vel ? 0x09u | (0x90u | ch) << 8 | (note & 127u) << 16 | (vel & 127u) << 24
                            : 0x08u | (0x80u | ch) << 8 | (note & 127u) << 16, 0);
}
static void mo_off(uint32_t note)
{
    if (note > 127u || !(mo_set[note >> 5] & (1u << (note & 31u))))
        return;
    mo_set[note >> 5] &= ~(1u << (note & 31u));
    midi_note(mo_ch, note, 0);
}
static void mo_track_off(void)
{
    uint32_t w, b;
    for (w = 0; w < 4u; w++)
        for (b = 0; mo_set[w]; b++)
            if (mo_set[w] & (1u << b)) {
                mo_set[w] &= ~(1u << b);
                midi_note(mo_ch, w * 32u + b, 0);
            }
}
static void mo_on(uint32_t note, uint32_t vel)
{
    mo_off(note);
    if (DRCH != mo_ch) {
        mo_track_off();
        mo_ch = DRCH;
    }
    mo_set[note >> 5] |= 1u << (note & 31u);
    midi_note(mo_ch, note, vel ? vel & 127u : 1u);
}
static void io_hit(void *ctx, uint32_t lane, uint32_t vel, uint32_t lvl, uint32_t kind)
{
    (void)ctx, (void)lvl;
    push(note_m, &nn_m, dseq_gm_note(lane), vel);
    cnt_kind[kind & 3u]++;
    if (kind != DSEQ_K_LIVE)
        mo_on(dseq_gm_note(lane), vel);          /* (the sequencer's and the rolls' hits go out; the keys echo themselves) */
}
static void io_off(void *ctx, int32_t lane)
{
    (void)ctx;
    if (lane < 0)
        mo_track_off();
    else
        mo_off(dseq_gm_note((uint32_t)lane));
}
static void io_click(void *ctx, uint32_t accent) { (void)ctx; push(click_m, &nc_m, accent, 0); cnt_click++; }
static int32_t io_get(void *ctx, uint32_t id) { (void)ctx; return id < R_NPARAM ? mp[id] : 0; }
static void io_set(void *ctx, uint32_t id, int32_t v) { (void)ctx; if (id < R_NPARAM) mp[id] = (int16_t)v; cnt_lockw++; }
static int io_lockable(void *ctx, uint32_t id) { (void)ctx; return ref_lockable(id); }
static int32_t io_clamp(void *ctx, uint32_t id, int32_t v) { (void)ctx; return ref_clamp(id, v); }

static void mod_op(int op, int32_t a, int32_t b, int32_t c)
{
    uint32_t s = (uint32_t)a % DSEQ_NSTEP;
    switch (op) {
    case OP_PLAY: dseq_play(&D); break;
    case OP_PLAY_EXT: dseq_play_ext(&D); break;
    case OP_STOP: dseq_stop(&D); break;
    case OP_STEP_SET: dseq_step_set(&D, s, (uint32_t)b, (uint32_t)c & 3u, ((uint32_t)c >> 2) & 3u); break;
    case OP_STEP_CLR: dseq_step_clr(&D, s, (uint32_t)b); break;
    case OP_STEP_TOGGLE: dseq_step_toggle(&D, s, (uint32_t)b); break;
    case OP_MICRO: dseq_micro_set(&D, s, c); break;
    case OP_FILL: dseq_fill_set(&D, s, (uint32_t)c); break;
    case OP_LOCK_SET: dseq_lock_set(&D, s, (uint32_t)b, c); break;
    case OP_LOCK_DEL: dseq_lock_del(&D, s, b < 0 ? DSEQ_NONE : (uint32_t)b); break;
    case OP_PARAM: mp[(uint32_t)b % ref_nparam()] = (int16_t)ref_clamp((uint32_t)b % ref_nparam(), c); break;
    case OP_LEN: dseq_set_len(&D, (uint32_t)c); break;
    case OP_DIV: dseq_set_div(&D, (uint32_t)c); break;
    case OP_SWING: dseq_set_swing(&D, (uint32_t)c); break;
    case OP_GSWING: C.swing = (uint8_t)c; break;
    case OP_BPM: C.bpm = (int16_t)c; break;
    case OP_ROLL_RATE: D.roll_rate = (uint8_t)c; break;
    case OP_CLICK: D.click_mode = (uint8_t)c; break;
    case OP_QUANT_OFF: D.quant_off = (uint8_t)c; break;
    case OP_REC_TEMPO: D.rec_tempo = (uint8_t)c; break;
    case OP_REC_COUNT: D.rec_count = (uint8_t)c; break;
    case OP_REC: dseq_record(&D, c); break;
    case OP_ARM: dseq_arm(&D, c); break;
    case OP_FILL_HELD: D.fill_held = (uint8_t)c; break;
    case OP_FILL_ARM: D.fill_arm = 1; break;
    case OP_MUTE: D.mute ^= (uint16_t)(1u << ((uint32_t)b & 15u)); break;
    case OP_UNDO: cnt_undo += (uint32_t)dseq_undo(&D); break;
    case OP_CLEAR: dseq_clear(&D); break;
    default: break;
    }
}

/* the keys as SLOOP's keyboard_block / key_down / key_up play the drum track (the white keys: one lane each) */
enum { KK_NONE, KK_DRUM, KK_ROLL, KK_ERASE };
static uint32_t kprev, key_lane[NKEY], lane_key[16];
static uint8_t kkind[NKEY];
static uint32_t key_lvl(uint32_t b) { return (b & B_GHOST) ? DSEQ_LV_GHOST : (b & B_HARD) ? DSEQ_LV_HARD : DSEQ_LV_NORM; }
static void mod_keys(uint32_t notes, uint32_t buttons)
{
    uint32_t ch = notes ^ kprev, k;
    if (!(buttons & B_ROLL))
        dseq_rolls_off(&D);                      /* ARP up: the rolls end */
    for (k = 0; k < NKEY && ch; k++) {
        uint32_t lane = key_lane[k];
        if (!((ch >> k) & 1u))
            continue;
        if ((notes >> k) & 1u) {
            if (buttons & B_ERASE) {
                kkind[k] = KK_ERASE;
                dseq_erase_on(&D, lane);
                cnt_erase++;
            } else if (buttons & B_ROLL) {
                kkind[k] = KK_ROLL;
                dseq_roll_on(&D, k, lane, key_lvl(buttons));
            } else {
                kkind[k] = KK_DRUM;
                dseq_hit(&D, lane, key_lvl(buttons));
                midi_note(DRCH, dseq_gm_note(lane), dseq_lvl_vel(key_lvl(buttons), 100u));   /* (the key's echo) */
            }
        } else {
            uint32_t kind = kkind[k];
            kkind[k] = KK_NONE;
            if (kind == KK_ERASE)
                dseq_erase_off(&D, lane);
            else if (kind == KK_ROLL)
                dseq_roll_off(&D, k);
            else if (kind == KK_DRUM)
                midi_note(DRCH, dseq_gm_note(lane), 0);
        }
        kprev ^= 1u << k;
    }
}

static void mod_snap(snap_t *s)
{
    uint32_t i;
    memset(s, 0, sizeof *s);
    s->playing = D.playing;
    s->rec = D.rec;
    s->rec_wait = D.rec_wait;
    s->ci_on = D.ci_on;
    s->take_on = D.take_on;
    s->take_bars = D.take_bars;
    D.take_bars = 0;
    s->rec_go = D.rec_go;
    D.rec_go = 0;
    s->er_flash = D.er_flash;
    D.er_flash = 0;
    s->len = P.len, s->div = P.div, s->swing = P.swing, s->gswing = C.swing;
    s->bpm = C.bpm;
    s->seq_idx = D.seq_idx;
    s->pass = D.pass;
    s->beat = C.beat;
    s->pos = C.pos;
    memcpy(s->step, P.step, sizeof s->step);
    memcpy(s->micro, P.micro, sizeof s->micro);
    memcpy(s->fill, P.fill, sizeof s->fill);
    for (i = 0; i < DSEQ_NLOCK; i++) {
        s->lock[4 * i] = P.lock[i].step;
        s->lock[4 * i + 1] = P.lock[i].param;
        s->lock[4 * i + 2] = (uint8_t)((uint16_t)P.lock[i].val & 0xFFu);
        s->lock[4 * i + 3] = (uint8_t)((uint16_t)P.lock[i].val >> 8);
    }
    for (i = 0; i < ref_nparam(); i++)
        s->p[i] = ref_lockable(i) ? mp[i] : 0;
}

/* ---- the session */
static uint32_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static uint32_t rn(uint32_t n) { return rnd() % n; }
static int chance(uint32_t n) { return rn(n) == 0; }

#define HIST 24u
static char hist[HIST][96];
static uint32_t nh;
static void note_hist(const char *s) { snprintf(hist[nh++ % HIST], sizeof hist[0], "%s", s); }
static void op_both(int op, int32_t a, int32_t b, int32_t c)
{
    static const char *const NM[OP_N] = {"PLAY", "PLAY_EXT", "STOP", "STEP_SET", "STEP_CLR", "STEP_TOGGLE", "MICRO",
        "FILL", "LOCK_SET", "LOCK_DEL", "PARAM", "LEN", "DIV", "SWING", "GSWING", "BPM", "ROLL_RATE", "CLICK",
        "QUANT_OFF", "REC_TEMPO", "REC_COUNT", "REC", "ARM", "FILL_HELD", "FILL_ARM", "MUTE", "UNDO", "CLEAR"};
    char b2[96];
    snprintf(b2, sizeof b2, "blk %u: %s %d %d %d", blk, NM[op], a, b, c);
    note_hist(b2);
    ref_op(op, a, b, c);
    mod_op(op, a, b, c);
}

static uint32_t lockable_ids[R_NPARAM], nlockable;
/* a lockable parameter: half the time one of three (steps in a row that lock the same one, a knob turned under a
 * lock) */
static uint32_t lock_pick(void) { return lockable_ids[chance(2) ? rn(3) : rn(nlockable)]; }
static uint32_t take_phase, lock_heavy, ext_mode;                      /* blocks left of a phase that leads to a free take or a count-in */
#define TAKE_ARM 0x7FFFFFFFu
static void random_ops(void)
{
    uint32_t r, i;
    if (take_phase) {                            /* an empty project, armed: only the keys (and REC / PLAY) for a while */
        if (take_phase-- == TAKE_ARM) {          /* (the block after the STOP: a STOP request disarms) */
            op_both(OP_ARM, 0, 0, 1);
            if (chance(3))
                op_both(OP_PLAY, 0, 0, 0);       /* (COUNT: the count-in) */
            take_phase = 2000 + rn(14000);
        }
        if (chance(3000)) op_both(OP_PLAY, 0, 0, 0);
        return;
    }
    if (chance(700)) op_both(OP_PLAY, 0, 0, 0);
    if (chance(900)) op_both(OP_STOP, 0, 0, 0);
    if (chance(4000)) op_both(OP_PLAY_EXT, 0, 0, 0);
    if (chance(5000)) {                          /* an empty project, armed: a free take, or a count-in, or the first hit */
        op_both(OP_STOP, 0, 0, 0);
        op_both(OP_CLEAR, 0, 0, 0);
        op_both(OP_REC_TEMPO, 0, 0, chance(4) ? 1 : 0);
        op_both(OP_REC_COUNT, 0, 0, chance(3) ? 1 : 0);
        op_both(OP_QUANT_OFF, 0, 0, (int32_t)rn(2));
        take_phase = TAKE_ARM;
    }
    if (chance(lock_heavy ? 40 : 400))
        op_both(OP_PARAM, 0, (int32_t)lockable_ids[rn(3)], (int32_t)rn(300) - 100);   /* (a knob, often) */
    if (lock_heavy && chance(200))               /* (every 4th session: locks on most steps, on three parameters) */
        op_both(OP_LOCK_SET, (int32_t)rn(16), (int32_t)lockable_ids[rn(3)], (int32_t)rn(300) - 100);
    if (chance(3000)) {                          /* a groove written at once */
        uint32_t len = 1u + rn(4) * 8u + (chance(2) ? 8u : 0u);
        op_both(OP_LEN, 0, 0, (int32_t)len);
        for (i = 0; i < len; i++) {
            if (i % 4u == 0u) op_both(OP_STEP_SET, (int32_t)i, 0, (int32_t)rn(4));
            if (i % 8u == 4u) op_both(OP_STEP_SET, (int32_t)i, 2, (int32_t)(rn(4) | (chance(4) ? rn(4) << 2 : 0)));
            if (chance(2)) op_both(OP_STEP_SET, (int32_t)i, 4, (int32_t)(rn(4) | (chance(5) ? rn(4) << 2 : 0)));
            if (chance(8)) op_both(OP_STEP_SET, (int32_t)i, (int32_t)rn(16), (int32_t)rn(16));
            if (chance(6)) op_both(OP_FILL, (int32_t)i, 0, (int32_t)(1 + rn(2)));   /* (fill / not in a fill) */
        }
    }
    if (!chance(25))
        return;
    r = rn(100);
    if (r < 22) op_both(OP_STEP_SET, (int32_t)rn(64), (int32_t)rn(16), (int32_t)(rn(4) | (chance(3) ? rn(4) << 2 : 0)));
    else if (r < 30) op_both(OP_STEP_CLR, (int32_t)rn(64), (int32_t)rn(16), 0);
    else if (r < 38) op_both(OP_STEP_TOGGLE, (int32_t)rn(64), (int32_t)rn(16), 0);
    else if (r < 44) op_both(OP_MICRO, (int32_t)rn(64), 0, (int32_t)rn(80) - 40);
    else if (r < 48) op_both(OP_FILL, (int32_t)rn(64), 0, (int32_t)rn(4));
    else if (r < 54) op_both(OP_LOCK_SET, (int32_t)rn(70), (int32_t)(chance(10) ? rn(R_NPARAM) : lock_pick()),
                             (int32_t)rn(300) - 100);
    else if (r < 56) op_both(OP_LOCK_DEL, (int32_t)rn(64), chance(3) ? -1 : (int32_t)lock_pick(), 0);
    else if (r < 61) op_both(OP_PARAM, 0, (int32_t)lock_pick(), (int32_t)rn(300) - 100);
    else if (r < 64) op_both(OP_LEN, 0, 0, (int32_t)(1 + rn(64)));
    else if (r < 66) op_both(OP_DIV, 0, 0, (int32_t)rn(9));
    else if (r < 68) op_both(OP_SWING, 0, 0, (int32_t)rn(101));
    else if (r < 69) op_both(OP_GSWING, 0, 0, (int32_t)rn(101));
    else if (r < 71) op_both(OP_BPM, 0, 0, (int32_t)(40 + rn(201)));
    else if (r < 72) op_both(OP_ROLL_RATE, 0, 0, (int32_t)rn(5));
    else if (r < 73) op_both(OP_CLICK, 0, 0, (int32_t)rn(3));
    else if (r < 74) op_both(OP_QUANT_OFF, 0, 0, (int32_t)rn(2));
    else if (r < 77) op_both(OP_REC, 0, 0, (int32_t)rn(2));
    else if (r < 79) op_both(OP_ARM, 0, 0, (int32_t)rn(2));
    else if (r < 82) op_both(OP_FILL_HELD, 0, 0, (int32_t)rn(2));
    else if (r < 84) op_both(OP_FILL_ARM, 0, 0, 0);
    else if (r < 87) op_both(OP_MUTE, 0, (int32_t)rn(16), 0);
    else if (r < 91) op_both(OP_UNDO, 0, 0, 0);
    else if (r < 92) op_both(OP_CLEAR, 0, 0, 0);
    else if (r < 94) op_both(OP_REC_TEMPO, 0, 0, (int32_t)rn(2));
    else if (r < 96) op_both(OP_REC_COUNT, 0, 0, (int32_t)rn(2));
}

static int diff_ev(const char *what, const ev_t *r, uint32_t nr, const ev_t *m, uint32_t nm)
{
    uint32_t i;
    if (nr == nm && !memcmp(r, m, nr * sizeof *r))
        return 0;
    printf("DIFFER at block %u: %s\n  SLOOP :", blk, what);
    for (i = 0; i < nr; i++) printf(" (%x %u)", r[i].a, r[i].b);
    printf("\n  module:");
    for (i = 0; i < nm; i++) printf(" (%x %u)", m[i].a, m[i].b);
    printf("\n");
    return 1;
}
static int diff_snap(const snap_t *r, const snap_t *m)
{
    static const struct { const char *n; size_t o, s; } F[] = {
#define FLD(x) {#x, offsetof(snap_t, x), sizeof(((snap_t *)0)->x)}
        FLD(playing), FLD(rec), FLD(rec_wait), FLD(ci_on), FLD(take_on), FLD(take_bars), FLD(rec_go), FLD(er_flash),
        FLD(len), FLD(div), FLD(swing), FLD(gswing), FLD(bpm), FLD(seq_idx), FLD(pass), FLD(beat), FLD(pos), FLD(step),
        FLD(micro), FLD(fill), FLD(lock), FLD(p)};
    uint32_t i, bad = 0;
    for (i = 0; i < sizeof F / sizeof F[0]; i++)
        if (memcmp((const char *)r + F[i].o, (const char *)m + F[i].o, F[i].s)) {
            printf("DIFFER at block %u: state %s\n", blk, F[i].n);
            bad = 1;
        }
    return bad;
}

/* the pattern packed and unpacked (dseq_pack / dseq_unpack): the same pattern back */
static uint32_t cnt_pack;
static int pack_back(void)
{
    static uint8_t buf[DSEQ_PACK_SIZE];
    static dseq_pat_t q;
    uint32_t i;
    memset(buf, 0xA5, sizeof buf);
    dseq_pack(&P, buf);
    if (dseq_unpack(&q, buf, sizeof buf) || dseq_unpack(&q, buf, sizeof buf - 1u) != -1)
        return 1;
    cnt_pack++;
    if (memcmp(q.step, P.step, sizeof q.step) || memcmp(q.micro, P.micro, sizeof q.micro) ||
        memcmp(q.fill, P.fill, sizeof q.fill) || q.len != P.len || q.div != P.div || q.swing != P.swing)
        return 1;
    for (i = 0; i < DSEQ_NLOCK; i++)
        if (q.lock[i].step != P.lock[i].step || (P.lock[i].step < DSEQ_NSTEP &&
            (q.lock[i].param != P.lock[i].param || q.lock[i].val != P.lock[i].val)))
            return 1;
    return 0;
}

static int session(uint32_t seed, uint32_t blocks)
{
    static const dseq_io_t io = {0, io_hit, io_off, io_click, io_get, io_set, io_lockable, io_clamp, 0, 0};
    uint32_t i, notes = 0, buttons = 0, bprev = 0, n = ref_ctl();
    snap_t a, b;
    rs = seed * 2654435761u + 1u;
    nh = 0;
    take_phase = 0;
    lock_heavy = seed % 4u == 0u;
    ext_mode = seed % 4u == 2u;                  /* (every 4th session: an external clock, half to twice the tempo) */
    dseq_clock_init(&C, ref_fs());
    C.bpm = 120;
    dseq_pat_init(&P);
    dseq_init(&D, &P, &C, 1, &io, &U, &T_);
    D.roll_rate = DSEQ_ROLL_16;
    memset(mo_set, 0, sizeof mo_set);
    mo_ch = 0;
    kprev = 0;
    memset(kkind, 0, sizeof kkind);
    for (i = 0; i < ref_nparam(); i++)
        mp[i] = (int16_t)ref_param(i);
    D.ext_clock = (uint8_t)ext_mode;
    for (blk = 0; blk < blocks; blk++) {
        uint32_t press, units;
        random_ops();
        if (chance(10)) {                        /* a key down or up (three at most) */
            uint32_t k = lane_key[rn(16)];
            if (((notes >> k) & 1u) || __builtin_popcount(notes) < 3)
                notes ^= 1u << k;
        }
        if (chance((buttons & B_ERASE) ? 60 : 900)) buttons ^= B_ERASE;   /* (erase: held briefly) */
        if (chance((buttons & B_ROLL) ? 150 : 400)) buttons ^= B_ROLL;
        if (take_phase)
            buttons &= ~(B_ERASE | B_ROLL);
        if (chance(150)) buttons ^= B_GHOST;
        if (chance(150)) buttons ^= B_HARD;
        buttons &= ~(B_REC | B_PLAY);
        if (chance(take_phase ? 1500 : 400)) buttons |= B_REC;   /* a free take: REC closes it, PLAY drops it (a press: */
        if (chance(take_phase ? 20000 : 1500)) buttons |= B_PLAY;   /* one block) */
        units = chance(30) ? 0u : n * (uint32_t)C.bpm * (32u + rn(97)) / 64u;
        nn_r = nn_m = nm_r = nm_m = nc_r = nc_m = 0;
        ref_ext((int)ext_mode, units);
        ref_block(notes, buttons);
        press = buttons & ~bprev;
        bprev = buttons;
        if (press & B_REC) dseq_take_close(&D);
        if (press & B_PLAY) dseq_take_drop(&D);
        if (ext_mode)                            /* (the units SLOOP's clock source gave: its cap is the source's) */
            dseq_block_begin_ext(&D, n, ref_ext_done());
        else
            dseq_block_begin(&D, n);
        mod_keys(notes, buttons);
        dseq_block_end(&D);
        ref_snap(&a);
        mod_snap(&b);
        if (b.take_bars) cnt_take[b.take_bars == 0xFF ? 0 : b.take_bars & 7u]++;
        if (b.ci_on) cnt_ci++;
        if (b.rec && b.playing) cnt_rec++;
        if (D.seq_skip) cnt_skipfill++;
        if (blk % 4096u == 0u && pack_back()) {
            printf("DIFFER at block %u: the pattern packed and unpacked\n", blk);
            return 1;
        }
        if (diff_ev("hits (GM note, velocity)", note_r, nn_r, note_m, nn_m) | diff_ev("MIDI out", midi_r, nm_r, midi_m, nm_m) |
            diff_ev("clicks", click_r, nc_r, click_m, nc_m) | diff_snap(&a, &b)) {
            printf("seed %u; the last edits:\n", seed);
            for (i = nh > HIST ? nh - HIST : 0; i < nh; i++)
                printf("  %s\n", hist[i % HIST]);
            printf("  keys %07x buttons %03x\n", notes, buttons);
            return 1;
        }
    }
    return 0;
}

/* the helpers against drums.c's tables, every input */
static int helpers(void)
{
    uint32_t i, l, bad = 0;
    for (i = 0; i < 256u; i++) {
        bad |= dseq_vel_lvl(i) != ref_vel_lvl(i);
        bad |= dseq_gm_lane(i) != ref_lane_of_note(i);
        for (l = 0; l < 4u; l++)
            bad |= dseq_lvl_vel(l, i) != ref_lvl_vel(l, i);
    }
    for (l = 0; l < 16u; l++)
        bad |= dseq_gm_note(l) != ref_lane_note(l) || dseq_gm_lane(dseq_gm_note(l)) != l;
    printf("helpers (lvl_vel, vel_lvl, GM notes): %s\n", bad ? "DIFFER" : "the same");
    return (int)bad;
}

/* one free take: armed on an empty project at a tempo, taps over T blocks, REC; then 8 s of the loop it made */
static int take(uint32_t T, uint32_t bpm)
{
    static const dseq_io_t io = {0, io_hit, io_off, io_click, io_get, io_set, io_lockable, io_clamp, 0, 0};
    uint32_t end, k = 0, n = ref_ctl(), bars = 0;
    snap_t a, b;
    dseq_clock_init(&C, ref_fs());
    C.bpm = 120;
    dseq_pat_init(&P);
    dseq_init(&D, &P, &C, 1, &io, &U, &T_);
    D.roll_rate = DSEQ_ROLL_16;
    for (n = 0; n < ref_nparam(); n++)
        mp[n] = (int16_t)ref_param(n);
    n = ref_ctl();
    op_both(OP_BPM, 0, 0, (int32_t)bpm);
    op_both(OP_QUANT_OFF, 0, 0, (int32_t)(T & 1u));
    op_both(OP_ARM, 0, 0, 1);
    end = T + 1u + 8u * ref_fs() / n;
    for (blk = 0; blk < end; blk++) {
        uint32_t notes = 0, buttons = 0;
        if (blk < T && blk % (T / 5u + 1u) == 0u)
            notes = 1u << lane_key[k++ % 16u];   /* (a tap: down one block) */
        if (blk == T)
            buttons = B_REC;
        nn_r = nn_m = nm_r = nm_m = nc_r = nc_m = 0;
        ref_block(notes, buttons);
        if (buttons & B_REC)
            dseq_take_close(&D);
        dseq_block_begin(&D, n);
        mod_keys(notes, buttons);
        dseq_block_end(&D);
        ref_snap(&a);
        mod_snap(&b);
        if (b.take_bars)
            bars = b.take_bars;
        if (diff_ev("hits (GM note, velocity)", note_r, nn_r, note_m, nn_m) | diff_ev("MIDI out", midi_r, nm_r, midi_m, nm_m) |
            diff_ev("clicks", click_r, nc_r, click_m, nc_m) | diff_snap(&a, &b)) {
            printf("a free take of %u blocks at %u BPM\n", T, bpm);
            return -1;
        }
    }
    return (int)bars;
}

/* each run in a child process: SLOOP's statics start from the boot's (sl_init sets the song, not the sequencer) */
static void child_init(void)
{
    uint32_t i;
    ref_init();
    for (i = 0; i < 16; i++) {
        lane_key[i] = ref_key_of_lane(i);
        key_lane[lane_key[i]] = i;
    }
    for (i = 0; i < ref_nparam() && i < R_NPARAM; i++)
        if (ref_lockable(i))
            lockable_ids[nlockable++] = i;
}
static int child_status(pid_t pid)
{
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) < 0)
        return -2;
    if (WIFSIGNALED(st))
        printf("(signal %d)\n", WTERMSIG(st));
    return WIFEXITED(st) ? WEXITSTATUS(st) : -2;
}

int main(int argc, char **argv)
{
    uint32_t seeds = argc > 1 ? (uint32_t)atoi(argv[1]) : 16u, blocks = argc > 2 ? (uint32_t)atoi(argv[2]) : 400000u, s;
    uint32_t T, bpm = 40, ntake = 0, nbars[8] = {0};
    pid_t pid;
    if (helpers())
        return 1;
    for (T = 40; T < 17000u; T += 23u + T / 64u) {   /* free takes of every length (the 24 s at most: 16537 blocks) */
        int r;
        bpm = 40u + (bpm * 7u + 13u) % 201u;
        fflush(stdout);
        pid = fork();
        if (pid == 0) {
            child_init();
            r = take(T, bpm);
            fflush(stdout);
            _exit(r < 0 ? 255 : r == 0xFF ? 7 : r & 7);   /* (0xFF: dropped, no tempo fits) */
        }
        r = child_status(pid);
        if (r < 0 || r == 255) {
            printf("FAIL (free take %u blocks, %u BPM)\n", T, bpm);
            return 1;
        }
        nbars[r & 7]++;
        ntake++;
    }
    printf("free takes: %u the same (closed into 1 bar %u, 2 bars %u, 4 bars %u; no tempo fits %u)\n", ntake, nbars[1],
           nbars[2], nbars[4], nbars[7]);
    for (s = 1; s <= seeds; s++) {
        fflush(stdout);
        pid = fork();
        if (pid == 0) {
            child_init();
            if (session(s, blocks)) {
                fflush(stdout);
                _exit(1);
            }
            printf("seed %u: %u blocks (%.1f min) the same; hits step %u ratchet %u roll %u live %u, clicks %u, count-in "
                   "blocks %u, recording blocks %u, fill-skip blocks %u, lock writes %u, undos %u, erase keys %u, takes "
                   "1 bar %u 2 bars %u 4 bars %u dropped %u, packed back %u\n", s, blocks, (double)blocks * ref_ctl() / ref_fs() / 60.0,
                   cnt_kind[DSEQ_K_STEP], cnt_kind[DSEQ_K_RATCHET], cnt_kind[DSEQ_K_ROLL], cnt_kind[DSEQ_K_LIVE], cnt_click,
                   cnt_ci, cnt_rec, cnt_skipfill, cnt_lockw, cnt_undo, cnt_erase, cnt_take[1], cnt_take[2], cnt_take[4],
                   cnt_take[0], cnt_pack);
            fflush(stdout);
            _exit(0);
        }
        if (child_status(pid)) {
            printf("FAIL (seed %u)\n", s);
            return 1;
        }
    }
    printf("same: %u sessions x %u blocks\n", seeds, blocks);
    return 0;
}
