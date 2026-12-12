/*
 * Host test of the drum machine core: WAV formats, sample library, kit and
 * pattern files, tracker -> engine timing and the engine.  Writes out/demo.wav.
 *   make -C host && ./host/test_dm
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "dm.h"
#include "dmio.h"
#include "wav.h"
#include "smplib.h"
#include "files.h"
#include "patfile.h"
#include "midifile.h"

#include "engine.h"
#include "wavetable.h"
#include "freeze.h"
#include "tables.h"

void host_set_root(const char *r);

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- */
/* WAV writer for the test files: fmt 1 (PCM) or 3 (float) */
static void put32(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); fputc(v >> 24, f); }
static void put16(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); }

static void write_wav(const char *path, int rate, int ch, int bits, int isfloat, int frames,
                      double (*gen)(int i, int c, int rate), int extensible, int smpl_loop)
{
    FILE *f = fopen(path, "wb");
    int bps = bits / 8, i, c, fmtlen = extensible ? 40 : 16;
    uint32_t data = (uint32_t)(frames * ch * bps);
    uint32_t riff = 4 + 8 + fmtlen + 8 + data + (smpl_loop ? 8 + 60 : 0);
    fwrite("RIFF", 1, 4, f); put32(f, riff); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); put32(f, fmtlen);
    put16(f, extensible ? 0xfffe : (isfloat ? 3 : 1)); put16(f, ch); put32(f, rate);
    put32(f, rate * ch * bps); put16(f, ch * bps); put16(f, bits);
    if (extensible) {
        put16(f, 22); put16(f, bits); put32(f, 0);
        put16(f, isfloat ? 3 : 1);
        fwrite("\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 1, 14, f);
    }
    if (smpl_loop) {                     /* smpl before data, like many editors */
        fwrite("smpl", 1, 4, f); put32(f, 60);
        for (i = 0; i < 7; i++) put32(f, 0);
        put32(f, 1); put32(f, 0);
        put32(f, 0); put32(f, 0); put32(f, frames / 4); put32(f, frames / 2 - 1); put32(f, 0); put32(f, 0);
    }
    fwrite("data", 1, 4, f); put32(f, data);
    for (i = 0; i < frames; i++)
        for (c = 0; c < ch; c++) {
            double x = gen(i, c, rate);
            if (x > 0.9999) x = 0.9999;
            if (x < -1) x = -1;
            if (isfloat) { float v = (float)x; uint32_t u; memcpy(&u, &v, 4); put32(f, u); }
            else if (bits == 8) fputc((int)(x * 127) + 128, f);
            else if (bits == 16) put16(f, (uint32_t)(int)(x * 32767));
            else if (bits == 24) { int v = (int)(x * 8388607); fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); }
            else put32(f, (uint32_t)(int)(x * 2147483647.0));
        }
    fclose(f);
}

static unsigned seed = 1;
static double noise(void) { seed = seed * 1103515245 + 12345; return ((seed >> 8) & 0xffff) / 32768.0 - 1; }

static double g_kick(int i, int c, int r)
{
    double t = (double)i / r, f = 50 + 120 * exp(-t * 30);
    (void)c;
    return (i == 0 ? 0.9 : 0.9 * sin(2 * M_PI * f * t)) * exp(-t * 6);
}
static double g_snare(int i, int c, int r)
{
    double t = (double)i / r;
    return (0.5 * noise() + 0.4 * sin(2 * M_PI * (c ? 190 : 180) * t)) * exp(-t * 18);
}
static double g_hat(int i, int c, int r) { double t = (double)i / r; (void)c; return 0.5 * noise() * exp(-t * 60); }
static double g_ohat(int i, int c, int r) { double t = (double)i / r; (void)c; return 0.4 * noise() * exp(-t * 7); }
static double g_clap(int i, int c, int r)
{
    double t = (double)i / r, e = 0;
    int k;
    (void)c;
    for (k = 0; k < 3; k++) if (t > k * 0.01) e += exp(-(t - k * 0.01) * 80);
    return 0.4 * noise() * e;
}
static double g_tom(int i, int c, int r) { double t = (double)i / r; (void)c; return 0.8 * sin(2 * M_PI * 110 * t) * exp(-t * 8); }
static double g_ramp(int i, int c, int r) { (void)r; (void)c; return (i % 1000) / 1000.0 - 0.5; }
static double g_imp(int i, int c, int r) { (void)c; (void)r; return i == 0 ? 0.5 : 0; }

/* ---------------------------------------------------------------- */
static void wav_out(const char *path, const int32_t *lr, int frames, int rate)
{
    FILE *f = fopen(path, "wb");
    int i;
    fwrite("RIFF", 1, 4, f); put32(f, 36 + frames * 6); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); put32(f, 16); put16(f, 1); put16(f, 2); put32(f, rate);
    put32(f, rate * 6); put16(f, 6); put16(f, 24);
    fwrite("data", 1, 4, f); put32(f, frames * 6);
    for (i = 0; i < frames * 2; i++) { int v = lr[i]; fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); }
    fclose(f);
}

static const char *midi_name(void *ctx, int inst)
{
    static char b[8];
    (void)ctx;
    if (inst < 1 || inst > 3) return 0;
    snprintf(b, sizeof b, "S%d", inst);
    return b;
}

static void test_wav_formats(void)
{
    static const struct { const char *f; int bits, fl, rate, ch, ext; } t[] = {
        { "Test/r8.wav", 8, 0, 22050, 1, 0 },   { "Test/r16.wav", 16, 0, 44100, 1, 0 },
        { "Test/r24.wav", 24, 0, 48000, 2, 0 }, { "Test/r32.wav", 32, 0, 96000, 2, 0 },
        { "Test/rf.wav", 32, 1, 44100, 1, 0 },  { "Test/rx24.wav", 24, 0, 88200, 2, 1 },
        { "Test/rxf.wav", 32, 1, 32000, 1, 1 },
    };
    unsigned k;
    char p[256];
    for (k = 0; k < sizeof t / sizeof t[0]; k++) {
        const char *err;
        struct sample *s;
        int i, maxerr = 0;
        snprintf(p, sizeof p, "sdroot%s/%s", DM_LIB_ROOT, t[k].f);
        write_wav(p, t[k].rate, t[k].ch, t[k].bits, t[k].fl, 3000, g_ramp, t[k].ext, k == 1);
        snprintf(p, sizeof p, "%s/%s", DM_LIB_ROOT, t[k].f);
        s = smp_get(p, 0, &err);
        CHECK(s, "%s: %s", t[k].f, err);
        if (!s) continue;
        CHECK(s->rate == (uint32_t)t[k].rate && s->channels == t[k].ch && s->frames == 3000,
              "%s: rate %u ch %u frames %u", t[k].f, s->rate, s->channels, s->frames);
        for (i = 0; i < 3000; i++) {
            int want = (int)(((i % 1000) / 1000.0 - 0.5) * 32767), got = s->data[i * s->channels];
            int e = abs(want - got);
            if (e > maxerr) maxerr = e;
        }
        CHECK(maxerr <= (t[k].bits == 8 ? 400 : 2), "%s: max error %d", t[k].f, maxerr);
        if (k == 1) CHECK(s->has_loop && s->loop_start == 750 && s->loop_end == 1500,
                          "smpl loop %d %u %u", s->has_loop, s->loop_start, s->loop_end);
        printf("  wav %-14s %2d bit%s %5u Hz %u ch: ok (max err %d)\n", t[k].f, t[k].bits,
               t[k].fl ? " float" : "", s->rate, s->channels, maxerr);
        smp_put(s, 0);
    }
    CHECK(smp_count() == 0, "refs left: %d", smp_count());
}

/* first frame >= from with |L| above a threshold */
static int onset(const int32_t *lr, int frames, int from)
{
    int i;
    for (i = from; i < frames; i++)
        if (abs(lr[2 * i]) > 1000) return i;
    return -1;
}

/* tracker player as the engine's event source */
static struct trk_player g_pl;
static struct dm_emit_ctx { dm_emit_fn emit; void *ectx; } g_ec;

static void trk_to_engine(void *c, uint32_t off, const struct trk_event *ev)
{
    struct dm_event d;
    (void)c;
    if (ev->inst < 1) return;
    d.inst = (uint8_t)(ev->inst - 1);
    d.vel = ev->vel;
    d.pitch = (int8_t)(ev->note - TRK_NOTE_BASE);
    d.gate = ev->gate;
    d.chan = (uint8_t)(ev->track + 1);
    d.nocut = ev->poly;
    g_ec.emit(g_ec.ectx, off, &d);
}

static void src(void *ctx, uint32_t frames, dm_emit_fn emit, void *ectx)
{
    (void)ctx;
    g_ec.emit = emit;
    g_ec.ectx = ectx;
    trk_play_process(&g_pl, frames, trk_to_engine, 0);
}

static void put_ev(struct trk_song *sg, int step, int t, int note, int inst, int vel, int gate)
{
    sg->ev[step][t].note = (uint8_t)note;
    sg->ev[step][t].inst = (uint8_t)inst;
    sg->ev[step][t].vel = (uint8_t)vel;
    sg->ev[step][t].gate = (uint8_t)gate;
}

static void test_timing(struct kit *k)
{
    static struct trk_song sg;
    static int32_t buf[2 * 44100 * 3];
    const int rate = 44100;
    int i, n, frames = rate * 2;
    double step = rate * 60.0 / 120 / 4;
    static const int at[] = { 0, 4, 5, 8, 9, 12, 14, 15 };

    trk_song_init(&sg);                            /* 16 steps, 120 BPM, 4 per beat */
    for (i = 0; i < (int)(sizeof at / sizeof at[0]); i++)
        put_ev(&sg, at[i], i % TRK_TRACKS, TRK_NOTE_BASE, 10, 0x7f, 1);
    k->s[9].smp = smp_get(DM_LIB_ROOT "/Test/imp.wav", 0, 0);      /* INST 0A = sample 10 */
    engine_set_kit(k);
    trk_play_init(&g_pl, &sg, rate);
    engine_set_source(src, 0);
    trk_play_start(&g_pl);
    for (i = 0; i < frames; ) {                    /* odd block sizes on purpose */
        int b = 37 + (i / 37) % 200;
        if (b > frames - i) b = frames - i;
        engine_render(buf + 2 * i, b);
        i += b;
    }
    trk_play_stop(&g_pl);
    {
        int from = 0;
        for (n = 0; n < (int)(sizeof at / sizeof at[0]); n++) {
            int w = (int)(at[n] * step), got = onset(buf, frames, from);
            CHECK(got >= w - 1 && got <= w + 1, "onset %d: want %d got %d", n, w, got);
            from = got + 10;
        }
        printf("  timing: %d onsets within 1 frame (step %.1f frames)\n", n, step);
    }
    engine_set_source(0, 0);
    smp_put(k->s[9].smp, 0);
    k->s[9].smp = 0;
}

/* ---------------------------------------------------------------- */
/* streamed samples: the same file played from RAM and streamed (head +
 * ring filled by the service between render blocks) must give the same
 * output, frame for frame */
static double g_noise2(int i, int c, int r) { (void)i; (void)r; (void)c; return 0.7 * noise(); }

static void render_cmp(int32_t *o, int frames, int service, int block)
{
    int i;
    for (i = 0; i < frames; i += block) {
        int b = frames - i < block ? frames - i : block;
        if (service && (i / block) % service == 0) while (sstream_service()) ;
        engine_render(o + 2 * i, b);
    }
}

static int diff(const int32_t *a, const int32_t *b, int n)
{
    int i;
    for (i = 0; i < 2 * n; i++) if (a[i] != b[i]) return i / 2;
    return -1;
}

/* prefetch on the PC: a plain copy (the unit uses DMA) */
static int16_t pfb[2][8192];
static const void *pf_copy(void *dst, const void *src, uint32_t bytes) { memcpy(dst, src, bytes); return dst; }
static int pf_done(void) { return 0; }

