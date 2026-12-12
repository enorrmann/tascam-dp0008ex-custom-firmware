/* tracker: player (see tracker.h).  Runs in the audio render context.
 *
 * Times are Q8 frames from the start of the block being rendered.  The
 * steps come every step_len; odd steps are late by the swing.  An event
 * with a phrase starts a run on its track (p->run[t]) that plays hits
 * on the beat grid (1/48 beat from the playback start, so phrases groove
 * together) up to the track's next event, which replaces it; the event's
 * gate is how long each hit sounds.  Everything due in the block is emitted in time order: the steps,
 * the runs' hits and their strummed notes. */
#include "tracker.h"
#include "trk_phrase.h"

#define STRUM_MS 12                /* between strummed notes */
#define MAX_FRAMES 8000000u        /* longest gate (keeps the Q8 times in int32) */

void trk_play_init(struct trk_player *p, const struct trk_song *s, uint32_t rate)
{
    int t;
    p->song = s;
    p->rate = rate;
    p->playing = 0;
    p->req = 0;
    p->pos = 0;
    p->next = 0;
    p->t_next = 0;
    p->step_len = 0;
    p->unit = 0;
    p->gen = 0;
    p->last_bpm = 0;
    p->last_spb = 0;
    for (t = 0; t < TRK_TRACKS; t++) p->run[t].on = 0;
}

void trk_play_start(struct trk_player *p) { p->req = 1; }
void trk_play_stop(struct trk_player *p)  { p->req = 2; }

static uint32_t song_len(const struct trk_song *s)
{
    return s->length ? s->length : 1;
}

int trk_play_step(const struct trk_player *p)
{
    uint32_t n = p->pos;
    if (!p->playing || !n)
        return -1;
    return (int)((n - 1) % song_len(p->song));
}

static uint32_t spb_of(const struct trk_song *s) { return s->spb < 1 ? 1 : s->spb > 8 ? 8 : s->spb; }

/* frames per step in Q8, without 64-bit arithmetic */
static void recalc(struct trk_player *p)
{
    uint32_t bpm = p->song->bpm, spb = spb_of(p->song);
    uint32_t a, q, r, fpb;
    if (bpm < 20) bpm = 20;
    if (bpm > 300) bpm = 300;
    a = p->rate * 60;
    q = a / bpm;
    r = a % bpm;
    fpb = (q << 8) + (r << 8) / bpm;            /* Q8 frames per beat */
    p->step_len = fpb / spb;
    p->unit = fpb / TRK_PT_BEAT;
    p->last_bpm = p->song->bpm;
    p->last_spb = p->song->spb;
}

static uint32_t swing_of(const struct trk_song *s)
{
    uint32_t w = s->swing;
    return w <= TRK_SWING_MIN ? 0 : (w > TRK_SWING_MAX ? TRK_SWING_MAX : w) * 2 - 100;   /* % of a step */
}

/* swing delay of step n / of grid position pt (odd 16ths) */
static int32_t sw_step(const struct trk_player *p, uint32_t n)
{
    return (n & 1) ? (int32_t)(p->step_len / 100 * swing_of(p->song)) : 0;
}

static int32_t sw_pt(const struct trk_player *p, uint32_t pt)
{
    return pt % 24 == 12 ? (int32_t)(p->unit * 12 / 100 * swing_of(p->song)) : 0;
}

static void out(trk_emit_fn emit, void *ctx, int32_t t, const struct trk_phr_run *r,
                int note, int vel, uint32_t frames, int poly, int chord)
{
    struct trk_event ev;
    ev.track = r->track;
    ev.inst = r->inst;
    ev.note = (uint8_t)(note < 0 ? 0 : note > TRK_NOTE_MAX ? TRK_NOTE_MAX : note);
    ev.vel = (uint8_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel);
    ev.gate = frames ? frames : 1;
    ev.poly = (uint8_t)poly;
    ev.chord = (uint8_t)chord;
    emit(ctx, (uint32_t)(t < 0 ? 0 : t) >> 8, &ev);
}

/* frames the event on step n of track t lasts: its gate, or (gate 0 or
 * tie = 1) up to the track's next event (the whole loop if none) */
