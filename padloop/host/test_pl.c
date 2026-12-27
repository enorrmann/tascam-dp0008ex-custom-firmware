/* PADLOOP host tests: the engine (core/) on the PC, the C models in place of the EMAC loops (the same words: the
 * unit's boot check and tools/bench/span_check.sh hold them to it).  Each test says what it checks and stops at the
 * first failure; `make run` runs them all (ASan + UBSan) and writes the golden renders into out/ (listen to them).
 *
 *   voice     a pad at its pitch: the output is the sample x the gain, word for word (the staging, the 1:1 loop)
 *   reverse   the sample backwards, word for word (a negative step through the loop)
 *   pitch     +12 semitones: every second frame;  speed 50 %: twice as long
 *   loop      forward from the loop point; forward and back: turns at both ends
 *   gate      a gate pad stops when let go (a release ramp), a one-shot ignores a second press
 *   mgroup    a mute group: a hit stops the other pad of its group
 *   seq       a pattern's hits land on the frames the tempo gives (impulses: exact frames); its loop; queueing
 *   roll      ROLL 1/16: a hit at once, then every 1/16 on the clock's grid
 *   record    pattern recording: the render's hits come back (pl_rec_get) with their ticks
 *   looper    a free loop of the mix: its playback is the capture, then overdub, undo, redo
 *   loopodd   a loop whose length is not a block multiple (the wrap mid-block, the SDRAM by lines): the capture, the
 *             playback x play level, an overdub (feedback, rec level) and its undo, word for word
 *   skipback  the last frames of the mix come back (the ring held still, read in two pieces)
 *   resample  REC from the mix: the take is the output (before the master)
 *   take      REC into a small ring emptied as the disk task does: the same frames; a stalled writer: frames lost, counted
 *   intake    REC from the input (stereo, mono; calls of odd sizes, the ring wrapping off the lines): the DC-blocked
 *             frames, word for word; the take ends at its length; REC from the mix in mono: (L + R) / 2
 *   stream    a pad streamed from a file (core/strm.c: its head, the reader's play order into a ring) gives the same
 *             words as the same pad in memory: forward, reverse, loops (forward, forward and back), pitch up and
 *             down, mono and stereo, regions off the cluster grid; without a head: the same, later by the blocks waited
 *   input     EXT SOURCE: the input heard after its measured lag, faded in
 *   mfx       every effect (core/mfxcf.c) at its defaults, its lowest, its highest and at random values: bounded, heard,
 *             its memory not left (ASan); Filter+Drive's low pass filters
 *   seqedit   quantize, insert order, gate lengths, double, erase (core/seq.c)
 *   smp       chop, attacks, tempo guess, normalize (core/smp.c)
 *   wav       WAV import at 8/11/22.05/32/44.1/48/88.2/96 kHz, 8/16/24/32-bit and float, mono and stereo: the length,
 *             the pitch (zero crossings), the level; read back as the unit does (wav_ours, wav_read_whole); the
 *             writers (wav_copy from memory and from a file, wav_write in two pieces): the same words
 *   sinc      the import's filter: a tone in the passband keeps its level, one above the new Nyquist is gone
 *             (48 kHz: the sinc; 44.1 kHz: a halving; 96 kHz: both)
 *   rsdot     the import's dot product (dsplib/rsdot.c) against a 64-bit sum
 *   demo      a beat: pads, a pattern, rolls, both buses' effects -> out/demo.wav
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include "pl.h"
#include "silence.h"
#include "mfx.h"
#include "mfxcf.h"
#include "seq.h"
#include "smp.h"
#include "wav.h"
#include "sfile.h"
#include "rsdot.h"
#include "mempool.h"
#include "cfint.h"
#include "plcheck.h"

#define SR ((int)PL_SR)
#define B  ((int)PL_BLK)

/* ---- the pool and the sequencer's memory on malloc ---- */
void *pool_alloc(uint32_t bytes) { return aligned_alloc(16, (bytes + 15u) & ~15u); }
void pool_free(void *p) { free(p); }
uint32_t pool_largest(void) { return 64u << 20; }
uint32_t pool_free_bytes(void) { return 64u << 20; }
void *seq_mem(uint32_t bytes) { return pool_alloc(bytes); }
void seq_mem_free(void *p) { free(p); }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; return; } } while (0)

/* ---- rendering ---- */
static int32_t *out;                      /* stereo, 24-bit, after pl_post */
static int32_t *pre;                      /* stereo, before pl_post (what render gave) */
static int out_n, out_cap;
static int packed;                        /* render(): pl_post writes the converter's words (t_packed) */

static void render(int frames)
{
    int32_t lr[2 * B], send[2 * B];
    int s;
    while (frames > 0) {
        if (out_n + B > out_cap) {
            out_cap = out_cap ? 2 * out_cap : SR * 8;
            out = realloc(out, (size_t)out_cap * 8);
            pre = realloc(pre, (size_t)out_cap * 8);
        }
        s = pl_render(lr, send, B);       /* (k2.1) 0: silence, nothing written (audio.h): zeros here */
        snd_fill(s, lr, send, B);
        memcpy(pre + 2 * out_n, lr, sizeof lr);
        if (packed) {                     /* (k2.2) the unit's way: the converter's words from the post's last loop */
            uint32_t pk[B];
            int r = pl_post(lr, pk, B, s), i;
            for (i = 0; i < B; i++) {     /* (kept as the two 16-bit words, in out's slots) */
                out[2 * (out_n + i)] = r ? (int16_t)(pk[i] >> 16) : 0;
                out[2 * (out_n + i) + 1] = r ? (int16_t)pk[i] : 0;
            }
            if (r && r != AUDIO_PACKED) packed = -1;   /* (it must say so: the kernel would pack lr) */
            out_n += B;
            frames -= B;
            continue;
        }
        snd_fill(pl_post(lr, 0, B, s), lr, 0, B);
        memcpy(out + 2 * out_n, lr, sizeof lr);
        out_n += B;
        frames -= B;
    }
}

static void fresh(void)
{
    pl_ctl_t *c;
    int k;
    pl_init();
    c = pl_ctl();
    c->master = 32767;
    c->send = 0;
    c->bpm10 = 1200;
    c->max_voices = 16;
    c->metro = PL_METRO_OFF;
    for (k = 0; k < MFX_NI; k++) { c->fx_on[k] = 0; c->fx_type[k] = MFX_BYPASS; c->fx_dirty[k] = 1; }
    out_n = 0;
}

/* an effect on, at its defaults, as the UI does it (its memory given if it needs some) */
static void fx_put(int k, int type)
{
    pl_ctl_t *c = pl_ctl();
    int i;
    uint32_t need;
    for (i = 0; i < MFX_NPAR; i++) c->fx_v[k][i] = i < mfx_np(type) ? (int16_t)mfx_def(type, i) : 0;
    c->fx_type[k] = (uint8_t)type;
    c->fx_on[k] = 1;
    c->fx_dirty[k] = 1;
    if ((need = pl_fx_need(k)) > pl_fx_have(k)) pl_fx_mem(k, pool_alloc(need), need);
}

static int16_t *mk(int frames, int stereo, int kind)
{
    int16_t *p = pool_alloc((uint32_t)(frames + (int)PL_PADF) * (stereo ? 4u : 2u));
    int i, ch = stereo ? 2 : 1;
    uint32_t r = 12345;
    for (i = 0; i < frames * ch; i++) {
        r = r * 1664525u + 1013904223u;
        switch (kind) {
        case 0: p[i] = (int16_t)(r >> 16); break;                          /* noise */
        case 1: p[i] = (int16_t)(i / ch * 7 % 30000 - 15000); break;       /* a ramp, frame-numbered */
        case 2: p[i] = i < ch ? 32767 : 0; break;                          /* an impulse */
        default: p[i] = (int16_t)(16000 * sin(2 * M_PI * 441.0 * (i / ch) / SR)); break;
        }
    }
    memset(p + frames * ch, 0, PL_PADF * (uint32_t)ch * 2u);
    return p;
}

static pl_smp_t smps[PL_NPAD];

static pl_pad_t *setpad(int i, int16_t *pcm, int frames, int stereo)
{
    pl_pad_t *p = pl_pad(i);
    pl_smp_t *s = &smps[i];
    memset(p, 0, sizeof *p);
    memset(s, 0, sizeof *s);
    s->pcm = pcm;
    s->frames = (uint32_t)frames;
    s->stereo = (uint8_t)stereo;
    s->users = 1;
    p->vol = 127;
    p->speed = 100;
    p->hold = 100;
    p->bus = PL_DRY;
    p->start = 0;
    p->end = (uint32_t)frames;
    p->smp = s;
    return p;
}

/* the voice's word for a sample s at full level, centre, through pl_post at master 32767 */
static int32_t model(int32_t s)
{
    int32_t v = (s * 32258) >> 7;         /* vg = 127^2 x 2 = 32258 (Q15), mix_gain */
    return cf_q15(v, 32767);
}

