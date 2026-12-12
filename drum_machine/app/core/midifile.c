/* MIDI export of a tracker pattern (see midifile.h). */
#include <string.h>
#include "midifile.h"
#include "dmio.h"

#define MAX_NOTES 3072
#define MAX_ACT   64             /* notes sounding at once on one MIDI track */

struct mnote { uint16_t on, off; uint8_t note, vel, inst, trk; };

struct col {
    struct mnote *n;
    int count, full;
    uint32_t end;                /* pattern length in ticks */
    const uint8_t *ok;           /* [inst] playable */
};

/* player events -> notes.  The player is run at rate = bpm * 8, so one
 * frame is one tick (480 per beat). */
static void collect(void *c, uint32_t t, const struct trk_event *ev)
{
    struct col *x = c;
    struct mnote *m;
    uint32_t e = t + ev->gate;
    int i;
    if (t >= x->end || !x->ok[ev->inst]) return;
    if (!ev->poly)               /* mono track: a new note ends its others */
        for (i = 0; i < x->count; i++)
            if (x->n[i].trk == ev->track && x->n[i].on < t && x->n[i].off > t) x->n[i].off = (uint16_t)t;
    if (x->count >= MAX_NOTES) { x->full = 1; return; }
    if (e > x->end) e = x->end;
    if (e <= t) e = t + 1;
    m = &x->n[x->count++];
    m->on = (uint16_t)t;
    m->off = (uint16_t)e;
    m->note = (uint8_t)(ev->note + 12 > 127 ? 127 : ev->note + 12);
    m->vel = ev->vel ? ev->vel : 1;
    m->inst = ev->inst;
    m->trk = ev->track;
}

/* ---------------------------------------------------------------- */
/* buffered writer; f = 0 only counts (a track's length goes before it) */
struct wr {
    dmfile *f;
    uint32_t n;
    int bl, err;
    uint32_t at;                 /* tick of the last event (deltas) */
    uint8_t buf[512];
};

static void flush(struct wr *w)
{
    if (w->f && w->bl && dmf_write(w->f, w->buf, (uint32_t)w->bl) != w->bl) w->err = 1;
    w->bl = 0;
}

static void put(struct wr *w, int b)
{
    w->n++;
    if (!w->f) return;
    if (w->bl == (int)sizeof w->buf) flush(w);
    w->buf[w->bl++] = (uint8_t)b;
}

static void put32(struct wr *w, uint32_t v)
{
    put(w, (int)(v >> 24)); put(w, (int)(v >> 16) & 255); put(w, (int)(v >> 8) & 255); put(w, (int)v & 255);
}

static void delta(struct wr *w, uint32_t t)
{
    uint32_t d = t > w->at ? t - w->at : 0, v = d & 0x7f;
    w->at = t;
    while ((d >>= 7)) v = (v << 8) | 0x80 | (d & 0x7f);
    for (;;) {
        put(w, (int)(v & 255));
        if (!(v & 0x80)) break;
        v >>= 8;
    }
}

static void meta_text(struct wr *w, int type, const char *s)
{
    size_t k = strlen(s);
    if (k > 120) k = 120;
    delta(w, 0);
    put(w, 0xff); put(w, type); put(w, (int)k);
    while (k--) put(w, *s++);
}

static void conductor(struct wr *w, const struct trk_song *s, const char *title, uint32_t end)
{
    uint32_t us = 60000000u / (s->bpm < 20 ? 20 : s->bpm > 300 ? 300 : s->bpm);
    w->at = 0;
    if (title && title[0]) meta_text(w, 0x03, title);
    delta(w, 0);                                   /* tempo */
    put(w, 0xff); put(w, 0x51); put(w, 3);
    put(w, (int)(us >> 16) & 255); put(w, (int)(us >> 8) & 255); put(w, (int)us & 255);
    delta(w, end);                                 /* end of track at the pattern's end */
    put(w, 0xff); put(w, 0x2f); put(w, 0);
}

/* the notes of one instrument: note-ons in time order (as the player
 * emitted them), note-offs merged in (an off before an on at the same tick) */