static uint32_t gate_frames(const struct trk_player *p, uint32_t n, int t, const struct trk_ev *e, int tie)
{
    uint32_t len = song_len(p->song), k = len, f;
    if (!e->gate || tie) {
        for (k = 1; k < len; k++)
            if (p->song->ev[(n + k) % len][t].note <= TRK_NOTE_MAX) break;
        f = (p->step_len >> 8) * k;
    } else {
        f = (p->step_len >> 8) * e->gate / TRK_TPS;
    }
    return f < 1 ? 1 : f > MAX_FRAMES ? MAX_FRAMES : f;
}

/* the run's next hit at or after grid position from */
static void arm(struct trk_player *p, struct trk_phr_run *r, uint32_t from)
{
    struct trk_phr_def d;
    uint32_t len, h;
    char w;
    if (!trk_phr_def((uint8_t)(r->style << 4 | r->var), &d)) { r->on = 0; return; }
    h = trk_phr_next(&d, from, &len, &w);
    r->tb += (int32_t)((h - r->pt) * p->unit);
    r->pt = h;
}

static void play_step(struct trk_player *p, uint32_t n, int32_t at, trk_emit_fn emit, void *ctx)
{
    const struct trk_ev *row = p->song->ev[n % song_len(p->song)];
    int t, k;
    for (t = 0; t < TRK_TRACKS; t++) {
        const struct trk_ev *e = &row[t];
        struct trk_phr_run *r = &p->run[t];
        uint32_t f;
        if (e->note > TRK_NOTE_MAX)
            continue;
        r->on = 0;                                 /* a new event replaces the track's run */
        if ((p->song->mute >> t) & 1)
            continue;
        f = gate_frames(p, n, t, e, 0);
        r->track = (uint8_t)t;
        r->inst = e->inst;
        r->vel = e->vel;
        r->n = (uint8_t)trk_chord_notes(e, r->note);
        if (e->phr && trk_phr_valid(e->phr)) {     /* phrase: hits from this step on */
            r->on = 1;
            r->style = (uint8_t)(e->phr >> 4);
            r->var = (uint8_t)(e->phr & 15);
            r->idx = 0;
            r->sn = 0;
            r->pt = n * TRK_PT_BEAT / spb_of(p->song);
            r->tb = p->t_next;                     /* the step's time without swing */
            r->t_end = at + (int32_t)(gate_frames(p, n, t, e, 1) << 8);   /* to the next event */
            r->hit = e->gate ? f : 0;
            arm(p, r, r->pt);
            continue;
        }
        for (k = 0; k < r->n; k++)                 /* the note, or the whole chord */
            out(emit, ctx, at, r, r->note[k], e->vel, f, k > 0, k > 0);
    }
}

/* time of the run's next sound; INT32_MAX-like when it has ended */
#define NEVER 0x7fffffff
static int32_t run_due(const struct trk_player *p, struct trk_phr_run *r)
{
    int32_t th;
    if (!r->on) return NEVER;
    th = r->tb + sw_pt(p, r->pt);
    if (r->sn && r->st <= th) return r->st;
    if (th >= r->t_end) {                          /* phrase over: only the strum may go on */
        if (r->sn) return r->st;
        r->on = 0;
        return NEVER;
    }
    return th;
}