static void wav_out(const char *name, const int32_t *x, int n)
{
    char p[128];
    FILE *f;
    int16_t *b = malloc((size_t)n * 4);
    int i;
    uint32_t h[11];
    mkdir("out", 0777);
    snprintf(p, sizeof p, "out/%s", name);
    for (i = 0; i < 2 * n; i++) {
        int32_t v = x[i] >> 8;
        b[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    memcpy(h, "RIFF", 4);
    h[1] = 36 + (uint32_t)n * 4;
    memcpy(h + 2, "WAVEfmt ", 8);
    h[4] = 16;
    h[5] = 1u | 2u << 16;
    h[6] = (uint32_t)SR;
    h[7] = (uint32_t)SR * 4;
    h[8] = 4u | 16u << 16;
    memcpy(h + 9, "data", 4);
    h[10] = (uint32_t)n * 4;
    f = fopen(p, "wb");
    fwrite(h, 4, 11, f);                  /* (the PC: little-endian) */
    fwrite(b, 2, (size_t)n * 2, f);
    fclose(f);
    free(b);
}

/* ---------------------------------------------------------------- tests */
static void t_voice(void)
{
    int16_t *s = mk(3000, 0, 1);
    int i;
    fresh();
    setpad(0, s, 3000, 0);
    pl_pad_on(0, 127, 0);
    render(3200);
    for (i = 0; i < 3000; i++) {
        CHECK(out[2 * i] == model(s[i]) && out[2 * i + 1] == model(s[i]), "frame %d: %d %d, want %d", i, out[2 * i],
              out[2 * i + 1], model(s[i]));
    }
    for (; i < 3200; i++) CHECK(out[2 * i] == 0, "after the end, frame %d: %d", i, out[2 * i]);
    /* stereo: L and R their own */
    s = mk(1000, 1, 0);
    fresh();
    setpad(5, s, 1000, 1);
    pl_pad_on(5, 127, 0);
    render(1024);
    for (i = 0; i < 1000; i++)
        CHECK(out[2 * i] == model(s[2 * i]) && out[2 * i + 1] == model(s[2 * i + 1]), "stereo frame %d", i);
}

static void t_reverse(void)
{
    int16_t *s = mk(2000, 0, 1);
    int i;
    fresh();
    setpad(0, s, 2000, 0)->rev = 1;
    pl_pad_on(0, 127, 0);
    render(2048);
    for (i = 0; i < 2000; i++)
        CHECK(out[2 * i] == model(s[1999 - i]), "frame %d: %d, want %d", i, out[2 * i], model(s[1999 - i]));
    s = mk(700, 1, 0);
    fresh();
    setpad(0, s, 700, 1)->rev = 1;
    pl_pad(0)->start = 100;
    pl_pad(0)->end = 600;
    pl_pad_on(0, 127, 0);
    render(544);
    for (i = 0; i < 500; i++)
        CHECK(out[2 * i] == model(s[2 * (599 - i)]) && out[2 * i + 1] == model(s[2 * (599 - i) + 1]), "stereo %d", i);
    CHECK(out[2 * 500] == 0, "plays past its start");
}

static void t_pitch(void)
{
    int16_t *s = mk(4000, 0, 1);
    int i, last = 0;
    fresh();
    setpad(0, s, 4000, 0)->pitch = 12;
    pl_pad_on(0, 127, 0);
    render(2100);
    for (i = 0; i < 2000; i++) CHECK(out[2 * i] == model(s[2 * i]), "+12, frame %d", i);
    CHECK(out[2 * 2000] == 0, "+12 longer than half");
    fresh();
    setpad(0, s, 4000, 0)->speed = 50;
    pl_pad_on(0, 127, 0);
    render(8200);
    for (i = 0; i < 8200; i++)
        if (out[2 * i]) last = i;
    CHECK(last >= 7990 && last <= 8002, "speed 50 %%: ends at %d, want ~8000", last);
}

static void t_loop(void)
{
    int16_t *s = mk(1000, 0, 1);
    int i;
    pl_pad_t *p;
    fresh();
    p = setpad(0, s, 1000, 0);
    p->loop = PL_LOOP_ON;
    p->lpt = 400;
    pl_pad_on(0, 127, 0);
    render(2400);
    for (i = 0; i < 2400; i++) {
        int k = i < 1000 ? i : 400 + (i - 1000) % 600;
        CHECK(out[2 * i] == model(s[k]), "loop frame %d (source %d)", i, k);
    }
    fresh();
    p = setpad(0, s, 1000, 0);
    p->loop = PL_LOOP_PP;
    p->lpt = 0;
    pl_pad_on(0, 127, 0);
    render(4000);
    for (i = 0; i < 4000; i++) {          /* 0..999, 999..0, 0..999 */
        int ph = i % 2000, k = ph < 1000 ? ph : 1999 - ph;
        int32_t a = out[2 * i], w = model(s[k]);
        CHECK(abs(a - w) <= 2 * abs(model(s[k ? k - 1 : 0]) - w) + 8, "fwd+back frame %d: %d want ~%d", i, a, w);
    }
    pl_pad_on(0, 127, 0);                 /* a press stops a loop */
    render(4000);
    CHECK(pl_voices() == 0, "a loop pad pressed again does not stop");
}

static void t_gate(void)
{
    int16_t *s = mk(SR * 2, 0, 3);
    int i;
    double e0 = 0, e1 = 0;
    fresh();
    setpad(0, s, SR * 2, 0)->gate = 1;
    pl_pad_on(0, 127, 0);
    render(SR / 4);
    pl_pad_off(0);
    render(SR / 4);
    for (i = SR / 4 - 2000; i < SR / 4; i++) e0 += (double)out[2 * i] * out[2 * i];
    for (i = SR / 4 + 500; i < SR / 2; i++) e1 += (double)out[2 * i] * out[2 * i];
    CHECK(e0 > 0 && e1 == 0, "gate: before %g after %g", e0, e1);
    CHECK(pl_voices() == 0, "gate: a voice left");
    fresh();
    setpad(0, s, SR * 2, 0)->oneshot = 1;
    pl_pad_on(0, 127, 0);
    render(SR / 2);
    pl_pad_on(0, 127, 0);
    render(B);
    CHECK(pl_voices() == 1, "one-shot: %d voices", pl_voices());
    for (i = SR / 2 - 100; i < SR / 2 + B; i++) CHECK(out[2 * i] == model(s[i]), "one-shot restarted at %d", i);
}

static void t_mgroup(void)
{
    int16_t *s = mk(SR, 0, 3);
    fresh();
    setpad(0, s, SR, 0)->mgrp = 1;
    setpad(1, s, SR, 0)->mgrp = 1;
    pl_pad_on(0, 127, 0);
    render(SR / 10);
    pl_pad_on(1, 127, 0);
    render(SR / 10);
    CHECK(pl_voices() == 1, "mute group: %d voices", pl_voices());
    CHECK(pl_playing(0) == 2, "mute group: pads %x", pl_playing(0));
}

/* the frame where tick t falls at bpm10 (as the engine: the first frame at or after it) */
static int tick_frame(uint32_t t, uint32_t bpm10)
{
    uint64_t num = (uint64_t)bpm10 * PL_PPQN, den = 600ull * PL_SR;
    return (int)((t * den + num - 1) / num);
}

static int onsets(int from, int to, int *at, int max)
{
    int i, n = 0;
    for (i = from; i < to && n < max; i++)
        if (out[2 * i] && (i == 0 || !out[2 * i - 2])) at[n++] = i;
    return n;
}

static void t_seq(void)
{
    int16_t *s = mk(64, 0, 2);
    pl_pat_t *p;
    pl_ev_t e;
    int at[64], n, i;
    uint32_t ticks[4] = { 0, 96, 216, 300 };
    fresh();
    setpad(3, s, 64, 0);
    pl_ctl()->bpm10 = 1337;               /* (a pattern goes at TEMPO SEL's tempo, not at one of its own: MANUAL.md) */
    p = pl_pat(7);
    p->bars = 1;
    p->beats = 4;
    p->bpm10 = 1337;
    memset(&e, 0, sizeof e);
    for (i = 0; i < 4; i++) {
        e.tick = ticks[i];
        e.pad = 3;
        e.vel = 127;
        e.pass = 0xff;
        CHECK(seq_insert(p, &e) >= 0, "insert");
    }
    pl_seq_play_now(7);
    render(tick_frame(384 * 2, 1337) + 64);
    n = onsets(0, tick_frame(384 * 2, 1337), at, 64);
    CHECK(n == 8, "%d hits in two bars, want 8", n);
    for (i = 0; i < 8; i++) {
        int want = tick_frame(ticks[i % 4] + 384u * (uint32_t)(i / 4), 1337);
        CHECK(at[i] == want, "hit %d at %d, want %d", i, at[i], want);
    }
    /* queueing: pattern 8 (one hit at its start) after this one's end */
    p = pl_pat(8);
    p->bars = 1;
    p->beats = 2;
    p->bpm10 = 1337;
    e.tick = 0;
    seq_insert(p, &e);
    out_n = 0;
    pl_seq_play(8);
    render(tick_frame(384 * 2, 1337));
    CHECK(pl_seq_playing() == 8, "queued pattern did not start (%d)", pl_seq_playing());
    pl_seq_stop();
    render(B * 4);
    CHECK(pl_seq_playing() < 0, "did not stop");
}

static void t_roll(void)
{
    int16_t *s = mk(64, 0, 2);
    int at[64], n, i, f0;
    fresh();
    setpad(2, s, 64, 0);
    render(B * 10);
    out_n = 0;
    pl_roll(2, 1);
    render(SR);
    pl_roll(2, 0);
    render(SR / 2);
    n = onsets(0, out_n, at, 64);
    CHECK(n >= 8, "roll: %d hits", n);
    CHECK(at[0] < B, "roll: the first hit at %d, not at once", at[0]);
    f0 = at[1];
    for (i = 2; i < n; i++) {
        int d = at[i] - at[i - 1], want = tick_frame(24, 1200);
        CHECK(abs(d - want) <= 1, "roll step %d: %d frames, want %d (from %d)", i, d, want, f0);
    }
    CHECK(at[n - 1] < SR + B, "roll went on after it stopped");
}

static void t_record(void)
{
    int16_t *s = mk(64, 0, 2);
    pl_rec_ev_t r;
    int k = 0;
    fresh();
    setpad(4, s, 64, 0);
    pl_pat(0)->bars = 1;
    pl_pat(0)->beats = 4;
    pl_pat(0)->bpm10 = 1200;
    pl_seq_play_now(0);
    pl_seq_rec(1, 0);
    render(tick_frame(100, 1200));
    pl_pad_on(4, 127, 0);
    render(B * 2);
    while (pl_rec_get(&r)) {
        CHECK(r.pat == 0 && r.pad == 4 && !r.off, "rec event");
        CHECK(r.tick >= 99 && r.tick <= 102, "rec tick %u", r.tick);
        k++;
    }
    CHECK(k == 1, "%d rec events", k);
}

static void t_looper(void)
{
    int16_t *s = mk(SR, 1, 0), *buf = pool_alloc(SR * 8), *undo = pool_alloc(SR * 8);
    pl_loop_info_t li;
    int i, L, start, o;
    fresh();
    pl_loop_set(buf, undo, SR * 2);
    setpad(0, s, SR, 1);
    pl_pad_on(0, 127, 0);
    render(B * 4);
    pl_loop_rec(0, 0, 0);                 /* free */
    start = out_n;
    render(B * 300);
    pl_loop_next();                       /* the end of the first pass: play */
    pl_loop_info(&li);
    L = (int)li.len;
    CHECK(li.st == LP_PLAY && L == B * 300, "loop: state %d len %d", li.st, L);
    pl_pad_stop(0);
    render(B * 4);                        /* (the pad's fade) */
    o = out_n;
    render(L + B * 4);
    pl_loop_info(&li);
    /* the playback: the capture of the pass (the mix as int16) x play 32767 >> 7, then the master */
    for (i = 0; i < L; i++) {
        int f = (int)((li.pos + (uint32_t)L - (uint32_t)(out_n - o - i) % (uint32_t)L) % (uint32_t)L);
        int32_t c = pre[2 * (start + f)] >> 8;
        int32_t w = cf_q15((c > 32767 ? 32767 : c < -32767 ? -32767 : c) * 32767 >> 7, 32767);
        CHECK(out[2 * (o + i)] == w, "loop frame %d (loop %d): %d want %d", i, f, out[2 * (o + i)], w);
    }
    /* overdub a pad on it, undo, redo */
    pl_pad_on(0, 127, 0);
    pl_loop_dub(1);
    render(L);
    pl_loop_dub(0);
    pl_pad_stop(0);
    render(B * 4);
    CHECK(pl_loop_undo(), "undo refused");
    render(B * 2);
    for (i = 0; i < 2 * L; i++)
        if (buf[i] != undo[i]) break;
    pl_loop_info(&li);
    CHECK(li.undone == 1, "not undone");
    CHECK(pl_loop_undo(), "redo refused");
    render(B * 2);
    pl_loop_info(&li);
    CHECK(li.undone == 0, "not redone");
}

static void t_skipback(void)
{
    int16_t *s = mk(SR * 2, 1, 0), *ring = pool_alloc(SR * 4 * 4), *d = pool_alloc(SR * 4);
    int i, n, end;
    fresh();
    pl_sb_set(ring, (uint32_t)SR * 4 / B * B, 0);
    setpad(0, s, SR * 2, 1);
    pl_pad_on(0, 127, 0);
    render(SR);
    end = out_n;
    {                                     /* the ring held: the oldest at a, to its end, then from its start */
        uint32_t a, k, len, first;
        const int16_t *r = pl_sb_hold((uint32_t)SR / 2, &a, &k, &len);
        first = len - a < k ? len - a : k;
        memcpy(d, r + 2 * a, first * 4);
        memcpy(d + 2 * first, r, (k - first) * 4);
        pl_sb_release();
        n = (int)k;
    }
    CHECK(n == SR / 2, "copy %d", n);
    for (i = 0; i < n; i++) {
        int32_t c = pre[2 * (end - n + i)] >> 8;
        c = c > 32767 ? 32767 : c < -32767 ? -32767 : c;
        CHECK(d[2 * i] == c, "skip back frame %d", i);
    }
}

static void t_resample(void)
{
    int16_t *s = mk(SR, 1, 3), *buf = pool_alloc(65536 * 4);
    int i, start;
    uint32_t n;
    fresh();
    setpad(0, s, SR, 1);
    pl_pad_on(0, 127, 0);
    render(B * 3);
    pl_rec_start(buf, 65536, (uint32_t)SR * 2, PL_SRC_MIX, 1, 0, PL_RS_NOW, 0, 4);
    start = out_n;
    render(SR / 2);
    n = pl_rec_stop();
    CHECK(n >= (uint32_t)SR / 2 - B, "resample: %u frames", n);
    for (i = 0; i < (int)n && i < SR / 2; i++) {
        int32_t c = pre[2 * (start + i)] >> 8;
        CHECK(buf[2 * i] == (c > 32767 ? 32767 : c < -32767 ? -32767 : c), "resample frame %d", i);
    }
}

static int32_t c16(int32_t x) { return x > 32767 ? 32767 : x < -32767 ? -32767 : x; }

/* a loop of 9604 frames, not a block multiple: each pass wraps at another point of the block */
static void t_loopodd(void)
{
    enum { L = 9604, PG = 20000, RG = 12000, FB = 25000 };   /* (lengths are 4-frame multiples: whole lines) */
    int16_t *s = mk(SR, 1, 0), *buf = pool_alloc(SR * 8), *undo = pool_alloc(SR * 8), *was = pool_alloc(L * 4);
    pl_loop_info_t li;
    int i, j, start, o, d0, nd;
    uint32_t p0;
    fresh();
    pl_loop_set(buf, undo, SR * 2);
    pl_loop_param(PG, RG, FB, PL_SRC_MIX);
    setpad(0, s, SR, 1);
    pl_pad(0)->loop = PL_LOOP_ON;
    pl_pad_on(0, 127, 0);
    render(B * 4);
    pl_loop_rec(L, 0, 0);
    start = out_n;
    render(L + B * 2);
    pl_loop_info(&li);
    CHECK(li.st == LP_PLAY && li.len == L, "loop: state %d len %u", li.st, li.len);
    for (i = 0; i < 2 * L; i++)           /* the pass: the capture */
        CHECK(buf[i] == c16(pre[2 * start + i] >> 8), "capture %d ch %d: %d want %d", i / 2, i & 1, buf[i],
              c16(pre[2 * start + i] >> 8));
    pl_pad_stop(0);
    render(B * 4);
    o = out_n;
    render(2 * L + B);                    /* two passes: the playback, x play level, then the master */
    pl_loop_info(&li);
    for (i = 0; i < 2 * L; i++) {
        int f = (int)((li.pos + (uint32_t)L - (uint32_t)(out_n - o - i) % (uint32_t)L) % (uint32_t)L);
        int32_t w = cf_q15(cf_q15(buf[2 * f] << 8, PG), 32767), wr = cf_q15(cf_q15(buf[2 * f + 1] << 8, PG), 32767);
        CHECK(out[2 * (o + i)] == w && out[2 * (o + i) + 1] == wr, "play frame %d (loop %d): %d %d want %d %d", i, f,
              out[2 * (o + i)], out[2 * (o + i) + 1], w, wr);
    }
    memcpy(was, buf, L * 4);              /* an overdub of 300 blocks (< one pass) over the pad */
    pl_pad_on(0, 127, 0);
    render(B * 2);
    pl_loop_info(&li);
    p0 = li.pos;
    pl_loop_dub(1);
    d0 = out_n;
    nd = (L / B) * B;
    render(nd);
    pl_loop_dub(0);
    render(B * 2);
    for (j = 0; j < L; j++) {
        int f = (int)((p0 + (uint32_t)j) % (uint32_t)L), c;
        for (c = 0; c < 2; c++) {
            int32_t want = j < nd ? c16(cf_q15(was[2 * f + c], FB) + cf_q15(c16(pre[2 * (d0 + j) + c] >> 8), RG))
                                  : was[2 * f + c];
            CHECK(buf[2 * f + c] == want, "dub %d (loop %d) ch %d: %d want %d", j, f, c, buf[2 * f + c], want);
            CHECK(j >= nd || undo[2 * f + c] == was[2 * f + c], "undo %d (loop %d) ch %d", j, f, c);
        }
    }
}

/* the input's take: the DC blocker's frames, given in calls of odd sizes, into a ring emptied as the disk task does */
static void t_intake(void)
{
    static const int CALL[] = { 37, 64, 5, 50, 1, 63, 22 };
    int16_t *ring = pool_alloc(1024 * 4), *got = pool_alloc(8192 * 4);
    int32_t in[2 * 64];
    int stereo, i, c, k, call;
    for (stereo = 1; stereo >= 0; stereo--) {
        const uint32_t MAX = 3001;
        uint32_t done = 0, n, fed = 0, r = 99;
        int32_t dx[2] = { 0, 0 }, dy[2] = { 0, 0 }, want[2];
        int ch = stereo ? 2 : 1;
        fresh();
        pl_ctl()->ext_gain = 32767;       /* (the take is at the input's LEVEL) */
        pl_rec_start(ring, 1024, MAX, PL_SRC_INPUT, stereo, PL_IN_STEREO, PL_RS_NOW, 0, 4);
        render(B);                        /* (it starts with the clock, in the render) */
        for (call = 0; pl_rec_on() && call < 1000; call++) {
            int m = CALL[call % 7];
            for (i = 0; i < m; i++)
                for (c = 0; c < 2; c++) {
                    r = r * 1664525u + 1013904223u;
                    in[2 * i + c] = (int32_t)(r >> 8) - (1 << 23) + (c ? 3000 << 8 : 0);
                }
            pl_input(in, (uint32_t)m);
            fed += (uint32_t)m;
            for (n = pl_rec_frames(); done < n; done++)
                memcpy(got + ch * done, ring + ch * (done & 1023u), (size_t)ch * 2u);
            pl_rec_done(done);
        }
        CHECK(!pl_rec_on() && pl_rec_frames() == MAX, "%s input take: %u frames, want %u", stereo ? "stereo" : "mono",
              pl_rec_frames(), MAX);
        CHECK(pl_rec_lost() == 0, "input take: %u lost", pl_rec_lost());
        r = 99;                           /* the model: the same input, the DC blocker of engine.c */
        for (k = 0; k < (int)MAX; k++) {
            for (c = 0; c < 2; c++) {
                int32_t x;
                r = r * 1664525u + 1013904223u;
                x = ((int32_t)(r >> 8) - (1 << 23) + (c ? 3000 << 8 : 0)) >> 8;
                dy[c] += ((x - dx[c]) << 8) - (dy[c] >> 8);
                dx[c] = x;
                want[c] = c16(dy[c] >> 8) * 32767 >> 15;
            }
            if (stereo) {
                CHECK(got[2 * k] == want[0] && got[2 * k + 1] == want[1], "stereo frame %d: %d %d want %d %d", k,
                      got[2 * k], got[2 * k + 1], want[0], want[1]);
            } else
                CHECK(got[k] == (want[0] + want[1]) >> 1, "mono frame %d: %d want %d", k, got[k], (want[0] + want[1]) >> 1);
        }
        (void)fed;
    }
    {                                     /* REC from the mix in mono: (L + R) / 2 of the capture */
        int16_t *sm = mk(SR, 1, 0), *mono = pool_alloc(65536 * 2);
        int start;
        uint32_t n2;
        fresh();
        setpad(0, sm, SR, 1);
        pl_pad_on(0, 127, 0);
        render(B * 3);
        pl_rec_start(mono, 65536, (uint32_t)SR, PL_SRC_MIX, 0, PL_IN_STEREO, PL_RS_NOW, 0, 4);
        start = out_n;
        render(SR / 4);
        n2 = pl_rec_stop();
        CHECK(n2 >= (uint32_t)SR / 4 - B, "mono take: %u frames", n2);
        for (i = 0; i < (int)n2 && i < SR / 4; i++) {
            int32_t a = c16(pre[2 * (start + i)] >> 8), b = c16(pre[2 * (start + i) + 1] >> 8);
            CHECK(mono[i] == (int16_t)((a + b) >> 1), "mono take frame %d: %d want %d", i, mono[i], (a + b) >> 1);
        }
    }
}

/* REC into a ring of 4096 frames, emptied every 8 blocks as the disk task does (pl_rec_done) */
static void t_take(void)
{
    int16_t *s = mk(SR, 1, 0), *ring = pool_alloc(4096 * 4), *got = pool_alloc((uint32_t)SR * 4);
    uint32_t done = 0, n, k;
    int i, start, blk = 0;
    fresh();
    setpad(0, s, SR, 1);
    pl_pad(0)->loop = PL_LOOP_ON;
    pl_pad_on(0, 127, 0);
    render(B * 3);
    pl_rec_start(ring, 4096, (uint32_t)SR / 2, PL_SRC_MIX, 1, 0, PL_RS_NOW, 0, 4);
    start = out_n;
    while (pl_rec_on() && blk++ < SR) {
        render(B);
        if (blk % 8 == 0 || !pl_rec_on()) {
            for (n = pl_rec_frames(); done < n; done++)
                memcpy(got + 2 * done, ring + 2 * (done & 4095u), 4);
            pl_rec_done(done);
        }
    }
    n = pl_rec_stop();
    for (; done < n; done++) memcpy(got + 2 * done, ring + 2 * (done & 4095u), 4);
    CHECK(n == (uint32_t)SR / 2, "take: %u frames, want %d", n, SR / 2);
    CHECK(pl_rec_lost() == 0, "take: %u lost", pl_rec_lost());
    for (i = 0; i < 2 * (int)n; i++) {   /* (both channels: noise, L and R apart) */
        int32_t c = pre[2 * start + i] >> 8;
        c = c > 32767 ? 32767 : c < -32767 ? -32767 : c;
        CHECK(got[i] == c, "take frame %d ch %d: %d, want %d", i / 2, i & 1, got[i], c);
    }
    pl_rec_start(ring, 4096, (uint32_t)SR, PL_SRC_MIX, 1, 0, PL_RS_NOW, 0, 4);   /* nobody writes it out: the ring fills */
    render(8192);
    k = pl_rec_frames();
    CHECK(k <= 4096 && k > 4096 - (uint32_t)B, "stalled: %u frames in the ring", k);
    CHECK(pl_rec_lost() >= 8192 - 4096 - (uint32_t)B, "stalled: %u lost", pl_rec_lost());
    pl_rec_stop();
}

/* ---- streamed pads (core/strm.c) ---- */
static uint32_t host_us(void) { return 0; }
static uint8_t *strm_mem;

/* the head proj.c makes: the region's first PL_HEAD frames in play order */
static int16_t *head_of(const int16_t *pcm, int stereo, const pl_pad_t *p)
{
    uint32_t ch = stereo ? 2u : 1u, n = p->end - p->start, k, c;
    int16_t *h;
    if (n > PL_HEAD) n = PL_HEAD;
    h = pool_alloc((n + PL_PADF) * ch * 2u);
    for (k = 0; k < n; k++)
        for (c = 0; c < ch; c++)
            h[k * ch + c] = p->rev ? pcm[(p->end - 1u - k) * ch + c] : pcm[(p->start + k) * ch + c];
    memset(h + n * ch, 0, PL_PADF * ch * 2u);
    return h;
}

struct scase { const char *what; int stereo, frames, kind; uint32_t start, end, lpt; int rev, loop, pitch, secs; };

/* 0 = the same words; with no head: the streamed one later by the blocks it waited */
static void strm_case(const struct scase *c, int with_head)
{
    int16_t *pcm = mk(c->frames, c->stereo, c->kind), *hd = 0;
    int32_t *ref;
    int n = c->secs * SR / B * B, i, d;
    pl_smp_t fs;
    pl_pad_t *p;
    pl_stats_t st;
    pl_strm_stats_t ss;
    sfile_t *fh;
    fresh();
    p = setpad(0, pcm, c->frames, c->stereo);
    p->start = c->start, p->end = c->end, p->lpt = c->lpt, p->rev = (uint8_t)c->rev, p->loop = (uint8_t)c->loop;
    p->pitch = (int8_t)c->pitch;
    pl_pad_on(0, 127, 0);
    render(n);
    ref = malloc((size_t)n * 8);
    memcpy(ref, out, (size_t)n * 8);
    CHECK(wav_write("out/strm.wav", pcm, (uint32_t)c->frames, 0, 0, c->stereo) == 0, "%s: write", c->what);
    CHECK((fh = sf_open("out/strm.wav")), "%s: open", c->what);
    fresh();
    pl_strm_setup(strm_mem, sf_read_le16, host_us);
    p = setpad(0, pcm, c->frames, c->stereo);
    p->smp = 0;
    memset(&fs, 0, sizeof fs);
    fs.fh = fh;
    fs.frames = (uint32_t)c->frames;
    fs.stereo = (uint8_t)c->stereo;
    fs.data_off = 44;
    fs.users = 1;
    p->start = c->start, p->end = c->end, p->lpt = c->lpt, p->rev = (uint8_t)c->rev, p->loop = (uint8_t)c->loop;
    p->pitch = (int8_t)c->pitch;
    if (with_head) {
        hd = head_of(pcm, c->stereo, p);
        p->head_n = p->end - p->start < PL_HEAD ? p->end - p->start : PL_HEAD;
        p->head_a = p->start;
        p->head_b = p->end;
        p->head_rev = p->rev;
        p->head = hd;
    }
    p->smp = &fs;
    pl_stats(&st);
    d = st.ss_wait;
    pl_pad_on(0, 127, 0);
    for (i = 0; i < n + 64 * B; i += B) {   /* the disk task: everything it can read, after each block */
        render(B);
        while (pl_strm_service())
            ;
    }
    pl_stats(&st);
    pl_strm_stats(&ss);
    d = (int)(st.ss_wait - (uint32_t)d) * B;
    if (with_head) CHECK(d == 0, "%s: waited %d frames with a head", c->what, d);
    CHECK(st.ss_under == 0, "%s: %u blocks ran out", c->what, st.ss_under);
    CHECK(ss.errors == 0, "%s: %u read errors", c->what, ss.errors);
    {   /* the same words, but:
         * - going backwards (REVERSE, the way back of forward and back) the frames are the same but read the other
         *   way: the interpolation's rounding may give one LSB of the sample apart (x the level: 252);
         * - at a seam (the end, a loop's wrap, a turn) the streamed voice's last frame leans toward the next frame in
         *   play order (the loop's start, the end frame again, zero), the one in memory toward the file's next frame:
         *   a frame or two apart, alone (the words on both sides the same) */
        int run = 0, bad = 0, lsb = 0, seams = 2, len = (int)(c->end - c->start);
        int back = c->rev || c->loop == PL_LOOP_PP;
        if (c->loop) seams += (int)((double)n * pow(2.0, c->pitch / 12.0) / (c->loop == PL_LOOP_PP ? len - (int)c->lpt + (int)c->start : (int)(c->end - (c->lpt > c->start ? c->lpt : c->start)))) + 2;
        for (i = 0; i + d < out_n && i < n; i++) {
            int32_t dl = out[2 * (i + d)] - ref[2 * i], dr = out[2 * (i + d) + 1] - ref[2 * i + 1];
            int same = !dl && !dr, near = back && abs(dl) <= 256 && abs(dr) <= 256;
            lsb += !same && near;
            same |= near;
            run = same ? 0 : run + 1;
            bad += !same;
            CHECK(run <= 2 && bad <= 2 * seams, "%s%s: frame %d: %d %d, in memory %d %d (%d apart, %d seams)", c->what,
                  with_head ? "" : " (no head)", i, out[2 * (i + d)], out[2 * (i + d) + 1], ref[2 * i], ref[2 * i + 1],
                  bad, seams);
        }
        printf("          %-22s%s: %5d frames, %d at a seam, %d an LSB apart\n", c->what, with_head ? "" : " (no head)",
               n, bad, lsb);
    }
    pl_kill(0);
    render(B * 4);
    while (pl_strm_service())
        ;
    CHECK(pl_strm_uses(&fs) == 0, "%s: a slot still on the sample", c->what);
    CHECK(!hd || pl_head_users(hd) == 0, "%s: a voice still on the head", c->what);
    pl_strm_setup(0, sf_read_le16, host_us);
    sf_close(fh);
    free(ref);
    pool_free(pcm);
    if (hd) pool_free(hd);
}

static void t_stream(void)
{
    static const struct scase C[] = {
        { "mono fwd", 0, 3 * 22050, 0, 0, 3 * 22050, 0, 0, PL_LOOP_OFF, 0, 4 },
        { "stereo fwd region +7", 1, 70000, 0, 1234, 60001, 0, 0, PL_LOOP_OFF, 7, 3 },
        { "stereo fwd +12", 1, 90000, 1, 3, 90000, 0, 0, PL_LOOP_OFF, 12, 3 },
        { "stereo rev -5", 1, 80000, 0, 5000, 70003, 0, 1, PL_LOOP_OFF, -5, 4 },
        { "mono rev", 0, 100000, 1, 17, 99999, 0, 1, PL_LOOP_OFF, 0, 5 },
        { "mono loop", 0, 50000, 0, 1000, 40000, 20000, 0, PL_LOOP_ON, 0, 5 },
        { "stereo loop +3", 1, 60000, 0, 777, 50000, 9000, 0, PL_LOOP_ON, 3, 5 },
        { "stereo pp", 1, 60000, 0, 100, 45000, 30000, 0, PL_LOOP_PP, 0, 6 },
        { "mono rev loop", 0, 70000, 0, 0, 65000, 0, 1, PL_LOOP_ON, -2, 6 },
        { "stereo rev pp", 1, 70000, 1, 500, 64000, 0, 1, PL_LOOP_PP, 5, 6 },
        { "short in head", 1, 3000, 0, 0, 3000, 0, 0, PL_LOOP_OFF, 0, 1 },
    };
    unsigned k;
    if (!strm_mem) strm_mem = aligned_alloc(16, (PL_STRM_MEM + 15u) & ~15u);
    for (k = 0; k < sizeof C / sizeof C[0]; k++) {
        int f0 = fails;
        strm_case(&C[k], 1);
        if (fails != f0) return;
        if (C[k].loop == PL_LOOP_OFF && C[k].end - C[k].start > PL_HEAD) strm_case(&C[k], 0);
        if (fails != f0) return;
    }
}

static void t_input(void)
{
    int32_t in[2 * 64];
    int i, k, first = -1;
    fresh();
    pl_ctl()->ext_on = 1;
    pl_ctl()->ext_bus = PL_DRY;
    pl_ctl()->ext_gain = 32767;
    pl_in_feed(1);
    for (k = 0; k < SR / B; k++) {        /* the input arrives as the kernel gives it: 5 blocks behind the render */
        for (i = 0; i < 64; i++) in[2 * i] = in[2 * i + 1] = (8000 << 8);
        if (k >= 5)
            for (i = 0; i < B; i += 64) pl_input(in, 64);   /* (64 frames a call at most: the kernel's) */
        render(B);
    }
    for (i = 0; i < out_n; i++)
        if (out[2 * i]) { first = i; break; }
    CHECK(first > 0 && first < SR / 2, "input heard from %d", first);
    CHECK(abs(out[2 * (out_n - 1)] - cf_q15(8000 << 8, 32767)) < 512, "input level %d", out[2 * (out_n - 1)]);
}

static void t_mfx(void)
{
    static int16_t scr[MFXR_SCRATCH / 2] __attribute__((aligned(16)));
    static int32_t x[2 * B];
    int t, var, i, k, a, z;
    uint32_t rs = 1;
    for (t = 1; t < MFX_N; t++)
        for (var = 0; var < 4; var++) {
            int16_t v[MFX_NPAR];
            uint32_t need, beat = 0;
            void *m = 0;
            int32_t pk = 0;
            double e = 0;
            mfxr_init(scr);
            for (i = 0; i < MFX_NPAR; i++) v[i] = i < mfx_np(t) ? (int16_t)mfx_def(t, i) : 0;
            for (i = 0; var && i < mfx_np(t); i++) {
                mfx_range(t, i, v, &a, &z);
                rs = rs * 1664525u + 1013904223u;
                if (z >= a) v[i] = (int16_t)(var == 1 ? a : var == 2 ? z : a + (int)((rs >> 16) % (uint32_t)(z - a + 1)));
            }
            mfx_check(t, v);
            mfx_wire(t, 1, v, mfxr_w);
            mfxr_new(0);
            if ((need = mfxr_need(0))) {  /* (as the pool gives it: not cleared) */
                m = pool_alloc(need);
                memset(m, 0x5a, need);
                mfxr_mem(0, m, need);
            }
            for (k = 0; k < 2 * SR / B; k++) {
                uint32_t s = cf_emac_frac();
                for (i = 0; i < B; i++) {
                    rs = rs * 1664525u + 1013904223u;
                    x[2 * i] = (int32_t)(3e6 * sin(2 * M_PI * 220.0 * (k * B + i) / SR)) + ((int32_t)rs >> 12);
                    x[2 * i + 1] = x[2 * i] / 4 * 3;
                }
                mfxr_w[MFX_W_BEAT] = beat;
                beat += (uint32_t)(4294967296.0 / 48 / (SR * 0.5)) * (uint32_t)B;
                mfxr_w[MFX_W_FPT] = (uint32_t)(SR * 0.5 / 96 * 65536);
                mfxr_run(0, x, (uint32_t)B);
                cf_emac_restore(s);
                for (i = 0; i < 2 * B; i++) {
                    if (abs(x[i]) > pk) pk = abs(x[i]);
                    e += (double)x[i] * x[i];
                }
            }
            free(m);
            CHECK(pk < 1 << 27, "%s (values %d): peak %d", mfx_name(t), var, pk);
            CHECK(var || sqrt(e / (4.0 * SR)) > 8000, "%s: not heard", mfx_name(t));
        }
    {                                     /* Filter+Drive: its low pass at its lowest, a 5 kHz sine down > 24 dB */
        int16_t v[MFX_NPAR];
        double ein = 0, eout = 0;
        mfxr_init(scr);
        for (i = 0; i < MFX_NPAR; i++) v[i] = (int16_t)mfx_def(MFX_FILTDRV, i);
        mfx_range(MFX_FILTDRV, 0, v, &a, &z);
        v[0] = (int16_t)a;
        mfx_check(MFX_FILTDRV, v);
        mfx_wire(MFX_FILTDRV, 1, v, mfxr_w);
        mfxr_new(0);
        for (k = 0; k < 400; k++) {
            uint32_t s = cf_emac_frac();
            for (i = 0; i < B; i++) x[2 * i] = x[2 * i + 1] = (int32_t)(4e6 * sin(2 * M_PI * 5000.0 * (k * B + i) / SR));
            if (k > 100) for (i = 0; i < 2 * B; i++) ein += (double)x[i] * x[i];
            mfxr_run(0, x, (uint32_t)B);
            cf_emac_restore(s);
            if (k > 100) for (i = 0; i < 2 * B; i++) eout += (double)x[i] * x[i];
        }
        CHECK(10 * log10(eout / ein) < -24, "low pass: %.1f dB", 10 * log10(eout / ein));
    }
}

static void t_seqedit(void)
{
    pl_pat_t p = { 0, 0, 0, 1, 4, 1200, 0, 0 };
    pl_ev_t e;
    int i;
    CHECK(seq_quantize(13, QZ_16, 0, 100, 384) == 24, "q 13 -> %u", seq_quantize(13, QZ_16, 0, 100, 384));
    CHECK(seq_quantize(11, QZ_16, 0, 100, 384) == 0, "q 11");
    CHECK(seq_quantize(380, QZ_16, 0, 100, 384) == 0, "q wraps");
    CHECK(seq_quantize(25, QZ_S16, 50, 100, 384) == 36, "shuffle: %u", seq_quantize(25, QZ_S16, 50, 100, 384));
    CHECK(seq_quantize(25, QZ_16, 50, 100, 384) == 24, "GRID: no shuffle");
    CHECK(seq_quantize(13, QZ_16, 0, 50, 384) == 18, "strength 50: %u", seq_quantize(13, QZ_16, 0, 50, 384));
    CHECK(seq_quantize(13, QZ_OFF, 0, 100, 384) == 13, "off");
    memset(&e, 0, sizeof e);
    for (i = 0; i < 300; i++) {
        e.tick = (uint32_t)(i * 37 % 384);
        e.pad = (uint8_t)(i % 5);
        CHECK(seq_insert(&p, &e) >= 0, "insert %d", i);
    }
    for (i = 1; i < p.n; i++) CHECK(p.ev[i - 1].tick <= p.ev[i].tick, "order at %d", i);
    CHECK(seq_count(&p, 2) == 60, "count %u", seq_count(&p, 2));
    CHECK(seq_erase(&p, 2) == 60 && p.n == 240, "erase");
    CHECK(seq_double(&p) == 0 && p.n == 480 && p.bars == 2, "double");
    for (i = 0; i < 240; i++) CHECK(p.ev[240 + i].tick == p.ev[i].tick + 384, "double tick %d", i);
    p.ev[5].pass = 7;
    p.ev[5].len = 0;
    i = seq_find_open(&p, p.ev[5].pad, p.ev[5].tick + 10, 7);
    CHECK(i >= 0 && p.ev[i].tick == p.ev[5].tick, "find_open %d", i);
    seq_free(&p);
}

static void t_smp(void)
{
    uint32_t at[17];
    int16_t *x = mk(SR * 2, 0, 0), *c = calloc(SR * 2 + 64, 2);
    int n, i;
    smp_chop_equal(100, 1100, 4, at);
    CHECK(at[0] == 100 && at[1] == 350 && at[4] == 1100, "chop equal");
    CHECK(smp_bpm_guess((uint32_t)SR * 2) == 1200, "bpm 2 s: %u", smp_bpm_guess((uint32_t)SR * 2));
    CHECK(smp_bpm_guess((uint32_t)SR * 8) == 1200, "bpm 8 s: %u", smp_bpm_guess((uint32_t)SR * 8));
    for (i = 0; i < SR * 2; i++) x[i] = (int16_t)(x[i] / 8);
    CHECK(smp_normalize(x, (uint32_t)SR * 2) > 4096 * 7, "normalize gain");
    for (i = 0, n = 0; i < SR * 2; i++) if (abs(x[i]) > n) n = abs(x[i]);
    CHECK(n >= 31000 && n <= 31651, "normalized peak %d", n);
    for (i = 0; i < 6; i++) {             /* six clicks with decays */
        int k, o = SR / 10 + i * SR / 4;
        for (k = 0; k < SR / 8; k++) c[o + k] = (int16_t)(20000.0 * exp(-k / 400.0) * sin(k * 0.3));
    }
    n = smp_chop_attacks(c, 0, 0, (uint32_t)SR * 2, 50, at, 16);
    CHECK(n == 7, "attacks: %d (want 6 + the start)", n);
    for (i = 1; i < n; i++) {
        int want = SR / 10 + (i - 1) * SR / 4;
        CHECK(abs((int)at[i] - want) < SR / 100, "attack %d at %u, want ~%d", i, at[i], want);
    }
    free(c);
}

static void mkwav(const char *path, int rate, int ch, int bits, int flt, int frames, double hz, double amp)
{
    FILE *f = fopen(path, "wb");
    int i, k, align = ch * bits / 8;
    uint32_t h[11];
    memcpy(h, "RIFF", 4);
    h[1] = 36u + (uint32_t)(frames * align);
    memcpy(h + 2, "WAVEfmt ", 8);
    h[4] = 16;
    h[5] = (flt ? 3u : 1u) | (uint32_t)ch << 16;
    h[6] = (uint32_t)rate;
    h[7] = (uint32_t)(rate * align);
    h[8] = (uint32_t)align | (uint32_t)bits << 16;
    memcpy(h + 9, "data", 4);
    h[10] = (uint32_t)(frames * align);
    fwrite(h, 4, 11, f);
    for (i = 0; i < frames; i++)
        for (k = 0; k < ch; k++) {
            double v = amp * sin(2 * M_PI * hz * i / rate) * (k ? -1 : 1);
            if (flt) { float fv = (float)v; fwrite(&fv, 4, 1, f); }
            else if (bits == 8) { uint8_t b = (uint8_t)(128 + (int)(v * 127)); fwrite(&b, 1, 1, f); }
            else if (bits == 16) { int16_t b = (int16_t)(v * 32767); fwrite(&b, 2, 1, f); }
            else if (bits == 24) { int32_t b = (int32_t)(v * 8388607); fwrite(&b, 3, 1, f); }
            else { int32_t b = (int32_t)(v * 2147483647.0); fwrite(&b, 4, 1, f); }
        }
    fclose(f);
}

/* one of ours read back as the unit does: wav_ours, then wav_read_whole (whole sectors into place) */
static int16_t *load_ours(const char *path, uint32_t *frames, int *stereo, void **mem)
{
    uint32_t off;
    sfile_t *f;
    int16_t *p;
    if (wav_ours(path, frames, stereo, &off) || !(f = sf_open(path))) return 0;
    p = wav_read_whole(f, off, *frames, *stereo, mem);
    sf_close(f);
    return p;
}

/* the browser's preview: any WAV's start at its own rate (wav_preview), played by a pad whose pitch + fine make up
 * the rate (wav_rate_cents): the engine as it is must sound it at its own pitch */
static int pv_calls;
static uint32_t pv_frames_then;
static void pv_ready_t(void *ctx) { pv_calls++; pv_frames_then = ((pl_smp_t *)ctx)->frames; }

static void t_preview(void)
{
    static const struct { int rate, ch, bits, flt; } C[] = {
        { 44100, 2, 16, 0 }, { 48000, 1, 24, 0 }, { 96000, 2, 32, 1 }, { 192000, 1, 16, 0 }, { 8000, 1, 8, 0 },
        { 22050, 2, 16, 0 }, { 11025, 1, 32, 0 }, { 32000, 2, 24, 0 },
    };
    static const uint32_t R[] = { 4000, 8000, 11025, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000 };
    unsigned c;
    for (c = 0; c < sizeof R / sizeof R[0]; c++) {
        double want = 1200.0 * log2((double)R[c] / SR);
        int32_t got = wav_rate_cents(R[c]);
        CHECK(fabs(got - want) < 1.0, "wav_rate_cents(%u) = %d, want %.1f", R[c], got, want);
    }
    for (c = 0; c < sizeof C / sizeof C[0]; c++) {
        char path[64];
        pl_smp_t sm;
        uint32_t rate, frames, k = C[c].rate > 8 * SR ? 2u : 1u, align = (uint32_t)(C[c].ch * C[c].bits / 8);
        void *mem;
        int cut, i, zc = 0, pk = 0, ch = C[c].ch >= 2 ? 2 : 1, a, b0, n;
        int32_t cents, semi;
        const char *err;
        double hz = 441.0, got;
        pl_pad_t *p;
        snprintf(path, sizeof path, "out/pv_%d_%d_%d.wav", C[c].rate, C[c].ch, C[c].bits);
        mkwav(path, C[c].rate, C[c].ch, C[c].bits, C[c].flt, C[c].rate * 2, hz, 0.5);
        pv_calls = 0;
        err = wav_preview(path, 1u << 20, &sm, &rate, &cut, &mem, pv_ready_t, &sm);
        CHECK(!err, "%s: %s", path, err);
        CHECK(pv_calls == 1 && pv_frames_then == sm.frames, "%s: ready called %d times, %u frames then", path,
              pv_calls, pv_frames_then);
        frames = (uint32_t)C[c].rate * 2u;
        if (frames > (1u << 20) / align) frames = (1u << 20) / align;
        if (frames / k > (1u << 20) / (2u * (uint32_t)ch)) frames = (1u << 20) / (2u * (uint32_t)ch) * k;
        frames -= frames % k;
        CHECK(sm.frames == frames / k, "%s: %u frames, want %u", path, sm.frames, frames / k);
        CHECK(rate == (uint32_t)C[c].rate / k, "%s: rate %u", path, rate);
        CHECK(cut == (frames < (uint32_t)C[c].rate * 2u), "%s: cut %d", path, cut);
        CHECK(sm.stereo == (ch == 2), "%s: stereo %d", path, sm.stereo);
        for (i = 0; i < (int)sm.frames; i++) {
            int l = sm.pcm[i * ch];
            if (abs(l) > pk) pk = abs(l);
            if (ch == 2) CHECK(abs(l + sm.pcm[2 * i + 1]) < 300, "%s: R is not -L at %d", path, i);
        }
        CHECK(pk > 16000 && pk < 16800, "%s: peak %d, want ~16384", path, pk);
        for (i = 0; i < (int)PL_PADF * ch; i++) CHECK(sm.pcm[sm.frames * (uint32_t)ch + (uint32_t)i] == 0, "%s: no zero frames", path);
        /* through the engine: the pad's pitch + fine make up the rate */
        cents = wav_rate_cents(rate);
        semi = (cents + 50 + 4800) / 100 - 48;
        fresh();
        p = setpad(0, sm.pcm, (int)sm.frames, sm.stereo);
        p->pitch = (int8_t)semi;
        p->fine = (int8_t)(cents - 100 * semi);
        CHECK(p->fine >= -50 && p->fine <= 50, "%s: fine %d", path, p->fine);
        pl_pad_on(0, 127, 0);
        n = (int)((uint64_t)sm.frames * SR / rate);
        if (n > SR) n = SR;
        render(n);
        a = n / 10;
        b0 = n - n / 10;
        for (i = a + 1; i < b0; i++)
            if ((out[2 * (i - 1)] < 0) != (out[2 * i] < 0)) zc++;
        got = zc / 2.0 / ((b0 - a - 1) / (double)SR);
        CHECK(fabs(got - hz) < hz * 0.01, "%s: the pad plays %.1f Hz, want %.0f (pitch %d fine %d)", path, got, hz,
              p->pitch, p->fine);
        printf("          %-26s -> %6u frames at %6u Hz%s, pitch %+d fine %+d: %.1f Hz\n", path + 4, sm.frames, rate,
               cut ? " (its start)" : "", p->pitch, p->fine, got);
        pool_free(mem);
    }
}

static void t_wav(void)
{
    static const struct { int rate, ch, bits, flt; } C[] = {
        { 44100, 2, 16, 0 }, { 48000, 1, 24, 0 }, { 22050, 1, 16, 0 }, { 96000, 2, 0 + 32, 1 }, { 8000, 1, 8, 0 },
        { 88200, 1, 32, 0 }, { 32000, 2, 16, 0 }, { 11025, 2, 16, 0 },
    };
    unsigned c;
    for (c = 0; c < sizeof C / sizeof C[0]; c++) {
        char path[64];
        wav_res_t res;
        const char *err;
        int16_t *w;
        void *mem;
        uint32_t frames;
        int stereo, zc = 0, i, pk = 0, want = (int)((int64_t)C[c].rate * 2 * SR / C[c].rate);
        double hz = C[c].rate >= 22050 ? 1000.0 : 300.0;
        snprintf(path, sizeof path, "out/in_%d_%d_%d.wav", C[c].rate, C[c].ch, C[c].bits);
        mkwav(path, C[c].rate, C[c].ch, C[c].bits, C[c].flt, C[c].rate * 2, hz, 0.5);
        err = wav_import(path, "out/imp.wav", &res, 0);
        CHECK(!err, "%s: %s", path, err);
        CHECK((w = load_ours("out/imp.wav", &frames, &stereo, &mem)), "%s: not read back", path);
        CHECK(frames == res.frames, "%s: %u frames, the import said %u", path, frames, res.frames);
        CHECK(stereo == (C[c].ch == 2), "%s: stereo %d", path, stereo);
        CHECK((int)frames == want, "%s: %u frames, want %d", path, frames, want);
        for (i = SR / 10; i < (int)frames - SR / 10; i++) {
            int16_t a = w[(i - 1) * (stereo ? 2 : 1)], b = w[i * (stereo ? 2 : 1)];
            if ((a < 0) != (b < 0)) zc++;
            if (abs(b) > pk) pk = abs(b);
            if (stereo) CHECK(abs(w[2 * i] + w[2 * i + 1]) < 400, "%s: R is not -L at %d", path, i);
        }
        {
            double got = zc / 2.0 / (((int)frames - SR / 5) / (double)SR);
            CHECK(fabs(got - hz) < hz * 0.01, "%s: %.1f Hz, want %.0f", path, got, hz);
        }
        CHECK(pk > 16000 && pk < 16800, "%s: peak %d, want ~16384", path, pk);
        for (i = 0; i < (int)PL_PADF * (stereo ? 2 : 1); i++)
            CHECK(w[(int)frames * (stereo ? 2 : 1) + i] == 0, "%s: no zero frames after the end", path);
        printf("          %-26s -> %6u frames, sinc %u (%u phases), %u ms\n", path + 4, frames, res.sinc,
               res.phases, res.ms);
        pool_free(mem);
    }
    {                                     /* out and in again: the same words (from memory, from a file, two pieces) */
        int16_t *s = mk(70000, 1, 0), *w;
        pl_smp_t m, f;
        uint32_t frames;
        int stereo;
        void *mem;
        sfile_t *fh;
        memset(&m, 0, sizeof m);
        m.pcm = s, m.frames = 70000, m.stereo = 1;
        CHECK(wav_copy(&m, 100, 60100, "out/rt.wav", 4096, 0) == 0, "copy from memory");
        CHECK((w = load_ours("out/rt.wav", &frames, &stereo, &mem)), "rt: not read back");
        CHECK(frames == 60000 && stereo, "rt frames %u", frames);
        CHECK(!memcmp(w, s + 200, 60000 * 4), "rt words");
        pool_free(mem);
        CHECK(wav_write("out/rt2.wav", s, 70000, 0, 0, 1) == 0, "write");
        CHECK((fh = sf_open("out/rt2.wav")), "open rt2");
        memset(&f, 0, sizeof f);
        f.fh = fh, f.frames = 70000, f.stereo = 1, f.data_off = 44;
        CHECK(wav_copy(&f, 3333, 66666, "out/rt3.wav", 4096, 0) == 0, "copy from a file");
        sf_close(fh);
        CHECK((w = load_ours("out/rt3.wav", &frames, &stereo, &mem)), "rt3: not read back");
        CHECK(frames == 66666 - 3333 && !memcmp(w, s + 2 * 3333, (66666 - 3333) * 4), "rt3 words");
        pool_free(mem);
        CHECK(wav_write("out/rt4.wav", s + 2 * 50000, 20000, s, 50000, 1) == 0, "two pieces");
        CHECK((w = load_ours("out/rt4.wav", &frames, &stereo, &mem)), "rt4: not read back");
        CHECK(frames == 70000 && !memcmp(w, s + 2 * 50000, 20000 * 4) && !memcmp(w + 2 * 20000, s, 50000 * 4), "rt4");
        pool_free(mem);
        m.frames = 5000;
        CHECK(wav_peak(&m, 0, 5000, 0) == 32768 || wav_peak(&m, 0, 5000, 0) > 30000, "peak");
        pool_free(s);
    }
}

/* the level of a tone in our file (RMS over its middle, re 0.5 full scale): dB */
static double tone_db(const char *src, int rate, double hz)
{
    wav_res_t res;
    int16_t *w;
    void *mem;
    uint32_t frames, i;
    int stereo;
    double e = 0;
    mkwav(src, rate, 1, 24, 0, rate * 2, hz, 0.5);
    if (wav_import(src, "out/tone.wav", &res, 0) || !(w = load_ours("out/tone.wav", &frames, &stereo, &mem))) return 99;
    for (i = frames / 4; i < frames * 3 / 4; i++) e += (double)w[i] * w[i];
    pool_free(mem);
    return 10 * log10(e / (frames / 2) / (16384.0 * 16384.0 / 2) + 1e-30);
}

static void t_sinc(void)
{
    static const struct { int rate; double hz; int pass; } C[] = {
        { 48000, 1000, 1 }, { 48000, 9000, 1 }, { 48000, 14000, 0 }, { 48000, 20000, 0 },
        { 44100, 9000, 1 }, { 44100, 14000, 0 }, { 44100, 19000, 0 },
        { 96000, 9000, 1 }, { 96000, 15000, 0 }, { 96000, 40000, 0 }, { 32000, 9000, 1 }, { 32000, 13000, 0 },
    };
    unsigned c;
    if (SR != 22050) return;              /* (the cutoffs below are 22.05 kHz's) */
    for (c = 0; c < sizeof C / sizeof C[0]; c++) {
        double db = tone_db("out/tone_in.wav", C[c].rate, C[c].hz);
        printf("          %5d Hz in, %5.0f Hz: %7.2f dB\n", C[c].rate, C[c].hz, db);
        if (C[c].pass) CHECK(fabs(db) < 0.5, "%d Hz, %.0f Hz tone: %.2f dB in the passband", C[c].rate, C[c].hz, db);
        else CHECK(db < -60, "%d Hz, %.0f Hz tone: %.2f dB above Nyquist", C[c].rate, C[c].hz, db);
    }
}

static void t_rsdot(void)
{
    static uint32_t x[136];
    static int16_t co[136];
    uint32_t r = 7, k, n, i;
    for (k = 0; k < 2000; k++) {
        int64_t el = 0, er = 0;
        int32_t l, rr;
        n = 1 + k % 136;
        for (i = 0; i < n; i++) {
            r = r * 1664525u + 1013904223u;
            x[i] = r;
            r = r * 1664525u + 1013904223u;
            co[i] = (int16_t)((int32_t)(r >> 16) % 2000);
            el += (int64_t)(int16_t)(x[i] >> 16) * co[i];
            er += (int64_t)(int16_t)x[i] * co[i];
        }
        rs_dot_c(x, co, n, &l, &rr);
        CHECK(l == el && rr == er, "rs_dot_c n %u: %d %d, want %lld %lld", n, l, rr, (long long)el, (long long)er);
    }
}

static void t_span(void)
{
    CHECK(pl_span_check(mix_span_mono_c, mix_span_stereo_c, 20000, 99) == 0, "the check fails on the model itself");
}

/* a beat for the ears: four pads, a pattern, a roll, bus 1 filter, bus 2 lo-fi */
/* (k2.2) the post's packed output (audio.h AUDIO_PACKED, what the unit plays): the same scene both ways, each word
 * the kernel's pack of the 24-bit output (cf_pack_dac: rounded, saturated).  Loud enough to clip, then silence. */
static void t_packed(void)
{
    int16_t *a = mk(5000, 1, 0), *b = mk(4000, 0, 1);
    int32_t *ref;
    int i, n, pass;
    for (pass = 0; pass < 2; pass++) {
        fresh();
        pl_ctl()->master = pass ? 32767 : 23170;
        setpad(0, a, 5000, 1);
        setpad(1, b, 4000, 0);
        setpad(2, a, 5000, 1)->pitch = 7;
        pl_pad_on(0, 127, 0);
        pl_pad_on(1, 127, 0);
        pl_pad_on(2, 127, 0);
        render(8000);
        n = out_n;
        ref = malloc((size_t)n * 8);
        memcpy(ref, out, (size_t)n * 8);
        fresh();
        pl_ctl()->master = pass ? 32767 : 23170;
        setpad(0, a, 5000, 1);
        setpad(1, b, 4000, 0);
        setpad(2, a, 5000, 1)->pitch = 7;
        pl_pad_on(0, 127, 0);
        pl_pad_on(1, 127, 0);
        pl_pad_on(2, 127, 0);
        packed = 1;
        render(8000);
        i = packed;
        packed = 0;
        CHECK(i == 1, "the post did not answer AUDIO_PACKED");
        CHECK(out_n == n, "frames %d, want %d", out_n, n);
        for (i = 0; i < n; i++) {
            uint32_t w = cf_pack_dac(ref[2 * i], ref[2 * i + 1]);
            CHECK(out[2 * i] == (int16_t)(w >> 16) && out[2 * i + 1] == (int16_t)w, "pass %d frame %d: %d %d, want %d %d",
                  pass, i, out[2 * i], out[2 * i + 1], (int16_t)(w >> 16), (int16_t)w);
        }
        free(ref);
    }
}

static void t_demo(void)
{
    pl_pat_t *p;
    pl_ev_t e;
    int i, kick = SR / 5, hat = SR / 20;
    int16_t *k = pool_alloc((uint32_t)(kick + 16) * 2), *h = pool_alloc((uint32_t)(hat + 16) * 2), *pad = mk(SR * 2, 1, 3);
    uint32_t z = 1;
    pl_ctl_t *c;
    fresh();
    c = pl_ctl();
    for (i = 0; i < kick + 16; i++) k[i] = i < kick ? (int16_t)(28000 * exp(-i / 2500.0) * sin(2 * M_PI * (50 + 100 * exp(-i / 400.0)) * i / SR)) : 0;
    for (i = 0; i < hat + 16; i++) k[0] = k[0], h[i] = i < hat ? (int16_t)((int32_t)((z = z * 1664525u + 1013904223u) >> 18) * exp(-i / 300.0) - 0) : 0;
    setpad(0, k, kick, 0)->bus = PL_BUS1;
    setpad(1, h, hat, 0)->bus = PL_BUS2;
    setpad(2, pad, SR * 2, 1)->bus = PL_BUS1;
    pl_pad(2)->vol = 70;
    pl_pad(2)->loop = PL_LOOP_ON;
    pl_pad(2)->pitch = -5;
    p = pl_pat(0);
    p->bars = 2;
    p->beats = 4;
    p->bpm10 = 1100;
    memset(&e, 0, sizeof e);
    e.vel = 127;
    e.pass = 0xff;
    for (i = 0; i < 8; i++) { e.tick = (uint32_t)i * 96; e.pad = 0; seq_insert(p, &e); }
    for (i = 0; i < 32; i++) { e.tick = (uint32_t)i * 24 + 12; e.pad = 1; e.vel = (uint8_t)(i & 1 ? 80 : 127); seq_insert(p, &e); }
    fx_put(MFX_B1, MFX_FILTDRV);
    fx_put(MFX_B2, MFX_LOFI);
    pl_seq_play_now(0);
    pl_pad_on(2, 127, 0);
    for (i = 0; i < 8 * SR; i += B) {
        c->fx_v[MFX_B1][0] = (int16_t)(30 + 60 * i / (8 * SR));   /* the filter opens */
        c->fx_dirty[MFX_B1] = 1;
        if (i == 5 * SR) pl_roll(1, 1);
        if (i == 6 * SR) pl_roll(1, 0);
        render(B);
    }
    wav_out("demo.wav", out, out_n);
    CHECK(pl_voices() >= 1, "demo: nothing plays");
}

/* The block's size must not be heard (make blkcheck: this scene at PL_BLK and at 32 frames, the two files compared):
 * a pattern's hits (each at its frame), a looping pad off its pitch, a stereo one in reverse, a gate pad let go
 * (the release), a roll; first every bus straight into the mix, then with both buses' effects on (constant
 * parameters).  The commands at multiples of 256 frames: the same instants at every size. */
static void t_blk(void)
{
    pl_pat_t *p;
    pl_ev_t e;
    char name[32];
    int i, pass, kick = SR / 5, hat = SR / 20, total = 0;
    for (pass = 0; pass < 2; pass++) {
        int16_t *k, *h, *ld, *st;
        fresh();
        k = mk(kick, 0, 3), h = mk(hat, 0, 0), ld = mk(SR * 2, 0, 3), st = mk(SR, 1, 1);
        setpad(0, k, kick, 0)->bus = PL_BUS1;
        setpad(1, h, hat, 0)->bus = PL_BUS2;
        setpad(2, ld, SR * 2, 0)->bus = PL_BUS1;
        pl_pad(2)->vol = 70;
        pl_pad(2)->loop = PL_LOOP_ON;
        pl_pad(2)->pitch = -5;
        setpad(3, st, SR, 1)->bus = PL_DRY;
        pl_pad(3)->rev = 1;
        pl_pad(3)->gate = 1;
        pl_pad(3)->att = 20;
        pl_pad(3)->rel = 40;
        p = pl_pat(0);
        p->bars = 1;
        p->beats = 4;
        p->bpm10 = 1270;                  /* (ticks off the blocks' edges) */
        memset(&e, 0, sizeof e);
        e.pass = 0xff;
        for (i = 0; i < 4; i++) { e.tick = (uint32_t)i * 96; e.pad = 0; e.vel = 127; seq_insert(p, &e); }
        for (i = 0; i < 16; i++) { e.tick = (uint32_t)i * 24 + 7; e.pad = 1; e.vel = (uint8_t)(i & 1 ? 70 : 120); seq_insert(p, &e); }
        if (pass) {
            fx_put(MFX_B1, MFX_FILTDRV);
            fx_put(MFX_B2, MFX_LOFI);
        }
        pl_seq_play_now(0);
        pl_pad_on(2, 127, 0);
        for (i = 0; i < 3 * SR / 256; i++) {
            if (i == 40) pl_pad_on(3, 100, 0);
            if (i == 140) pl_pad_off(3);
            if (i == 300) pl_roll(1, 1);
            if (i == 380) pl_roll(1, 0);
            render(256);
        }
        CHECK(pl_voices() >= 1, "blk: nothing plays");
        total += out_n;
        snprintf(name, sizeof name, "blk%d_%d.wav", pass, B);
        wav_out(name, out, out_n);
    }
    CHECK(total > 0, "blk: nothing rendered");
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } T[] = {
        { "voice", t_voice }, { "reverse", t_reverse }, { "pitch", t_pitch }, { "loop", t_loop }, { "gate", t_gate },
        { "mgroup", t_mgroup }, { "seq", t_seq }, { "roll", t_roll }, { "record", t_record }, { "looper", t_looper }, { "loopodd", t_loopodd },
        { "skipback", t_skipback }, { "resample", t_resample }, { "take", t_take }, { "intake", t_intake }, { "stream", t_stream },
        { "input", t_input }, { "mfx", t_mfx }, { "seqedit", t_seqedit }, { "smp", t_smp }, { "wav", t_wav }, { "preview", t_preview },
        { "sinc", t_sinc }, { "rsdot", t_rsdot }, { "span", t_span }, { "packed", t_packed }, { "blk", t_blk }, { "demo", t_demo },
    };
    unsigned i;
    int ran = 0;
    mkdir("out", 0777);                   /* (the tests' files and the golden renders) */
    printf("PADLOOP host tests at %d Hz\n", SR);
    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        int f0 = fails;
        if (argc > 1 && strcmp(argv[1], T[i].name)) continue;
        T[i].fn();
        printf("%-9s %s\n", T[i].name, fails == f0 ? "ok" : "FAILED");
        ran++;
    }
    printf("%d tests, %d failed\n", ran, fails);
    return fails != 0;
}
