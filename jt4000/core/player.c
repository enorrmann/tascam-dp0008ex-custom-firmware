/*
 * Player: what turns key presses into notes, in the audio context.
 *   keys     pads (or anything posting JC_KEY_*), with chord memory: one key
 *            plays the stored chord shape from its note
 *   arp      up / down / up-down / random / as played, 1..4 octaves, rate
 *            from 1/4 to 1/32 (triplets), gate, latch, swing
 *   seq      step sequencer (JT_SEQS slots of up to 64 steps: note, rest,
 *            tie, accent), keys can transpose it while it plays
 *   clock    one tempo (bpm) for both, sample accurate: the render is cut
 *            at every step and gate edge
 * The UI posts commands (jt_post, lock-free single producer ring); the
 * render drains them at the start of each block.
 */
#include <string.h>
#include "jt.h"
#include "dsplib.h"
#include "silence.h"

#define QN 64
#define KEYS 16
#define POOL 64

static struct {
    struct jt_global *g;
    struct jt_seq *seqs;
    uint32_t q[QN];
    volatile uint32_t qh, qt;
    uint8_t keys[KEYS], nkeys;                 /* held, in press order */
    uint8_t kn[KEYS][JT_CHORD_MAX], kc[KEYS];  /* the notes each held key sounds (direct play) */
    uint8_t latch[KEYS], nlatch;               /* arp latch: the keys of the last chord */
    /* arpeggiator */
    uint8_t arp_run;
    int32_t arp_t, arp_off;                    /* Q8 frames to the next step / gate off, < 0 = none */
    int16_t arp_note;
    uint32_t arp_step;
    uint8_t pool_n;
    /* sequencer */
    volatile uint8_t seq_run;
    volatile int8_t seq_pos;
    int32_t seq_t, seq_off;
    uint8_t seq_notes[JT_CHORD_MAX], seq_nn;
    int8_t transpose;
    uint32_t seq_step;
    uint32_t rng;
} PL;

static const uint8_t scales[SC_COUNT][13] = {   /* count, intervals */
    { 12, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 },
    { 7, 0, 2, 4, 5, 7, 9, 11 },
    { 7, 0, 2, 3, 5, 7, 8, 10 },
    { 7, 0, 2, 3, 5, 7, 9, 10 },
    { 7, 0, 2, 4, 5, 7, 9, 10 },
    { 7, 0, 2, 3, 5, 7, 8, 11 },
    { 5, 0, 2, 4, 7, 9 },
    { 5, 0, 3, 5, 7, 10 },
    { 6, 0, 3, 5, 6, 7, 10 },
};

int jt_pad_note(const struct jt_global *g, int pad)
{
    const uint8_t *s = scales[g->scale < SC_COUNT ? g->scale : 0];
    int n = s[0], note = 48 + 12 * g->octave + g->root + 12 * (pad / n) + s[1 + pad % n];
    return note < 0 ? 0 : note > 127 ? 127 : note;
}

void jt_player_init(struct jt_global *g, struct jt_seq *seqs)
{
    memset(&PL, 0, sizeof PL);
    PL.g = g;
    PL.seqs = seqs;
    PL.arp_note = -1;
    PL.seq_pos = -1;
    PL.arp_off = PL.seq_off = -1;
    PL.rng = 0x51f15e;
    jt_engine_global(g);
}

int jt_post(int cmd, int arg)
{
    uint32_t h = PL.qh, n = (h + 1) % QN;
    if (n == PL.qt) return -1;                  /* full */
    PL.q[h] = (uint32_t)cmd | (uint32_t)(arg & 0xffff) << 8;
    PL.qh = n;
    return 0;
}

int jt_seq_playing(void) { return PL.seq_run; }
int jt_seq_pos(void) { return PL.seq_run ? PL.seq_pos : -1; }
int jt_arp_count(void) { return PL.arp_run ? PL.pool_n : 0; }