static void fire(struct trk_player *p, struct trk_phr_run *r, int32_t now, trk_emit_fn emit, void *ctx)
{
    struct trk_phr_def d;
    uint32_t len, frames, q;
    int32_t th = r->tb + sw_pt(p, r->pt), left;
    int muted = (p->song->mute >> r->track) & 1, k, vel;
    char w;
    if (r->sn && r->st <= th) {                    /* the next strummed note */
        int i = r->sdir ? r->n - 1 - r->sk : r->sk;
        if (!muted) out(emit, ctx, now, r, r->note[i], r->svel, r->slen, 1, 0);   /* later: not a chord */
        r->sk++;
        r->sn--;
        r->svel = (uint8_t)(r->svel * 15 / 16 + 1);
        r->st += (int32_t)(p->rate * STRUM_MS / 1000) << 8;
        return;
    }
    if (!trk_phr_def((uint8_t)(r->style << 4 | r->var), &d)) { r->on = 0; return; }
    trk_phr_next(&d, r->pt, &len, &w);
    q = len * p->unit;
    q -= q / 16;                                   /* a little air before the next hit */
    if (r->hit && r->hit < (q >> 8)) q = r->hit << 8;   /* GATE: shorter hits */
    left = r->t_end - th;
    if (left > 0 && q > (uint32_t)left) q = (uint32_t)left;
    frames = q >> 8;
    vel = w >= 'a' ? r->vel * 3 / 4 : r->vel;
    if (!muted) switch (w | 32) {
    case 'a':
        out(emit, ctx, now, r, trk_arp_note(r->note, r->n, d.mode, r->idx), vel, frames, 0, 0);
        break;
    case 'b':
        out(emit, ctx, now, r, r->note[0], vel, frames, 0, 0);
        break;
    case 'u':                                      /* over the bass: joins it */
        for (k = r->n > 1 ? 1 : 0; k < r->n; k++)        /* the first: after the bass, the rest with it */
            out(emit, ctx, now, r, r->note[k], vel, frames, 1, k > (r->n > 1 ? 1 : 0));
        break;
    case 'd': case 'p':                            /* strum: the first now, the rest after */
        r->sdir = (uint8_t)((w | 32) == 'p');
        out(emit, ctx, now, r, r->note[r->sdir ? r->n - 1 : 0], vel, frames, 0, 0);
        r->sn = (uint8_t)(r->n - 1);
        r->sk = 1;
        r->svel = (uint8_t)(vel * 15 / 16 + 1);
        r->slen = frames;
        r->st = now + ((int32_t)(p->rate * STRUM_MS / 1000) << 8);
        break;
    default:                                       /* 'c': the whole chord */
        for (k = 0; k < r->n; k++)
            out(emit, ctx, now, r, r->note[k], vel, frames, k > 0, k > 0);
        break;
    }
    if ((w | 32) == 'a') r->idx++;
    arm(p, r, r->pt + 1);
}

void trk_play_process(struct trk_player *p, uint32_t frames, trk_emit_fn emit, void *ctx)
{
    int32_t end = (int32_t)(frames << 8), now = 0;
    int t;

    p->gen++;
    if (p->req == 1) {
        p->req = 0;
        p->next = 0;
        p->pos = 0;
        p->t_next = 0;
        recalc(p);
        for (t = 0; t < TRK_TRACKS; t++) p->run[t].on = 0;
        p->playing = 1;
    } else if (p->req == 2) {
        p->req = 0;
        p->playing = 0;
        for (t = 0; t < TRK_TRACKS; t++) p->run[t].on = 0;
    }
    if (!p->playing) {
        p->gen++;
        return;
    }
    if (p->song->bpm != p->last_bpm || p->song->spb != p->last_spb)
        recalc(p);

    for (;;) {
        int32_t best = p->t_next + sw_step(p, p->next), d;
        int who = -1;
        for (t = 0; t < TRK_TRACKS; t++)
            if ((d = run_due(p, &p->run[t])) < best) { best = d; who = t; }   /* a tie: the step first */
        if (best >= end) break;
        if (best > now) now = best;
        if (who < 0) {
            play_step(p, p->next, now, emit, ctx);
            p->next++;
            p->pos = p->next;
            p->t_next += (int32_t)p->step_len;
        } else {
            fire(p, &p->run[who], now, emit, ctx);
        }
    }
    p->t_next -= end;
    for (t = 0; t < TRK_TRACKS; t++) {
        struct trk_phr_run *r = &p->run[t];
        if (!r->on) continue;
        r->tb -= end;
        r->t_end -= end;
        r->st -= end;
    }
    p->gen++;
}

int trk_play_nearest(const struct trk_player *p, uint32_t behind, int *ahead)
{
    uint32_t g, next, sl, len = song_len(p->song);
    int32_t step, el, tn;
    int playing, tries = 0;
    do {                                       /* consistent copy (seqlock) */
        g = p->gen;
        next = p->next;
        tn = p->t_next;
        sl = p->step_len;
        playing = p->playing;
    } while ((g & 1 || g != p->gen) && ++tries < 1000);
    if (ahead) *ahead = 0;
    if (!playing || !next || !sl)
        return -1;
    if (tn < 0) tn = 0;
    step = (int32_t)next - 1;                  /* last step rendered ... */
    el = (int32_t)(sl - ((uint32_t)tn < sl ? (uint32_t)tn : sl)) - (int32_t)(behind << 8);   /* ... Q8 frames into it, heard */
    while (el < 0 && step > 0) { step--; el += (int32_t)sl; }
    if (el < 0) el = 0;
    if ((uint32_t)el >= sl / 2) {              /* nearer to the next step */
        step++;
        if (ahead && (uint32_t)step >= next) *ahead = 1;
    }
    return (int)((uint32_t)step % len);
}