static void inst_track(struct wr *w, const struct col *x, int inst, int ch, const char *name)
{
    int act[MAX_ACT], na = 0, i = 0, k, mk;
    uint32_t mo;
    w->at = 0;
    meta_text(w, 0x03, name);
    for (;;) {
        while (i < x->count && x->n[i].inst != inst) i++;
        mk = -1;
        mo = 0;
        for (k = 0; k < na; k++)
            if (mk < 0 || x->n[act[k]].off < mo) { mk = k; mo = x->n[act[k]].off; }
        if (mk >= 0 && (i >= x->count || mo <= x->n[i].on || na == MAX_ACT)) {
            const struct mnote *m = &x->n[act[mk]];
            delta(w, i < x->count && mo > x->n[i].on ? x->n[i].on : mo);   /* full: cut early */
            put(w, 0x80 | ch); put(w, m->note); put(w, 0);
            act[mk] = act[--na];
            continue;
        }
        if (i >= x->count) break;
        delta(w, x->n[i].on);
        put(w, 0x90 | ch); put(w, x->n[i].note); put(w, x->n[i].vel);
        act[na++] = i++;
    }
    delta(w, x->end);
    put(w, 0xff); put(w, 0x2f); put(w, 0);
}

/* the track chunk: counted first, then written */
static void chunk(struct wr *w, const struct trk_song *s, const char *title, const struct col *x,
                  int inst, int ch, const char *name)
{
    static struct wr c;               /* only counts: f = 0 */
    memset(&c, 0, sizeof c);
    if (inst < 0) conductor(&c, s, title, x->end);
    else inst_track(&c, x, inst, ch, name);
    put(w, 'M'); put(w, 'T'); put(w, 'r'); put(w, 'k');
    put32(w, c.n);
    if (inst < 0) conductor(w, s, title, x->end);
    else inst_track(w, x, inst, ch, name);
}

int midi_export(const char *path, const struct trk_song *s, const char *title,
                const char *(*name)(void *ctx, int inst), void *ctx, int *full)
{
    static struct trk_player pl;
    static struct wr w;
    static uint8_t ok[256], used[256];
    struct col x;
    uint32_t spb = s->spb < 1 ? 1 : s->spb > 8 ? 8 : s->spb;
    int i, ntrk = 1, k;

    *full = 0;
    for (i = 0; i < 256; i++) { ok[i] = name(ctx, i) != 0; used[i] = 0; }
    x.n = dm_alloc(MAX_NOTES * sizeof *x.n);
    if (!x.n) return -2;
    x.count = x.full = 0;
    x.ok = ok;
    x.end = ((uint32_t)(s->length ? s->length : 1) * MIDI_PPQ + spb - 1) / spb;

    trk_play_init(&pl, s, (uint32_t)(s->bpm < 20 ? 20 : s->bpm > 300 ? 300 : s->bpm) * MIDI_PPQ / 60);
    trk_play_start(&pl);
    trk_play_process(&pl, x.end, collect, &x);     /* one pass, in one block */
    *full = x.full;

    for (i = 0; i < x.count; i++)
        if (!used[x.n[i].inst]) { used[x.n[i].inst] = 1; ntrk++; }

    memset(&w, 0, sizeof w);
    w.f = dmf_open(path, DMF_WRITE);
    if (!w.f) { dm_free(x.n); return -1; }
    put(&w, 'M'); put(&w, 'T'); put(&w, 'h'); put(&w, 'd');
    put32(&w, 6);
    put(&w, 0); put(&w, 1);                        /* format 1 */
    put(&w, ntrk >> 8); put(&w, ntrk & 255);
    put(&w, MIDI_PPQ >> 8); put(&w, MIDI_PPQ & 255);
    chunk(&w, s, title, &x, -1, 0, 0);
    for (i = 0, k = 0; i < 256; i++) {
        int ch;
        if (!used[i]) continue;
        ch = k++ % 15;
        if (ch >= 9) ch++;                         /* not channel 10 (GM drums) */
        chunk(&w, s, title, &x, i, ch, name(ctx, i));
    }
    flush(&w);
    dmf_close(w.f);
    i = x.count;
    dm_free(x.n);
    return w.err ? -1 : i;
}
