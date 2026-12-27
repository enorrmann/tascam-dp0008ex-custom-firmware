/* SPDX-License-Identifier: MIT
 * LOOPER host tests: a player, a codec and a card simulated in frames around the engine (core/engine.c) and the disk
 * task's scheduler (core/store.c).  README.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "lp.h"
#include "tune.h"
#include "song.h"
#include "sample.h"
#include "cfint.h"
#include "mfx.h"
#include "insoff.h"

static int fails, checks, verbose;
#define OK(c, ...) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the card: a file a track */
#define FMAX (64u * 1100u)                       /* blocks a file */
static int16_t *file_[LP_TR];
static uint32_t file_n[LP_TR];                   /* blocks */
static double wr_ms = 16, rd_ms = 8, stall_ms;   /* the unit: 4.1 MB/s read, 2 MB/s written */
static double io_cost;                           /* ms of the last call */
static int wr_ready = 1, io_fail;
static void file_size(int t, uint32_t b)
{
    if (b < file_n[t]) return;
    file_[t] = realloc(file_[t], (size_t)(b + 1) * LP_BBYTES);
    memset((char *)file_[t] + (size_t)file_n[t] * LP_BBYTES, 0x55, (size_t)(b + 1 - file_n[t]) * LP_BBYTES);
    file_n[t] = b + 1;
}
static int huge;                                 /* t_huge: files of 2 GB, not kept: made up as they are read, checked as they are written */
static int16_t made(uint32_t f, int c) { uint32_t x = (f * 2u + (uint32_t)c) * 2654435761u; x ^= x >> 15; x *= 2246822519u; return (int16_t)((int32_t)x >> 19); }
static void huge_wr(uint32_t b, const int16_t *s, uint32_t n);
static int16_t *alt_; static uint32_t alt_id, alt_n;   /* another version of a loop (lp_swap): its file, its id, its blocks */
static uint32_t mid_io;                          /* the audio task runs this many passes while a block is on its way (now and then) */
static void audio_pass(void);
static int f_rd(int t, const lp_ply_t *p, uint32_t b, int16_t *d, uint32_t n)
{
    static uint32_t x = 1;
    uint32_t k = mid_io && (x = x * 1664525u + 1013904223u) >> 30 == 0 ? mid_io : 0;
    io_cost = rd_ms * n / LP_BFR + stall_ms;
    while (k--) audio_pass();
    if (huge) {
        uint32_t i;
        OK(b < p->nblk, "block %u of %u", b, p->nblk);
        for (i = 0; i < 2 * n; i++) d[i] = made(b * LP_BFR + i / 2, (int)(i & 1));
        return 0;
    }
    if (io_fail) return -1;
    if (alt_id && p->id == alt_id) {
        OK(b < alt_n, "read past the other version: block %u of %u", b, alt_n);
        if (b < alt_n) memcpy(d, alt_ + (size_t)b * LP_BFR * 2, n * 4);
        return 0;
    }
    OK(b < file_n[t], "read past the file: track %d block %u of %u", t, b, file_n[t]);
    if (b >= file_n[t]) return -1;
    memcpy(d, file_[t] + (size_t)b * LP_BFR * 2, n * 4);
    if (n < LP_BFR) memset(d + 2 * n, 0x77, (LP_BFR - n) * 4);   /* (garbage after the loop's end: never heard) */
    return 0;
}
static int f_wr(int t, uint32_t b, const int16_t *s, uint32_t n)
{
    io_cost = wr_ms + stall_ms;
    if (huge) { huge_wr(b, s, n); return 0; }
    file_size(t, b);
    memcpy(file_[t] + (size_t)b * LP_BFR * 2, s, n * 4);
    return 0;
}
/* its file grows as it comes in, and ends where the take does (ui/disk.c) */
static int f_ok(int t)
{
    const lp_trk_t *k = &lp_t[t];
    return wr_ready && (!k->tlen || k->done + 1u <= (k->tlen + LP_BFR - 1u) / LP_BFR);
}
static const lp_io_t IO = { f_rd, f_wr, f_ok, 0 };

/* ---------------------------------------------------------------- the unit */
#define AHEAD 512u
#define OUTMAX (44100u * 400u)
static int16_t *mem, *pre;
static int32_t *out;                             /* the output after the post stage, as the converter gets it */
static int16_t *in16;                            /* the input as the engine should keep it (gain, no DC), by input frame */
static uint32_t o_n, i_n;                        /* frames rendered, frames of input given */
static double disk_ms;                           /* the card's time owed (the disk task runs when < 0) */
static uint32_t call_n = 128, lat;               /* frames a render call; the converters' real latency */
static int32_t (*sig)(uint32_t h, int c);        /* what the player plays when hearing output frame h: 24-bit scale */
static int32_t dcs[2];
static int saved = 1;                            /* TK_DONE takes are put in their place */
static uint32_t dflt = 185, blocks = 185;                    /* the memory, blocks of 32 KB (the unit's: about 185) */

static int32_t noise(uint32_t h, int c)
{
    uint32_t x = (h * 2u + (uint32_t)c) * 2654435761u;
    x ^= x >> 15; x *= 2246822519u; x ^= x >> 13;
    return ((int32_t)x >> 18) << 8;              /* +-8192 */
}
static int32_t tone(uint32_t h, int c) { return (int32_t)lrint(8000.0 * sin(h * (c ? 0.0313 : 0.0291))) * 256; }
static int32_t quiet(uint32_t h, int c) { return 0; }

static void reset(void)
{
    int i;
    for (i = 0; i < LP_TR; i++) { free(file_[i]); file_[i] = 0; file_n[i] = 0; }
    lp_init(mem, blocks, pre);
    memset(mem, 0x33, (size_t)blocks * LP_BBYTES);
    for (i = 0; i < LP_TR; i++) lp_gains(i, 127, 64, 0);
    o_n = i_n = 0;
    disk_ms = 0;
    dcs[0] = dcs[1] = 0;
    call_n = 128;
    lat = 40;
    lp_e.io_lat = 40;
    lp_e.click = CLICK_OFF;
    lp_e.monitor = MON_OFF;
    sig = noise;
    wr_ms = 16, rd_ms = 8, stall_ms = 0;
    wr_ready = 1;
    io_fail = 0;
    saved = 1;
    huge = 0;
    mid_io = 0;
}
/* every block of the memory is one loop's, or nobody's */
static void mem_ok(void)
{
    uint8_t seen[LP_MAXMEM] = { 0 };
    uint32_t i, k, n = lp_e.mem_free, twice = 0;
    int w;
    const lp_ply_t *s = lp_shadow(&w);
    for (i = 0; i < LP_TR; i++) {
        const lp_ply_t *p = lp_t[i].p;
        for (k = 0; k < p->own; k++) twice += seen[p->map[k]]++;
        n += p->own;
        OK(p->own >= (lp_t[i].st == LP_REC ? LP_MIN : lp_t[i].st == LP_EMPTY ? 0 : p->nblk < LP_MIN ? p->nblk : LP_MIN), "T%u: %u blocks for %u", i + 1, p->own, p->nblk);
        OK(!p->res || p->own >= p->nblk, "T%u: in memory, %u blocks of %u", i + 1, p->own, p->nblk);
    }
    if (s) for (k = 0; k < s->own; k++) twice += seen[s->map[k]]++;
    if (s) n += s->own;
    OK(!twice && n == lp_e.mem_n, "%u blocks in two places, %u of %u in all", twice, n, lp_e.mem_n);
}

/* one pass of the audio task (2 ms and what it renders), the input before the render */
static void audio_pass(void)
{
    static int32_t lr[2 * 128], snd[2 * 128];
    static uint32_t w[128];
    int32_t ib[128];
    uint32_t played, q, i, n;
    q = o_n - (o_n > AHEAD ? 0 : 0);
    (void)q;
    /* real time: AHEAD frames rendered and not played; one call's worth goes out now */
    played = o_n > AHEAD ? o_n - AHEAD + call_n : 0;
    if (played > o_n) played = o_n;
    while (i_n < played) {
        n = played - i_n > 64 ? 64 : played - i_n;
        for (i = 0; i < n; i++) {
            uint32_t h = i_n + i >= lat ? i_n + i - lat : 0;
            int c;
            for (c = 0; c < 2; c++) {
                int32_t x = i_n + i >= lat ? sig(h, c) : 0, y;
                ib[2 * i + (uint32_t)c] = x;
                dcs[c] += ((x << 6) - dcs[c]) >> 11;
                y = (int32_t)(((int64_t)((x - (dcs[c] >> 6)) * 16) * lp_e.in_gain[c]) >> 31);
                in16[2 * (i_n + i) + (uint32_t)c] = (int16_t)cf_sat16r8(y);
            }
        }
        i_n += n;
        lp_input(ib, n, o_n - i_n);
    }
    {
        int s, p;
        memset(lr, 0x11, sizeof lr);
        memset(snd, 0x11, sizeof snd);
        s = lp_render(lr, snd, call_n);
        p = lp_post(lr, w, call_n, s);
        OK(s == 0 || s == 1 || s == 2, "render says %d", s);
        for (i = 0; i < call_n && o_n + i < OUTMAX; i++) out[o_n + i] = p ? (int32_t)w[i] : 0;
        o_n += call_n;
    }
}
/* then the disk task's time */
static void pass(void)
{
    int i;
    audio_pass();
    for (disk_ms -= call_n / 44.1; disk_ms < 0;) {
        io_cost = 0;
        if (!lp_disk_step(&IO)) { disk_ms = 0; break; }
        disk_ms += io_cost;
    }
    if (saved) for (i = 0; i < LP_TR; i++) lp_take_saved((int)i);
}
static void run(uint32_t frames) { uint32_t e = o_n + frames; while (o_n < e) pass(); mem_ok(); }
static void run_to(uint32_t f) { while (o_n < f) pass(); }
/* until the player hears frame f (in output frames) */
static void heard_to(uint32_t f) { while (o_n < f + AHEAD) pass(); }

/* the input frame the player played hearing output frame h */
static const int16_t *played_at(uint32_t h) { return in16 + 2 * (h + lat); }

static int16_t OL(uint32_t f) { return (int16_t)(out[f] >> 16); }
static int16_t OR(uint32_t f) { return (int16_t)out[f]; }

/* a loop's file against what was played from output frame a on: every frame but the seam's exact, the seam's as the
 * crossfade says */
static void take_is(int t, uint32_t a, uint32_t len, const char *what)
{
    uint32_t i, bad = 0, first = 0, sb = 0, lead = lp_t[t].p->lead;
    int c;
    if (file_n[t] * LP_BFR < len) { OK(0, "%s: file of %u blocks for %u frames", what, file_n[t], len); return; }
    for (i = 0; i < len; i++)
        for (c = 0; c < 2; c++) {
            int32_t want = played_at(a + i)[c], got = file_[t][2 * i + (uint32_t)c];
            if (i >= len - lead) {
                uint32_t k = i - (len - lead);
                int32_t up = (int32_t)(k * 128), dn = 32767 - up;
                want = k >= LP_SEAM ? played_at(a - lead + k)[c] : cf_sat16(((want * dn) >> 15) + ((played_at(a - lead + k)[c] * up) >> 15));
                if (want != got) sb++;
            } else if (want != got) { if (!bad) first = i; bad++; }
        }
    OK(!bad, "%s: %u samples wrong, from frame %u of %u", what, bad, first, len);
    OK(!sb, "%s: %u seam samples wrong", what, sb);
}

/* the output from f0 to f1 is the sum of the loops (gains settled at 127, centre), their phase counted from `bar1` */
static uint32_t g_unity;
static void out_ok(const int *tr, const uint32_t *len, int n, uint32_t bar1, uint32_t f0, uint32_t f1, const char *what)
{
    uint32_t f, bad = 0, first = 0;
    for (f = f0; f < f1; f++) {
        int c, k;
        for (c = 0; c < 2; c++) {
            int32_t s = 0;
            for (k = 0; k < n; k++) s += (file_[tr[k]][2 * ((f - bar1) % len[k]) + (uint32_t)c] * (int32_t)g_unity) >> 7;
            s = cf_sat16r8((int32_t)(((int64_t)s * 32767) >> 15));
            if (s != (c ? OR(f) : OL(f))) { if (!bad) first = f; bad++; }
        }
    }
    OK(!bad, "%s: %u output samples wrong, first at %u (from %u)", what, bad, first, f0);
}

static uint32_t rec_at(int t) { return lp_t[t].a; }
static void wait_rec(int t, uint32_t max) { uint32_t e = o_n + max; while (lp_e.rec != t && o_n < e) pass(); OK(lp_e.rec == t, "track %d never started", t); }
static void wait_idle(void) { uint32_t e = o_n + 44100 * 20; int i, b = 1; while (b && o_n < e) { pass(); for (b = 0, i = 0; i < LP_TR; i++) b |= lp_t[i].tk != TK_NONE; } OK(!b, "a take never saved"); }

/* ---------------------------------------------------------------- the tests */
static void t_bars(void)
{
    static const uint32_t W[] = { 1, 2, 4, 4, 8, 8, 8, 8, 16, 16 };
    uint32_t i, bar = 88200, g = bar / 16;
    for (i = 0; i < 10; i++) {
        uint32_t x = i * bar + bar / 2, w = lp_pow2_bars(x, bar, g, 64);
        OK(w == W[i], "stopped in bar %u: %u bars, not %u", i + 1, w, W[i]);
    }
    OK(lp_pow2_bars(4 * bar + g, bar, g, 64) == 4, "just past bar 4");
    OK(lp_pow2_bars(4 * bar + g + 1, bar, g, 64) == 8, "a quarter beat past bar 4");
    OK(lp_pow2_bars(4 * bar, bar, g, 64) == 4 && lp_pow2_bars(4 * bar - 1, bar, g, 64) == 4, "at bar 4's end");
    OK(lp_pow2_bars(100 * bar, bar, g, 64) == 64 && lp_pow2_bars(100 * bar, bar, g, 16) == 16, "the maximum");
    OK(lp_pow2_bars(0, bar, g, 64) == 1, "at once");
    OK(lp_bar_frames(1200, 4) == 88200, "120 BPM: %u", lp_bar_frames(1200, 4));
    for (i = LP_BPM_MIN; i <= LP_BPM_MAX; i += 7) {
        double e = fabs(44100.0 * 600 * 4 / i - lp_bar_frames(i, 4));
        OK(e <= 0.5001, "bar at %u: off by %f", i, e);
    }
}

