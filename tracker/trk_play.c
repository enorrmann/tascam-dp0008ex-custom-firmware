/* tracker: player (see tracker.h).  Runs in the audio render context. */
#include "tracker.h"

void trk_play_init(struct trk_player *p, const struct trk_song *s, uint32_t rate)
{
    p->song = s;
    p->rate = rate;
    p->playing = 0;
    p->req = 0;
    p->pos = 0;
    p->next = 0;
    p->t_next = 0;
    p->step_len = 0;
    p->gen = 0;
    p->last_bpm = 0;
    p->last_spb = 0;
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

/* frames per step in Q8, without 64-bit arithmetic */
static void recalc(struct trk_player *p)
{
    uint32_t bpm = p->song->bpm, spb = p->song->spb;
    uint32_t a, q, r, fpb;
    if (bpm < 20) bpm = 20;
    if (bpm > 300) bpm = 300;
    if (spb < 1) spb = 1;
    a = p->rate * 60;
    q = a / bpm;
    r = a % bpm;
    fpb = (q << 8) + (r << 8) / bpm;            /* Q8 frames per beat */
    p->step_len = fpb / spb;
    p->last_bpm = p->song->bpm;
    p->last_spb = p->song->spb;
}

static void play_step(struct trk_player *p, uint32_t n, uint32_t off, trk_emit_fn emit, void *ctx)
{
    const struct trk_ev *row = p->song->ev[n % song_len(p->song)];
    int t;
    for (t = 0; t < TRK_TRACKS; t++) {
        const struct trk_ev *e = &row[t];
        struct trk_event ev;
        if (e->note > TRK_NOTE_MAX || ((p->song->mute >> t) & 1))
            continue;
        ev.track = (uint8_t)t;
        ev.inst = e->inst;
        ev.note = e->note;
        ev.vel = e->vel;
        ev.gate = (p->step_len >> 8) * (e->gate ? e->gate : 1) / TRK_TPS;
        if (!ev.gate) ev.gate = 1;
        emit(ctx, off, &ev);
    }
}

void trk_play_process(struct trk_player *p, uint32_t frames, trk_emit_fn emit, void *ctx)
{
    uint32_t end = frames << 8;

    p->gen++;
    if (p->req == 1) {
        p->req = 0;
        p->next = 0;
        p->pos = 0;
        p->t_next = 0;
        recalc(p);
        p->playing = 1;
    } else if (p->req == 2) {
        p->req = 0;
        p->playing = 0;
    }
    if (!p->playing) {
        p->gen++;
        return;
    }
    if (p->song->bpm != p->last_bpm || p->song->spb != p->last_spb)
        recalc(p);

    while (p->t_next < end) {
        play_step(p, p->next, p->t_next >> 8, emit, ctx);
        p->next++;
        p->pos = p->next;
        p->t_next += p->step_len;
    }
    p->t_next -= end;
    p->gen++;
}

int trk_play_nearest(const struct trk_player *p, uint32_t behind, int *ahead)
{
    uint32_t g, next, tn, sl, len = song_len(p->song);
    int32_t step, el;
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
    step = (int32_t)next - 1;                  /* last step rendered ... */
    el = (int32_t)(sl - (tn < sl ? tn : sl)) - (int32_t)(behind << 8);   /* ... Q8 frames into it, heard */
    while (el < 0 && step > 0) { step--; el += (int32_t)sl; }
    if (el < 0) el = 0;
    if ((uint32_t)el >= sl / 2) {              /* nearer to the next step */
        step++;
        if (ahead && (uint32_t)step >= next) *ahead = 1;
    }
    return (int)((uint32_t)step % len);
}