/* ---------------------------------------------------------------- */
static int chord_of(int note, uint8_t *out)
{
    const struct jt_global *g = PL.g;
    int i, n = 0;
    if (!g->chord_on) {
        out[0] = (uint8_t)note;
        return 1;
    }
    for (i = 0; i < g->chord_n && i < JT_CHORD_MAX; i++) {
        int x = note + (i ? g->chord[i] : 0);
        if (x >= 0 && x <= 127) out[n++] = (uint8_t)x;
    }
    return n;
}

/* step length in Q8 frames */
static int32_t step_len(int rate, uint32_t step)
{
    static const uint8_t div[RT_COUNT] = { 1, 2, 3, 4, 6, 8 };
    const struct jt_global *g = PL.g;
    uint32_t q = (uint32_t)dsp_rate() * 60u * 256u / g->bpm;      /* quarter note */
    int32_t l = (int32_t)(q / div[rate < RT_COUNT ? rate : RT_16]);
    if (g->swing > 50) {                                          /* longer even steps */
        int32_t a = l / 50 * g->swing;
        l = (step & 1) ? 2 * l - a : a;
    }
    return l;
}

/* the arpeggio's notes (sorted, every octave; as played for AM_ORDER) */
static int arp_pool(uint8_t *pool)
{
    const struct jt_global *g = PL.g;
    const uint8_t *k = g->arp_latch ? PL.latch : PL.keys;
    int nk = g->arp_latch ? PL.nlatch : PL.nkeys, n = 0, i, j, o;
    uint8_t base[KEYS * JT_CHORD_MAX];
    int nb = 0;
    for (i = 0; i < nk; i++) {
        uint8_t c[JT_CHORD_MAX];
        int m = chord_of(k[i], c);
        for (j = 0; j < m; j++) {
            int dup = 0, t;
            for (t = 0; t < nb; t++) dup |= base[t] == c[j];
            if (!dup && nb < (int)sizeof base) base[nb++] = c[j];
        }
    }
    if (g->arp_mode != AM_ORDER)                                  /* sort */
        for (i = 1; i < nb; i++)
            for (j = i; j > 0 && base[j - 1] > base[j]; j--) {
                uint8_t t = base[j];
                base[j] = base[j - 1];
                base[j - 1] = t;
            }
    for (o = 0; o < g->arp_oct; o++)
        for (i = 0; i < nb && n < POOL; i++)
            if (base[i] + 12 * o <= 127) pool[n++] = (uint8_t)(base[i] + 12 * o);
    return n;
}

static void arp_stop(void)
{
    if (PL.arp_note >= 0) jt_voice_off(PL.arp_note);
    PL.arp_note = -1;
    PL.arp_run = 0;
    PL.arp_off = -1;
    PL.pool_n = 0;
}

static void arp_tick(void)
{
    const struct jt_global *g = PL.g;
    uint8_t pool[POOL];
    int n = arp_pool(pool), idx;
    int32_t len;
    PL.pool_n = (uint8_t)n;
    if (PL.arp_note >= 0) jt_voice_off(PL.arp_note);
    PL.arp_note = -1;
    if (!n) {
        arp_stop();
        return;
    }
    switch (g->arp_mode) {
    case AM_DOWN:   idx = n - 1 - (int)(PL.arp_step % n); break;
    case AM_UPDOWN:
        if (n == 1) idx = 0;
        else {
            int per = 2 * n - 2, s = (int)(PL.arp_step % per);
            idx = s < n ? s : per - s;
        }
        break;
    case AM_RANDOM: idx = (int)(dsp_rand(&PL.rng) % n); break;
    default:        idx = (int)(PL.arp_step % n); break;
    }
    PL.arp_note = pool[idx];
    jt_voice_on(PL.arp_note, 0);
    len = step_len(g->arp_rate, PL.arp_step);
    PL.arp_t += len;
    PL.arp_off = g->arp_gate >= 100 ? -1 : (int32_t)((len >> 7) * g->arp_gate / 100) << 7;
    if (PL.arp_off == 0) PL.arp_off = 256;
    PL.arp_step++;
}