/* a take from stopped, with a count-in: where it starts, what it holds, what plays after it */
static void one_take(uint32_t bpm10, uint32_t beats, int countin, uint32_t rec_bars, double stop_bar, uint32_t want, const char *what)
{
    uint32_t bar = lp_bar_frames(bpm10, beats), play, a, len = want * bar, from;   /* from: it plays (a stop past the bar: from there) */
    int tr[1] = { 2 };
    reset();
    lp_tempo(bpm10, beats);
    run(4096);
    lp_e.countin = (uint8_t)countin;
    lp_e.rec_bars = (uint16_t)rec_bars;
    lp_cmd(OP_ARM, 2);
    play = o_n;
    lp_cmd(OP_PLAY, 0);
    wait_rec(2, 4 * bar + 1000);
    a = rec_at(2);
    OK(a == play + (uint32_t)countin * bar, "%s: starts at %u, not %u", what, a - play, (uint32_t)countin * bar);
    if (stop_bar >= 0) {
        heard_to(a + (uint32_t)(stop_bar * bar));
        lp_cmd(OP_STOP, 0);
    }
    from = (o_n > a + len ? o_n : a + len) + 64;
    run_to(from + 256);
    OK(lp_e.rec < 0 && lp_t[2].st == LP_LOOP, "%s: not closed", what);
    OK(lp_t[2].p->len == len && lp_t[2].p->bars == want, "%s: %u frames (%u bars), not %u", what, lp_t[2].p->len, lp_t[2].p->bars, len);
    OK(lp_e.run, "%s: the transport stopped", what);
    wait_idle();
    take_is(2, a, len, what);
    run_to(a + 3 * len + 6000);
    out_ok(tr, &len, 1, a, from, a + 3 * len, what);
    OK(!lp_e.under, "%s: %u reads late", what, lp_e.under);
    if (verbose) printf("    %s: %u bars, %u frames, least ahead %d\n", what, want, len, lp_e.min_left);
}
static void t_take(void)
{
    one_take(1200, 4, 1, 0, 0.5, 1, "free, stop in bar 1");
    one_take(1200, 4, 0, 0, 1.5, 2, "free, stop in bar 2, no count-in");
    one_take(1200, 4, 2, 0, 2.2, 4, "free, stop in bar 3");
    one_take(1200, 4, 1, 0, 3.9, 4, "free, stop in bar 4");
    one_take(1200, 4, 1, 0, 4.05, 4, "free, stop just after bar 4");
    one_take(1200, 4, 1, 0, 4.2, 8, "free, stop in bar 5");
    one_take(1200, 4, 1, 0, 1.02, 1, "free, stop just after bar 1");
    one_take(1200, 4, 1, 0, 0.999, 1, "free, stop at the very end of bar 1");
    one_take(1200, 4, 1, 0, 1.996, 2, "free, stop while the end is rendered");
    one_take(1000, 3, 1, 4, -1, 4, "preset 4 bars of 3/4");
    one_take(937, 7, 1, 1, -1, 1, "preset 1 bar of 7/4 at 93.7");
    one_take(1200, 4, 1, 8, -1, 8, "preset 8");
    one_take(1200, 4, 1, 8, 2.5, 4, "preset 8, stop in bar 3");
    one_take(1200, 4, 1, 2, 1.5, 2, "preset 2, stop in bar 2");
    one_take(3000, 2, 1, 0, 0.3, 1, "the shortest bar");
    one_take(1733, 5, 1, 16, -1, 16, "preset 16 of 5/4 at 173.3");
}

/* nobody presses STOP: the longest take its file has room for */
static void t_longest(void)
{
    uint32_t bar = lp_bar_frames(3000, 2), a;
    reset();
    lp_tempo(3000, 2);
    run(256);
    lp_t[1].maxb = 16;
    lp_cmd(OP_ARM, 1);
    lp_cmd(OP_PLAY, 0);
    wait_rec(1, 100000);
    a = rec_at(1);
    run_to(a + 17 * bar);
    OK(lp_t[1].p->len == 16 * bar && lp_e.rec < 0, "the longest take: %u bars", lp_t[1].p->bars);
    wait_idle();
    take_is(1, a, 16 * bar, "the longest take");
}

/* longer than 64 bars: the card is the limit, not the memory (4 s a track) */
/* the threshold: quiet (under it) until output frame loud_at */
static uint32_t loud_at;
static int32_t enter(uint32_t h, int c) { return h >= loud_at ? noise(h, c) : noise(h, c) / 64; }
static void t_thresh(void)
{
    uint32_t bar, a, g, len[2], c0, p;
    int tr[2] = { 2, 5 }, k;
#define BEGIN() (reset(), sig = enter, lp_tempo(1200, 4), bar = lp_bar_frames(1200, 4), g = bar / 16, lp_e.countin = 0, lp_e.thr = 1000, loud_at = 0xffffffffu, run(4096))
    (void)g;
    BEGIN();                                     /* stopped: bar 1 is where it comes in, its attack whole */
    lp_cmd(OP_ARM, 2);
    run(60000);
    OK(!lp_e.run && lp_e.rec < 0 && lp_e.armed == 2, "waiting, stopped");
    loud_at = o_n + 1000;
    run(3000);
    a = rec_at(2);
    OK(lp_e.run && lp_e.rec == 2 && a <= loud_at - 250 && a + 300 > loud_at, "starts by itself: bar 1 at %d of the sound", (int)(a - loud_at));
    heard_to(a + 2 * bar + bar / 2);
    lp_cmd(OP_STOP, 0);
    run_to(a + 4 * bar + 2000);
    len[0] = 4 * bar;
    OK(lp_t[2].p->len == len[0], "%u bars", lp_t[2].p->bars);
    wait_idle();
    take_is(2, a, len[0], "started by the sound");
    run_to(a + 9 * bar);
    out_ok(tr, len, 1, a, a + 4 * bar + 3000, o_n, "started by the sound: played");
    lp_cmd(OP_ARM, 5);                           /* over that loop: in at bar 3 of its second round from here */
    loud_at = a + 14 * bar + bar / 3;
    run_to(a + 14 * bar);
    OK(lp_e.wait && lp_e.rec == 5, "waits with the loop");
    out_ok(tr, len, 1, a, a + 9 * bar + 64, o_n, "the loop while it waits");
    heard_to(a + 15 * bar);
    OK(!lp_e.wait && rec_at(5) == a + 12 * bar, "its bar 1 the cycle's: %d", (int)(rec_at(5) - a));
    lp_cmd(OP_STOP, 0);
    run_to(a + 16 * bar + 3000);
    len[1] = 4 * bar;
    wait_idle();
    take_is(5, a + 12 * bar, len[1], "in at bar 3");
    run_to(a + 22 * bar);
    out_ok(tr, len, 2, a, a + 16 * bar + 3000, o_n, "both");
    lp_e.rec_bars = 1;                           /* one bar chosen: any bar of the cycle */
    lp_cmd(OP_ARM, 0);
    loud_at = a + 26 * bar + bar / 2;            /* (bar 3) */
    run_to(a + 28 * bar + 3000);
    OK(lp_t[0].p->len == bar && rec_at(0) == a + 26 * bar, "one bar, at bar 3: %u at %d", lp_t[0].p->len, (int)(rec_at(0) - a));
    wait_idle();
    take_is(0, a + 26 * bar, bar, "one bar at bar 3");
    run_to(a + 33 * bar);
    { int t3[3] = { 2, 5, 0 }; uint32_t l3[3] = { 4 * bar, 4 * bar, bar }; out_ok(t3, l3, 3, a, a + 28 * bar + 3000, o_n, "the three in time"); }
    for (k = 0; k < 3; k++) {                    /* running, no loop: the bar it comes in; just before a bar 1: that one */
        static const double in[3] = { 3.4, 2.97, 4.0 };
        static const uint32_t want[3] = { 3, 3, 4 };
        BEGIN();
        lp_cmd(OP_ARM, 2);
        p = o_n;
        lp_cmd(OP_PLAY, 0);
        loud_at = p + (uint32_t)(in[k] * bar);
        run_to(p + 5 * bar);
        OK(lp_e.rec == 2 && !lp_e.wait && rec_at(2) == p + want[k] * bar, "in at %.2f: bar 1 at %.3f", in[k], (double)(rec_at(2) - p) / bar);
        lp_e.rec_bars = 0;
        lp_cmd(OP_STOP, 0);
        run_to(p + 9 * bar);
        wait_idle();
        take_is(2, p + want[k] * bar, lp_t[2].p->len, "running");
    }
    BEGIN();                                     /* a cycle longer than the memory: what came before is there */
    file_size(2, 32 * bar / LP_BFR + 1);
    for (c0 = 0; c0 < 64 * bar; c0++) file_[2][c0] = made(c0 / 2, (int)(c0 & 1));
    lp_load(2, 1, 32 * bar, 32);
    run(44100);
    a = o_n;
    lp_cmd(OP_ARM, 5);
    lp_cmd(OP_PLAY, 0);
    loud_at = a + 60 * bar;                      /* (bar 29 of the second round) */
    run_to(a + 64 * bar + 3000);
    len[0] = 32 * bar;
    out_ok(tr, len, 1, a, a + 64, a + 64 * bar - LP_SEAM, "a long loop while it waits");
    lp_cmd(OP_STOP, 0);
    run_to(a + 64 * bar + 60000);
    wait_idle();
    OK(!lp_e.under && !lp_e.late, "late");
    OK(rec_at(5) == a + 32 * bar && lp_t[5].p->len == 32 * bar, "long: from the second round's bar 1");
    take_is(5, a + 32 * bar, 32 * bar, "long, its quiet part too");
    BEGIN();                                     /* STOP and REC while it waits: nothing kept, nothing starts later */
    lp_cmd(OP_ARM, 2);
    lp_cmd(OP_PLAY, 0);
    run(3 * bar);
    OK(lp_e.wait, "waits");
    lp_cmd(OP_STOP, 0);
    run(2000);
    loud_at = o_n;
    run(2 * bar);
    OK(!lp_e.run && lp_e.rec < 0 && lp_e.armed < 0 && lp_t[2].st == LP_EMPTY && !lp_e.aborted && lp_t[2].tk == TK_NONE, "stopped while it waited");
#undef BEGIN
}

/* a first hit ahead of the beat: all of it, where it was played, each time round and from PLAY */
static uint32_t hit_at;
static int32_t hits(uint32_t h, int c)
{
    int32_t x = noise(h, c), d = (int32_t)(h - hit_at);
    return d < 0 || d >= 16384 ? x / 1024 : x / 16384 * (16384 - d);
}
static void t_early(void)
{
    static const uint32_t E[] = { 0, 40, 132, 660, 1764, 3300 };
    static const uint32_t C[] = { 128, 37 };
    uint32_t e, bar, a, len, p, L, k;
    int tr[1] = { 2 };
    for (k = 0; k < 2; k++)
        for (e = 0; e < 6; e++) {
            reset();
            sig = hits;
            call_n = C[k];
            lp_tempo(1200, 4);
            bar = lp_bar_frames(1200, 4);
            lp_e.rec_bars = 2;
            hit_at = 0x7fffffffu;
            run(4096);
            lp_cmd(OP_ARM, 2);
            p = o_n;
            lp_cmd(OP_PLAY, 0);
            hit_at = p + bar - E[e];
            len = 2 * bar;
            run_to(p + bar + len + 3000);
            a = rec_at(2);
            L = lp_t[2].p->lead;
            OK(a == p + bar && lp_t[2].p->len == len, "bar 1");
            OK(E[e] < 64 ? L >= LP_SEAM : L >= LP_SEAM + E[e] && L <= LP_SEAM + E[e] + 128, "%u frames early: lead %u", E[e], L);
            wait_idle();
            take_is(2, a, len, "a hit ahead of the beat");
            run_to(a + 3 * len);
            out_ok(tr, &len, 1, a, a + len - (L - LP_SEAM), o_n, "from the first time round");
            lp_cmd(OP_STOP, 0);
            run(5000);
            p = o_n;
            lp_cmd(OP_PLAY, 0);
            run(2 * len);
            if (L == LP_SEAM) L = 0;
            out_ok(tr, &len, 1, p + L - len, p + (L ? LP_SEAM : 64), o_n, "PLAY: from the hit's start");
        }
    reset();                                     /* sounding all along: nothing of its end is taken for a hit */
    lp_tempo(1200, 4);
    lp_cmd(OP_ARM, 2);
    lp_e.rec_bars = 1;
    lp_cmd(OP_PLAY, 0);
    run(4 * 88200);
    OK(lp_t[2].p->lead == LP_SEAM, "a sound with no start: lead %u", lp_t[2].p->lead);
}