static void test_stream(void)
{
    static struct kit k;
    static int32_t a[2 * 44100 * 3], b[2 * 44100 * 3];
    static const struct { const char *f; int ch, bits, rate, frames, mode, tune; } t[] = {
        { "st16.wav", 2, 16, 44100, 60000, PM_ONESHOT, 0 },
        { "mo16.wav", 1, 16, 44100, 45001, PM_ONESHOT, 2 },
        { "mo24.wav", 1, 24, 44100, 50000, PM_ONESHOT, 7 },
        { "st24.wav", 2, 24, 48000, 40000, PM_ONESHOT, -5 },
        { "lp16.wav", 2, 16, 44100, 30000, PM_LOOP, 0 },     /* loops 3x over the render */
        { "lpf.wav",  1, 32, 44100, 20000, PM_LOOP, 3 },
    };
    unsigned n;
    const int frames = 44100 * 2;
    char p[256], q[256];
    for (n = 0; n < sizeof t / sizeof t[0]; n++) {
        struct sample *ss, *rs;
        int d, fl = t[n].bits == 32;
        seed = 7;
        snprintf(p, sizeof p, "sdroot%s/Test/%s", DM_LIB_ROOT, t[n].f);
        write_wav(p, t[n].rate, t[n].ch, t[n].bits, fl, t[n].frames, g_noise2, 0, 0);
        snprintf(q, sizeof q, "sdroot%s/Test/ram_%s", DM_LIB_ROOT, t[n].f);
        seed = 7;
        write_wav(q, t[n].rate, t[n].ch, t[n].bits, fl, t[n].frames, g_noise2, 0, 0);
        snprintf(p, sizeof p, "%s/Test/%s", DM_LIB_ROOT, t[n].f);
        snprintf(q, sizeof q, "%s/Test/ram_%s", DM_LIB_ROOT, t[n].f);
        ss = smp_get(p, 1, 0);
        rs = smp_get(q, 0, 0);
        CHECK(ss && rs && ss->sf && ss->loaded == smp_head_frames(ss->data_off, ss->src_block) && ss->loaded < ss->frames && !rs->sf && rs->loaded == rs->frames,
              "%s: stream head / ram whole", t[n].f);
        if (!ss || !rs) continue;
        kit_defaults(&k, "S");
        k.s[0].smp = ss; k.s[0].stream = 1;
        k.s[1].smp = rs; k.s[1].stream = 0;
        k.s[0].p.mode = k.s[1].p.mode = (uint8_t)t[n].mode;
        k.s[0].p.tune = k.s[1].p.tune = (int8_t)t[n].tune;
        engine_set_kit(&k);
        engine_kill_all();
        engine_trigger(1, 127, 0);
        render_cmp(a, frames, 0, 64);
        engine_kill_all();
        memset(&ss_stats, 0, sizeof ss_stats);
        engine_set_prefetch(pf_copy, pf_done, pfb[0], pfb[1], sizeof pfb[0]);   /* and through the prefetch */
        engine_trigger(0, 127, 0);
        render_cmp(b, frames, 1, 64);
        {
            uint32_t pe, ph;
            engine_prefetch_state(&pe, &ph);
            CHECK(ph > 0 && pe == 0, "%s: prefetch hits %u errors %u", t[n].f, ph, pe);
        }
        engine_prefetch_on(0);
        d = diff(a, b, frames);
        if (t[n].mode == PM_LOOP && t[n].tune) {
            /* pitched loop: at the wrap the RAM voice interpolates towards
             * the frame after the loop end (or holds the last one), the
             * stream towards the loop start: a frame or two per wrap differ */
            int i, nd = 0;
            for (i = 0; i < frames; i++) nd += a[2 * i] != b[2 * i] || a[2 * i + 1] != b[2 * i + 1];
            CHECK(nd <= 8, "%s: %d frames differ from RAM", t[n].f, nd);
            d = -1;
        }
        CHECK(d < 0, "%s: streamed differs from RAM at frame %d (und %u)", t[n].f, d, ss_stats.underruns);
        CHECK(ss_stats.underruns == 0 && ss_stats.reads > 0, "%s: reads %u underruns %u", t[n].f,
              ss_stats.reads, ss_stats.underruns);
        if (t[n].mode != PM_LOOP)                       /* straight on from the head: no jump, */
            CHECK(ss_stats.seeks == 0 &&                /* every byte read is new */
                  ss_stats.reads <= (ss->frames - ss->loaded) * ss->src_block / SS_RB + 1,
                  "%s: seeks %u reads %u", t[n].f, ss_stats.seeks, ss_stats.reads);
        if (t[n].bits == 16)
            CHECK(ss_stats.direct > 0, "%s: no read went straight into the ring", t[n].f);
        printf("  stream %-9s %d ch %d bit %5d Hz tune %+d %s: same as RAM, %u reads of 32K (%u direct), %u jumps\n",
               t[n].f, t[n].ch, t[n].bits, t[n].rate, t[n].tune, t[n].mode == PM_LOOP ? "loop" : "oneshot",
               ss_stats.reads, ss_stats.direct, ss_stats.seeks);
        /* no service at all: the head plays, then silence counted as underruns, no crash */
        if (n == 0) {
            engine_kill_all();
            memset(&ss_stats, 0, sizeof ss_stats);
            engine_trigger(0, 127, 0);
            render_cmp(b, 20000, 0, 64);
            CHECK(diff(a, b, (int)k.s[0].smp->loaded - 64) < 0 && ss_stats.underruns > 0,
                  "starved: head differs or no underrun (%u)", ss_stats.underruns);
            printf("  stream: starved -> head ok, then %u underruns\n", ss_stats.underruns);
            /* the service only every 2048 frames (46 ms): still no gap */
            engine_kill_all();
            memset(&ss_stats, 0, sizeof ss_stats);
            engine_trigger(0, 127, 0);
            render_cmp(b, frames, 32, 64);
            CHECK(diff(a, b, frames) < 0 && !ss_stats.underruns, "slow service: und %u", ss_stats.underruns);
            printf("  stream: service every 2048 frames -> same, 0 underruns\n");
            /* polyphony: more streamed voices than slots -> extra ones play the head only */
            engine_kill_all();
            memset(&ss_stats, 0, sizeof ss_stats);
            for (d = 0; d < SS_COUNT + 2; d++) engine_trigger(0, 60, 0);
            render_cmp(b, 512, 1, 64);
            CHECK(ss_stats.busy >= 2, "busy %u", ss_stats.busy);
            printf("  stream: %d voices -> %u without slot (head only)\n", SS_COUNT + 2, ss_stats.busy);
        }
        engine_kill_all();
        k.s[0].smp = k.s[1].smp = 0;
        smp_put(ss, 1);
        smp_put(rs, 0);
    }
    /* one file, two users: RAM wins while one wants it, head again after */
    {
        struct sample *x = smp_get(p, 1, 0), *y;
        CHECK(x && x->sf, "shared: streamed first");
        y = smp_get(p, 0, 0);
        CHECK(y == x && !x->sf && x->loaded == x->frames && x->refs == 2, "shared: whole when one wants RAM");
        smp_put(y, 0);
        CHECK(x->sf && x->loaded < x->frames && x->refs == 1, "shared: back to head");
        smp_put(x, 1);
    }
    CHECK(smp_count() == 0 && sstream_ring_bytes() == 0, "stream: samples %d rings %u left",
          smp_count(), sstream_ring_bytes());
    /* the size decides the first choice */
    dm_ram_limit_kb = 60;
    CHECK(stream_by_size(DM_LIB_ROOT "/Test/st16.wav") == 1 && stream_by_size(DM_LIB_ROOT "/Test/imp.wav") == 0,
          "stream_by_size");
    dm_ram_limit_kb = 8192;
    engine_set_kit(0);
}

/* import as 16-bit: dithered conversion, loop kept, size predicted, dedupe */
static double g_silent_ramp(int i, int c, int r) { (void)r; return i < 1000 ? 0 : ((i % 997) / 997.0 - 0.5) * (c ? 0.5 : 0.9); }

/* ---------------------------------------------------------------- */
/* wavetable: Serum-style file (float mono, "clm " chunk), frame k = gen(k, i) */
static void write_wt(const char *path, int fsize, int nf, double (*gen)(int k, int i, int n))
{
    FILE *f = fopen(path, "wb");
    uint32_t data = (uint32_t)(fsize * nf * 4);
    char clm[17];
    int k, i;
    snprintf(clm, sizeof clm, "<!>%-4d 10000000", fsize);
    fwrite("RIFF", 1, 4, f); put32(f, 4 + 24 + 24 + 8 + data); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); put32(f, 16); put16(f, 3); put16(f, 1); put32(f, 44100);
    put32(f, 44100 * 4); put16(f, 4); put16(f, 32);
    fwrite("clm ", 1, 4, f); put32(f, 16); fwrite(clm, 1, 16, f);
    fwrite("data", 1, 4, f); put32(f, data);
    for (k = 0; k < nf; k++)
        for (i = 0; i < fsize; i++) { float v = (float)gen(k, i, fsize); uint32_t u; memcpy(&u, &v, 4); put32(f, u); }
    fclose(f);
}
static double wt_dc(int k, int i, int n) { (void)i; (void)n; return 0.5 - k / 3.0; }   /* +0.5 .. -0.5 */
static double wt_sin(int k, int i, int n) { (void)k; return 0.5 * sin(2 * M_PI * i / n); }
static double wt_h40(int k, int i, int n) { (void)k; return 0.5 * sin(2 * M_PI * 40 * i / n); }
static double wt_h1_300(int k, int i, int n) { (void)k; return 0.4 * sin(2 * M_PI * i / n) + 0.3 * sin(2 * M_PI * 300 * i / n); }
static double corr(const int16_t *d, int n, int h)        /* amplitude of harmonic h (sine phase), full scale 1 */
{
    double s = 0;
    int i;
    for (i = 0; i < n; i++) s += d[i] * sin(2 * M_PI * h * i / n);
    return 2 * s / n / 32768;
}
static double wt_flip(int k, int i, int n) { return (k ? -0.5 : 0.5) * sin(2 * M_PI * i / n); }

static void test_wavetable(void)
{
    static struct kit k, k2;
    static int32_t o[2 * 44100];
    struct sample *s;
    struct wav_info wi;
    dmfile *f;
    int i, zc = 0;
    write_wt("sdroot" DM_LIB_ROOT "/Test/wt_dc.wav", 256, 4, wt_dc);
    write_wt("sdroot" DM_LIB_ROOT "/Test/wt_sin.wav", 2048, 2, wt_sin);
    write_wt("sdroot" DM_LIB_ROOT "/Test/wt_flip.wav", 2048, 2, wt_flip);
    s = smp_get(DM_LIB_ROOT "/Test/wt_dc.wav", 0, 0);
    CHECK(s && s->wt_frame == 256 && s->frames == 1024, "wt: clm %u frames %u", s ? s->wt_frame : 0, s ? s->frames : 0);
    if (!s) return;
    kit_defaults(&k, "W");
    k.s[0].smp = s;
    k.s[0].p.mode = PM_WAVE;
    k.s[0].p.amp_env = 0;
    k.s[0].p.env_pos = 127;                     /* env 1 = last frame (-0.5), env 0 = first (+0.5) */
    k.s[0].p.attack = 0;
    k.s[0].p.decay = 80;                        /* 322 ms */
    k.s[0].p.sustain = 0;
    k.s[0].p.pan = 0;                           /* left only: full gain */
    engine_set_kit(&k);
    engine_kill_all();
    engine_trigger(0, 127, 0);
    render_cmp(o, 44100, 0, 64);
    CHECK(o[2 * 100] < 0 && o[2 * 44000] > 0 && engine_voices() == 1,
          "wt: env sweep %d -> %d voices %d", o[2 * 100], o[2 * 44000], engine_voices());
    CHECK(abs(o[2 * 100] + o[2 * 44000]) < o[2 * 44000] / 50, "wt: full level both ends %d %d", o[2 * 100], o[2 * 44000]);
    engine_note_off(0);
    render_cmp(o, 44100, 0, 64);
    CHECK(engine_voices() == 0, "wt: note-off ends it (%d voices)", engine_voices());
    k.s[0].p.env_pos = 0;                       /* position alone: WT pos 127 = last frame */
    k.s[0].p.wt_pos = 127;
    k.s[0].p.amp_env = 127;
    k.s[0].p.sustain = 127;
    engine_trigger(0, 127, 0);
    render_cmp(o, 4410, 0, 64);
    CHECK(o[2 * 4000] < 0, "wt: wt_pos last frame %d", o[2 * 4000]);
    engine_kill_all();
    engine_sync();
    smp_put(s, 0);

    s = smp_get(DM_LIB_ROOT "/Test/wt_sin.wav", 0, 0);   /* pitch: C-4 at tune 0 */
    if (!s) return;
    k.s[0].smp = s;
    k.s[0].p.wt_pos = 0;
    engine_trigger(0, 127, 0);
    render_cmp(o, 44100, 0, 64);
    for (i = 1; i < 44100; i++) zc += o[2 * i - 2] < 0 && o[2 * i] >= 0;
    CHECK(zc >= 260 && zc <= 263, "wt: C-4 = %d Hz", zc);
    engine_kill_all();
    engine_sync();
    smp_put(s, 0);

    /* frame changes only at the cycle end: sine -> inverted sine with no jump */
    s = smp_get(DM_LIB_ROOT "/Test/wt_flip.wav", 0, 0);
    if (s) {
        int maxd = 0, peak = 0;
        k.s[0].smp = s;
        k.s[0].p.amp_env = 0;
        k.s[0].p.env_pos = 127;                 /* starts on frame 2 (-sin), decays to frame 1 (+sin) */
        k.s[0].p.sustain = 0;
        engine_trigger(0, 127, 0);
        render_cmp(o, 44100, 0, 64);
        for (i = 1; i < 44100; i++) {
            int dd = abs(o[2 * i] - o[2 * i - 2]);
            if (dd > maxd) maxd = dd;
            if (abs(o[2 * i]) > peak) peak = abs(o[2 * i]);
        }
        {   /* the end on frame 1 (+sin) at the phase the oscillator has there */
            const uint32_t c4 = 17146184;
            uint64_t step = (c4 / 44100) * 2048 + (c4 % 44100) * 2048 / 44100;
            int agree = 0, n = 0;
            for (i = 40000; i < 44100; i++) {
                double ph = (double)(((uint64_t)(i + 1) * step) & ((2048ull << 16) - 1)) / (2048 << 16);
                double want = sin(2 * M_PI * ph);
                if (fabs(want) < 0.5) continue;
                n++;
                agree += (want > 0) == (o[2 * i] > 0);
            }
            CHECK(o[2 * 20] < 0 && agree == n && maxd < peak / 10,
                  "wt: switch at cycle end: start %d end %d/%d max step %d peak %d", o[2 * 20], agree, n, maxd, peak);
        }
        engine_kill_all();
        engine_sync();
        smp_put(s, 0);
    }

    /* precalculated in-between frames: 4 DC frames -> 64, linear between them */
    {
        const char *err;
        struct wtable *t;
        s = smp_get(DM_LIB_ROOT "/Test/wt_dc.wav", 0, 0);
        t = s ? wt_build(s, 0, s->frames, 256, 64, 0, &err) : 0;
        CHECK(t && t->nf == 64 && t->levels == 1, "wt frames: build %s", t ? "" : err);
        if (t) {
            int v21 = t->lv[0][21 * 256 + 7], v10 = t->lv[0][10 * 256 + 7], v63 = t->lv[0][63 * 256];
            CHECK(abs(v21 - (int)(32768 * (0.5 - 1 / 3.0))) <= 2 && abs(v10 - (int)(32768 * (0.5 - 10 / 63.0))) <= 3 &&
                  abs(v63 + 16384) <= 2, "wt frames: values %d %d %d", v21, v10, v63);
            /* the engine plays it: a sweep with 64 levels, not 4 */
            kit_defaults(&k, "W");
            k.s[0].smp = s; k.s[0].wt = t;
            k.s[0].p.mode = PM_WAVE; k.s[0].p.amp_env = 0; k.s[0].p.env_pos = 127;
            k.s[0].p.decay = 80; k.s[0].p.sustain = 0; k.s[0].p.pan = 0;
            engine_set_kit(&k);
            engine_trigger(0, 127, 0);
            render_cmp(o, 44100, 0, 64);
            {
                int lv = 1, maxd = 0;
                for (i = 1; i < 44100; i++) {
                    int dd = abs(o[2 * i] - o[2 * i - 2]);
                    if (dd > 1000) lv++;
                    if (dd > maxd) maxd = dd;
                }
                CHECK(lv > 40 && maxd < 260000, "wt frames: sweep %d levels, max step %d", lv, maxd);
            }
            engine_kill_table(t);
            k.s[0].wt = 0;
            wt_free(t);
        }
        /* real-time crossfade, no table: smooth */
        if (s) {
            int maxd = 0;
            kit_defaults(&k, "W");
            k.s[0].smp = s;
            k.s[0].p.mode = PM_WAVE; k.s[0].p.amp_env = 0; k.s[0].p.env_pos = 127; k.s[0].p.wt_xfade = 1;
            k.s[0].p.decay = 80; k.s[0].p.sustain = 0; k.s[0].p.pan = 0;
            engine_set_kit(&k);
            engine_trigger(0, 127, 0);
            render_cmp(o, 44100, 0, 64);
            for (i = 1; i < 44100; i++) if (abs(o[2 * i] - o[2 * i - 2]) > maxd) maxd = abs(o[2 * i] - o[2 * i - 2]);
            CHECK(o[2 * 50] < -1400000 && o[2 * 44000] > 1500000 && maxd < 3000,
                  "wt xfade: %d -> %d, max step %d", o[2 * 50], o[2 * 44000], maxd);
            engine_kill_all();
            engine_sync();
            smp_put(s, 0);
        }
    }
    /* mipmaps: harmonic 300 kept at level 0 (<= 512), gone at level 1 (<= 256) */
    write_wt("sdroot" DM_LIB_ROOT "/Test/wt_mix.wav", 2048, 1, wt_h1_300);
    write_wt("sdroot" DM_LIB_ROOT "/Test/wt_h40.wav", 2048, 2, wt_h40);
    {
        const char *err;
        struct wtable *t;
        s = smp_get(DM_LIB_ROOT "/Test/wt_mix.wav", 0, 0);
        t = s ? wt_build(s, 0, s->frames, 2048, 0, 1, &err) : 0;
        CHECK(t && t->levels == 8 && t->len[7] == 16 && t->nf == 1, "wt mip: build %s", t ? "" : err);
        if (t) {
            double a1 = corr(t->lv[0], 2048, 1), a300 = corr(t->lv[0], 2048, 300);
            double b1 = corr(t->lv[1], 1024, 1), b300 = corr(t->lv[1], 1024, 300 - 1024 + 1024);
            CHECK(fabs(a1 - 0.4) < 0.004 && fabs(a300 - 0.3) < 0.004 && fabs(b1 - 0.4) < 0.004 && fabs(b300) < 0.002,
                  "wt mip: L0 h1 %.4f h300 %.4f, L1 h1 %.4f h300 %.4f", a1, a300, b1, b300);
            CHECK(wt_level(t, 65536 * 2) == 0 && wt_level(t, 65536 * 3) == 1 && wt_level(t, 0xffffff) == 7, "wt mip: levels");
            wt_free(t);
        }
        if (s) smp_put(s, 0);
        /* harmonic 40 two octaves up (C-6: 40 x 1046 Hz, way over Nyquist): alias without, silence with */
        s = smp_get(DM_LIB_ROOT "/Test/wt_h40.wav", 0, 0);
        t = s ? wt_build(s, 0, s->frames, 2048, 0, 1, &err) : 0;
        if (s && t) {
            int mip, peak[2] = { 0, 0 };
            for (mip = 0; mip < 2; mip++) {
                kit_defaults(&k, "W");
                k.s[0].smp = s; k.s[0].wt = mip ? t : 0;
                k.s[0].p.mode = PM_WAVE; k.s[0].p.tune = 24; k.s[0].p.pan = 0;
                engine_set_kit(&k);
                engine_trigger(0, 127, 0);
                render_cmp(o, 8820, 0, 64);
                for (i = 4410; i < 8820; i++) if (abs(o[2 * i]) > peak[mip]) peak[mip] = abs(o[2 * i]);
                engine_kill_all();
                engine_sync();
            }
            CHECK(peak[0] > 800000 && peak[1] < peak[0] / 100, "wt mip: alias peak without %d with %d", peak[0], peak[1]);
            wt_free(t);
        }
        if (s) smp_put(s, 0);
    }
    /* tracker preview (gate + mono channel): a wave note ends by itself */
    s = smp_get(DM_LIB_ROOT "/Test/wt_sin.wav", 0, 0);
    if (s) {
        int n1;
        kit_defaults(&k, "W");
        k.s[0].smp = s;
        k.s[0].p.mode = PM_WAVE;
        engine_set_kit(&k);
        engine_trigger_gate(0, 100, 0, 4410, 1);
        engine_trigger_gate(0, 100, 2, 4410, 1);              /* the same channel: the first one goes */
        render_cmp(o, 2205, 0, 64);
        n1 = engine_voices();
        render_cmp(o, 44100, 0, 64);
        CHECK(n1 == 1 && engine_voices() == 0, "preview gate: voices %d then %d", n1, engine_voices());
        engine_kill_all();
        engine_sync();
        smp_put(s, 0);
    }

    /* kit file round trip, import keeps the clm chunk */
    k.s[0].p.wt_size = 3; k.s[0].p.env_pos = -60; k.s[0].p.amp_env = 0; k.s[0].p.wt_pos = 99;
    k.s[0].p.wt_xfade = 1; k.s[0].p.wt_frames = 2; k.s[0].p.wt_mip = 1;
    k.s[0].p.filter = 1; k.s[0].p.cutoff = 33; k.s[0].p.reso = 90; k.s[0].p.env_flt = -45;
    dm_strlcpy(k.s[0].file, "SAMPLES/x.wav", sizeof k.s[0].file);
    kit_save(DM_LIB_ROOT "/Test/wt.kit", &k);
    kit_load(DM_LIB_ROOT "/Test/wt.kit", &k2);
    CHECK(k2.s[0].p.mode == PM_WAVE && k2.s[0].p.wt_size == 3 && k2.s[0].p.env_pos == -60 &&
          k2.s[0].p.amp_env == 0 && k2.s[0].p.wt_pos == 99 && k2.s[1].p.amp_env == 127 &&
          k2.s[0].p.wt_xfade == 1 && k2.s[0].p.wt_frames == 2 && k2.s[0].p.wt_mip == 1 &&
          k2.s[0].p.filter == 1 && k2.s[0].p.cutoff == 33 && k2.s[0].p.reso == 90 && k2.s[0].p.env_flt == -45 &&
          !k2.s[1].p.filter && k2.s[1].p.cutoff == 127, "wt: kit round trip");
    dm_import_16 = 1;
    CHECK(dm_import_into(DM_LIB_ROOT "/Test/wt_dc.wav", DM_LIB_ROOT "/Test/wt_out.wav", 0, 0) == 0, "wt: import");
    f = dmf_open(DM_LIB_ROOT "/Test/wt_out.wav", DMF_READ);
    CHECK(f && !wav_read_info(f, &wi) && wi.clm == 256 && wi.bits == 16 && wi.frames == 1024 &&
          dmf_size(f) == dm_import_size(DM_LIB_ROOT "/Test/wt_dc.wav"), "wt: import keeps clm (%u)", wi.clm);
    if (f) dmf_close(f);
    dm_import_16 = 0;
}