/* ---------------------------------------------------------------- */
static void seq_notes_off(void)
{
    int i;
    for (i = 0; i < PL.seq_nn; i++) jt_voice_off(PL.seq_notes[i]);
    PL.seq_nn = 0;
}

static void seq_tick(void)
{
    const struct jt_seq *s = &PL.seqs[PL.g->seq_sel % JT_SEQS];
    int len = s->len >= 1 && s->len <= JT_SEQ_STEPS ? s->len : 16, pos, v, nx, i;
    int32_t l;
    pos = (PL.seq_pos + 1) % len;
    PL.seq_pos = (int8_t)pos;
    v = s->step[pos];
    nx = s->step[(pos + 1) % len];
    if (v != SQ_TIE) seq_notes_off();
    if (v >= 2) {
        uint8_t c[JT_CHORD_MAX];
        int note = v + PL.transpose, m;
        if (note < 0) note = 0;
        if (note > 127) note = 127;
        m = chord_of(note, c);
        for (i = 0; i < m; i++) {
            jt_voice_on(c[i], s->acc[pos]);
            PL.seq_notes[i] = c[i];
        }
        PL.seq_nn = (uint8_t)m;
    }
    l = step_len(s->rate, PL.seq_step);
    PL.seq_t += l;
    if (PL.seq_nn && nx != SQ_TIE && s->gate < 100) {
        PL.seq_off = (int32_t)((l >> 7) * (s->gate ? s->gate : 60) / 100) << 7;
        if (PL.seq_off == 0) PL.seq_off = 256;
    } else PL.seq_off = -1;
    PL.seq_step++;
}

static void seq_start(void)
{
    seq_notes_off();
    PL.seq_run = 1;
    PL.seq_pos = -1;
    PL.seq_t = 0;
    PL.seq_off = -1;
    PL.seq_step = 0;
    PL.transpose = 0;
}

static void seq_stop(void)
{
    seq_notes_off();
    PL.seq_run = 0;
    PL.seq_pos = -1;
    PL.seq_off = -1;
}

/* ---------------------------------------------------------------- */
static void key_on(int note, int accent)
{
    const struct jt_global *g = PL.g;
    int i;
    if (PL.seq_run && g->seq_transpose) {               /* the key transposes the sequence */
        PL.transpose = (int8_t)(note - jt_pad_note(g, 0));
        return;
    }
    for (i = 0; i < PL.nkeys; i++)
        if (PL.keys[i] == note) return;
    if (PL.nkeys >= KEYS) return;
    if (g->arp_on) {
        if (g->arp_latch && PL.nkeys == 0) PL.nlatch = 0;   /* a new chord replaces the latched one */
        if (PL.nlatch < KEYS) PL.latch[PL.nlatch++] = (uint8_t)note;
        PL.keys[PL.nkeys] = (uint8_t)note;
        PL.kc[PL.nkeys] = 0;
        PL.nkeys++;
        if (!PL.arp_run) {                               /* starts at once, on the beat of the press */
            PL.arp_run = 1;
            PL.arp_step = 0;
            PL.arp_t = 0;
        }
        return;
    }
    PL.keys[PL.nkeys] = (uint8_t)note;
    PL.kc[PL.nkeys] = (uint8_t)chord_of(note, PL.kn[PL.nkeys]);
    for (i = 0; i < PL.kc[PL.nkeys]; i++) jt_voice_on(PL.kn[PL.nkeys][i], accent);
    PL.nkeys++;
}