/* samples made into loops (core/sample.c) */
static uint32_t *sm_x, *sm_y, sm_n, sm_reads;
static int sm_get(void *c, uint32_t p, uint32_t n, uint32_t *d) { OK(p + n <= sm_n, "read past the sample"); sm_reads++; memcpy(d, sm_x + p, n * 4u); return 0; }
static int sm_put(void *c, const uint32_t *x, uint32_t n) { uint32_t *k = c; memcpy(sm_y + *k, x, n * 4u); *k += n; return 0; }
static uint32_t *sm_go(sm_par_t p, void *work)
{
    sm_src_t s = { sm_get, 0, sm_n };
    uint32_t k = 0;
    sm_dst_t d = { sm_put, 0, &k };
    int e = sm_render(&s, &p, &d, work);
    OK(!e && k == p.out, "render %d: %u of %u frames", e, k, p.out);
    return sm_y;
}
static double L_(uint32_t v) { return (double)((int32_t)v >> 16); }
static double R_(uint32_t v) { return (double)(int16_t)v; }
/* how much of y[a .. a + n) is a sine of f Hz: the rest under it, dB */
static double purity(const uint32_t *y, uint32_t a, uint32_t n, double f, double *amp)
{
    double c = 0, s = 0, e = 0, w = 2 * M_PI * f / 44100, r = 0, cc = 0, ss = 0, cs = 0, d, x, z;
    uint32_t i;
    for (i = 0; i < n; i++) c += L_(y[a + i]) * cos(w * i), s += L_(y[a + i]) * sin(w * i), e += L_(y[a + i]) * L_(y[a + i]),
        cc += cos(w * i) * cos(w * i), ss += sin(w * i) * sin(w * i), cs += cos(w * i) * sin(w * i);
    d = cc * ss - cs * cs, x = (c * ss - s * cs) / d, z = (s * cc - c * cs) / d;   /* (least squares) */
    r = x * c + z * s;
    if (amp) *amp = sqrt(x * x + z * z);
    return 10 * log10((e - r + 1e-9) / (r + 1e-9));
}
static void t_sample(void)
{
    uint32_t cap = 44100 * 12, i, k, n, f;
    void *work;
    sm_par_t p = { SM_STRETCH, 0, 0, 0, 0, 0, 0 };
    double amp, q;
    sm_x = malloc(cap * 4), sm_y = malloc(cap * 4);
    if (posix_memalign(&work, 16, SM_WORK)) return;
    sm_n = p.b = 176400;
    for (i = 0; i < sm_n; i++) sm_x[i] = (uint32_t)(uint16_t)(noise(i, 0) >> 8) << 16 | (uint16_t)(noise(i, 1) >> 8);
    for (f = 0; f < 3; f++) {                    /* its own length: as it is */
        p.fit = (uint8_t)f, p.out = sm_n;
        sm_go(p, work);
        for (k = 0, i = 0; i < sm_n - 128; i++) k += sm_y[i] != sm_x[i];
        OK(!k, "fit %u, the same length: %u frames changed", f, k);
    }
    p.rev = 1, sm_go(p, work), p.rev = 0;
    for (k = 0, i = 0; i < sm_n - 128; i++) k += sm_y[i] != sm_x[sm_n - 1 - i];
    OK(!k, "reversed: %u frames", k);
    p.fit = SM_CUT, p.a = 1000, p.b = 31000, p.out = 44100, sm_go(p, work);
    for (k = 0, i = 0; i < 44100 - 128; i++) k += sm_y[i] != (i < 30000 ? sm_x[1000 + i] : 0);
    OK(!k, "cut, silence after it: %u frames", k);
    /* a tone: longer, shorter, as a tape, a fifth up */
    sm_n = 88200, p.a = 0, p.b = sm_n, p.gain = 0;
    for (i = 0; i < sm_n; i++) { int v = (int)lrint(12000 * sin(2 * M_PI * 440 * i / 44100.0)); sm_x[i] = (uint32_t)v << 16 | (uint16_t)v; }
    {
        static const struct { uint8_t fit; int8_t pitch; uint32_t out; double hz, db; uint32_t rate; } C[] = {
            { SM_STRETCH, 0, 110250, 440, -26 }, { SM_STRETCH, 0, 66150, 440, -26 }, { SM_STRETCH, 0, 90000, 440, -26 },
            { SM_REPITCH, 0, 110250, 352, -66 }, { SM_REPITCH, 0, 66150, 440 * 88200.0 / 66150, -66 }, { SM_REPITCH, 0, 90001, 440 * 88200.0 / 90001, -56 },
            { SM_STRETCH, 7, 88200, 440 * 98193 / 65536.0, -26 }, { SM_CUT, -5, 88200, 440 * 49097 / 65536.0, -26 },
            { SM_STRETCH, 0, 110250, 440 * 48000.0 / 44100, -26, 48000 }, { SM_CUT, 0, 80000, 440 * 48000.0 / 44100, -56, 48000 } };   /* (a source at 48 kHz: its tone is 479 Hz) */
        for (k = 0; k < sizeof C / sizeof C[0]; k++) {
            double step = 0;
            p.fit = C[k].fit, p.pitch = C[k].pitch, p.out = C[k].out, p.rate = C[k].rate;
            sm_go(p, work);
            q = purity(sm_y, 4000, 40000, C[k].hz, &amp);
            for (i = 1; i < p.out; i++) { double e = fabs(L_(sm_y[i]) - L_(sm_y[i - 1])); if (e > step) step = e; }
            if (verbose) printf("  fit %u pitch %d, %u frames: %.1f Hz, the rest %.1f dB, amplitude %.0f, step %.0f\n", C[k].fit, C[k].pitch, p.out, C[k].hz, q, amp, step);
            OK(q < C[k].db && fabs(amp - 12000) < 400, "fit %u pitch %d, %u frames: %.1f Hz, the rest %.1f dB, amplitude %.0f", C[k].fit, C[k].pitch, p.out, C[k].hz, q, amp);
            OK(step < 12000 * 2 * M_PI * C[k].hz / 44100 * 1.5, "fit %u, %u frames: a click, step %.0f", C[k].fit, p.out, step);
        }
    }
    /* hits at uneven places: each one once, whole, on its time */
    p.pitch = 0, p.fit = SM_STRETCH, p.rate = 0;
    sm_n = p.b = 176400;
    {
        static const uint32_t at[] = { 0, 22050, 33000, 44100, 66150, 77175, 88200, 99225, 121275, 132300, 143325, 154350, 165375 };
        static const uint32_t N[] = { 132300, 150000, 200000, 235200 };
        uint32_t c, h = sizeof at / sizeof at[0];
        memset(sm_x, 0, sm_n * 4u);
        for (k = 0; k < h; k++)
            for (i = 0; i < 9000 && at[k] + i < sm_n; i++) {
                int v = (int)((noise(i + k * 77, 0) >> 8) * exp(-(double)i / 1800));
                sm_x[at[k] + i] = (uint32_t)v << 16 | (uint16_t)v;
            }
        for (c = 0; c < 4; c++) {
            p.out = N[c];
            sm_go(p, work);
            for (k = 0; k < h; k++) {            /* the first 1500 frames of each hit, exact, at its scaled time */
                uint32_t t = (uint32_t)((uint64_t)at[k] * N[c] / sm_n), bd = 99999, o, bo = 0;
                for (o = t > 80 ? t - 80 : 0; o < t + 80; o++) {
                    uint32_t bad = 0;
                    for (i = 0; i < 1500; i++) bad += fabs(L_(sm_y[o + i]) - L_(sm_x[at[k] + i])) > 700;
                    if (bad < bd) bd = bad, bo = o;
                }
                OK(bd < 20 && abs((int)(bo - t)) <= 34, "%u -> %u: hit %u: %u frames wrong, %d frames off", sm_n, N[c], k, bd, (int)(bo - t));
            }
            for (n = 0, i = 400; i + 64 < N[c]; i += 32) {  /* and no other: attacks counted */
                double a0 = 0, a1 = 0;
                for (k = 0; k < 256; k++) a0 += fabs(L_(sm_y[i - 1 - k]));
                for (k = 0; k < 64; k++) a1 += fabs(L_(sm_y[i + k]));
                if (a1 / 64 > 1500 && a1 / 64 > 2.5 * a0 / 256) { if (verbose) printf(" %.0f", i * (double)sm_n / N[c]); n++, i += 1500; }
            }
            if (verbose) printf(" <- hits, %u -> %u\n", sm_n, N[c]);
            OK(n == h - 1, "%u -> %u: %u hits after the first, not %u", sm_n, N[c], n, h - 1);
        }
        i = sm_attack(&(sm_src_t){ sm_get, 0, sm_n }, 66150 + 400, work);
        OK(i <= 66150 && i + 100 > 66150, "the attack near a start: %u", i);
        i = sm_attack(&(sm_src_t){ sm_get, 0, sm_n }, 60000, work);
        OK(i == 60000, "no attack near: %u", i);
    }
    /* the gain; the end meets the start */
    for (i = 0; i < 44100; i++) { int v = (int)lrint(1000 * cos(2 * M_PI * 100.3 * i / 44100.0)); sm_x[i] = (uint32_t)v << 16 | (uint16_t)-v; }
    sm_n = p.b = 44100, p.fit = SM_CUT, p.out = 44000, p.gain = SM_AUTO;
    sm_go(p, work);
    for (n = 0, i = 0; i < p.out; i++) { double e = fabs(L_(sm_y[i])); if (e > n) n = (uint32_t)e; }
    OK(n > 14000 && n < 17000, "normalised, +24 dB at most: %u", n);
    OK(fabs(L_(sm_y[p.out - 1]) - L_(sm_y[0])) < 500, "the end meets the start: %.0f %.0f", L_(sm_y[p.out - 1]), L_(sm_y[0]));
    /* the rate */
    {
        static const uint32_t F[] = { 48000, 96000, 22050, 32000, 8000, 47999 };
        p.gain = 0;
        for (k = 0; k < 6; k++) {
            sm_src_t s = { sm_get, 0, F[k] * 2u };
            uint32_t m = 0;
            sm_dst_t d = { sm_put, 0, &m };
            sm_n = s.frames;
            for (i = 0; i < sm_n; i++) { int v = (int)lrint(12000 * sin(2 * M_PI * 1000 * i / (double)F[k])); sm_x[i] = (uint32_t)v << 16 | (uint16_t)v; }
            OK(!sm_convert(&s, F[k], 44100, 88200, &d, work) && m == 88200, "%u Hz", F[k]);
            q = purity(sm_y, 4000, 44100, 1000, &amp);
            OK(q < (F[k] == 47999 ? -60 : -66) && fabs(amp - 12000) < 60, "%u Hz: the rest %.1f dB, amplitude %.0f", F[k], q, amp);
            if (verbose) printf("  %u Hz: the rest %.1f dB, amplitude %.0f\n", F[k], q, amp);
        }
    }
    free(sm_x), free(sm_y), free(work);
}

/* ---------------------------------------------------------------- the voice tuner */
#define TNN (44100u * 8u)
static int16_t tn_x[2 * TNN], tn_y[2 * TNN];
static double tn_ph;
static uint32_t tn_o;                             /* frames so far */
static void tn_begin(int key, int scale, int speed, int amount) { tn_par_t p = { (uint8_t)key, (uint8_t)scale, (uint16_t)speed, (uint8_t)amount, 4400 }; tn_set(&p); tn_start(); tn_ph = 0; tn_o = 0; }
/* a voice: a dozen harmonics under two formants; f(t) its pitch; n frames of it, and what comes out */
static void tn_sing(double (*f)(uint32_t), uint32_t n, double amp)
{
    uint32_t i, k;
    for (i = 0; i < n; i++) {
        double h = f(tn_o + i), v = 0;
        tn_ph += h / 44100;
        for (k = 1; k <= 12 && k * h < 9000; k++) {
            double q = k * h, a = 1 / (1 + pow((q - 550) / 250, 2)) + .5 / (1 + pow((q - 1700) / 300, 2)) + .25 / k;
            v += a * sin(2 * M_PI * k * tn_ph + k * k);
        }
        tn_x[2 * (tn_o + i)] = (int16_t)lrint(amp * v);
        tn_x[2 * (tn_o + i) + 1] = (int16_t)lrint(amp * .6 * v);
    }
    for (i = 0; i < n; i += k) {
        k = n - i < 64 ? n - i : i % 5 ? 64 : 48;
        memcpy(tn_y + 2 * (tn_o + i), tn_x + 2 * (tn_o + i), k * 4);
        tn_run(tn_y + 2 * (tn_o + i), k, TN_CORRECT);
    }
    tn_o += n;
}
/* the pitch of n frames at x, near f: the phases of its first harmonics, half the window apart; and what is left without
 * its harmonics, dB */
