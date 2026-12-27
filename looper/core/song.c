/* SPDX-License-Identifier: MIT
 * LOOPER: SONG.BIN and the takes' WAV header (song.h). */
#include <string.h>
#include "song.h"
#include "mfx.h"

static uint8_t *w16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; return p + 2; }
static uint8_t *w32(uint8_t *p, uint32_t v) { return w16(w16(p, v >> 16), v & 0xffffu); }
static uint32_t r16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t r32(const uint8_t *p) { return r16(p) << 16 | r16(p + 2); }
static void le32(uint8_t *p, uint32_t v) { int i; for (i = 0; i < 4; i++, v >>= 8) p[i] = (uint8_t)v; }
static uint32_t rl32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

void song_new(song_t *s)
{
    int i;
    memset(s, 0, sizeof *s);
    s->bpm10 = 1200;
    s->beats = 4;
    s->next_id = 1;
    for (i = 0; i < LP_TR; i++) s->t[i].pan = 64;
}

int bars_step(uint32_t bars) { int i = 0; while (i < LP_RECSTEPS && bars >> i) i++; return i; }

int song_empty(const song_t *s)
{
    int i;
    for (i = 0; i < LP_TR; i++) if (s->t[i].cur.id) return 0;
    return 1;
}

#define TAKE_B 18
#define INS_B  14
static uint8_t *w_take(uint8_t *p, const take_t *t)
{
    p = w32(w16(w16(p, t->id), t->bars), t->len);
    *p++ = t->beats;
    *p++ = t->fit;
    return w16(w32(w16(p, t->sid), t->slen), t->sfx);
}
uint16_t ins_key(const ins_t *i)
{
    uint32_t h = 2166136261u, k;
    if (!i->type || !i->on) return 0;
    h = (h ^ i->type) * 16777619u;
    for (k = 0; k < 6; k++) h = (h ^ (uint16_t)i->v[k]) * 16777619u;
    h = (h ^ h >> 16) & 0xffffu;
    return (uint16_t)(h ? h : 1u);
}
/* whole bars, a power of two of them, of a tempo there is (or a sample's: at 40 one that is 1.4 bars long, at 48 kHz) */
int take_ok(uint32_t len, uint32_t bars, uint32_t beats)
{
    return bars && !(bars & (bars - 1u)) && beats >= 1 && beats <= LP_MAXBEATS && len <= LP_MAXFR && !(len % bars) &&
           len / bars >= lp_bar_frames(LP_BPM_MAX, beats) / 2u && len / bars <= lp_bar_frames(LP_BPM_MIN, beats) * 8u / 5u;
}
static const uint8_t *r_take(const uint8_t *p, take_t *t, uint32_t beats)   /* beats: a song before 12-26, all its takes'; 0: in it */
{
    memset(t, 0, sizeof *t);
    t->id = (uint16_t)r16(p);
    t->bars = (uint16_t)r16(p + 2);
    t->len = r32(p + 4);
    p += 8;
    t->beats = (uint8_t)beats;
    if (!beats) {
        t->beats = p[0];
        t->fit = p[1] <= FIT_CUT ? p[1] : FIT_REPITCH;
        t->sid = (uint16_t)r16(p + 2);
        t->slen = r32(p + 4);
        t->sfx = (uint16_t)r16(p + 8);
        p += TAKE_B - 8;
        if (!(t->sid & ID_S) || !take_ok(t->slen, t->bars, t->beats)) t->sid = 0, t->slen = 0, t->sfx = 0;
    }
    if (!t->id || t->id > ID_MAX || !take_ok(t->len, t->bars, t->beats)) memset(t, 0, sizeof *t);
    return p;
}

int song_pack(const song_t *s, uint8_t *b)
{
    uint8_t *p = b;
    int i, k, n = s->fxn <= SONG_FX ? s->fxn : 0;
    memcpy(p, "LPS2", 4);
    p = w16(w16(p + 4, s->bpm10), s->next_id);
    *p++ = s->beats;
    *p++ = (uint8_t)bars_step(s->rec_bars);
    for (i = 0; i < LP_TR; i++) {
        p = w_take(w_take(p, &s->t[i].cur), &s->t[i].prev);
        *p++ = s->t[i].mute;
        *p++ = s->t[i].pan;
        *p++ = s->t[i].ins.type;
        *p++ = (uint8_t)(s->t[i].ins.on | s->t[i].ins.frz << 1);
        for (k = 0; k < 6; k++) p = w16(p, (uint16_t)s->t[i].ins.v[k]);
    }
    p = w16(p, (uint32_t)n);
    memcpy(p, s->fx, (size_t)n);
    return (int)(p - b) + n;
}