static void key_off(int note)
{
    int i, j;
    for (i = 0; i < PL.nkeys; i++)
        if (PL.keys[i] == note) break;
    if (i == PL.nkeys) return;
    for (j = 0; j < PL.kc[i]; j++) jt_voice_off(PL.kn[i][j]);
    memmove(PL.keys + i, PL.keys + i + 1, PL.nkeys - i - 1);
    memmove(PL.kc + i, PL.kc + i + 1, PL.nkeys - i - 1);
    memmove(PL.kn + i, PL.kn + i + 1, (PL.nkeys - i - 1) * sizeof PL.kn[0]);
    PL.nkeys--;
}

static void all_off(void)
{
    PL.nkeys = 0;
    PL.nlatch = 0;
    arp_stop();
    jt_voices_release();
}

void jt_player_block(uint32_t frames)
{
    (void)frames;
    while (PL.qt != PL.qh) {
        uint32_t c = PL.q[PL.qt];
        int arg = (int)(c >> 8) & 0xffff;
        PL.qt = (PL.qt + 1) % QN;
        switch (c & 0xff) {
        case JC_KEY_ON:    key_on(arg & 127, arg >> 7 & 1); break;
        case JC_KEY_OFF:   key_off(arg & 127); break;
        case JC_NOTE_ON:   jt_voice_on(arg & 127, arg >> 7 & 1); break;
        case JC_NOTE_OFF:  jt_voice_off(arg & 127); break;
        case JC_ALL_OFF:   all_off(); seq_stop(); break;
        case JC_PANIC:     all_off(); seq_stop(); jt_voices_kill(); break;
        case JC_SEQ_PLAY:  seq_start(); break;
        case JC_SEQ_STOP:  seq_stop(); break;
        case JC_ARP_CLEAR: PL.nlatch = 0; if (!PL.nkeys) arp_stop(); break;
        }
    }
    if (!PL.g->arp_on && PL.arp_run) {                  /* arp switched off */
        arp_stop();
        PL.nkeys = 0;
        PL.nlatch = 0;
    }
    if (PL.arp_run && !PL.g->arp_latch && !PL.nkeys) arp_stop();
}

static uint32_t frames_to(int32_t t) { return t <= 0 ? 0 : (uint32_t)(t + 255) >> 8; }

int jt_render(int32_t *lr, int32_t *send, uint32_t frames)
{
    uint32_t pos = 0;
    snd_pieces sp = SND_PIECES;
    jt_player_block(frames);
    while (pos < frames) {
        uint32_t n = frames - pos, f;
        int32_t q;
        if (PL.arp_run) {
            if ((f = frames_to(PL.arp_t)) < n) n = f;
            if (PL.arp_off >= 0 && (f = frames_to(PL.arp_off)) < n) n = f;
        }
        if (PL.seq_run) {
            if ((f = frames_to(PL.seq_t)) < n) n = f;
            if (PL.seq_off >= 0 && (f = frames_to(PL.seq_off)) < n) n = f;
        }
        if (n) {
            snd_piece(&sp, lr, send, pos, n, jt_engine_render(lr + 2 * pos, send ? send + 2 * pos : 0, n));
            pos += n;
            q = (int32_t)(n << 8);
            if (PL.arp_run) {
                PL.arp_t -= q;
                if (PL.arp_off >= 0) PL.arp_off = PL.arp_off > q ? PL.arp_off - q : 0;
            }
            if (PL.seq_run) {
                PL.seq_t -= q;
                if (PL.seq_off >= 0) PL.seq_off = PL.seq_off > q ? PL.seq_off - q : 0;
            }
        }
        /* events due now */
        if (PL.arp_run && PL.arp_off == 0) {
            if (PL.arp_note >= 0) jt_voice_off(PL.arp_note);
            PL.arp_note = -1;
            PL.arp_off = -1;
        }
        if (PL.arp_run && PL.arp_t <= 0) arp_tick();
        if (PL.seq_run && PL.seq_off == 0) {
            seq_notes_off();
            PL.seq_off = -1;
        }
        if (PL.seq_run && PL.seq_t <= 0) seq_tick();
    }
    return snd_done(&sp);
}