static double tn_pitch(const int16_t *x, uint32_t n, double f, double *left)
{
    uint32_t i, k, it;
    double tot = 0, sum = 0;
    for (it = 0; it < 6; it++) {
        double num = 0, den = 0;
        for (k = 1; k <= 6; k++) {
            double c[2] = { 0, 0 }, s[2] = { 0, 0 }, d;
            for (i = 0; i < n; i++) {
                uint32_t j = i % (n / 2);
                double w = .5 - .5 * cos(2 * M_PI * (j + .5) / (n / 2)), a = 2 * M_PI * k * f * i / 44100;
                c[i >= n / 2] += w * x[2 * i] * cos(a), s[i >= n / 2] += w * x[2 * i] * sin(a);
            }
            d = atan2(s[0] * c[1] - c[0] * s[1], c[0] * c[1] + s[0] * s[1]);   /* (phase gone back: too high) */
            num += d * k * hypot(c[1], s[1]), den += k * k * hypot(c[1], s[1]);
        }
        f += num / den / (2 * M_PI) * 44100 / (n / 2.);
    }
    for (i = 0; i < n; i++) { double w = .5 - .5 * cos(2 * M_PI * (i + .5) / n); tot += w * w * x[2 * i] * x[2 * i]; }
    for (k = 1; k <= 14; k++) {
        double c = 0, s = 0, ww = 0;
        for (i = 0; i < n; i++) { double w = .5 - .5 * cos(2 * M_PI * (i + .5) / n), a = 2 * M_PI * k * f * i / 44100; c += w * x[2 * i] * cos(a), s += w * x[2 * i] * sin(a), ww += w; }
        sum += 2 * (c * c + s * s) / ww / ww * (n * .375);
    }
    if (left) *left = 10 * log10(fabs(tot - sum) / tot + 1e-12);
    return f;
}
static double tn_f0, tn_vib;
static double tn_flat(uint32_t i) { return tn_f0; }
static double tn_wave(uint32_t i) { return tn_f0 * pow(2, tn_vib * sin(2 * M_PI * 5.5 * i / 44100) / 1200); }
static double tn_hz(int note) { return 440 * pow(2, (note - 69) / 12.); }
static double cents(double a, double b) { return 1200 * log2(a / b); }
static void t_tune(void)
{
    double worst = 0, wm = 0, wl = -200;
    int i, k;
    tn_view_t v;
    tn_init();
    srand(5);
    for (i = 0; i < 40; i++) {                    /* a held note, up to 45 cents out: heard as it is, and put right */
        int note = 38 + rand() % 45;              /* D2 73 Hz .. B5 988 */
        double off = rand() % 91 - 45, l, f, m;
        tn_begin(0, TN_CHROMATIC, 0, 100);
        tn_f0 = tn_hz(note) * pow(2, off / 1200);
        tn_sing(tn_flat, 44100, 7000);
        tn_view(&v);
        m = v.voiced ? fabs(v.cents - (100. * note + off)) : 999;
        if (m > wm) wm = m;
        OK(v.voiced && v.note == note && m < 3, "note %d %+.0f: heard %d cents, to %d", note, off, v.cents, v.note);
        f = tn_pitch(tn_y + 2 * 20000, 22050, tn_hz(note), 0);
        m = fabs(cents(f, tn_hz(note)));
        for (l = -200, k = 0; k < 8; k++) {       /* (short windows: jumps, not a tenth of a cent of drift) */
            double u, z;
            tn_pitch(tn_x + 2 * (18000 + k * 3000), 4096, tn_f0, &z);
            tn_pitch(tn_y + 2 * (18000 + k * 3000), 4096, f, &u);
            if (u > l) l = u;
            (void)z;
        }
        if (m > worst) worst = m;
        if (l > wl) wl = l;
        OK(m < 4, "note %d %+.0f: comes out %.1f cents off", note, off, m);
        OK(l < -36, "note %d %+.0f: %.1f dB beside its harmonics", note, off, l);
        if (verbose) printf("    %2d %+3.0f: %.2f cents, rest %.1f dB\n", note, off, m, l);
    }
    printf("  heard within %.2f cents, put within %.2f, the rest under %.1f dB\n", wm, worst, wl);

    for (i = 0; i < 12; i++) {                    /* C major: the black notes go to a neighbour */
        int note = 60 + i, to;
        tn_begin(0, TN_MAJOR, 0, 100);
        tn_f0 = tn_hz(note) * pow(2, 8 / 1200.);
        tn_sing(tn_flat, 22050, 7000);
        tn_view(&v);
        to = v.note % 12;
        OK((0xab5 >> to & 1) && abs(v.note - note) <= 1 && ((0xab5 >> i & 1) ? v.note == note : 1), "C major: %d goes to %d", note, v.note);
        tn_begin(2, TN_MINOR, 0, 100);            /* D minor */
        tn_sing(tn_flat, 22050, 7000);
        tn_view(&v);
        OK(0x5ad >> ((v.note + 10) % 12) & 1, "D minor: %d goes to %d", note, v.note);
    }
    tn_begin(0, TN_CHROMATIC, 0, 50);             /* half the way */
    tn_f0 = tn_hz(57) * pow(2, 40 / 1200.);
    tn_sing(tn_flat, 44100, 7000);
    OK(fabs(cents(tn_pitch(tn_y + 2 * 20000, 4096, tn_f0, 0), tn_hz(57)) - 20) < 3, "amount 50 %%: %.1f", cents(tn_pitch(tn_y + 2 * 20000, 4096, tn_f0, 0), tn_hz(57)));

    /* vibrato: slow keeps it, fast takes it away */
    for (k = 0; k < 2; k++) {
        double lo = 1e9, hi = -1e9;
        tn_begin(0, TN_CHROMATIC, k ? 0 : 200, 100);
        tn_f0 = tn_hz(57), tn_vib = 40;
        tn_sing(tn_wave, 88200, 7000);
        for (i = 44100; i < 80000; i += 700) {
            double c = cents(tn_pitch(tn_y + 2 * i, 1764, tn_hz(57), 0), tn_hz(57));
            if (c < lo) lo = c;
            if (c > hi) hi = c;
        }
        if (verbose) printf("    vibrato of +-40: %.0f .. %.0f at %s\n", lo, hi, k ? "once" : "200 ms");
        OK(k ? hi - lo < 36 : hi - lo > 60, "vibrato %.0f .. %.0f, speed %d", lo, hi, k ? 0 : 200);
    }
    {                                             /* a slide over three octaves, breath 24 dB under it: followed, no octave lost */
        uint32_t n = 44100 * 6, off = 0, all = 0;
        tn_begin(0, TN_CHROMATIC, 0, 100);
        for (k = 0; k < (int)n; k += 64) {
            double f = 90 * pow(2, 3. * k / n), v0 = 0;
            for (i = 0; i < 64; i++) {
                int h;
                tn_ph += f / 44100;
                for (h = 1, v0 = 0; h <= 10; h++) v0 += sin(2 * M_PI * h * tn_ph + h * h) / (1 + pow((h * f - 600) / 300, 2));
                tn_x[2 * i] = tn_x[2 * i + 1] = (int16_t)(5000 * v0 + rand() % 1000 - 500);
            }
            tn_run(tn_x, 64, TN_CORRECT);
            tn_view(&v);
            if (k < 4096) continue;
            all++;
            if (!v.voiced || fabs(cents(f, 440) + 6900 - v.cents) > 40) off++;
        }
        if (verbose) printf("    slide: %u of %u pieces off\n", off, all);
        OK(off * 100 < all, "slide: %u of %u pieces off", off, all);
    }
    /* no pitch: every bit as it came, TN_DELAY later; after singing too, soon */
    tn_begin(0, TN_CHROMATIC, 0, 100);
    tn_f0 = tn_hz(50) * pow(2, 30 / 1200.);
    for (k = 0; k < 2; k++) {
        uint32_t n = 44100, a = tn_o, bad = 0, j;
        for (j = 0; j < 2 * n; j++) tn_x[2 * a + j] = (int16_t)(rand() % 12001 - 6000);
        memcpy(tn_y + 2 * a, tn_x + 2 * a, n * 4);
        for (j = 0; j < n; j += 60) tn_run(tn_y + 2 * (a + j), 60, TN_CORRECT);
        tn_o += n;
        for (j = a + (k ? 3000 : TN_DELAY); j < a + n; j++) bad += tn_y[2 * j] != tn_x[2 * (j - TN_DELAY)] || tn_y[2 * j + 1] != tn_x[2 * (j - TN_DELAY) + 1];
        OK(!bad, "noise %d: %u of %u frames not as they came", k, bad, n);
        if (!k) tn_sing(tn_flat, 44100, 7000);
    }
    {                                             /* notes one after another, slides, breaths: no jump louder than the voice's own */
        int32_t own = 0, got = 0;
        uint32_t j;
        tn_begin(0, TN_PENTA, 10, 100);
        for (k = 0; k < 12; k++) {
            tn_f0 = 90 + rand() % 500, tn_vib = rand() % 60;
            tn_sing(tn_wave, 18000, 5000);
        }
        for (j = 2000; j + 1 < tn_o; j++) {
            int32_t d = abs(tn_x[2 * j + 2] - tn_x[2 * j]), e = abs(tn_y[2 * j + 2] - tn_y[2 * j]);
            if (d > own) own = d;
            if (e > got) got = e;
        }
        if (verbose) printf("    steepest step: %d in, %d out\n", own, got);
        OK(got < own * 13 / 10, "a click: %d against %d", got, own);
    }
    {                                             /* in the looper: a take is where it was played, tuner or not */
        uint32_t bar = lp_bar_frames(1200, 4), a, j, bad = 0;
        const int16_t *x;
        reset();
        sig = noise;
        lp_tempo(1200, 4);
        lp_e.countin = 0;
        lp_e.rec_bars = 1;
        lp_e.tune_rq = TN_CORRECT;
        run(4096);
        OK(lp_e.tune == TN_CORRECT && lp_e.io_lat == (int)(lat + TN_DELAY), "it is on");
        lp_cmd(OP_ARM, 2);
        lp_cmd(OP_PLAY, 0);
        wait_rec(2, 2 * bar);
        a = rec_at(2);
        run_to(a + bar + 2000);
        wait_idle();
        x = file_[2];
        for (j = 0; j < bar - lp_t[2].p->lead; j++) bad += x[2 * j] != played_at(a + j)[0] || x[2 * j + 1] != played_at(a + j)[1];
        OK(!bad, "a take of noise through the tuner: %u of %u frames not as played", bad, bar);
        lp_e.tune_rq = 0;
    }
}

static void t_long(void)
{
    one_take(3000, 1, 1, 0, 129.5, 256, "free, stop in bar 130");
    one_take(3000, 1, 0, 128, -1, 128, "preset 128");
}

/* the longest file, 2 GB: 32768 bars of 16384 frames.  The middle is skipped by moving the engine's counts on by whole
 * rounds of its memory */
static uint32_t h_a, h_skip, h_bad, h_n;
static void huge_wr(uint32_t b, const int16_t *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint32_t f = b * LP_BFR + i;
        const int16_t *w = played_at(h_a + (f >= h_skip ? f - h_skip : f));
        if (f >= LP_MAXFR - LP_SEAM) break;      /* (the seam) */
        h_bad += w[0] != s[2 * i] || w[1] != s[2 * i + 1];
    }
    h_n = b + 1;
}
static void t_huge(void)
{
    static uint8_t h[TAKE_HDR];
    uint32_t bar = lp_bar_frames(1615, 1), ring, skip, a, f, bad = 0, first = 0;
    OK(bar == 16384, "bar of %u", bar);
    OK(lp_fit_bars(LP_MAXFR, bar) == 32768 && lp_fit_bars(LP_MAXFR - 1, bar) == 16384 && lp_fit_bars(bar - 1, bar) == 0 &&
       lp_fit_bars(LP_MAXFR, lp_bar_frames(LP_BPM_MIN, LP_MAXBEATS)) == 512, "bars that fit");
    take_header(h, LP_MAXFR, LP_SEAM, LP_SR);
    OK(take_frames(h, TAKE_HDR + LP_MAXFR * 4u) == LP_MAXFR, "its header");
    reset();                                     /* a loop of that length: over its end, and a short one with it */
    huge = 1;
    lp_tempo(1615, 1);
    run(256);
    OK(!lp_load(0, 1, LP_MAXFR, 32768), "load");
    run(44100);
    OK(lp_t[0].st == LP_LOOP && lp_t[0].p->bars == 32768 && lp_e.cyc == LP_MAXFR, "loaded");
    a = o_n;
    lp_cmd(OP_PLAY, 0);
    run(20000);
    lp_e.pos += 32750 * (int32_t)bar, lp_e.bar += 32750, a -= 32750 * bar;
    run(44100);
    lp_e.under = 0;
    for (first = o_n; o_n < first + 40 * bar;) pass();
    for (f = first; f < o_n; f++) {
        uint32_t ph = (f - a) % LP_MAXFR;
        int c;
        for (c = 0; c < 2; c++) bad += cf_sat16r8((int32_t)(((int64_t)((made(ph, c) * (int32_t)g_unity) >> 7) * 32767) >> 15)) != (c ? OR(f) : OL(f));
    }
    OK(!bad && !lp_e.under, "a 2 GB loop over its end: %u wrong, %u late", bad, lp_e.under);
    OK(lp_e.bar < 40, "round again: bar %d", lp_e.bar);
    blocks = LP_MINMEM;                          /* a take nobody stops: it ends there (a round of 8 blocks: 4 bars) */
    reset();
    blocks = dflt;
    huge = 1;
    lp_tempo(1615, 1);
    run(4096);
    h_skip = 0xffffffffu, h_bad = 0;
    lp_e.countin = 0;
    lp_cmd(OP_ARM, 3);
    lp_cmd(OP_PLAY, 0);
    wait_rec(3, 1000);
    h_a = a = rec_at(3);
    run(256);
    ring = lp_t[3].p->ring * LP_BFR;
    run_to(a + 6 * ring);
    OK(lp_t[3].done > LP_HEAD && !(ring % bar), "writing");
    skip = (LP_MAXFR - 9 * ring) / ring * ring;
    h_skip = skip;
    lp_t[3].a -= skip, lp_t[3].n += skip, lp_t[3].done += skip / LP_BFR;
    lp_e.pos += (int32_t)skip, lp_e.bar += (int32_t)(skip / bar);
    f = LP_MAXFR - skip;
    run_to(a + f - 1000);
    OK(lp_e.rec == 3, "still going at %d", lp_e.bar);
    run_to(a + f + 20000);
    OK(lp_e.rec < 0 && lp_t[3].p->len == LP_MAXFR && lp_t[3].p->bars == 32768, "it ends at 2 GB: %u frames", lp_t[3].p->len);
    wait_idle();
    OK(h_n == LP_MAXFR / LP_BFR && !h_bad, "its file: %u blocks, %u frames wrong", h_n, h_bad);
    OK(!lp_e.late, "late");
}