int song_unpack(song_t *s, const uint8_t *b, int n)
{
    const uint8_t *p = b + 10;
    int i, k, old = n >= 4 && !memcmp(b, "LPS1", 4);
    song_new(s);
    if (n < 10 + LP_TR * (old ? 18 : 2 * TAKE_B + 2 + INS_B) + 2 || (!old && memcmp(b, "LPS2", 4))) return -1;
    s->bpm10 = (uint16_t)r16(b + 4);
    s->next_id = (uint16_t)r16(b + 6);
    s->beats = b[8];
    s->rec_bars = b[9] && b[9] <= LP_RECSTEPS ? (uint16_t)(1u << (b[9] - 1)) : 0;
    if (s->bpm10 < LP_BPM_MIN || s->bpm10 > LP_BPM_MAX || s->beats < 1 || s->beats > LP_MAXBEATS) { song_new(s); return -1; }
    for (i = 0; i < LP_TR; i++) {
        strk_t *t = &s->t[i];
        p = r_take(r_take(p, &t->cur, old ? s->beats : 0), &t->prev, old ? s->beats : 0);
        if (t->cur.beats != s->beats) memset(&t->cur, 0, sizeof t->cur);
        t->mute = *p++ != 0;
        t->pan = *p++;
        if (t->pan > 127) t->pan = 64;
        if (!old) {
            if (p[0] < MFX_N) {
                t->ins.type = p[0];
                t->ins.on = p[1] & 1u;
                t->ins.frz = p[1] >> 1 & 1u;
                for (k = 0; k < 6; k++) t->ins.v[k] = (int16_t)r16(p + 2 + 2 * k);
                mfx_check(t->ins.type, t->ins.v);
            }
            p += INS_B;
        }
        for (k = 0; k < 4; k++) {
            uint32_t id = (k < 2 ? k ? t->cur.sid : t->cur.id : k & 1 ? t->prev.sid : t->prev.id) & ID_MAX;
            if (id >= s->next_id) s->next_id = (uint16_t)(id + 1u);
        }
    }
    if (!s->next_id || s->next_id > ID_MAX) s->next_id = 1;
    i = (int)r16(p);
    p += 2;
    if (i <= SONG_FX && (int)(p - b) + i <= n) {
        s->fxn = (uint16_t)i;
        memcpy(s->fx, p, (size_t)i);
    }
    return 0;
}

uint32_t take_lead(const uint8_t *h)
{
    uint32_t l = rl32(h + 48);
    return memcmp(h + 44, "LEAD", 4) || l < LP_SEAM || l > LP_PRE ? LP_SEAM : l;
}

uint32_t take_rate(const uint8_t *h) { return rl32(h + 24); }

void take_header(uint8_t *h, uint32_t frames, uint32_t lead, uint32_t rate)
{
    uint32_t n = frames * 4u;
    memcpy(h, "RIFF", 4);
    le32(h + 4, TAKE_HDR - 8u + n);
    memcpy(h + 8, "WAVEfmt ", 8);
    le32(h + 16, 16);
    le32(h + 20, 2u << 16 | 1u);           /* PCM, stereo */
    le32(h + 24, rate);
    le32(h + 28, rate * 4u);
    le32(h + 32, 16u << 16 | 4u);
    memcpy(h + 36, "JUNK", 4);
    le32(h + 40, TAKE_HDR - 44u - 8u);
    memcpy(h + 44, "LEAD", 4);
    le32(h + 48, lead);
    memcpy(h + TAKE_HDR - 8u, "data", 4);
    le32(h + TAKE_HDR - 4u, n);
}

uint32_t take_frames(const uint8_t *h, uint32_t size)
{
    if (size <= TAKE_HDR || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVEfmt ", 8) || rl32(h + 20) != (2u << 16 | 1u) ||
        (rl32(h + 24) != LP_SR && rl32(h + 24) != 48000u) || memcmp(h + 36, "JUNK", 4) || rl32(h + 40) != TAKE_HDR - 52u) return 0;
    return (size - TAKE_HDR) / 4u;
}