/* ---------------------------------------------------------------- */
static double g_s440(int i, int c, int r) { (void)c; return 0.5 * sin(2 * M_PI * 440 * i / r); }
static double g_s5k(int i, int c, int r) { (void)c; return 0.5 * sin(2 * M_PI * 5000 * i / r); }
static double g_s1k(int i, int c, int r) { (void)c; return 0.03 * sin(2 * M_PI * 1000 * i / r); }
static double g_s2k_st(int i, int c, int r) { return (c ? 0.25 : 0.5) * sin(2 * M_PI * 2000 * i / r); }

/* peak of the left channel of sample 0 played with params p, frames a..b */
static uint32_t guard_now, guard_step;
static uint32_t guard_clock(void) { return guard_now += guard_step; }

static int flt_peak(struct sample *s, const struct sound_params *p, int a, int b)
{
    static struct kit k;
    static int32_t o[2 * (44100 + 64)];
    int i, pk = 0;
    kit_defaults(&k, "F");
    k.s[0].smp = s;
    k.s[0].p = *p;
    engine_set_kit(&k);
    engine_kill_all();
    engine_trigger(0, 127, 0);
    render_cmp(o, b, 0, 64);
    for (i = a; i < b; i++) if (abs(o[2 * i]) > pk) pk = abs(o[2 * i]);
    engine_kill_all();
    engine_sync();
    return pk;
}

static int cutoff_for(int hz)
{
    extern const uint16_t flt_hz[128];
    int c = 0;
    while (c < 127 && flt_hz[c] < hz) c++;
    return c;
}