/* the takes on top of others: bar 1 of the cycle, every length; all of them checked together */
static void t_cycle(void)
{
    static const uint32_t BARS[8] = { 4, 1, 2, 8, 4, 16, 1, 2 };
    int tr[8], k;
    uint32_t len[8], bar, a0 = 0, a, cyc = 0;
    reset();
    lp_tempo(1400, 4);
    bar = lp_e.bar_fr ? lp_bar_frames(1400, 4) : 0;
    run(2000);
    for (k = 0; k < 8; k++) {
        lp_e.rec_bars = (uint8_t)BARS[k];
        lp_cmd(OP_ARM, k);
        if (!k) lp_cmd(OP_PLAY, 0);
        else run(bar / 3 + 777u * (uint32_t)k);
        wait_rec(k, 20 * bar);
        a = rec_at(k);
        if (!k) a0 = a;
        else OK((a - a0) % cyc == 0, "take %d starts %u frames past bar 1", k, (a - a0) % cyc);
        tr[k] = k;
        len[k] = BARS[k] * bar;
        if (len[k] > cyc) cyc = len[k], a0 = a;   /* (the longest: the cycle's bar 1 is its own) */
        while (lp_e.rec == k) pass();
        OK(lp_e.cyc == cyc && lp_e.cyc_bars == cyc / bar, "cycle %u, not %u", lp_e.cyc, cyc);
        wait_idle();
        take_is(k, a, len[k], "a take on the others");
        run_to(a + len[k] + 6000);
        a = o_n;
        run(bar * 2);
        out_ok(tr, len, k + 1, a0, a, o_n, "the loops together");
    }
    run(cyc * 2);
    a = o_n;
    run(cyc + bar);
    out_ok(tr, len, 8, a0, a, o_n, "the eight");
    OK(!lp_e.under && !lp_e.late && !lp_e.err, "late: %u reads, %u takes", lp_e.under, lp_e.late);
    if (verbose) printf("    eight tracks: least ahead %d frames, spans/block %.2f\n", lp_e.min_left, (double)lp_e.spans / lp_e.blocks);
    /* stop, start: from bar 1 at once, the long ones too */
    lp_cmd(OP_STOP, 0);
    run(300);
    OK(!lp_e.run, "stopped");
    a = o_n;
    run(4000);
    for (k = 0; k < 4000; k++) if (out[a + (uint32_t)k]) break;
    OK(k == 4000, "sound while stopped");
    a = o_n;
    lp_cmd(OP_PLAY, 0);
    run(cyc + bar);
    out_ok(tr, len, 8, a, a + 64, o_n, "played again from bar 1");
    /* stopped and started again at once, five times: the first blocks are in memory */
    for (k = 0; k < 5; k++) {
        run(bar + 12345);
        lp_cmd(OP_STOP, 0);
        run(256);
        a = o_n;
        lp_cmd(OP_PLAY, 0);
        run(2 * bar);
        out_ok(tr, len, 8, a, a + 64, o_n, "stopped and started at once");
    }
    OK(!lp_e.under, "%u reads late after the stops", lp_e.under);
}

/* two takes with no gap: the second starts on the frame the first ends */
static void t_chain(void)
{
    uint32_t bar, a, b, len[2];
    int tr[2] = { 0, 1 };
    reset();
    lp_tempo(1200, 4);
    bar = 88200;
    lp_e.rec_bars = 4;
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    wait_rec(0, 200000);
    a = rec_at(0);
    run(bar);
    lp_cmd(OP_ARM, 1);
    wait_rec(1, 5 * bar);
    b = rec_at(1);
    OK(b == a + 4 * bar, "the second take starts %u after the first", b - a);
    run_to(b + 4 * bar + 6000);
    wait_idle();
    take_is(0, a, 4 * bar, "first of two");
    take_is(1, b, 4 * bar, "second of two");
    len[0] = len[1] = 4 * bar;
    a = o_n;
    run(5 * bar);
    out_ok(tr, len, 2, b, a, o_n, "both");
}

/* a take over a loop: the old one until bar 1, then the new one; a load (UN/REDO) back; clear */
static void t_replace(void)
{
    uint32_t bar = 88200, a, b, len = 2 * bar, k, x;
    int tr[1] = { 0 };
    int16_t *old;
    reset();
    lp_e.rec_bars = 2;
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    wait_rec(0, 200000);
    a = rec_at(0);
    run_to(a + len + 6000);
    wait_idle();
    old = malloc(len * 4 + LP_BBYTES);
    memcpy(old, file_[0], len * 4);
    lp_cmd(OP_ARM, 0);
    wait_rec(0, 3 * bar);
    b = rec_at(0);
    OK((b - a) % len == 0, "the new take on bar 1");
    out_ok(tr, &len, 1, a, a + len + 64, b, "the old loop until bar 1");
    run_to(b + len + 6000);
    for (k = b + 256, x = 0; k < b + len - LP_SEAM; k++) x += out[k] != 0;
    OK(!x, "%u frames of sound under the new take", x);
    wait_idle();
    take_is(0, b, len, "the new take");
    memcpy(file_[0], old, len * 4);              /* the old one again, as UN/REDO's file */
    OK(lp_load(0, 1, len, 2) == 0, "load");
    run(44100);
    a = o_n;
    run(3 * bar);
    out_ok(tr, &len, 1, b, a, o_n, "the old loop loaded back in time");
    lp_cmd(OP_CLEAR, 0);
    run(1000);
    OK(lp_t[0].st == LP_EMPTY && !lp_e.cyc, "cleared");
    for (k = o_n - 500, x = 0; k < o_n; k++) x += out[k] != 0;
    OK(!x, "sound after a clear");
    OK(lp_tempo(900, 3) == 0, "the tempo is free again");
    run(1000);
    OK(lp_e.bpm10 == 900 && lp_e.beats == 3, "tempo %u", lp_e.bpm10);
    free(old);
}

/* long loops from the card: every track 32 bars long at 60 BPM (128 s), a take coming in at the same time */
static void t_card(void)
{
    uint32_t bar = lp_bar_frames(600, 4), len[8], k, i, a, bl;
    int tr[8];
    reset();
    lp_tempo(600, 4);
    run(256);
    for (k = 0; k < 7; k++) {
        tr[k] = (int)k;
        len[k] = (k < 5 ? 32u : k == 5 ? 4u : 1u) * bar;
        bl = (len[k] + LP_BFR - 1) / LP_BFR;
        file_size((int)k, bl);
        for (i = 0; i < 2 * bl * LP_BFR; i++) file_[k][i] = (int16_t)((int32_t)((i * 7919u + k * 104729u) * 2654435761u) >> 19);
        OK(!lp_load((int)k, 1, len[k], len[k] / bar), "load");
    }
    run(44100 * 3);
    for (k = 0; k < 7; k++) OK(lp_t[k].st == LP_LOOP, "track %u not loaded", k);
    a = o_n;
    lp_e.countin = 0;
    lp_e.rec_bars = 16;
    lp_cmd(OP_ARM, 7);
    lp_cmd(OP_PLAY, 0);
    run(33 * bar);
    OK(!lp_e.under && !lp_e.late, "late: %u reads, %u takes", lp_e.under, lp_e.late);
    out_ok(tr, len, 7, a, a + 64, a + 16 * bar - LP_SEAM, "seven from the card, one coming in");
    wait_idle();
    take_is(7, a, 16 * bar, "the take");
    tr[7] = 7, len[7] = 16 * bar;
    out_ok(tr, len, 8, a, a + 16 * bar + 64, o_n, "eight from the card");
    if (verbose) printf("    eight from the card: least ahead %d frames (%.0f ms)\n", lp_e.min_left, lp_e.min_left / 44.1);
    OK(lp_e.min_left > 8192, "only %d frames ahead", lp_e.min_left);
    /* the card stops for 400 ms now and then (its own housekeeping) */
    lp_e.min_left = 0x7fffffff;
    for (k = 0; k < 12; k++) { stall_ms = 400; run(2000); stall_ms = 0; run(44100 * 2); }
    OK(!lp_e.under, "%u reads late with a card that stalls", lp_e.under);
    if (verbose) printf("    with 400 ms stalls: least ahead %d frames\n", lp_e.min_left);
}

/* the memory: eight loops of 4 s go in whole and the card is left alone; a take, a longer loop, another version take their
 * part of it while they play, and give it back: not a sample of it heard */
static void noise_file(int t, uint32_t len, uint32_t seed)
{
    uint32_t i, bl = (len + LP_BFR - 1) / LP_BFR;
    file_size(t, bl);
    for (i = 0; i < 2 * bl * LP_BFR; i++) file_[t][i] = (int16_t)((int32_t)((i * 7919u + seed * 104729u) * 2654435761u) >> 19);
}
static uint32_t whole(void) { uint32_t i, n = 0; for (i = 0; i < LP_TR; i++) n += lp_t[i].st == LP_LOOP && lp_t[i].p->res; return n; }
static void t_memory(void)
{
    uint32_t bar = lp_bar_frames(1200, 4), len[8], k, a, b, rd, v;
    int tr[8] = { 0, 1, 2, 3, 4, 5, 6, 7 }, o7[7] = { 0, 1, 2, 4, 5, 6, 7 };
    for (v = 0; v < 3; v++) {
        uint32_t l7[7];
        blocks = v == 2 ? 140 : 185;
        reset();
        blocks = dflt;
        mid_io = v;
        lp_tempo(1200, 4);
        run(256);
        for (k = 0; k < 8; k++) {
            len[k] = 2 * bar;
            noise_file((int)k, len[k], k);
            lp_load((int)k, 1, len[k], 2);
        }
        for (k = 0; k < 7; k++) l7[k] = 2 * bar;
        run(44100);
        a = o_n;
        lp_cmd(OP_PLAY, 0);
        run(6 * bar);
        OK(whole() == (v == 2 ? 4 : 8), "%u: %u loops whole in memory", v, whole());
        rd = lp_e.rd_n;
        run(4 * bar);
        OK(v == 2 || lp_e.rd_n == rd, "%u: %u blocks read with all of it in memory", v, lp_e.rd_n - rd);
        out_ok(tr, len, 8, a, a + 64, o_n, "eight of 4 s");
        lp_e.rec_bars = 8;                       /* T4 again, 16 s: 87 blocks, more than there is */
        lp_cmd(OP_ARM, 3);
        wait_rec(3, 5 * bar);
        b = rec_at(3);
        run(9 * bar);
        wait_idle();
        OK(!lp_e.under && !lp_e.late, "late: %u reads, %u takes", lp_e.under, lp_e.late);
        take_is(3, b, 8 * bar, "the take");
        out_ok(o7, l7, 7, a, b + 64, b + 8 * bar - LP_PRE, "the others while it came in");
        len[3] = 8 * bar;
        b = lp_t[3].a;
        run(4 * bar);
        OK(whole() == (v == 2 ? 4 : 7), "%u: %u loops whole, a long one there", v, whole());
        {                                        /* (the long one from its own bar 1) */
            uint32_t f, bad = 0;
            for (f = o_n - 3 * bar; f < o_n; f++) {
                int32_t s = (file_[3][2 * ((f - b) % len[3])] * (int32_t)g_unity) >> 7;
                for (k = 0; k < 7; k++) s += (file_[o7[k]][2 * ((f - a) % l7[k])] * (int32_t)g_unity) >> 7;
                bad += cf_sat16r8((int32_t)(((int64_t)s * 32767) >> 15)) != OL(f);
            }
            OK(!bad, "%u: eight, one of 16 s: %u wrong", v, bad);
        }
        lp_cmd(OP_CLEAR, 5);
        lp_cmd(OP_CLEAR, 6);
        lp_cmd(OP_CLEAR, 7);
        run(10 * bar);
        OK(whole() == (v == 2 ? 4 : 5), "%u: %u loops whole of the five left", v, whole());
        rd = lp_e.rd_n;
        run(8 * bar);
        OK(v == 2 || lp_e.rd_n == rd, "%u: %u blocks read with five there", v, lp_e.rd_n - rd);
        OK(!lp_e.under && !lp_e.late, "late: %u reads, %u takes", lp_e.under, lp_e.late);
        if (verbose) printf("    %u blocks: least ahead %d frames\n", lp_e.mem_n, lp_e.min_left);
    }
}

/* the click: each beat on its frame, the first one another; the count-in; the modes */
static void t_click(void)
{
    static const uint32_t TB[4][2] = { { 1200, 4 }, { 1333, 3 }, { 971, 5 }, { 2400, 7 } };
    uint32_t k;
    for (k = 0; k < 4; k++) {
        uint32_t bar = lp_bar_frames(TB[k][0], TB[k][1]), bt = TB[k][1], b, a, i, miss = 0, same = 0, peak1 = 0, peak = 0;
        reset();
        sig = quiet;
        lp_tempo(TB[k][0], bt);
        run(512);
        lp_e.click = CLICK_ON;
        lp_e.countin = 2;
        lp_cmd(OP_ARM, 0);
        a = o_n;
        lp_cmd(OP_PLAY, 0);
        run(6 * bar);
        for (b = 0; b < 5 * bt; b++) {
            uint32_t f = a + b / bt * bar + (b % bt) * bar / bt, z, p = 0;
            for (z = 1; z < 200 && !out[f - z]; z++) ;
            if (f > a + 200 && z < 200) miss++;                       /* sound before the beat */
            for (z = 0; z < 8 && !out[f + z]; z++) ;
            if (z == 8) miss++;                                       /* none on it */
            for (i = 0; i < 1000; i++) if ((uint32_t)abs(OL(f + i)) > p) p = (uint32_t)abs(OL(f + i));
            if (b % bt == 0) peak1 = p; else peak = p;
            if (b % bt && p * 3 > peak1 * 2) same++;
        }
        OK(!miss, "%u beats off their frame at %u/%u", miss, TB[k][0], bt);
        OK(!same && peak > 1000, "the first beat is not louder (%u, %u)", peak1, peak);
    }
    {   /* CLICK_REC: the count-in and the take, nothing after */
        uint32_t a, i, n1 = 0, n2 = 0;
        reset();
        sig = quiet;
        lp_e.click = CLICK_REC;
        lp_e.rec_bars = 1;
        lp_cmd(OP_ARM, 0);
        a = o_n;
        lp_cmd(OP_PLAY, 0);
        run(5 * 88200);
        for (i = a; i < a + 2 * 88200; i++) n1 += out[i] != 0;
        for (i = a + 2 * 88200 + 2000; i < o_n; i++) n2 += out[i] != 0;
        OK(n1 > 5000 && !n2, "click only while recording: %u, %u", n1, n2);
    }
}

/* the tempo moved while only the click runs: the place in the bar kept, the beats go on at the new one */
static void t_tempo(void)
{
    uint32_t k, last = 0, n = 0, i;
    reset();
    sig = quiet;
    lp_e.click = CLICK_ON;
    lp_cmd(OP_PLAY, 0);
    run(100000);
    for (k = 0; k < 40; k++) {
        OK(lp_tempo(600 + k * 50, 3 + k % 4) == 0, "tempo");
        run(7777);
        OK(lp_e.pos >= lp_e.bar * (int32_t)lp_e.bar_fr && lp_e.pos < (lp_e.bar + 1) * (int32_t)lp_e.bar_fr, "pos out of its bar");
        OK((uint32_t)(lp_e.pos - lp_e.bar * (int32_t)lp_e.bar_fr) >= lp_e.beat_at[lp_e.beat] || lp_e.tick_, "pos before its beat");
    }
    lp_tempo(1200, 4);
    run(88200);
    n = o_n;
    run(88200 * 2);
    for (i = n; i < o_n; i++) if (out[i] && !out[i - 1] && !out[i - 2] && !out[i - 300]) {
        if (last) OK(i - last == 22050, "beats %u apart after the changes", i - last);
        last = i;
    }
    OK(last, "no click");
}

/* STOP twice: the take ends on its bar and the transport with it; the loop then plays from bar 1 */
static void t_stop2(void)
{
    uint32_t a, len = 2 * 88200, b;
    int tr[1] = { 5 };
    reset();
    lp_cmd(OP_ARM, 5);
    lp_cmd(OP_PLAY, 0);
    wait_rec(5, 200000);
    a = rec_at(5);
    heard_to(a + 100000);
    lp_cmd(OP_STOP, 0);
    run(2000);
    OK(lp_e.closing && !lp_e.stop_after && lp_e.run, "first STOP");
    lp_cmd(OP_STOP, 0);
    run(2000);
    OK(lp_e.stop_after && lp_e.run, "second STOP");
    run_to(a + len + 512);
    OK(!lp_e.run && lp_t[5].st == LP_LOOP, "stopped at the end of the take");
    wait_idle();
    take_is(5, a, len, "a take ended by STOP twice");
    b = o_n;
    lp_cmd(OP_PLAY, 0);
    run(3 * len);
    out_ok(tr, &len, 1, b, b + 64, o_n, "and played");
    /* STOP in the count-in: nothing recorded, still armed */
    lp_cmd(OP_STOP, 0);
    run(500);
    lp_cmd(OP_ARM, 6);
    lp_cmd(OP_PLAY, 0);
    run(20000);
    lp_cmd(OP_STOP, 0);
    run(88200 * 2);
    OK(!lp_e.run && lp_e.rec < 0 && lp_e.armed == 6 && lp_t[6].st == LP_EMPTY, "STOP in the count-in");
}

/* a card too slow for the take: it is given up with an error, the rest goes on */
static void t_slow(void)
{
    blocks = 185;                                /* (what it stands is what the memory holds) */
    uint32_t k;
    reset();
    lp_tempo(600, 4);
    lp_e.rec_bars = 32;
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    run(300000);
    wr_ms = 400;
    for (k = 0; k < 400 && !lp_e.aborted; k++) run(8192);
    OK(lp_e.aborted == 1 && lp_e.err == LPE_SLOW && lp_e.rec < 0 && lp_t[0].st == LP_EMPTY, "a slow card: aborted %u err %u", lp_e.aborted, lp_e.err);
    OK(lp_e.run, "the transport goes on");
    lp_e.aborted = lp_e.err = 0;
    wr_ms = 16;
    disk_ms = 0;
    lp_e.rec_bars = 1;
    lp_cmd(OP_ARM, 0);
    wait_rec(0, 500000);
    k = rec_at(0);
    run(2 * 176400 + 6000);
    wait_idle();
    take_is(0, k, 176400, "a take after it");
    /* given up by hand */
    lp_cmd(OP_ARM, 1);
    wait_rec(1, 500000);
    run(50000);
    lp_cmd(OP_ABORT, 0);
    run(2000);
    OK(lp_e.aborted == 2 && lp_t[1].tk == TK_NONE && lp_t[1].st == LP_EMPTY, "abort");
    lp_e.aborted = 0;
    lp_cmd(OP_ARM, 1);
    wait_rec(1, 500000);
    k = rec_at(1);
    run(2 * 176400 + 6000);
    wait_idle();
    take_is(1, k, 176400, "a take after an abort");
    /* the take's file not there yet: it waits in memory */
    wr_ready = 0;
    lp_cmd(OP_ARM, 2);
    wait_rec(2, 500000);
    k = rec_at(2);
    run(176400 + 60000);
    OK(lp_t[2].tk == TK_TAIL, "waits for its file");
    wr_ready = 1;
    wait_idle();
    take_is(2, k, 176400, "its file came late");
}

/* level, pan, send, mute, insert */
static void t_mix(void)
{
    static int32_t lr[256], sd[256];
    uint32_t a, len = 88200, i, bad = 0;
    int s;
    reset();
    lp_e.rec_bars = 1;
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    wait_rec(0, 200000);
    a = rec_at(0);
    run_to(a + len + 88200);
    wait_idle();
    lp_gains(0, 90, 20, 70);
    run(12800);
    s = lp_render(lr, sd, 128);
    OK(s == 1, "a send: render says %d", s);
    for (i = 0; i < 128; i++) {
        int16_t *f = file_[0] + 2 * ((o_n + i - a) % len);
        bad += lr[2 * i] != (f[0] * (lp_t[0].tgt[0] >> 16)) >> 7 || lr[2 * i + 1] != (f[1] * (lp_t[0].tgt[1] >> 16)) >> 7;
        bad += sd[2 * i] != (f[0] * (lp_t[0].tgt[2] >> 16)) >> 7 || sd[2 * i + 1] != (f[1] * (lp_t[0].tgt[3] >> 16)) >> 7;
    }
    o_n += 128;
    OK(!bad, "%u samples wrong with level, pan and send", bad);
    OK(lp_t[0].tgt[0] > lp_t[0].tgt[1], "pan to the left");
    lp_e.fx_insert = 1;
    s = lp_render(lr, sd, 128);
    for (bad = 0, i = 0; i < 128; i++) {
        int16_t *f = file_[0] + 2 * ((o_n + i - a) % len);
        bad += lr[2 * i] || lr[2 * i + 1] || sd[2 * i] != (f[0] * (lp_t[0].tgt[0] >> 16)) >> 7;
    }
    o_n += 128;
    OK(s == 1 && !bad, "insert: %u", bad);
    lp_e.fx_insert = 0;
    lp_gains(0, 90, 64, 0);
    run(12800);
    OK(lp_render(lr, sd, 128) == 2, "no send: AUDIO_DRY");
    o_n += 128;
    lp_t[0].mute = 1;
    lp_gains(0, 90, 64, 0);
    run(12800);
    OK(lp_render(lr, sd, 128) == 0, "muted: silence");
    o_n += 128;
    lp_t[0].mute = 0;
    lp_gains(0, 127, 64, 0);
    run(12800);
    {
        int tr[1] = { 0 };
        uint32_t f = o_n;
        run(88200 * 2);
        out_ok(tr, &len, 1, a, f, o_n, "unmuted, in time");
    }
    /* full scale: eight loops at once saturate, no wrap */
    OK(cf_sat16r8(0x7fffff * 8) == 32767, "saturation");
}

/* the monitor: heard with a fixed lag, only while it should */
static void t_monitor(void)
{
    uint32_t i, k, best = 0, n = 0;
    reset();
    sig = tone;
    lp_e.monitor = MON_AUTO;
    run(44100);
    for (i = 1000; i < o_n; i++) n += out[i] != 0;
    OK(!n, "heard while nothing is armed");
    lp_cmd(OP_ARM, 0);
    run(44100 * 2);
    for (k = 0; k < 2000 && !best; k++) {
        uint32_t bad = 0;
        for (i = o_n - 3000; i < o_n - 100 && bad < 3; i++) bad += abs(OL(i) - in16[2 * (i - k)]) > 3;
        if (bad < 3) best = k;
    }
    OK(best && best < 700, "the monitor's lag: %u", best);
    if (verbose) printf("    monitor: %u frames behind the input\n", best);
    OK(!lp_e.mon_cuts, "%u cuts", lp_e.mon_cuts);
    lp_cmd(OP_DISARM, 0);
    run(8000);
    for (n = 0, i = o_n - 3000; i < o_n; i++) n += out[i] != 0;
    OK(!n, "heard after disarming");
}

/* gains, channels */
static void t_input(void)
{
    uint32_t a, i, bad, m;
    for (m = FMT_A; m <= FMT_AB; m++) {
        reset();
        lp_e.in_gain[0] = 1 << 28;               /* +6 dB */
        lp_e.in_gain[1] = 1 << 26;
        lp_e.fmt = (uint8_t)m;
        lp_e.rec_bars = 1;
        lp_cmd(OP_ARM, 0);
        lp_cmd(OP_PLAY, 0);
        wait_rec(0, 200000);
        a = rec_at(0);
        run_to(a + 88200 + 6000);
        wait_idle();
        for (bad = 0, i = 0; i < 88200 - LP_SEAM; i++) {
            const int16_t *p = played_at(a + i);
            int w = m == FMT_A ? p[0] : m == FMT_B ? p[1] : (p[0] + p[1]) >> 1;
            bad += file_[0][2 * i] != w || file_[0][2 * i + 1] != w;
        }
        OK(!bad, "format %u: %u wrong", m, bad);
        OK(lp_e.in_pk[0] > 15000 && lp_e.in_pk[1] < 5000, "peaks %d %d", lp_e.in_pk[0], lp_e.in_pk[1]);
    }
}

/* the seam: a steady tone looped has no step at the loop's end, nor the first time it plays */
static void t_seam(void)
{
    uint32_t a, len = 88200, i;
    int worst = 0, inside = 0;
    reset();
    sig = tone;
    lp_e.rec_bars = 1;
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    wait_rec(0, 200000);
    a = rec_at(0);
    run_to(a + 3 * len);
    for (i = a + len - LP_SEAM + 1; i < a + 3 * len - 1; i++) {
        int d = abs(OL(i) - OL(i - 1));
        if (i > a + len + 1000 && i < a + 2 * len - 1000) { if (d > inside) inside = d; }
        else if (d > worst) worst = d;
    }
    OK(worst <= inside + inside / 2, "a step of %d at the seam, %d inside", worst, inside);
    if (verbose) printf("    seam: the largest step %d, inside the loop %d\n", worst, inside);
}

/* the block's size must not be heard */
static uint32_t scene(uint32_t n, int32_t *dst, uint32_t max)
{
    uint32_t bar = 88200;
    reset();
    call_n = n;
    lp_e.click = CLICK_ON;
    lp_e.rec_bars = 2;
    run(12800);
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    run_to(12800 + 5 * 128 * 690);
    lp_e.rec_bars = 1;
    lp_cmd(OP_ARM, 1);
    run_to(12800 + 14 * bar / 128 * 128);
    memcpy(dst, out, (max < o_n ? max : o_n) * 4);
    return rec_at(1);
}
static void t_block(void)
{
    static const uint32_t N[3] = { 64, 32, 16 };
    uint32_t max = 12800 + 14 * 88200 / 128 * 128, i, k, a, b, bad;
    int32_t *r = malloc(max * 4), *x = malloc(max * 4);
    a = scene(128, r, max);
    for (k = 0; k < 3; k++) {
        b = scene(N[k], x, max);
        for (bad = 0, i = 0; i < max; i++) bad += r[i] != x[i];
        OK(a == b, "blocks of %u: the take at %u, not %u", N[k], b, a);
        OK(bad < 400, "blocks of %u: %u frames differ", N[k], bad);   /* (the pieces' ramps: a start's few frames) */
        if (verbose) printf("    blocks of %u: %u frames of %u differ (the starts' ramps)\n", N[k], bad, max);
    }
    free(r), free(x);
}

/* what the screen shows */
static void t_view(void)
{
    lp_view_t v;
    uint32_t a, bar = 88200, i;
    reset();
    run(5000);
    lp_view(&v);
    OK(!v.run && v.rec < 0, "stopped");
    lp_e.countin = 1;
    lp_cmd(OP_ARM, 3);
    lp_cmd(OP_PLAY, 0);
    run(20000);
    lp_view(&v);
    OK(v.run && v.countin == 1 && v.beat == 0, "count-in: %u, beat %u", v.countin, v.beat);
    wait_rec(3, bar * 2);
    a = rec_at(3);
    for (i = 0; i < 12; i++) {                   /* each beat on the screen when it is heard */
        heard_to(a + lat + i * 22050 + 2000);
        lp_view(&v);
        OK(v.bar == (int32_t)(i / 4) && v.beat == i % 4 && v.rec == 3 && !v.countin, "beat %u shown as %d.%u", i, v.bar, v.beat);
    }
    lp_cmd(OP_STOP, 0);
    run(1000);
    lp_view(&v);
    OK(v.closing && v.rec_bars == 4, "closing at %u", v.rec_bars);
    run_to(a + 4 * bar + 2 * bar + 3000);
    lp_cmd(OP_ARM, 4);
    run(1000);
    lp_view(&v);
    OK(v.cyc_bars == 4 && v.bar == 2 && v.to_start == 2, "bar %d of %u, starts in %u", v.bar, v.cyc_bars, v.to_start);
    OK(v.prog[3] == 8, "the loop at %u/16", v.prog[3]);
}