static void test_filter(void)
{
    struct sample *s440, *s5k, *s1k, *sst;
    struct sound_params p;
    int a, b, c;
    write_wav("sdroot" DM_LIB_ROOT "/Test/s440.wav", 44100, 1, 16, 0, 44100, g_s440, 0, 0);
    write_wav("sdroot" DM_LIB_ROOT "/Test/s5k.wav", 44100, 1, 16, 0, 44100, g_s5k, 0, 0);
    write_wav("sdroot" DM_LIB_ROOT "/Test/s1k.wav", 44100, 1, 16, 0, 44100, g_s1k, 0, 0);
    write_wav("sdroot" DM_LIB_ROOT "/Test/s2kst.wav", 44100, 2, 16, 0, 44100, g_s2k_st, 0, 0);
    s440 = smp_get(DM_LIB_ROOT "/Test/s440.wav", 0, 0);
    s5k = smp_get(DM_LIB_ROOT "/Test/s5k.wav", 0, 0);
    s1k = smp_get(DM_LIB_ROOT "/Test/s1k.wav", 0, 0);
    sst = smp_get(DM_LIB_ROOT "/Test/s2kst.wav", 0, 0);
    if (!s440 || !s5k || !s1k || !sst) { CHECK(0, "filter: samples"); return; }
    sound_defaults(&p);
    p.pan = 0;
    a = flt_peak(s440, &p, 4410, 22050);
    p.filter = 1;                                          /* open, no reso: passes */
    b = flt_peak(s440, &p, 4410, 22050);
    CHECK(abs(a - b) < a / 100, "filter open: %d vs %d", b, a);
    p.cutoff = (uint8_t)cutoff_for(500);                   /* 5 kHz, 3.3 octaves over: ~-40 dB */
    a = flt_peak(s5k, &p, 4410, 22050);
    b = flt_peak(s440, &p, 4410, 22050);
    CHECK(a < flt_peak(s440, &(struct sound_params){ .vol = 100, .pan = 0, .decay = 127, .sustain = 127, .vel_sens = 100 }, 4410, 22050) / 40 &&
          b > 0, "filter 500 Hz: 5 kHz peak %d, 440 Hz peak %d", a, b);
    p.cutoff = (uint8_t)cutoff_for(1000);                  /* resonance at the tone */
    p.reso = 0;
    a = flt_peak(s1k, &p, 4410, 22050);
    p.reso = 127;
    b = flt_peak(s1k, &p, 4410, 22050);
    CHECK(b > a * 8, "filter reso: %d -> %d (x%.1f)", a, b, (double)b / a);
    {   /* analog-style types: low-pass, resonance, bounded when self-oscillating */
        static const char *const nm[4] = { "ladder", "acid", "warm", "scream" };
        int t;
        for (t = 0; t < 4; t++) {
            int lo, hi, open, rs, r0;
            sound_defaults(&p);
            p.pan = 0; p.filter = (uint8_t)(FT_LADDER + t);
            open = flt_peak(s440, &p, 4410, 22050);
            p.cutoff = (uint8_t)cutoff_for(500);
            hi = flt_peak(s5k, &p, 4410, 22050);
            lo = flt_peak(s440, &p, 4410, 22050);
            p.cutoff = (uint8_t)cutoff_for(1000);
            r0 = flt_peak(s1k, &p, 4410, 22050);
            p.reso = 127;
            rs = flt_peak(s1k, &p, 4410, 22050);
            p.cutoff = (uint8_t)cutoff_for(300);
            c = flt_peak(s5k, &p, 4410, 22050);           /* rings / whistles at 300 Hz: bounded */
            CHECK(open > 0 && hi < lo / 20 && rs > r0 * 2 && c < open * 4 && rs < open * 4,
                  "filter %s: open %d, 500 Hz: 5k %d 440 %d, reso %d -> %d, self-osc %d",
                  nm[t], open, hi, lo, r0, rs, c);
            printf("  %-6s open %d, 5k/440 at 500 Hz %.3f, reso x%.1f, ringing %d\n",
                   nm[t], open, (double)hi / lo, (double)rs / r0, c);
        }
    }
    /* envelope: cutoff 20 Hz + 127: open at first, closed after the decay */
    sound_defaults(&p);
    /* attack 0, decay ~0.5 s to sustain 0 (amplitude too: the filter is
     * compared with the same envelope unfiltered) */
    p.pan = 0; p.env_flt = 127; p.decay = 90; p.sustain = 0;
    p.f_decay = 90; p.f_sustain = 0;                       /* the filter's own envelope, same shape */
    a = flt_peak(s5k, &p, 100, 600);
    c = flt_peak(s5k, &p, 22050, 23000);
    p.filter = 1; p.cutoff = 0;
    b = flt_peak(s5k, &p, 100, 600);
    {
        int d2 = flt_peak(s5k, &p, 22050, 23000);
        CHECK(b > a * 9 / 10 && d2 < c / 50, "filter env: open %d of %d, closed %d of %d", b, a, d2, c);
    }
    /* the filter envelope is its own: amp flat, filter closes -> the level
     * stays up unfiltered, the 5 kHz tone goes; and the other way round */
    sound_defaults(&p);
    p.pan = 0; p.filter = 1; p.cutoff = 0; p.env_flt = 127; p.f_decay = 90; p.f_sustain = 0;
    a = flt_peak(s5k, &p, 100, 600);
    b = flt_peak(s5k, &p, 22050, 23000);
    p.filter = 0;
    c = flt_peak(s5k, &p, 22050, 23000);
    CHECK(a > c * 9 / 10 && b < c / 50, "filter env own: open %d, closed %d, unfiltered %d", a, b, c);
    sound_defaults(&p);
    p.pan = 0; p.filter = 1; p.cutoff = 0; p.env_flt = 127; p.decay = 90; p.sustain = 0;   /* amp decays, filter stays open */
    a = flt_peak(s5k, &p, 11000, 11600);
    p.filter = 0;
    b = flt_peak(s5k, &p, 11000, 11600);
    CHECK(b > 1000 && abs(a - b) < b / 10, "filter env own: amp decay moved the filter (%d vs %d)", a, b);
    /* cyclic filter envelope while held: the level goes up and down */
    sound_defaults(&p);
    p.pan = 0; p.mode = PM_GATE; p.filter = 1; p.cutoff = 20; p.env_flt = 100;
    p.f_mode = EM_CYCLIC; p.f_attack = 60; p.f_decay = 60; p.f_sustain = 0;
    {
        int lo = 1 << 30, hi = 0, w;
        for (w = 2205; w < 44100 - 441; w += 441) {
            int v = flt_peak(s5k, &p, w, w + 441);
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        CHECK(hi > lo * 4, "filter env cyclic: %d..%d", lo, hi);
    }
    /* CPU guard: renders slower than real time drop voices (one per fade)
     * and cap the polyphony; light ones bring the cap back */
    {
        static struct kit kg;
        static int32_t o[2 * 64];
        struct engine_meters me;
        int i, n0, n1, shed = 0;
        kit_defaults(&kg, "G");
        for (i = 0; i < 4; i++) {
            kg.s[i].smp = s440;
            sound_defaults(&kg.s[i].p);
            kg.s[i].p.mode = PM_GATE;
            kg.s[i].p.filter = i == 2 ? FT_LADDER : FT_OFF;
        }
        engine_set_kit(&kg);
        engine_kill_all();
        engine_sync();
        engine_meters(&me);
        for (i = 0; i < 4; i++) engine_trigger(i, 100, 0);
        engine_render(o, 64);
        n0 = engine_voices();
        guard_step = 2000;                             /* 2 ms for 64 frames (1.45 ms) */
        engine_set_clock(guard_clock);
        for (i = 0; i < 80; i++) { engine_render(o, 64); engine_meters(&me); shed += me.shed; }
        n1 = engine_voices();
        CHECK(n0 == 4 && n1 == 0 && shed == 4, "cpu guard: %d voices -> %d, %d shed", n0, n1, shed);
        guard_step = 100;                              /* light: the cap comes back slowly */
        for (i = 0; i < 4; i++) engine_trigger(i, 100, 0);
        engine_render(o, 64);
        n0 = engine_voices();
        for (i = 0; i < 4 * 256 + 8; i++) engine_render(o, 64);
        for (i = 0; i < 4; i++) engine_trigger(i, 100, 0);
        engine_render(o, 64);
        n1 = engine_voices();
        engine_meters(&me);
        CHECK(n0 == 1 && n1 >= 4 && !me.shed, "cpu guard cap: %d, then %d voices", n0, n1);
        /* a short peak (one call at 2x, as a chord change) is absorbed */
        engine_kill_all();
        engine_sync();
        guard_step = 900;
        for (i = 0; i < 4; i++) engine_trigger(i, 100, 0);
        for (i = 0; i < 40; i++) {
            guard_step = i == 20 ? 2900 : 900;
            engine_render(o, 64);
            engine_meters(&me);
            shed += me.shed;
        }
        CHECK(engine_voices() == 4 && !me.shed, "cpu guard: a peak cut %d voices", 4 - engine_voices());
        engine_set_clock(0);
        engine_kill_all();
        engine_sync();
    }
    /* paraphonic filter: a chord on one tracker channel shares one filter;
     * with a linear filter it sounds as one filter per note (the same
     * chord on four channels).  The highest note is the leader and its
     * sample ends first: another note takes the filter over. */
    {
        static struct kit kp;
        static int32_t o[2 * 64], a[2 * 16384], b[2 * 16384];
        static const int pit[4] = { 0, 4, 7, 24 };
        int i, k, run, grouped = 0, single = 0;
        double ps = 0, pe = 0;
        kit_defaults(&kp, "P");
        kp.s[0].smp = s440;
        sound_defaults(&kp.s[0].p);
        kp.s[0].p.mode = PM_GATE;
        kp.s[0].p.filter = FT_LPF;
        kp.s[0].p.cutoff = 70;
        kp.s[0].p.reso = 90;
        engine_set_kit(&kp);
        for (run = 0; run < 2; run++) {
            int32_t *d = run ? b : a;
            engine_kill_all();
            engine_sync();
            for (i = 0; i < 64; i++) engine_render(o, 64);     /* the fades out */
            for (k = 0; k < 4; k++)                            /* run 0: chan 1, the others join; 1: chans 1..4 */
                engine_trigger_gate(0, 60, pit[k], 100000, run ? 1 + k : (k ? 0x81 : 1));
            for (i = 0; i < 256; i++) {
                engine_render(o, 64);
                memcpy(d + 128 * i, o, sizeof o);
                if (run) single += engine_filter_groups();
                else grouped += engine_filter_groups() == 1;
            }
        }
        for (i = 0; i < 2 * 16384; i++) {
            ps += (double)b[i] * b[i];
            pe += ((double)a[i] - b[i]) * ((double)a[i] - b[i]);
        }
        printf("  paraphonic lpf: grouped %d/256 blocks, SNR %.1f dB against a filter per note\n", grouped,
               10 * log10(ps / (pe + 1)));
        CHECK(grouped == 256 && !single && ps > 0 && 10 * log10(ps / (pe + 1)) > 50,
              "paraphonic lpf: grouped %d/256, %d on 4 channels, SNR %.1f dB", grouped, single,
              10 * log10(ps / (pe + 1)));
        kp.s[0].p.filter = FT_LADDER;                         /* saturating: the chord as a whole */
        engine_kill_all();
        engine_sync();
        for (i = 0; i < 64; i++) engine_render(o, 64);
        for (k = 0; k < 4; k++) engine_trigger_gate(0, 60, pit[k], 100000, k ? 0x81 : 1);
        for (ps = 0, i = 0; i < 64; i++) {
            engine_render(o, 64);
            for (k = 0; k < 128; k++) ps += (double)o[k] * o[k];
        }
        CHECK(ps > 0, "paraphonic ladder: silent");
        engine_kill_all();
        engine_sync();
    }
    /* Env>Amp: 127 = the envelope, 0 = full level, 64 ~ half way at
     * sustain 0, -127 = inverted (silent at the top, full at the bottom) */
    sound_defaults(&p);
    p.pan = 0;
    c = flt_peak(s440, &p, 22050, 23000);                  /* flat: full level */
    p.decay = 70; p.sustain = 0;                           /* ~0.2 s to silence */
    p.amp_env = 127;
    a = flt_peak(s440, &p, 22050, 23000);
    CHECK(a == 0, "Env>Amp 127: decayed to sustain 0 still sounds (%d)", a);
    p.amp_env = 0;
    a = flt_peak(s440, &p, 22050, 23000);
    CHECK(abs(a - c) < c / 100, "Env>Amp 0: %d, full level %d", a, c);
    p.amp_env = 64;
    a = flt_peak(s440, &p, 22050, 23000);
    CHECK(a > c * 45 / 100 && a < c * 55 / 100, "Env>Amp 64 at sustain 0: %d of %d", a, c);
    p.amp_env = -127;
    a = flt_peak(s440, &p, 0, 64);
    b = flt_peak(s440, &p, 22050, 23000);
    CHECK(a < c / 20 && abs(b - c) < c / 100, "Env>Amp -127: start %d, end %d of %d", a, b, c);
    {   /* release with Env>Amp 0: fades from full level to silence, ends */
        static struct kit ka;
        static int32_t o[2 * 44100];
        int x, y;
        sound_defaults(&p);
        p.pan = 0; p.mode = PM_GATE; p.amp_env = 0; p.decay = 60; p.sustain = 0; p.release = 70;
        kit_defaults(&ka, "A");
        ka.s[0].smp = s440;
        ka.s[0].p = p;
        engine_set_kit(&ka);
        engine_kill_all();
        engine_trigger(0, 127, 0);
        render_cmp(o, 22050, 0, 64);
        engine_note_off(0);
        render_cmp(o, 22050, 0, 64);
        for (x = 0, y = 0, a = 0; x < 441; x++) if (abs(o[2 * x]) > a) a = abs(o[2 * x]);
        for (x = 4410, b = 0; x < 4851; x++) if (abs(o[2 * x]) > b) b = abs(o[2 * x]);
        for (x = 0; x < 22050; x++) if (o[2 * x]) y = x;
        CHECK(a > c * 8 / 10 && b < a / 2 && b > 0 && y < 20000 && engine_voices() == 0,
              "Env>Amp 0 release: %d -> %d, last sound %d, voices %d", a, b, y, engine_voices());
        engine_kill_all();
        engine_set_kit(0);
    }
    /* env amount negative from open: closes at the start */
    sound_defaults(&p);
    p.pan = 0; p.filter = 1; p.cutoff = 127; p.env_flt = -127;
    a = flt_peak(s5k, &p, 4410, 22050);
    CHECK(a < 20000, "filter env -127 at sustain 127: %d", a);
    /* stereo voice: both channels filtered, stable at the extremes */
    sound_defaults(&p);
    p.filter = 1; p.cutoff = 127; p.reso = 127;
    a = flt_peak(sst, &p, 4410, 22050);
    p.cutoff = 0;
    b = flt_peak(sst, &p, 35000, 44000);                   /* after the 20 Hz ringing of the onset */
    CHECK(a > 0 && a < 3000000 && b < 1000, "filter stereo: open %d closed %d", a, b);
    smp_put(s440, 0); smp_put(s5k, 0); smp_put(s1k, 0); smp_put(sst, 0);
}

/* ---------------------------------------------------------------- */
/* Freeze: the copy sounds like the sample with its settings; off = the
 * sample again; held modes rendered for Frz len; chop refused.  Preview. */
static int peak_of(const int32_t *o, int a, int b)
{
    int i, pk = 0;
    for (i = 2 * a; i < 2 * b; i++) if (abs(o[i]) > pk) pk = abs(o[i]);
    return pk;
}

static void test_freeze(void)
{
    static struct kit k;
    static int32_t o1[2 * 40000], o2[2 * 40000];
    struct sample *s, *sst, *z;
    const char *err;
    int i, md = 0, pk;
    const int N = 40000;
    s = smp_get(DM_LIB_ROOT "/Test/s440.wav", 0, 0);
    sst = smp_get(DM_LIB_ROOT "/Test/s2kst.wav", 0, 0);
    if (!s || !sst) { CHECK(0, "freeze: samples"); return; }
    kit_defaults(&k, "Z");
    k.s[0].smp = s;
    dm_strlcpy(k.s[0].file, "SAMPLES/s440.wav", sizeof k.s[0].file);
    k.s[0].p.tune = 3; k.s[0].p.fine = 20; k.s[0].p.vel_sens = 0;
    k.s[0].p.filter = FT_LPF; k.s[0].p.cutoff = 70; k.s[0].p.reso = 60; k.s[0].p.env_flt = 40;
    k.s[0].p.decay = 80; k.s[0].p.sustain = 40;
    k.s[0].p.pe_depth = 12; k.s[0].p.pe_decay = 50;
    k.s[0].start = 1000;
    engine_set_kit(&k);
    engine_kill_all();
    engine_trigger(0, 127, 0);
    render_cmp(o1, N, 0, 64);
    engine_kill_all();
    z = fz_build(&k.s[0], 44100, &err);
    CHECK(z && z->channels == 1, "freeze: build %s", err);
    if (!z) return;
    k.s[0].fz = z;
    k.s[0].p.freeze = 1;
    engine_trigger(0, 127, 0);
    render_cmp(o2, N, 0, 64);
    engine_kill_all();
    pk = peak_of(o1, 0, N);
    {   /* up to the sample end (the live engine cuts the filter's ringing at
         * its block end, the render at its own: the tails differ) */
        int last = 0;
        for (i = 0; i < N; i++) if (o1[2 * i]) last = i;
        for (i = 0; i < 2 * (last - 64); i++) if (abs(o1[i] - o2[i]) > md) md = abs(o1[i] - o2[i]);
    }
    CHECK(pk > 100000 && md < pk / 200, "freeze: same sound, peak %d, max diff %d", pk, md);
    printf("  frozen one-shot: %u frames, peak %d, max diff %d\n", (unsigned)z->frames, pk, md);
    /* the note's pitch still works on the copy: +12 = half as long */
    {
        int a = 0, b = 0;
        engine_trigger(0, 127, 0);
        render_cmp(o2, N, 0, 64);
        engine_kill_all();
        for (i = 0; i < N; i++) if (o2[2 * i]) a = i;
        engine_trigger(0, 127, 12);
        render_cmp(o2, N, 0, 64);
        engine_kill_all();
        for (i = 0; i < N; i++) if (o2[2 * i]) b = i;
        CHECK(abs(2 * b - a) < 600, "freeze: +12 lasts %d of %d", b, a);
    }
    /* off: the sample again, bit for bit */
    k.s[0].p.freeze = 0;
    engine_trigger(0, 127, 0);
    render_cmp(o2, N, 0, 64);
    engine_kill_all();
    CHECK(diff(o1, o2, N) < 0, "freeze off: not the original at %d", diff(o1, o2, N));
    /* key: live settings do not matter, baked ones do */
    {
        uint32_t k0 = fz_key(&k.s[0], 1);
        k.s[0].p.vol = 3; k.s[0].p.pan = 0; k.s[0].p.release = 99; k.s[0].p.freeze = 1;
        k.s[0].p.send = 90; k.s[0].p.send2 = 40;           /* effect sends: external FX */
        CHECK(fz_key(&k.s[0], 1) == k0, "freeze key: live settings changed it");
        k.s[0].p.cutoff++;
        CHECK(fz_key(&k.s[0], 1) != k0, "freeze key: cutoff did not change it");
        CHECK(fz_key(&k.s[0], 0) != fz_key(&k.s[0], 1), "freeze key: env on/off");
    }
    /* saved copy: loads back the same, only with the same key */
    {
        uint32_t key = fz_key(&k.s[0], 1);
        struct sample *y;
        dm_mkdir("/FROZEN");
        CHECK(fz_save(z, "/FROZEN/01.wav", key) == 0, "freeze: save");
        y = fz_load("/FROZEN/01.wav", key, "x");
        CHECK(y && y->frames == z->frames && y->channels == z->channels && y->rate == z->rate &&
              !memcmp(y->data, z->data, z->frames * 2), "freeze: saved copy differs");
        CHECK(!fz_load("/FROZEN/01.wav", key + 1, "x"), "freeze: stale copy loaded");
        CHECK(!fz_load(DM_LIB_ROOT "/Test/s440.wav", key, "x"), "freeze: a plain WAV loaded");
        {   /* a normal WAV for any player */
            struct wav_info wi;
            dmfile *f = dmf_open("/FROZEN/01.wav", DMF_READ);
            CHECK(f && !wav_read_info(f, &wi) && wi.bits == 16 && wi.channels == 1 && wi.frames == z->frames,
                  "freeze: file not a readable WAV");
            if (f) dmf_close(f);
        }
        if (y) fz_free(y);
    }
    /* resample: a plain WAV of the copy in another kit sample sounds the
     * same as the frozen sample, bit for bit */
    {
        struct sample *r;
        k.s[0].p.vol = 90; k.s[0].p.pan = 30;
        CHECK(fz_save(z, DM_LIB_ROOT "/Test/rs.wav", 0) == 0, "resample: save");
        r = smp_get(DM_LIB_ROOT "/Test/rs.wav", 0, 0);
        CHECK(r && r->frames == z->frames, "resample: plain WAV does not load");
        if (r) {
            k.s[0].fz = z; k.s[0].p.freeze = 1;
            engine_trigger(0, 100, 5);
            render_cmp(o1, N, 0, 64);
            engine_kill_all();
            k.s[2].smp = r;
            dm_strlcpy(k.s[2].file, "SAMPLES/rs.wav", sizeof k.s[2].file);
            fz_resample_params(&k.s[0], &k.s[2].p);
            engine_trigger(2, 100, 5);
            render_cmp(o2, N, 0, 64);
            engine_kill_all();
            CHECK(peak_of(o1, 0, N) > 10000 && diff(o1, o2, N) < 0, "resample: differs from the freeze at %d",
                  diff(o1, o2, N));
            k.s[2].smp = 0;
            smp_put(r, 0);
        }
    }
    k.s[0].fz = 0;
    fz_free(z);
    /* chop: refused */
    k.s[0].p.chop = 8;
    CHECK(!fz_build(&k.s[0], 44100, &err), "freeze with chop built");
    k.s[0].p.chop = 0;
    /* grain, auto pan per grain: stereo copy of Frz len; held, release live */
    sound_defaults(&k.s[1].p);
    k.s[1].smp = s;
    dm_strlcpy(k.s[1].file, "SAMPLES/s440.wav", sizeof k.s[1].file);
    k.s[1].p.mode = PM_GRAIN; k.s[1].p.auto_pan = AP_ALT; k.s[1].p.fz_len = 1; k.s[1].p.release = 20;
    z = fz_build(&k.s[1], 44100, &err);
    CHECK(z && z->channels == 2 && z->frames == 22050, "freeze grain: %s ch %d frames %u", err,
          z ? z->channels : 0, z ? (unsigned)z->frames : 0);
    if (z) {
        k.s[1].fz = z;
        k.s[1].p.freeze = 1;
        engine_trigger(1, 127, 0);
        render_cmp(o2, 8000, 0, 64);
        engine_note_off(1);
        render_cmp(o2 + 2 * 8000, 30000, 0, 64);
        CHECK(peak_of(o2, 0, 8000) > 10000 && peak_of(o2, 30000, 38000) == 0,
              "freeze grain: held %d, after release %d", peak_of(o2, 0, 8000), peak_of(o2, 30000, 38000));
        engine_kill_all();
        k.s[1].fz = 0;
        fz_free(z);
    }
    /* kit file keeps freeze / fz_len */
    {
        static struct kit k2;
        k.s[0].p.freeze = 1; k.s[0].p.fz_len = 7;
        CHECK(kit_save("/fz.kit", &k) == 0, "freeze: kit save");
        k.s[0].p.f_mode = EM_ADR; k.s[0].p.f_attack = 11; k.s[0].p.f_decay = 22;
        k.s[0].p.f_sustain = 33; k.s[0].p.f_release = 44;
        CHECK(kit_save("/fz.kit", &k) == 0, "freeze: kit save");
        CHECK(kit_load("/fz.kit", &k2) == 0 && k2.s[0].p.freeze == 1 && k2.s[0].p.fz_len == 7,
              "freeze: kit round trip");
        CHECK(k2.s[0].p.f_mode == EM_ADR && k2.s[0].p.f_attack == 11 && k2.s[0].p.f_decay == 22 &&
              k2.s[0].p.f_sustain == 33 && k2.s[0].p.f_release == 44, "filter envelope: kit round trip");
        {   /* a kit without filter envelope keys: a copy of the amp envelope */
            dmfile *f = dmf_open("/old.kit", DMF_WRITE);
            dmf_printf(f, "[kit]\r\nformat = dmkit 2\r\n[sample 1]\r\nfile = SAMPLES/a.wav\r\n"
                          "attack = 5\r\ndecay = 70\r\nsustain = 20\r\nrelease = 30\r\nenv_mode = cyclic\r\n");
            dmf_close(f);
            CHECK(kit_load("/old.kit", &k2) == 0 && k2.s[0].p.f_attack == 5 && k2.s[0].p.f_decay == 70 &&
                  k2.s[0].p.f_sustain == 20 && k2.s[0].p.f_release == 30 && k2.s[0].p.f_mode == EM_CYCLIC,
                  "filter envelope: not copied from amp in an old kit");
        }
    }
    /* preview: its own slot, plays, stops, no pad meter */
    {
        static struct kit_slot pv;
        struct engine_meters m;
        memset(&pv, 0, sizeof pv);
        sound_defaults(&pv.p);
        pv.smp = sst;
        engine_meters(&m);
        engine_preview(&pv);
        engine_trigger(ENG_PREVIEW, 110, 0);
        render_cmp(o2, 4000, 0, 64);
        engine_meters(&m);
        CHECK(peak_of(o2, 0, 4000) > 10000 && !m.trig, "preview: peak %d trig %x", peak_of(o2, 0, 4000), m.trig);
        engine_preview(0);
        render_cmp(o2, 4000, 0, 64);
        CHECK(peak_of(o2, 0, 4000) == 0 && engine_voices() == 0, "preview: still sounding after stop");
        engine_trigger(ENG_PREVIEW, 110, 0);          /* no slot: nothing */
        render_cmp(o2, 1000, 0, 64);
        CHECK(peak_of(o2, 0, 1000) == 0, "preview: played without a slot");
    }
    k.s[0].smp = k.s[1].smp = 0;
    engine_set_kit(0);
    smp_put(s, 0);
    smp_put(sst, 0);
}

/* ---------------------------------------------------------------- */
/* P-6 style features: granular, envelope modes, pitch envelope, filter
 * types, key / velocity follow, chop, auto pan, randomness */
static struct kit ck;
static int32_t co[2 * 88200];

/* sample s with params p: note pitch / vel, note-off after off frames
 * (0 = none), n frames into co */
static void play(struct sample *s, const struct sound_params *p, int pitch, int vel, int n, int off)
{
    kit_defaults(&ck, "C");
    ck.s[0].smp = s;
    ck.s[0].p = *p;
    engine_set_kit(&ck);
    engine_kill_all();
    engine_trigger(0, vel, pitch);
    if (off) {
        render_cmp(co, off, 0, 64);
        engine_note_off(0);
        render_cmp(co + 2 * off, n - off, 0, 64);
    } else {
        render_cmp(co, n, 0, 64);
    }
}

static double rms(int ch, int a, int b)
{
    double e = 0;
    int i;
    for (i = a; i < b; i++) e += (double)co[2 * i + ch] * co[2 * i + ch];
    return sqrt(e / (b - a)) / 256;              /* 16-bit units */
}
static double mean(int ch, int a, int b)
{
    double e = 0;
    int i;
    for (i = a; i < b; i++) e += co[2 * i + ch];
    return e / (b - a) / 256;
}
static double freq(int a, int b)                 /* zero crossings up, left */
{
    int i, n = 0, first = -1, last = 0;
    for (i = a + 1; i < b; i++)
        if (co[2 * (i - 1)] < 0 && co[2 * i] >= 0) { if (first < 0) first = i; last = i; n++; }
    return n > 1 ? (n - 1) * 44100.0 / (last - first) : 0;
}
static int time_idx(int ms)
{
    int i = 0;
    while (i < 127 && tab_time_ms[i] < ms) i++;
    return i;
}

static double g_lvl(int i, int c, int r) { (void)c; (void)r; return 0.9 * i / 88200.0; }
static double g_slices(int i, int c, int r) { (void)c; (void)r; return 0.1 * (i / 4000 + 1); }

static void test_creative(void)
{
    struct sample *s440, *sst, *lvl, *sl, *s5k, *s1k;
    struct sound_params p, q;
    double a, b, c;
    int i, n;
    write_wav("sdroot" DM_LIB_ROOT "/Test/lvl.wav", 44100, 1, 16, 0, 88200, g_lvl, 0, 0);
    write_wav("sdroot" DM_LIB_ROOT "/Test/slices.wav", 44100, 1, 16, 0, 16000, g_slices, 0, 0);
    s440 = smp_get(DM_LIB_ROOT "/Test/s440.wav", 0, 0);
    s5k = smp_get(DM_LIB_ROOT "/Test/s5k.wav", 0, 0);
    s1k = smp_get(DM_LIB_ROOT "/Test/s1k.wav", 0, 0);
    sst = smp_get(DM_LIB_ROOT "/Test/s2kst.wav", 0, 0);
    lvl = smp_get(DM_LIB_ROOT "/Test/lvl.wav", 0, 0);
    sl = smp_get(DM_LIB_ROOT "/Test/slices.wav", 0, 0);
    if (!s440 || !sst || !lvl || !sl || !s5k || !s1k) { CHECK(0, "creative: samples"); return; }

    /* granular: a steady cloud at the note's pitch */
    sound_defaults(&p);
    p.mode = PM_GRAIN;
    p.pan = 64;
    play(s440, &p, 0, 127, 44100, 0);
    a = 1e9; b = 0;
    for (i = 4410; i + 4410 <= 44100; i += 4410) { c = rms(0, i, i + 4410); if (c < a) a = c; if (c > b) b = c; }
    CHECK(a > 0.5 * b && b > 2000, "grain: steady cloud rms %.0f..%.0f", a, b);
    a = freq(4410, 44100);
    CHECK(fabs(a - 440) < 15, "grain: pitch 0 -> %.1f Hz", a);
    play(s440, &p, 12, 127, 44100, 0);
    a = freq(4410, 44100);
    CHECK(fabs(a - 880) < 30, "grain: pitch +12 -> %.1f Hz", a);
    q = p; q.g_rev = 100;
    play(s440, &q, 0, 127, 44100, 0);
    a = freq(4410, 44100);
    CHECK(fabs(a - 440) < 15 && rms(0, 4410, 44100) > 1000, "grain: all reversed -> %.1f Hz rms %.0f", a, rms(0, 4410, 44100));
    printf("grain: cloud at 440 / 880 Hz, reversed grains ok\n");
    /* the head moves through the region at g_speed (lvl.wav rises over 2 s) */
    q = p; q.g_size = 30; q.g_speed = 20; q.g_pos = 0;
    play(lvl, &q, 0, 127, 88200, 0);
    a = mean(0, 8820, 13230); b = mean(0, 70560, 74970);
    CHECK(b > 3 * a && b > 3000, "grain: head speed 1: level %.0f -> %.0f", a, b);
    q.g_speed = 0; q.g_pos = 64;
    play(lvl, &q, 0, 127, 88200, 0);
    a = mean(0, 8820, 13230); b = mean(0, 70560, 74970);
    CHECK(fabs(b - a) < 0.1 * a && a > 3000, "grain: frozen head: level %.0f / %.0f", a, b);
    q.g_speed = -40; q.g_pos = 127;
    play(lvl, &q, 0, 127, 44100, 0);
    a = mean(0, 2205, 4410); b = mean(0, 30870, 35280);
    CHECK(a > 1.5 * b && b > 0, "grain: head speed -2 from the end: %.0f -> %.0f", a, b);
    printf("grain: head moves forward, frozen, backwards\n");
    /* hot start: full density at once; cold: builds up */
    q = p; q.g_size = 90; q.g_dens = 16;
    n = 2 * 44100 * (int)engine_grain_ms10(90) / 10000 / 8;      /* a quarter of the grain */
    play(s440, &q, 0, 127, n, 0);
    a = rms(0, 0, n);
    q.g_hot = 1;
    play(s440, &q, 0, 127, n, 0);
    b = rms(0, 0, n);
    CHECK(b > 1.5 * a, "grain: hot %.0f vs cold %.0f at the start", b, a);
    /* note-off: the release ends it */
    q = p; q.release = 30;
    play(s440, &q, 0, 127, 44100, 11025);
    CHECK(engine_voices() == 0 && rms(0, 40000, 44100) < 1, "grain: release ends (%d voices)", engine_voices());
    /* auto pan per grain spreads the cloud */
    q = p; q.auto_pan = AP_ALT; q.g_size = 40; q.g_dens = 2;
    play(sst, &q, 0, 127, 22050, 0);
    CHECK(rms(0, 4410, 22050) > 500 && rms(1, 4410, 22050) > 300, "grain: alt pan both sides");
    /* random settings: never reads outside the sample (ASan), never stalls */
    for (i = 0; i < 300; i++) {
        q = p;
        q.g_pos = (uint8_t)(rand() % 128); q.g_speed = (int8_t)(rand() % 161 - 80);
        q.g_spread = (uint8_t)(rand() % 101); q.g_dens = (uint8_t)(rand() % 16 + 1);
        q.g_shape = (uint8_t)(rand() % 101); q.g_size = (uint8_t)(rand() % 128);
        q.g_rev = (uint8_t)(rand() % 101); q.g_jit = (uint8_t)(rand() % 101);
        q.g_keyf = (uint8_t)(rand() % 128); q.g_hot = (uint8_t)(rand() & 1);
        q.detune = (uint8_t)(rand() % 101); q.auto_pan = (uint8_t)(rand() % AP_COUNT);
        q.lvl_jit = (uint8_t)(rand() % 101);
        q.pe_depth = (int8_t)(rand() % 97 - 48); q.pe_mode = (uint8_t)(rand() % EM_COUNT);
        q.pe_decay = (uint8_t)(rand() % 128); q.pe_attack = (uint8_t)(rand() % 60);
        q.env_mode = (uint8_t)(rand() % EM_COUNT); q.decay = (uint8_t)(rand() % 128);
        q.sustain = (uint8_t)(rand() % 128);
        q.filter = (uint8_t)(rand() % FT_COUNT); q.cutoff = (uint8_t)(rand() % 128);
        q.reso = (uint8_t)(rand() % 128); q.flt_key = (uint8_t)(rand() % 128); q.flt_vel = (uint8_t)(rand() % 128);
        q.mode = (uint8_t)(rand() % PM_COUNT);
        q.chop = (uint8_t)(rand() % 3 ? 0 : rand() % 63 + 2);
        q.reverse = (uint8_t)(rand() & 1);
        play(i & 1 ? sst : (i & 2 ? lvl : s440), &q, rand() % 121 - 60, rand() % 127 + 1, 4096, rand() % 2 ? 2048 : 0);
    }
    printf("grain / random settings: 300 notes, no reads outside the samples\n");

    /* cyclic envelope: A D A D ... while held */
    sound_defaults(&p);
    p.mode = PM_GATE; p.pan = 64; p.env_mode = EM_CYCLIC;
    p.decay = (uint8_t)time_idx(150); p.sustain = 0;
    play(s440, &p, 0, 127, 40000, 0);                     /* the sample lasts 1 s */
    {
        int rises = 0, prev = 0, up = 0;
        for (i = 0; i + 441 <= 40000; i += 441) {
            int e = (int)rms(0, i, i + 441);
            if (e > prev * 3 / 2 + 50 && !up) { rises++; up = 1; }
            if (e < prev) up = 0;
            prev = e;
        }
        CHECK(rises >= 4 && engine_voices() == 1, "cyclic: %d attacks in 0.9 s, voices %d", rises, engine_voices());
        printf("cyclic envelope: %d attacks in 1 s\n", rises);
    }
    /* ADR: the release starts at the sustain level, held or not */
    p.env_mode = EM_ADR; p.sustain = 100; p.decay = (uint8_t)time_idx(100); p.release = (uint8_t)time_idx(100);
    play(s440, &p, 0, 127, 44100, 0);
    CHECK(engine_voices() == 0 && rms(0, 30000, 44100) < 1, "ADR: ended while held (voices %d)", engine_voices());
    /* pitch envelope: +12 at the peak, back to the note */
    sound_defaults(&p);
    p.pan = 64; p.pe_depth = 12; p.pe_decay = (uint8_t)time_idx(1000);
    play(s440, &p, 0, 127, 44100, 0);
    a = freq(0, 1500); b = freq(25000, 38000);
    CHECK(a > 780 && a < 900 && fabs(b - 440) < 10, "pitch env: %.0f Hz -> %.0f Hz", a, b);
    p.pe_vel = 127;                                       /* soft note: less depth */
    play(s440, &p, 0, 30, 44100, 0);
    c = freq(0, 1500);
    CHECK(c < a - 100, "pitch env velocity: %.0f Hz at vel 30 (%.0f at 127)", c, a);
    printf("pitch envelope: %.0f -> %.0f Hz\n", a, b);

    /* filter types */
    sound_defaults(&p);
    p.pan = 0;
    a = flt_peak(s440, &p, 4410, 22050);
    c = flt_peak(s5k, &p, 4410, 22050);
    p.filter = FT_HPF; p.cutoff = (uint8_t)cutoff_for(3000);
    CHECK(flt_peak(s440, &p, 4410, 22050) < a / 20 && flt_peak(s5k, &p, 4410, 22050) > c / 2,
          "hpf: 440 %d of %.0f, 5k %d of %.0f", flt_peak(s440, &p, 4410, 22050), a, flt_peak(s5k, &p, 4410, 22050), c);
    p.filter = FT_BPF; p.cutoff = (uint8_t)cutoff_for(1000); p.reso = 100;
    b = flt_peak(s1k, &p, 4410, 22050);
    {
        struct sound_params u = p;
        u.filter = 0;
        double b0 = flt_peak(s1k, &u, 4410, 22050);
        CHECK(b > 0.6 * b0 && b < 1.4 * b0 && flt_peak(s440, &p, 4410, 22050) < a / 4 &&
              flt_peak(s5k, &p, 4410, 22050) < c / 4, "bpf: 1k %.0f of %.0f, 440 %d, 5k %d", b, b0,
              flt_peak(s440, &p, 4410, 22050), flt_peak(s5k, &p, 4410, 22050));
        p.filter = FT_PEAK; p.reso = 64;
        b = flt_peak(s1k, &p, 4410, 22050);
        CHECK(b > 3 * b0 && b < 5 * b0 && abs(flt_peak(s5k, &p, 4410, 22050) - (int)c) < c / 3,
              "peak: 1k x%.2f, 5k %d of %.0f", b / b0, flt_peak(s5k, &p, 4410, 22050), c);
    }
    /* key follow: the cutoff moves with the note */
    sound_defaults(&p);
    p.pan = 0; p.filter = FT_LPF; p.cutoff = (uint8_t)cutoff_for(440);
    play(s440, &p, 24, 127, 22050, 0);
    a = rms(0, 4410, 22050);
    p.flt_key = 127;
    play(s440, &p, 24, 127, 22050, 0);
    b = rms(0, 4410, 22050);
    CHECK(b > 2.5 * a, "key follow: +24 st %.0f -> %.0f", a, b);
    p.flt_key = 0; p.flt_vel = 127;
    play(s440, &p, 0, 127, 22050, 0);
    a = rms(0, 4410, 22050);
    play(s440, &p, 0, 20, 22050, 0);
    b = rms(0, 4410, 22050);
    p.vel_sens = 0;
    CHECK(a > b * 3, "filter velocity: %.0f at 127, %.0f at 20", a, b);
    printf("filters: hpf, bpf, peak, key follow, velocity\n");

    /* chop: the note picks the slice (C-4 = the first, wrapping) */
    sound_defaults(&p);
    p.pan = 64; p.chop = 4; p.vel_sens = 0;
    play(sl, &p, 2, 127, 2000, 0);
    a = mean(0, 500, 1500);
    play(sl, &p, 0, 127, 2000, 0);
    b = mean(0, 500, 1500);
    play(sl, &p, 5, 127, 2000, 0);
    c = mean(0, 500, 1500);
    CHECK(fabs(a / b - 3) < 0.1 && fabs(c / b - 2) < 0.1, "chop: slices %.0f %.0f %.0f", b, a, c);
    play(sl, &p, 0, 127, 6000, 0);
    CHECK(engine_voices() == 0, "chop: the slice ends");
    /* auto pan: alternate */
    sound_defaults(&p);
    p.auto_pan = AP_ALT; p.vel_sens = 0;
    kit_defaults(&ck, "C");
    ck.s[0].smp = s440; ck.s[0].p = p;
    engine_set_kit(&ck);
    engine_init(44100);
    engine_set_env(1);
    engine_set_kit(&ck);
    engine_trigger(0, 127, 0);
    render_cmp(co, 4410, 0, 64);
    a = rms(0, 1000, 4410) - rms(1, 1000, 4410);
    engine_kill_all();
    engine_trigger(0, 127, 0);
    render_cmp(co, 4410, 0, 64);
    b = rms(0, 1000, 4410) - rms(1, 1000, 4410);
    CHECK(a * b < 0 && fabs(a) > 1000, "auto pan alt: %.0f then %.0f", a, b);
    engine_kill_all();
    printf("chop slices, auto pan ok\n");

    /* unison: n oscillators in one voice (one envelope / filter), the level
     * about the same, spread in stereo; grains: n voices */
    sound_defaults(&p);
    p.mode = PM_LOOP; p.vel_sens = 0;
    play(s440, &p, 0, 127, 22050, 0);
    a = rms(0, 4410, 22050) + rms(1, 4410, 22050);
    p.unison = 7; p.uni_detune = 30;
    kit_defaults(&ck, "U");
    ck.s[0].smp = s440; ck.s[0].p = p;
    engine_init(44100);
    engine_set_env(1);
    engine_set_kit(&ck);
    engine_trigger(0, 127, 0);
    render_cmp(co, 1024, 0, 64);
    n = engine_voices();
    engine_kill_all();
    play(s440, &p, 0, 127, 22050, 0);
    b = rms(0, 4410, 22050) + rms(1, 4410, 22050);
    c = fabs(rms(0, 4410, 22050) - rms(1, 4410, 22050));
    CHECK(n == 1 && b > a * 0.4 && b < a * 2.5, "unison: %d voices, rms %.0f vs %.0f", n, b, a);
    {   /* a chord on one tracker track: its notes join (nocut), a new note cuts them */
        struct sound_params g;
        sound_defaults(&g);
        g.mode = PM_LOOP;
        ck.s[1].smp = s440; ck.s[1].p = g;
        engine_kill_all();
        engine_trigger_gate(1, 100, 0, 20000, 3);
        engine_trigger_gate(1, 100, 4, 20000, 3 | ENG_NOCUT);
        engine_trigger_gate(1, 100, 7, 20000, 3 | ENG_NOCUT);
        render_cmp(co, 1024, 0, 64);
        n = engine_voices();
        engine_trigger_gate(1, 100, 2, 20000, 3);
        render_cmp(co, 1024, 0, 64);
        CHECK(n == 3 && engine_voices() == 1, "chord on a track: %d voices, then %d", n, engine_voices());
        engine_kill_all();
        ck.s[1].smp = 0;
    }
    p.filter = FT_LADDER; p.cutoff = 90;                /* filtered: still one voice */
    play(s440, &p, 0, 127, 22050, 0);
    CHECK(engine_voices() == 1 && rms(0, 4410, 22050) > 100, "unison filtered: %d voices", engine_voices());
    p.filter = FT_OFF;
    for (i = 0; i < 2; i++) {                           /* wave: own phase and frame each */
        p.mode = PM_WAVE; p.wt_xfade = (uint8_t)i; p.env_pos = 127; p.decay = 80; p.sustain = 0;
        play(s440, &p, 0, 127, 22050, 0);
        CHECK(engine_voices() <= 1 && rms(0, 1000, 8000) > 100 && rms(1, 1000, 8000) > 100,
              "unison wave xf %d: voices %d rms %.0f", i, engine_voices(), rms(0, 1000, 8000));
    }
    sound_defaults(&p);
    p.vel_sens = 0; p.unison = 7; p.uni_detune = 30;
    p.mode = PM_GRAIN;
    ck.s[0].p = p;
    engine_kill_all();
    engine_trigger(0, 127, 0);
    render_cmp(co, 1024, 0, 64);
    i = engine_voices();
    engine_kill_all();
    engine_set_poly(4);
    engine_trigger(0, 127, 0);
    render_cmp(co, 1024, 0, 64);
    n = engine_voices();
    engine_kill_all();
    engine_set_poly(DM_DEF_POLY);
    CHECK(i == 7 && n == 4, "unison grains: %d voices, %d with polyphony 4", i, n);
    printf("unison: 7 oscillators in 1 voice, level %.2fx; grains 7 voices\n", b / a);

    /* kit file round trip */
    {
        static struct kit k, k2;
        struct sound_params *x = &k.s[2].p;
        kit_defaults(&k, "R");
        dm_strlcpy(k.s[2].file, "SAMPLES/x.wav", sizeof k.s[2].file);
        x->mode = PM_GRAIN; x->filter = FT_PEAK; x->flt_key = 5; x->flt_vel = 6; x->env_mode = EM_CYCLIC;
        x->pe_mode = EM_ADR; x->pe_attack = 7; x->pe_decay = 8; x->pe_sustain = 9; x->pe_release = 10;
        x->pe_depth = -33; x->pe_vel = 11; x->detune = 12; x->auto_pan = AP_SWING; x->lvl_jit = 13; x->chop = 16;
        x->g_pos = 14; x->g_speed = -15; x->g_spread = 16; x->g_dens = 9; x->g_shape = 0; x->g_size = 18;
        x->g_rev = 19; x->g_jit = 20; x->g_keyf = 21; x->g_hot = 1;
        x->unison = 9; x->uni_detune = 42;
        kit_save(DM_LIB_ROOT "/Test/cr.kit", &k);
        kit_load(DM_LIB_ROOT "/Test/cr.kit", &k2);
        CHECK(!memcmp(&k.s[2].p, &k2.s[2].p, sizeof k.s[2].p) && !memcmp(&k.s[3].p, &k2.s[3].p, sizeof k.s[3].p),
              "creative: kit round trip");
    }
    smp_put(s440, 0); smp_put(sst, 0); smp_put(lvl, 0); smp_put(sl, 0); smp_put(s5k, 0); smp_put(s1k, 0);
}

/* unison baked into the frozen copy: stereo, one voice, the same sound */
static void test_unison_freeze(void)
{
    static struct kit k;
    static int32_t o1[2 * 30000], o2[2 * 30000];
    struct sample *s, *z;
    const char *err;
    int i, md = 0, pk, n1, n2;
    const int N = 30000;
    s = smp_get(DM_LIB_ROOT "/Test/s440.wav", 0, 0);
    if (!s) { CHECK(0, "unison freeze: sample"); return; }
    kit_defaults(&k, "U");
    k.s[0].smp = s;
    dm_strlcpy(k.s[0].file, "SAMPLES/s440.wav", sizeof k.s[0].file);
    k.s[0].p.vel_sens = 0; k.s[0].p.unison = 5; k.s[0].p.uni_detune = 25;
    engine_set_kit(&k);
    engine_kill_all();
    engine_trigger(0, 127, 0);
    render_cmp(o1, 512, 0, 64);
    n1 = engine_voices();
    render_cmp(o1 + 2 * 512, N - 512, 0, 64);
    engine_kill_all();
    z = fz_build(&k.s[0], 44100, &err);
    CHECK(z && z->channels == 2, "unison freeze: build %s", err);
    if (!z) return;
    k.s[0].fz = z;
    k.s[0].p.freeze = 1;
    engine_trigger(0, 127, 0);
    render_cmp(o2, 512, 0, 64);
    n2 = engine_voices();
    render_cmp(o2 + 2 * 512, N - 512, 0, 64);
    engine_kill_all();
    pk = peak_of(o1, 0, N);
    {   /* the copy is scaled down to fit 16 bits (the voices start in phase) */
        double k = (double)peak_of(o2, 0, N) / pk;
        for (i = 0; i < 2 * N; i++) if (fabs(o1[i] * k - o2[i]) > md) md = (int)fabs(o1[i] * k - o2[i]);
        CHECK(n1 == 1 && n2 == 1 && pk > 100000 && k > 0.3 && k <= 1.0 && md < pk / 100,
              "unison freeze: voices %d -> %d, peak %d, scale %.2f, max diff %d", n1, n2, pk, k, md);
    }
    printf("  frozen unison x5: %d voice live, %d frozen, peak %d, max diff %d\n", n1, n2, pk, md);
    k.s[0].fz = 0;
    fz_free(z);
    smp_put(s, 0);
}

static void test_import16(void)
{
    static const struct { const char *f; int ch, bits, fl; } t[] = {
        { "i24.wav", 2, 24, 0 }, { "if.wav", 1, 32, 1 }, { "i32.wav", 2, 32, 0 }, { "i8.wav", 1, 8, 0 },
        { "i16.wav", 2, 16, 0 },
    };
    unsigned k;
    char p[256], src[256], dst[256];
    dm_import_16 = 1;
    for (k = 0; k < sizeof t / sizeof t[0]; k++) {
        struct wav_info a, b;
        dmfile *f;
        uint32_t want, sz, st;
        int i, c, maxe = 0, frames = 40000;
        double sum = 0;
        static uint8_t ia[40000 * 8], ib[40000 * 4];
        snprintf(p, sizeof p, "sdroot%s/Test/%s", DM_LIB_ROOT, t[k].f);
        write_wav(p, 44100, t[k].ch, t[k].bits, t[k].fl, frames, g_silent_ramp, 0, 1);
        snprintf(src, sizeof src, "%s/Test/%s", DM_LIB_ROOT, t[k].f);
        snprintf(dst, sizeof dst, "%s/Test/out_%s", DM_LIB_ROOT, t[k].f);
        want = dm_import_size(src);
        CHECK(dm_import_into(src, dst, 0, 0) == 0, "import %s", t[k].f);
        CHECK(dm_stat(dst, &sz, &st) == 0 && sz == want, "%s: size %u predicted %u", t[k].f, sz, want);
        f = dmf_open(src, DMF_READ); wav_read_info(f, &a); dmf_seek(f, a.data_off); dmf_read(f, ia, a.data_len); dmf_close(f);
        f = dmf_open(dst, DMF_READ); wav_read_info(f, &b); dmf_seek(f, b.data_off); dmf_read(f, ib, b.data_len); dmf_close(f);
        CHECK(b.bits == 16 && !b.is_float && b.channels == t[k].ch && b.frames == (uint32_t)frames && b.rate == 44100 &&
              b.has_loop && b.loop_start == a.loop_start && b.loop_end == a.loop_end,
              "%s: %u bit %u ch %u frames loop %u-%u", t[k].f, b.bits, b.channels, b.frames, b.loop_start, b.loop_end);
        for (i = 0; i < frames; i++)
            for (c = 0; c < t[k].ch; c++) {
                const uint8_t *q = ia + i * a.block + c * (a.bits / 8);
                double x, y = (int16_t)(ib[(i * t[k].ch + c) * 2] | ib[(i * t[k].ch + c) * 2 + 1] << 8);
                int e;
                if (a.bits == 24) x = ((int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) >> 8) / 256.0;
                else if (a.bits == 8) x = (q[0] - 128) * 256.0;
                else if (a.bits == 16) x = (int16_t)(q[0] | q[1] << 8);
                else if (t[k].fl) { float v; uint32_t u = q[0] | q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24; memcpy(&v, &u, 4); x = v * 32768.0; }
                else x = (int32_t)(q[0] | q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24) / 65536.0;
                if (i < 1000) CHECK(y == 0, "%s: silence frame %d = %g", t[k].f, i, y);
                e = (int)fabs(y - x + 0.0);
                if (fabs(y - x) > maxe) maxe = (int)ceil(fabs(y - x));
                sum += y - x;
                (void)e;
            }
        CHECK(maxe <= 2, "%s: max error %d LSB", t[k].f, maxe);
        CHECK(fabs(sum / (frames * t[k].ch)) < 0.05, "%s: mean error %.4f LSB", t[k].f, sum / (frames * t[k].ch));
        printf("  import %-7s %2d bit%s -> 16 bit: %u B (predicted), max err %d LSB, mean %+.4f, loop kept\n",
               t[k].f, t[k].bits, t[k].fl ? " float" : "", sz, maxe, sum / (frames * t[k].ch));
    }
    {   /* MONO: stereo -> (L+R)/2, also from 16-bit; mono 16-bit copied as is */
        static const char *const mf[] = { "i24.wav", "i16.wav", "i8.wav" };
        static uint8_t ma[40000 * 6], mb[40000 * 2];
        dm_import_16 = 2;
        for (k = 0; k < 3; k++) {
            struct wav_info a, b;
            dmfile *f;
            uint32_t want, sz, st;
            int i, maxe = 0;
            snprintf(src, sizeof src, "%s/Test/%s", DM_LIB_ROOT, mf[k]);
            snprintf(dst, sizeof dst, "%s/Test/mono_%s", DM_LIB_ROOT, mf[k]);
            want = dm_import_size(src);
            CHECK(dm_import_into(src, dst, 0, 0) == 0 && dm_stat(dst, &sz, &st) == 0 && sz == want,
                  "mono %s: size %u predicted %u", mf[k], sz, want);
            f = dmf_open(src, DMF_READ); wav_read_info(f, &a); dmf_seek(f, a.data_off); dmf_read(f, ma, a.data_len); dmf_close(f);
            f = dmf_open(dst, DMF_READ); wav_read_info(f, &b); dmf_seek(f, b.data_off); dmf_read(f, mb, b.data_len); dmf_close(f);
            CHECK(b.channels == 1 && b.bits == 16 && b.frames == a.frames && b.has_loop, "mono %s: %u ch %u bit",
                  mf[k], b.channels, b.bits);
            for (i = 0; i < (int)a.frames; i++) {
                double x = 0, y = (int16_t)(mb[2 * i] | mb[2 * i + 1] << 8);
                int c;
                for (c = 0; c < a.channels; c++) {
                    const uint8_t *q = ma + i * a.block + c * (a.bits / 8);
                    if (a.bits == 24) x += ((int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) >> 8) / 256.0;
                    else if (a.bits == 16) x += (int16_t)(q[0] | q[1] << 8);
                    else x += (q[0] - 128) * 256.0;
                }
                x /= a.channels;
                if (fabs(y - x) > maxe) maxe = (int)ceil(fabs(y - x));
            }
            CHECK(maxe <= 2, "mono %s: max error %d", mf[k], maxe);
            printf("  import MONO %-7s %d ch %2d bit -> 1 ch 16 bit: max err %d LSB\n", mf[k], a.channels, a.bits, maxe);
        }
        dm_import_16 = 1;
    }
    {   /* in a project: the 16-bit copy is recognised again (no name-2) */
        char rel[DM_PATH_MAX], rel2[DM_PATH_MAX];
        int cp;
        snprintf(src, sizeof src, "%s/Test/i24.wav", DM_LIB_ROOT);
        CHECK(project_create("Imp") == 0, "project Imp");
        CHECK(project_import_sample("Imp", src, rel, sizeof rel) == 0 && !strcmp(rel, "SAMPLES/i24.wav"), "import24 %s", rel);
        CHECK(project_plan_sample("Imp", src, rel2, sizeof rel2, &cp, 0) == 0 && cp == 0 && !strcmp(rel2, rel),
              "converted copy reused: %s %d", rel2, cp);
        CHECK(project_remove("Imp") == 0, "remove Imp");
    }
    dm_import_16 = 0;
}

/* resampling to 44.1 kHz on import: tone accuracy, anti-alias, loop, bits */
static double g_freq, g_amp;
static double g_tone(int i, int c, int r) { return g_amp * sin(2 * M_PI * g_freq * i / r + c * 0.5); }

static void test_resample(void)
{
    static const struct { int rate, ch, bits, mode; double f, amp; int alias; } t[] = {
        { 48000, 2, 24, 0, 1000, 0.5, 0 },   { 48000, 2, 24, 1, 9000, 0.5, 0 },
        { 96000, 1, 24, 1, 15000, 0.5, 0 },  { 96000, 1, 24, 0, 30000, 0.5, 1 },
        { 22050, 1, 16, 1, 5000, 0.5, 0 },   { 32000, 2, 16, 2, 3000, 0.5, 0 },
        { 88200, 2, 32, 1, 7000, 0.5, 0 },
    };
    static uint8_t buf[44100 * 2 * 3 + 4096];
    unsigned k;
    char p[256], src[256], dst[256];
    int mode0 = dm_import_16;
    for (k = 0; k < sizeof t / sizeof t[0]; k++) {
        struct wav_info b;
        dmfile *f;
        int frames = t[k].rate / 2, i, c, n0, n1;
        double err = 0, sig = 0, peak = 0;
        uint32_t want, sz, st, expf;
        g_freq = t[k].f;
        g_amp = t[k].amp;
        dm_import_16 = t[k].mode;
        snprintf(p, sizeof p, "sdroot%s/Test/rs%u.wav", DM_LIB_ROOT, k);
        write_wav(p, t[k].rate, t[k].ch, t[k].bits, 0, frames, g_tone, 0, 1);
        snprintf(src, sizeof src, "%s/Test/rs%u.wav", DM_LIB_ROOT, k);
        snprintf(dst, sizeof dst, "%s/Test/rs%u_out.wav", DM_LIB_ROOT, k);
        want = dm_import_size(src);
        CHECK(dm_import_needed(src, 0) == 1, "rs%u needed", k);
        CHECK(dm_import_into(src, dst, 0, 0) == 0 && dm_stat(dst, &sz, &st) == 0 && sz == want,
              "rs%u: size %u predicted %u", k, sz, want);
        f = dmf_open(dst, DMF_READ); wav_read_info(f, &b); dmf_seek(f, b.data_off); dmf_read(f, buf, b.data_len); dmf_close(f);
        expf = (uint32_t)ceil((double)frames * 44100 / t[k].rate);
        CHECK(b.rate == 44100 && b.frames == expf, "rs%u: rate %u frames %u want %u", k, b.rate, b.frames, expf);
        CHECK(b.bits == (t[k].mode ? 16 : (t[k].bits > 16 ? 24 : 16)), "rs%u: bits %u", k, b.bits);
        CHECK(b.channels == (t[k].mode == 2 ? 1 : t[k].ch), "rs%u: channels %u", k, b.channels);
        CHECK(b.has_loop && abs((int)b.loop_start - (int)lround(frames / 4.0 * 44100 / t[k].rate)) <= 1,
              "rs%u: loop %u", k, b.loop_start);
        n0 = 1000; n1 = (int)b.frames - 1000;               /* away from the edges */
        for (i = n0; i < n1; i++)
            for (c = 0; c < (int)b.channels; c++) {
                const uint8_t *q = buf + (i * b.channels + c) * (b.bits / 8);
                double y = b.bits == 16 ? (int16_t)(q[0] | q[1] << 8) / 32768.0
                                        : ((int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) >> 8) / 8388608.0;
                double x;
                if (t[k].mode == 2 && t[k].ch == 2)
                    x = (g_tone(i, 0, 44100) + g_tone(i, 1, 44100)) / 2;
                else x = g_tone(i, c, 44100);
                if (t[k].alias) x = 0;                      /* above 22.05 kHz: must be gone */
                err += (y - x) * (y - x);
                sig += x * x;
                if (fabs(y) > peak) peak = fabs(y);
            }
        if (t[k].alias) {
            double db = 20 * log10(peak / t[k].amp + 1e-12);
            CHECK(db < -70, "rs%u: 30 kHz alias at %.1f dB", k, db);
            printf("  resample %5d Hz %d ch %2d bit, %5.0f Hz tone -> 44.1k: alias peak %.1f dB\n",
                   t[k].rate, t[k].ch, t[k].bits, t[k].f, db);
        } else {
            double snr = 10 * log10(sig / (err + 1e-30));
            CHECK(snr > (b.bits == 16 ? 75 : 78), "rs%u: SNR %.1f dB", k, snr);
            printf("  resample %5d Hz %d ch %2d bit, %5.0f Hz tone -> 44.1k %d ch %d bit: SNR %.1f dB\n",
                   t[k].rate, t[k].ch, t[k].bits, t[k].f, b.channels, b.bits, snr);
        }
    }
    dm_import_16 = mode0;
}

static char names_buf[16][DM_NAME_MAX];
static int taken_perc(const char *rel) { return !strcmp(rel, "SAMPLES/perc.wav"); }

int main(void)
{
    static struct kit kit, kit2;
    static struct trk_song song;
    static int32_t out[2 * 44100 * 10];
    struct project pr;
    char path[256], miss[DM_PATH_MAX];
    int r, i;
    const int rate = 44100;

    system("rm -rf sdroot && mkdir -p sdroot out");
    host_set_root("sdroot");
    smp_init();
    CHECK(project_create("Demo") == 0, "project_create");
    dm_mkdir(DM_LIB_ROOT "/Test");
    dm_mkdir(DM_LIB_ROOT "/Drums");

    dm_ram_limit_kb = 8192;                     /* everything in RAM, streaming on its own below */
    printf("WAV formats:\n");
    test_wav_formats();
    write_wav("sdroot/DRUMS/SAMPLES/Test/imp.wav", 44100, 1, 16, 0, 100, g_imp, 0, 0);
    engine_init(44100);
    CHECK(!engine_env_on(), "envelopes off by default");
    engine_set_env(1);                           /* the tests cover the envelopes */
    printf("Streaming:\n");
    test_stream();
    printf("Import as 16-bit:\n");
    test_import16();
    printf("Resample on import:\n");
    test_resample();
    printf("Wavetable:\n");
    test_wavetable();
    printf("Filter:\n");
    test_filter();
    printf("Freeze, preview:\n");
    test_freeze();
    test_unison_freeze();
    printf("P-6 features:\n");
    test_creative();

    /* demo samples in different formats */
    write_wav("sdroot/DRUMS/SAMPLES/Drums/kick.wav", 44100, 1, 16, 0, 22050, g_kick, 0, 0);
    write_wav("sdroot/DRUMS/SAMPLES/Drums/snare.wav", 48000, 2, 24, 0, 16000, g_snare, 0, 0);
    write_wav("sdroot/DRUMS/SAMPLES/Drums/hat.wav", 96000, 1, 32, 1, 9600, g_hat, 0, 0);
    write_wav("sdroot/DRUMS/SAMPLES/Drums/ohat.wav", 44100, 1, 32, 0, 30000, g_ohat, 1, 0);
    write_wav("sdroot/DRUMS/SAMPLES/Drums/clap.wav", 22050, 1, 8, 0, 8000, g_clap, 0, 0);
    write_wav("sdroot/DRUMS/SAMPLES/Drums/tom.wav", 32000, 1, 16, 0, 20000, g_tom, 0, 0);
    write_wav("sdroot/DRUMS/SAMPLES/Test/imp.wav", 44100, 1, 16, 0, 100, g_imp, 0, 0);

    /* kit */
    kit_defaults(&kit, "Demo Kit");
    /* samples come into the project: copied once, same name + size reused */
    {
        static const char *const src[] = { "kick", "snare", "clap", "hat", "ohat", "tom" };
        char rel[DM_PATH_MAX], rel2[DM_PATH_MAX], sp[DM_PATH_MAX];
        uint32_t sz, st, sz2;
        for (i = 0; i < 6; i++) {
            snprintf(sp, sizeof sp, DM_LIB_ROOT "/Drums/%s.wav", src[i]);
            CHECK(project_import_sample("Demo", sp, rel, sizeof rel) == 0, "import %s", src[i]);
            dm_strlcpy(kit.s[i].file, rel, sizeof kit.s[i].file);
        }
        CHECK(!strcmp(kit.s[0].file, "SAMPLES/kick.wav"), "import path %s", kit.s[0].file);
        CHECK(project_import_sample("Demo", DM_LIB_ROOT "/Drums/tom.wav", rel, sizeof rel) == 0 &&
              !strcmp(rel, "SAMPLES/tom.wav"), "same file again: reused (%s)", rel);
        CHECK(project_import_sample("Demo", "/DRUMS/PROJECTS/Demo/SAMPLES/tom.wav", rel, sizeof rel) == 0 &&
              !strcmp(rel, "SAMPLES/tom.wav"), "file inside the project used in place");
        dm_strlcpy(kit.s[13].file, rel, sizeof kit.s[13].file);
        /* another file called kick.wav (different size) -> kick-2.wav, then reused */
        dm_mkdir(DM_LIB_ROOT "/Other");
        write_wav("sdroot/DRUMS/SAMPLES/Other/kick.wav", 44100, 1, 16, 0, 1234, g_kick, 0, 0);
        CHECK(project_import_sample("Demo", DM_LIB_ROOT "/Other/kick.wav", rel, sizeof rel) == 0 &&
              !strcmp(rel, "SAMPLES/kick-2.wav"), "name clash: %s", rel);
        CHECK(project_import_sample("Demo", DM_LIB_ROOT "/Other/kick.wav", rel2, sizeof rel2) == 0 &&
              !strcmp(rel2, "SAMPLES/kick-2.wav"), "clash reused: %s", rel2);
        CHECK(dm_stat("/DRUMS/PROJECTS/Demo/SAMPLES/kick-2.wav", &sz, &st) == 0 &&
              dm_stat(DM_LIB_ROOT "/Other/kick.wav", &sz2, &st) == 0 && sz == sz2, "copy size");
        r = dm_list("/DRUMS/PROJECTS/Demo/SAMPLES", ".wav", (char (*)[DM_NAME_MAX])names_buf, 16);
        CHECK(r == 7, "7 files in SAMPLES, got %d", r);
        CHECK(project_import_sample("Demo", DM_LIB_ROOT "/nope.wav", rel, sizeof rel) != 0, "missing source");
        {   /* plan only (background copy): name decided, nothing written; a name
             * promised to a copy in progress is skipped */
            int cp;
            dm_mkdir(DM_LIB_ROOT "/New");
            write_wav("sdroot/DRUMS/SAMPLES/New/perc.wav", 44100, 1, 16, 0, 500, g_kick, 0, 0);
            CHECK(project_plan_sample("Demo", DM_LIB_ROOT "/New/perc.wav", rel, sizeof rel, &cp, 0) == 0 &&
                  cp == 1 && !strcmp(rel, "SAMPLES/perc.wav") &&
                  !dm_exists("/DRUMS/PROJECTS/Demo/SAMPLES/perc.wav"), "plan: %s %d", rel, cp);
            CHECK(project_plan_sample("Demo", DM_LIB_ROOT "/New/perc.wav", rel, sizeof rel, &cp, taken_perc) == 0 &&
                  cp == 1 && !strcmp(rel, "SAMPLES/perc-2.wav"), "plan taken: %s", rel);
            CHECK(project_plan_sample("Demo", DM_LIB_ROOT "/Drums/kick.wav", rel, sizeof rel, &cp, 0) == 0 &&
                  cp == 0 && !strcmp(rel, "SAMPLES/kick.wav"), "plan existing: %s %d", rel, cp);
        }
    }
    kit.s[13].start = 200;
    strcpy(kit.s[7].file, "SAMPLES/missing.wav");
    kit.s[1].p.pan = 40;
    kit.s[5].p.tune = -5;
    kit.s[6].p.reverse = 1;
    strcpy(kit.s[6].file, "SAMPLES/snare.wav");
    kit.s[4].stream = 1;                          /* open hat (30000 frames): head + stream */
    kit.s[0].stream = 0;
    CHECK(kit.size == DM_KIT_DEF && !kit.s[63].file[0] && kit.s[0].p.vol == 100, "kit defaults: flat, empty");
    project_dir(path, sizeof path, "Demo", "KITS/Demo Kit.kit");
    CHECK(kit_save(path, &kit) == 0, "kit_save");
    CHECK(kit_load(path, &kit2) == 0, "kit_load");
    CHECK(!strcmp(kit2.name, "Demo Kit") && kit2.size == 64 && kit2.s[1].p.pan == 40 &&
          kit2.s[5].p.tune == -5 && kit2.s[13].start == 200 && kit2.s[6].p.reverse &&
          !kit2.s[5].p.reverse && !strcmp(kit2.s[3].file, "SAMPLES/hat.wav") &&
          !strcmp(kit2.s[13].file, "SAMPLES/tom.wav"), "kit round trip");
    CHECK(kit2.s[4].stream == 1 && kit2.s[0].stream == 0 && kit2.s[1].stream == 2, "kit stream flags %d %d %d",
          kit2.s[4].stream, kit2.s[0].stream, kit2.s[1].stream);
    r = kit_resolve(&kit2, "/DRUMS/PROJECTS/Demo", miss, sizeof miss);
    CHECK(kit2.s[4].smp && kit2.s[4].smp->sf && kit2.s[1].stream == 0 && !kit2.s[1].smp->sf,
          "resolve: open hat streamed, snare by size -> RAM");
    CHECK(r == 1 && !strcmp(miss, "SAMPLES/missing.wav"), "missing %d %s", r, miss);
    CHECK(kit2.s[5].smp == kit2.s[13].smp && kit2.s[1].smp == kit2.s[6].smp, "shared samples");
    {
        static struct kit k1;
        FILE *hf;
        hf = fopen("sdroot/DRUMS/PROJECTS/Demo/KITS/small.kit", "w");
        fputs("[kit]\nformat = dmkit 2\nsize = 20\n[sample 3]\nfile = SAMPLES/kick.wav\ntune = 4\n", hf);
        fclose(hf);
        project_dir(path, sizeof path, "Demo", "KITS/small.kit");
        CHECK(kit_load(path, &k1) == 0 && k1.size == 24 && k1.s[2].p.tune == 4 &&
              !strcmp(k1.s[2].file, "SAMPLES/kick.wav"), "kit size rounded to banks");
        /* unused samples: only on request; kits in KITS count as users */
        {
            uint32_t by;
            int u = project_unused_samples("Demo", &kit, 0, &by);
            CHECK(u == 1 && by > 0, "unused count %d", u);          /* kick-2.wav */
            CHECK(dm_exists("/DRUMS/PROJECTS/Demo/SAMPLES/kick-2.wav") == 1, "nothing deleted by counting");
            u = project_unused_samples("Demo", &kit, 1, &by);
            CHECK(u == 1 && !dm_exists("/DRUMS/PROJECTS/Demo/SAMPLES/kick-2.wav") &&
                  dm_exists("/DRUMS/PROJECTS/Demo/SAMPLES/kick.wav") == 1 &&
                  dm_exists("/DRUMS/PROJECTS/Demo/SAMPLES/tom.wav") == 1, "unused deleted, used kept");
            CHECK(project_unused_samples("Demo", &kit, 0, &by) == 0, "none left");
        }
    }
    printf("kit: saved, reloaded, %d missing (%s), %d samples in memory\n", r, miss, smp_count());

    /* project */
    project_load("Demo", &pr);
    pr.master = 77;
    pr.env = 1;
    strcpy(pr.kit, "Demo Kit");
    CHECK(project_save(&pr) == 0, "project_save");
    project_load("Demo", &pr);
    CHECK(pr.master == 77 && pr.env == 1 && !strcmp(pr.kit, "Demo Kit"), "project round trip");

    /* tracker pattern file (plain text) */
    {
        static struct trk_song sg, sg2;
        static char names[8][DM_NAME_MAX];
        FILE *hf;
        trk_song_init(&sg);
        sg.length = 32; sg.bpm = 97; sg.spb = 3; sg.mute = 0x12;
        sg.ev[0][0] = (struct trk_ev){ 48, 1, 0x64, 6, 0, 0 };
        sg.ev[5][3] = (struct trk_ev){ 61, 0x4a, 0x7f, 0xff, 0, 0 };
        sg.ev[31][7] = (struct trk_ev){ 0, 0x80, 1, 1, 0, 0 };
        sg.ev[8][2] = (struct trk_ev){ 50, 2, 0x70, 0, 12, 0x2a };   /* tie, chord set 12, Arp 16 */
        sg.swing = 61;
        project_dir(path, sizeof path, "Demo", "PATTERNS/Groove A.pat");
        CHECK(trkpat_save(path, &sg) == 0, "trkpat_save");
        CHECK(trkpat_load(path, &sg2) == 0 && !memcmp(&sg, &sg2, sizeof sg), "trkpat round trip");
        /* hand-written file: lower case, flats, missing vel/gate, junk */
        hf = fopen("sdroot/DRUMS/PROJECTS/Demo/PATTERNS/hand.pat", "w");
        fputs("[pattern]\nlength = 8\nbpm=140\n[events]\n3 t2 = db5 0a\n07 T8 = A-3 02 40 0C\n"
              "99 T1 = C-4 01\nxx = yy\n2 T9 = C-4 01\n", hf);
        fclose(hf);
        project_dir(path, sizeof path, "Demo", "PATTERNS/hand.pat");
        CHECK(trkpat_load(path, &sg2) == 0 && sg2.length == 8 && sg2.bpm == 140 &&
              sg2.ev[3][1].note == 61 && sg2.ev[3][1].inst == 10 && sg2.ev[3][1].vel == 0x64 &&
              sg2.ev[3][1].gate == TRK_TPS && sg2.ev[7][7].note == 45 && sg2.ev[7][7].gate == 12 &&
              sg2.ev[2][0].note == TRK_NOTE_EMPTY, "trkpat hand-written");
        /* MIDI export: one pass as heard (gates, ties, mono cut, chord, mute) */
        {
            static struct trk_song ms;
            uint8_t hd[14];
            int full, n, nc;
            uint8_t cn[4];
            trk_song_init(&ms);
            ms.length = 16; ms.bpm = 120; ms.spb = 4; ms.swing = 50;
            ms.ev[0][0] = (struct trk_ev){ 48, 1, 100, 6, 0, 0 };   /* one step */
            ms.ev[4][0] = (struct trk_ev){ 48, 1, 100, 0, 0, 0 };   /* tie: to the end */
            ms.ev[0][1] = (struct trk_ev){ 50, 2, 90, 24, 0, 0 };   /* cut by the next at step 2 */
            ms.ev[2][1] = (struct trk_ev){ 52, 2, 90, 6, 0, 0 };
            ms.ev[8][2] = (struct trk_ev){ 48, 3, 80, 6, 1, 0 };    /* chord */
            ms.ev[0][3] = (struct trk_ev){ 60, 1, 80, 6, 0, 0 };    /* muted */
            ms.ev[1][4] = (struct trk_ev){ 60, 9, 80, 6, 0, 0 };    /* not a kit sample */
            ms.mute = 1u << 3;
            nc = trk_chord_notes(&ms.ev[8][2], cn);
            dm_mkdir("/DRUMS/PROJECTS/Demo/MIDI");
            project_dir(path, sizeof path, "Demo", "MIDI/Groove A.mid");
            n = midi_export(path, &ms, "Groove A", midi_name, 0, &full);
            CHECK(n == 4 + nc && !full, "midi_export %d notes (want %d)", n, 4 + nc);
            hf = fopen("sdroot/DRUMS/PROJECTS/Demo/MIDI/Groove A.mid", "rb");
            CHECK(hf && fread(hd, 1, 14, hf) == 14 && !memcmp(hd, "MThd\0\0\0\6\0\1\0\4\1\xe0", 14),
                  "midi header");
            if (hf) fclose(hf);
        }
        project_dir(path, sizeof path, "Demo", "PATTERNS");
        r = dm_list(path, PAT_EXT, names, 8);
        CHECK(r == 2 && !strcmp(names[0], "Groove A") && !strcmp(names[1], "hand"), "dm_list %d", r);
        /* project folder operations */
        CHECK(project_copy("Demo", "Demo 2") == 0, "project_copy");
        project_dir(path, sizeof path, "Demo 2", "PATTERNS/Groove A.pat");
        CHECK(trkpat_load(path, &sg2) == 0 && !memcmp(&sg, &sg2, sizeof sg), "copied pattern");
        CHECK(project_copy("Demo", "Demo 2") != 0, "copy onto existing refused");
        CHECK(project_rename("Demo 2", "Demo 3") == 0 && dm_exists("/DRUMS/PROJECTS/Demo 3/KITS") == 2 &&
              !dm_exists("/DRUMS/PROJECTS/Demo 2"), "project_rename");
        project_load("Demo 3", &pr);
        CHECK(!strcmp(pr.name, "Demo 3") && pr.master == 77, "renamed project.ini");
        r = dm_list(DM_PROJECTS, 0, names, 8);
        CHECK(r == 2 && !strcmp(names[1], "Demo 3"), "project list");
        CHECK(project_remove("Demo 3") == 0 && !dm_exists("/DRUMS/PROJECTS/Demo 3"), "project_remove");
        set_last_project("Demo");
        CHECK(last_project(miss, sizeof miss) == 0 && !strcmp(miss, "Demo"), "last project");
    }

    /* engine + tracker */
    engine_init(rate);
    engine_set_env(1);
    printf("tracker -> engine timing:\n");
    test_timing(&kit2);

    engine_init(rate);
    engine_set_env(1);
    engine_set_kit(&kit2);
    trk_song_init(&song);
    for (i = 0; i < 16; i += 4) put_ev(&song, i, 0, TRK_NOTE_BASE, 1, 0x7f, 24);        /* kick */
    put_ev(&song, 4, 1, TRK_NOTE_BASE, 2, 0x70, 24);                                     /* snare */
    put_ev(&song, 12, 1, TRK_NOTE_BASE, 2, 0x7f, 24);
    put_ev(&song, 12, 2, TRK_NOTE_BASE, 3, 0x60, 24);                                    /* clap */
    for (i = 0; i < 16; i += 2) put_ev(&song, i, 3, TRK_NOTE_BASE, 4, i % 4 ? 0x40 : 0x64, 6);
    put_ev(&song, 6, 4, TRK_NOTE_BASE, 5, 0x64, 12);                                     /* open hat */
    put_ev(&song, 13, 5, TRK_NOTE_BASE + 3, 6, 0x64, 18);                                /* tom */
    put_ev(&song, 14, 5, TRK_NOTE_BASE - 2, 14, 0x64, 12);                               /* tom, region */
    put_ev(&song, 15, 6, TRK_NOTE_BASE, 7, 0x64, 6);                                     /* reverse snare */
    trk_play_init(&g_pl, &song, rate);
    engine_set_source(src, 0);
    trk_play_start(&g_pl);
    engine_render(out, rate * 8);                 /* 4 bars */
    {
        struct engine_meters m;
        engine_meters(&m);
        int32_t pk = 0;
        for (i = 0; i < 2 * rate * 8; i++) if (abs(out[i]) > pk) pk = abs(out[i]);
        printf("demo: 8 s rendered, peak %d, clips %d, pads triggered %02x\n", pk >> 8, m.clips, m.trig);
        CHECK(pk > 1000 << 8 && m.trig, "demo output");
    }
    /* live volume: a sounding voice follows the fader, with a short ramp */
    {
        static int32_t lv[2 * 8192];
        int32_t pk1 = 0, pk2 = 0, pkr = 0;
        uint8_t vol0 = kit2.s[4].p.vol;
        engine_set_source(0, 0);
        engine_kill_all();
        engine_trigger(4, 127, 0);                    /* open hat, long */
        engine_render(lv, 2048);
        for (i = 1024; i < 2048; i++) if (abs(lv[2 * i]) > pk1) pk1 = abs(lv[2 * i]);
        kit2.s[4].p.vol = 0;                           /* fader down while it sounds */
        engine_params_changed();
        engine_render(lv, 8192);
        for (i = 0; i < 64; i++) if (abs(lv[2 * i]) > pkr) pkr = abs(lv[2 * i]);
        for (i = 2048; i < 8192; i++) if (abs(lv[2 * i]) > pk2) pk2 = abs(lv[2 * i]);
        CHECK(pk1 > 10000 && pk2 == 0 && pkr > 0, "live volume: before %d ramp %d after %d", pk1, pkr, pk2);
        kit2.s[4].p.vol = vol0;
        engine_kill_all();
        printf("live volume: %d -> 0 within 2048 frames\n", pk1);
        /* STOP with the sequencer stopped: every voice out in FADE_LEN frames */
        engine_trigger(4, 127, 0);
        engine_trigger(1, 127, 0);
        engine_render(lv, 1024);
        engine_fade_all();
        engine_render(lv, 4096);
        pk2 = 0;
        for (i = 128; i < 4096; i++) if (abs(lv[2 * i]) > pk2) pk2 = abs(lv[2 * i]);
        {
            struct engine_meters mm;
            engine_meters(&mm);
            CHECK(pk2 == 0 && mm.voices == 0, "fade all: peak %d voices %d", pk2, mm.voices);
        }
        printf("fade all: silent after 128 frames\n");
    }
    /* pads on top, voice stealing with polyphony 2 */
    trk_play_stop(&g_pl);
    engine_render(out + 2 * rate * 8, 1);         /* stop picked up */
    engine_set_source(0, 0);
    engine_set_poly(2);
    for (i = 0; i < 6; i++) engine_trigger(i % 3, 127, 0);
    engine_render(out + 2 * rate * 8, 100);
    {
        struct engine_meters m;
        engine_meters(&m);
        CHECK(m.voices <= 2, "poly limit: %d voices", m.voices);
        printf("voice stealing: %d voices after 6 pads with polyphony 2\n", m.voices);
    }
    engine_render(out + 2 * (rate * 8 + 100), rate * 2 - 100);
    {   /* RAM voices (pitch, reverse, region, loop) through the prefetch: same output */
        static int32_t pa[2 * 20000], pb[2 * 20000];
        int pass, d;
        uint32_t pe, ph;
        engine_set_poly(16);
        for (pass = 0; pass < 2; pass++) {
            engine_kill_all();
            if (pass) engine_set_prefetch(pf_copy, pf_done, pfb[0], pfb[1], sizeof pfb[0]);
            for (i = 0; i < 8; i++) engine_trigger(i, 100, (i * 5) % 13 - 6);
            engine_trigger(13, 100, 3);
            render_cmp(pass ? pb : pa, 20000, 0, 64);
        }
        engine_prefetch_state(&pe, &ph);
        engine_prefetch_on(0);
        d = diff(pa, pb, 20000);
        CHECK(d < 0 && ph > 0 && !pe, "prefetch RAM voices: differ at %d, hits %u", d, ph);
        printf("prefetch: 9 RAM voices same output, %u spans from the copy\n", ph);
        engine_kill_all();
    }
    wav_out("out/demo.wav", out, rate * 10, rate);
    printf("wrote host/out/demo.wav\n");

    kit_release(&kit2);
    CHECK(smp_count() == 0, "samples left after release: %d", smp_count());
    printf(fails ? "%d FAILED\n" : "all tests passed\n", fails);
    return fails != 0;
}