/* anything at any moment: nothing out of its memory (ASan), nothing stuck, the invariants hold */
static uint32_t rs = 1;
static uint32_t rnd(uint32_t n) { rs = rs * 1664525u + 1013904223u; return (rs >> 8) % n; }
static void t_random(void)
{
    uint32_t k, s;
    for (s = 1; s <= 6; s++) {
        rs = s * 7919u;
        blocks = s & 1 ? LP_MINMEM : 185;
        reset();
        mid_io = s > 2 ? 1 + s % 3 : 0;
        lp_tempo(1800 + rnd(1200), 2 + rnd(6));
        lp_e.monitor = MON_ON;
        lp_e.click = CLICK_ON;
        for (k = 0; k < 900; k++) {
            uint32_t t = rnd(8), v = rnd(128);
            static const uint8_t RB[8] = { 0, 1, 2, 4, 8, 16, 0, 1 };
            call_n = 1u + rnd(128);
            stall_ms = rnd(20) ? 0 : (double)rnd(300);
            switch (rnd(12)) {
            case 0: lp_cmd(OP_PLAY, 0); break;
            case 1: lp_cmd(OP_STOP, 0); break;
            case 2: case 3: lp_cmd(OP_ARM, (int)t); break;
            case 4: if (!rnd(4)) lp_cmd(OP_ABORT, 0); break;
            case 5: if (!rnd(3)) lp_cmd(OP_CLEAR, (int)t); break;
            case 6: lp_t[t].mute = (uint8_t)rnd(2); lp_gains((int)t, (int)v, (int)rnd(128), (int)rnd(128)); break;
            case 7: lp_e.rec_bars = RB[rnd(8)]; break;
            case 8: lp_tempo(1500 + rnd(1500), 1 + rnd(8)); break;
            case 9: if (file_n[t] && lp_t[t].st != LP_EMPTY) lp_load((int)t, 1, lp_t[t].p->len ? lp_t[t].p->len : lp_e.bar_fr, lp_t[t].p->bars ? lp_t[t].p->bars : 1); break;
            case 10: lp_cmd(OP_FINISH, 0); break;
            case 11: lp_e.fx_insert = (uint8_t)rnd(2); break;
            }
            run(rnd(30000));
            OK(!lp_e.cyc || lp_e.rec >= 0 || lp_e.pos < (int32_t)lp_e.cyc + 128, "pos %d past the cycle %u", lp_e.pos, lp_e.cyc);
            OK(lp_e.pos - lp_e.bar * (int32_t)lp_e.bar_fr <= (int32_t)lp_e.bar_fr, "pos %d in bar %d", lp_e.pos, lp_e.bar);
            OK(lp_e.rec < 0 || lp_t[lp_e.rec].tk == TK_REC, "a take without its state");
            { lp_view_t w; lp_view(&w); }
            if (o_n > OUTMAX - 100000) o_n = i_n = o_n;
            if (o_n > OUTMAX - 100000) break;
            lp_e.aborted = lp_e.err = 0;
        }
        stall_ms = 0;
        call_n = 128;
        lp_cmd(OP_STOP, 0);
        run(200);
        lp_cmd(OP_STOP, 0);
        lp_cmd(OP_DISARM, 0);
        for (k = 0; k < 100 && lp_e.run; k++) run(44100);
        OK(!lp_e.run, "still running (seed %u)", s);
        wait_idle();
        for (k = 0; k < 8; k++) lp_cmd(OP_CLEAR, (int)k);
        run(2000);
        OK(lp_empty(), "not empty after clearing (seed %u)", s);
    }
    blocks = dflt;
}

/* ---- the tempo while loops play ---- */
static double bp[OUTMAX / 128u + 4];             /* the place at each call's start, bars (call_n 128) */
static void run_bp(uint32_t frames)
{
    uint32_t e = o_n + frames;
    while (o_n < e) {
        uint32_t k = o_n / 128u;
        pass();
        /* (what it began at: after the commands and a new tempo) */
        bp[k] = (lp_e.pos - 128.0 + lp_e.rem / 4096.0) / lp_e.bar_fr;
    }
}
#define WR 441.0
static void sine_file(int t, uint32_t len)       /* a turn is 441 frames: a loop of whole turns, or near */
{
    uint32_t i;
    double w = 2 * M_PI * round(len / WR) / len;
    file_size(t, (len - 1) / LP_BFR);
    for (i = 0; i < len; i++) file_[t][2 * i] = file_[t][2 * i + 1] = (int16_t)lrint(12000 * sin(w * i));
}
static void t_retempo(void)
{
    static const uint16_t BPM[] = { 1200, 1210, 1333, 900, 1799, 600, 2400, 1201, 1200 };
    uint32_t bar = lp_bar_frames(1200, 4), len[2] = { 2 * bar, 16 * bar }, k, f;
    int tr[2] = { 1, 3 }, v;
    for (v = 0; v < 2; v++) {                    /* in memory; from the card */
        double worst = 0, jump = 0, w = 2 * M_PI * round(len[v] / WR) / len[v];
        uint32_t st = 0, a = 0;
        reset();
        lp_tempo(1200, 4);
        run(256);
        sine_file(tr[v], len[v]);
        lp_load(tr[v], 1, len[v], len[v] / bar);
        run(44160);
        o_n = i_n = 0;                           /* (the calls from the tables' start) */
        lp_cmd(OP_PLAY, 0);
        run_bp(bar / 2);
        for (k = 1; k < sizeof BPM / sizeof BPM[0]; k++) {
            OK(!lp_tempo(BPM[k], 4), "tempo refused");
            run_bp(k == 3 ? 128 : 60000 + 777 * k);
        }
        OK(lp_tempo(1200, 3) == -1, "other beats with a loop there");
        st = o_n;
        run_bp(2 * bar);
        for (f = 4096; f + 128 < st; f++) {      /* the place the bar gives, between a call's start and the next's */
            uint32_t c = f / 128u;
            double b0 = bp[c], b1 = bp[c + 1], b, e;
            if (b1 < b0) continue;               /* (the cycle came round in it) */
            b = b0 + (b1 - b0) * (f - c * 128u) / 128.0;
            e = fabs(OL(f) - 12000 * sin(w * b * bar) * g_unity * 2 / 65536);
            if (e > worst) worst = e, a = f;
            e = abs(OL(f + 1) - OL(f));
            if (e > jump) jump = e;
        }
        if (verbose) printf("    %s: off by %.1f at worst (%u), a step of %.0f\n", v ? "from the card" : "in memory", worst, a, jump);
        OK(worst < 400, "off the bar: %.1f at %u", worst, a);   /* (171 a frame) */
        OK(jump < 12000 * w * 2.1, "a click: %.0f", jump);
        /* at its own tempo again: its samples, exactly */
        {
            uint32_t bar1 = o_n - (uint32_t)lp_e.pos;
            if (bar1 > st) bar1 -= len[v];
            out_ok(&tr[v], &len[v], 1, bar1, st + 512, st + bar, "back at its tempo");
        }
        OK(!lp_e.under, "%u late", lp_e.under);
    }
}

/* the tempo moves while a take comes in: it lies on its bars */
static int32_t soft(uint32_t h, int c) { return (int32_t)lrint(9000.0 * sin(h * (c ? 0.031 : 0.043))) * 256; }
static void t_vary(void)
{
    static const uint16_t BPM[] = { 1200, 1260, 1100, 1105, 1110, 1300, 1200 };
    uint32_t bar = lp_bar_frames(1200, 4), k, a, len = 4 * bar, s, bad = 0, first = 0, c, e;
    double worst = 0;
    int ch;
    reset();
    sig = soft;
    lp_tempo(1200, 4);
    lp_e.countin = 0;
    lp_e.rec_bars = 4;
    o_n = i_n = 0;
    run_bp(1280);
    lp_cmd(OP_ARM, 2);
    lp_cmd(OP_PLAY, 0);
    run_bp(128);
    a = rec_at(2);
    run_bp(bar);
    for (k = 1; k < 7; k++) { lp_tempo(BPM[k], 4); run_bp(k == 3 ? 256 : bar / 3); }
    run_bp(5 * bar);
    wait_idle();
    OK(lp_t[2].p->len == len && lp_t[2].p->bars == 4 && lp_t[2].p->bar == bar, "%u frames, %u bars", lp_t[2].p->len, lp_t[2].p->bars);
    c = a / 128u;
    for (s = 0; s < len - lp_t[2].p->lead; s++) {   /* frame s was heard where the bars say */
        double b = (double)s / bar, f;
        const int16_t *q;
        while (bp[c + 1] <= b && bp[c + 1] > bp[c]) c++;
        f = c * 128.0 + (bp[c + 1] > bp[c] ? (b - bp[c]) / (bp[c + 1] - bp[c]) * 128 : 0);
        e = (uint32_t)f;
        q = played_at(e);
        for (ch = 0; ch < 2; ch++) {
            double want = q[ch] + (q[2 + ch] - q[ch]) * (f - e), d = fabs(want - file_[2][2 * s + (uint32_t)ch]);
            if (d > worst) worst = d;
            if (d > 700) { if (!bad++) first = s; }   /* (387 a frame: the ends of a call's piece are its) */
        }
    }
    if (verbose) printf("    a take across %d tempos: off by %.0f at worst\n", 6, worst);
    OK(!bad, "%u samples off their bar, first %u, %.0f at worst", bad, first, worst);
    for (e = 0, s = 1; s < len - lp_t[2].p->lead; s++) if (abs(file_[2][2 * s] - file_[2][2 * s - 2]) > 520) e++;
    OK(!e, "%u clicks in it", e);
}

/* the same loop from another file, while it plays: no gap; another length: the pitch is its own */
static void t_swap(void)
{
    uint32_t bar = lp_bar_frames(1200, 4), nb = lp_bar_frames(1500, 4), v, i, st;
    for (v = 0; v < 4; v++) {                    /* 2 bars, 16; the same tempo, another */
        uint32_t bars = v & 1 ? 16 : 2, len = bars * bar, l2 = v & 2 ? bars * nb : len, f, bad = 0;
        double jump = 0, w = 2 * M_PI * round(l2 / WR) / l2;
        int tr = 4;
        reset();
        lp_tempo(1200, 4);
        run(256);
        sine_file(tr, len);
        alt_n = (l2 - 1) / LP_BFR + 1;
        alt_ = calloc(alt_n, LP_BBYTES);
        for (i = 0; i < l2; i++) alt_[2 * i] = alt_[2 * i + 1] = (int16_t)lrint(12000 * sin(w * i));
        alt_id = 77;
        lp_load(tr, 1, len, bars);
        run(30000);
        lp_cmd(OP_PLAY, 0);
        run(bar + 5000);
        if (v & 2) lp_tempo(1500, 4), run(20000);
        st = o_n;
        OK(!lp_swap(tr, 77, l2, bars) && lp_swapping() && lp_swap(tr, 78, l2, bars) == -1, "one at a time");
        run(4 * bar);
        OK(!lp_swapping() && lp_t[tr].p->id == 77 && lp_e.swaps == 1 && !lp_e.under, "swapped: %u, late %u", lp_e.swaps, lp_e.under);
        for (f = st; f < o_n - 1; f++) {
            double e = abs(OL(f + 1) - OL(f));
            if (e > jump) jump = e;
        }
        OK(jump < 12000 * 2 * M_PI / WR * 1.35, "%u: a click, %.0f", v, jump);
        if (!(v & 2)) {                          /* (the same sound: it never was another level) */
            uint32_t b1 = o_n - (uint32_t)lp_e.pos;
            for (f = st; f < o_n; f++) {
                int32_t x = (file_[tr][2 * ((f + 64 * len - b1) % len)] * (int32_t)g_unity) >> 7;
                x = cf_sat16r8((int32_t)(((int64_t)x * 32767) >> 15));
                if (abs(x - OL(f)) > 3) bad++;
            }
            OK(!bad, "%u samples not as before", bad);
        }
        /* given up: the track cleared while it reads */
        lp_swap(tr, 1, len, bars);
        run(128);
        lp_cmd(OP_CLEAR, tr);
        run(30000);
        OK(!lp_swapping() && lp_t[tr].st == LP_EMPTY && lp_empty(), "given up");
        alt_id = 0;
        free(alt_);
    }
}

/* ---- the inserts ---- */
static void *imem[LP_TR];
static void ins_mem(int t)                       /* as the UI task does */
{
    uint32_t n = lp_ins_need(t);
    if (n <= lp_ins_have(t)) return;
    lp_ins_mem(t, 0, 0);
    free(imem[t]);
    if (posix_memalign(&imem[t], 16, n)) exit(2);
    memset(imem[t], 0x5a, n);
    lp_ins_mem(t, imem[t], n);
}
static void ins_set(int t, int type, int on, int16_t *v)
{
    int i;
    for (i = 0; v && i < 6; i++) v[i] = (int16_t)mfx_def(type, i);
    if (v) mfx_check(type, v);
    (void)on;
}
static void t_insert(void)
{
    uint32_t bar = lp_bar_frames(1200, 4), len = 2 * bar, f, bad, b1, k, st;
    int16_t v[6];
    int t;
    double jump = 0;
    /* one that does nothing: the loop as it was, on, off, across STOP */
    reset();
    lp_tempo(1200, 4);
    run(256);
    sine_file(2, len);
    lp_load(2, 1, len, 2);
    run(30000);
    ins_set(2, MFX_EQ, 1, v);
    v[0] = v[1] = v[2] = 0;
    { int a, b; mfx_range(MFX_EQ, 0, v, &a, &b); v[0] = v[1] = v[2] = (int16_t)((a + b) / 2); }
    lp_cmd(OP_PLAY, 0);
    run(bar);
    st = o_n;
    for (k = 0; k < 4; k++) { lp_insert(2, MFX_EQ, !(k & 1), v); run(20000); OK(lp_e.ins_run == (k & 1 ? 0 : 4), "runs: %u", lp_e.ins_run); }
    b1 = o_n - (uint32_t)lp_e.pos;
    for (bad = 0, f = st; f < o_n; f++) {
        int32_t x = (file_[2][2 * ((f + 64 * len - b1) % len)] * (int32_t)g_unity) >> 7;
        x = cf_sat16r8((int32_t)(((int64_t)x * 32767) >> 15));
        if (abs(x - OL(f)) > 4) bad++;
    }
    OK(!bad, "a flat EQ: %u samples not as before", bad);
    /* every effect of the list, one after another: nothing out of its memory (ASan), no more than full scale, silence in the end */
    for (t = 1; t < MFX_N; t++) {
        ins_set(2, t, 1, v);
        lp_insert(2, t, 1, v);
        run(256);
        ins_mem(2);
        run(9000);
        OK(lp_e.ins_run & 4, "%s does not run", mfx_name(t));
    }
    /* an echo: it rings after STOP, then there is silence and nothing runs on */
    ins_set(2, MFX_SYNCDLY, 1, v);
    lp_insert(2, MFX_SYNCDLY, 1, v);
    run(256);
    ins_mem(2);
    run(2 * bar);
    lp_cmd(OP_STOP, 0);
    run(256);
    st = o_n;
    run(bar);
    for (k = 0, f = st + 600; f < st + bar / 2; f++) if (abs(OL(f)) > 1000) k++;
    OK(k > 5000, "the echo rings after STOP: %u", k);
    run(44100 * 12);
    for (k = 0, f = o_n - 1000; f < o_n; f++) if (out[f]) k++;
    OK(!k, "silence after it");
    {
        static int32_t lr[256], sn[256];
        OK(!lp_render(lr, sn, 128), "and it says so");
        o_n += 128;
    }
    lp_cmd(OP_PLAY, 0);
    run(bar);
    for (f = o_n - bar + 600; f < o_n - 1; f++) if (abs(OL(f + 1) - OL(f)) > jump) jump = abs(OL(f + 1) - OL(f));
    OK(jump < 700, "a click at the start: %.0f", jump);
    lp_insert(2, MFX_SYNCDLY, 0, v);
    run(4000);
    OK(!lp_e.ins_run, "off");
    /* the CPU's guard: the last one turned on */
    lp_insert(2, MFX_ISO, 1, v);
    lp_insert(5, MFX_ISO, 1, v);
    run(256);
    for (k = 0; k < 40; k++) lp_busy(60);
    run(4000);
    OK(lp_e.ins_cut == 32, "cut: %u", lp_e.ins_cut);
    for (k = 0; k < 400; k++) lp_busy(40);
    OK(lp_e.ins_cut == 32, "only that one");
    lp_insert(2, 0, 0, v);
    run(256);
    OK(!lp_e.ins_cut, "back when another goes");
}

static int16_t *fz_;
static uint32_t fz_n;
static int fz_get(void *c, uint32_t pos, uint32_t n, uint32_t *d)
{
    const int16_t *s = file_[*(int *)c] + 2 * pos;
    for (; n; n--, s += 2) *d++ = (uint32_t)(uint16_t)s[0] << 16 | (uint16_t)s[1];
    return 0;
}
static int fz_put(void *c, const uint32_t *x, uint32_t n)
{
    (void)c;
    for (; n; n--, x++, fz_n++) fz_[2 * fz_n] = (int16_t)(*x >> 16), fz_[2 * fz_n + 1] = (int16_t)*x;
    return 0;
}
/* FREEZE: the file sounds as the loop through its insert did, and nothing is heard when one takes the other's place */
static void t_freeze(void)
{
    static const struct { uint8_t type; double db; } C[] = { { MFX_SYNCDLY, -45 }, { MFX_FILTDRV, -45 }, { MFX_REVERB, -40 }, { MFX_SLICER, -45 }, { MFX_TREM, -40 } };
    uint32_t bar = lp_bar_frames(1200, 4), k, i, f;
    for (k = 0; k < sizeof C / sizeof C[0]; k++) {
        uint32_t bars = k & 1 ? 1 : 2, len = bars * bar, b1, n = 0, late;
        int t = 6;
        int16_t v[6];
        double e0 = 0, e1 = 0, x0 = 0, j = 0;
        void *m = 0;
        sm_src_t s = { fz_get, &t, len };
        sm_dst_t d = { fz_put, 0, 0 };
        reset();
        lp_tempo(1200, 4);
        run(256);
        file_size(t, (len - 1) / LP_BFR);        /* hits: a burst a beat, one side louder */
        for (i = 0; i < len; i++) {
            double q = (i % (bar / 4)) / 3000.0;
            file_[t][2 * i] = (int16_t)(9000 * exp(-q) * sin(i * 0.05));
            file_[t][2 * i + 1] = (int16_t)(6000 * exp(-q) * sin(i * 0.031));
        }
        ins_set(t, C[k].type, 1, v);
        if (C[k].type == MFX_TREM) v[4] = 0, mfx_pset(MFX_TREM, 4, v, 1);   /* (on the beat) */
        lp_load(t, 1, len, bars);
        lp_insert(t, C[k].type, 1, v);
        run(30000);
        ins_mem(t);
        lp_cmd(OP_PLAY, 0);
        run(12 * bar);
        i = io_need(C[k].type, v);
        if (i && posix_memalign(&m, 16, i)) exit(2);
        fz_ = calloc((len - 1) / LP_BFR + 1, LP_BBYTES), fz_n = 0;
        OK(!io_render(&s, &d, C[k].type, v, bars, 4, m) && fz_n == len, "render: %u frames", fz_n);
        free(m);
        alt_ = fz_, alt_id = 9 | LP_WET, alt_n = (len - 1) / LP_BFR + 1;
        lp_swap(t, 9 | LP_WET, len, bars);
        run(4 * bar);
        OK(lp_t[t].p->id == (9 | LP_WET) && !lp_e.ins_run && !lp_swapping(), "%s: frozen, the insert off (%u)", mfx_name(C[k].type), lp_e.ins_run);
        b1 = o_n - (uint32_t)lp_e.pos;
        (void)b1;
        late = o_n;
        for (f = late - len; f < late; f++) {    /* against the live one, whole loops before */
            double a = OL(f), b = OL(f - 6 * bar + (bars == 2 ? 0 : 0));
            e0 += b * b, e1 += (a - b) * (a - b), n++;
        }
        for (f = late - 5 * bar; f < late - bar; f++) {
            double a = OL(f) - OL(f - 4 * bar);
            if (fabs(a) > j) j = fabs(a);
            if (abs(OL(f)) > x0) x0 = abs(OL(f));
        }
        e1 = 10 * log10((e1 + 1e-9) / (e0 + 1e-9));
        if (verbose) printf("    %s: frozen against live %.1f dB, %.0f at worst of %.0f while they change\n", mfx_name(C[k].type), e1, j, x0);
        OK(e1 < C[k].db, "%s: frozen is not live: %.1f dB", mfx_name(C[k].type), e1);
        OK(j < x0 / 50, "%s: heard when it changed: %.0f of %.0f", mfx_name(C[k].type), j, x0);
        /* and back: the insert again, its echoes there already */
        lp_swap(t, 1, len, bars);
        run(6 * bar);
        OK(lp_t[t].p->id == 1 && lp_e.ins_run == 64 && !lp_swapping(), "back to the loop and its insert");
        for (j = 0, f = o_n - 6 * bar; f < o_n; f++) { double a = fabs((double)OL(f) - OL(f - 8 * bar)); if (a > j) j = a; }
        if (verbose) printf("      and back: %.0f at worst\n", j);
        OK(j < x0 / 50, "%s: heard when it came back: %.0f of %.0f", mfx_name(C[k].type), j, x0);
        alt_id = 0;
        free(fz_);
    }
}

static void t_song(void)
{
    static song_t a, b;
    static uint8_t buf[SONG_MAX], h[TAKE_HDR];
    int n, i;
    song_new(&a);
    OK(song_empty(&a), "a new song");
    a.bpm10 = 1234, a.beats = 7, a.rec_bars = 8, a.next_id = 9, a.fxn = 700;
    for (i = 0; i < 700; i++) a.fx[i] = (uint8_t)(i * 31);
    a.t[2].cur = (take_t){ 5, 4, 4 * lp_bar_frames(1234, 7), 7, FIT_STRETCH, ID_S | 6, 4 * lp_bar_frames(1500, 7), 0x1234 };
    a.t[2].prev = (take_t){ 3, 64, 64 * lp_bar_frames(900, 7), 7, FIT_CUT, 0, 0, 0 };
    a.t[4].prev = (take_t){ 8, 2, 2 * lp_bar_frames(900, 3), 3, FIT_REPITCH, 0, 0, 0 };
    a.t[2].mute = 1, a.t[2].pan = 99;
    a.t[3].ins = (ins_t){ MFX_SYNCDLY, 1, 1, { 5, 44, 70, 1, 2, 0 } };
    OK(ins_key(&a.t[3].ins) && !ins_key(&a.t[2].ins), "an insert's key");
    n = song_pack(&a, buf);
    OK(n > 0 && n <= SONG_MAX, "packed %d", n);
    OK(!song_unpack(&b, buf, n), "unpack");
    OK(!memcmp(&a, &b, sizeof a), "a song there and back");
    for (i = 0; i < n; i++) song_unpack(&b, buf, i);     /* cut anywhere: no read past it (ASan) */
    a.t[2].cur.len++;
    n = song_pack(&a, buf);
    song_unpack(&b, buf, n);
    OK(!b.t[2].cur.id && b.t[2].prev.id == 3, "a take that is not whole bars is dropped");
    a.t[2].cur.len--, a.t[2].cur.slen++, a.next_id = 2;
    n = song_pack(&a, buf);
    song_unpack(&b, buf, n);
    OK(b.t[2].cur.id == 5 && !b.t[2].cur.sid && b.next_id == 9, "nor its S file; the next id %u", b.next_id);
    buf[0] = 'X';
    OK(song_unpack(&b, buf, n) == -1, "not a song");
    {                                            /* a song of before: every take at its tempo and beats */
        uint8_t o[10 + 8 * 18 + 2] = "LPS1\x04\xb0\x00\x09\x04\x01";
        uint32_t l = 2 * lp_bar_frames(1200, 4);
        o[11] = 7, o[13] = 2, o[14] = (uint8_t)(l >> 24), o[15] = (uint8_t)(l >> 16), o[16] = (uint8_t)(l >> 8), o[17] = (uint8_t)l;
        OK(!song_unpack(&b, o, sizeof o) && b.t[0].cur.id == 7 && b.t[0].cur.len == l && b.t[0].cur.beats == 4 && b.t[0].cur.fit == FIT_REPITCH, "a song of before");
    }
    a.t[2].cur.slen--, a.t[2].cur.len = 4 * 100000, a.t[2].cur.bars = 4;      /* (a sample as it was: no tempo's bar) */
    n = song_pack(&a, buf), buf[0] = 'L';
    song_unpack(&b, buf, n);
    OK(b.t[2].cur.len == 400000, "an imported take, its own length");
    OK(take_ok(2 * 122359, 2, 4) && !take_ok(244719, 2, 4) && !take_ok(3 * 88200, 3, 4) && !take_ok(8000, 1, 4), "what the engine plays as a tape");
    take_header(h, 1000, 777, 48000);
    OK(take_rate(h) == 48000 && h[28] + 256 * h[29] + 65536 * h[30] == 192000, "a take at 48 kHz");
    OK(take_frames(h, TAKE_HDR + 4000) == 1000, "and its frames");
    take_header(h, 1000, 777, LP_SR);
    OK(take_lead(h) == 777, "the lead in the header");
    OK(take_frames(h, TAKE_HDR + 4000) == 1000, "a take's header");
    OK(!memcmp(h + TAKE_HDR - 8, "data", 4) && h[40] + 256 * h[41] == 32768 - 52, "chunks");
    OK(take_frames(h, 100) == 0, "a short file");
    if (verbose) { FILE *f = fopen("/tmp/lp_hdr.wav", "wb"); if (f) { static uint8_t z[4000]; fwrite(h, 1, sizeof h, f); fwrite(z, 1, sizeof z, f); fclose(f); } }
}

static const struct { const char *name; void (*fn)(void); } TESTS[] = {
    { "bars", t_bars }, { "take", t_take }, { "cycle", t_cycle }, { "chain", t_chain }, { "replace", t_replace },
    { "card", t_card }, { "memory", t_memory }, { "click", t_click }, { "tempo", t_tempo }, { "stop2", t_stop2 }, { "slow", t_slow },
    { "mix", t_mix }, { "monitor", t_monitor }, { "input", t_input }, { "seam", t_seam }, { "block", t_block },
    { "view", t_view }, { "song", t_song }, { "longest", t_longest }, { "long", t_long }, { "thresh", t_thresh }, { "early", t_early }, { "tune", t_tune }, { "sample", t_sample }, { "huge", t_huge }, { "random", t_random },
    { "retempo", t_retempo }, { "vary", t_vary }, { "swap", t_swap }, { "insert", t_insert }, { "freeze", t_freeze },
};

int main(int argc, char **argv)
{
    uint32_t i;
    int k, any = 0;
    if (getenv("BLOCKS")) blocks = dflt = (uint32_t)atoi(getenv("BLOCKS"));
    for (k = 1; k < argc; k++) if (!strcmp(argv[k], "-v")) verbose = 1; else any = 1;
    if (posix_memalign((void **)&mem, 16, (size_t)LP_MAXMEM * LP_BBYTES + LP_GUARD) ||
        posix_memalign((void **)&pre, 16, LP_PREBYTES + LP_GUARD)) return 2;
    out = calloc(OUTMAX + 256, 4);
    in16 = calloc(OUTMAX + 256, 4);
    g_unity = (127 * 127 * 2 + 127 * 127 / 32);
    for (i = 0; i < sizeof TESTS / sizeof TESTS[0]; i++) {
        int f = fails, c = checks, sel = !any;
        for (k = 1; k < argc; k++) sel |= !strcmp(argv[k], TESTS[i].name);
        if (!sel) continue;
        TESTS[i].fn();
        printf("%-8s %s (%d checks)\n", TESTS[i].name, fails == f ? "ok" : "FAIL", checks - c);
        fflush(stdout);
    }
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
