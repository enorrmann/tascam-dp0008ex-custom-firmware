/*
 * Host tests of the JT-4000 core: renders every factory preset (a short
 * phrase) to out/NN_NAME.wav, plus arp / sequencer / mono / unison demos,
 * and checks: SysEx round trip, CC map, pitch accuracy, no runaway levels,
 * clock timing.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "silence.h"
#include "jt.h"
#include "dsplib.h"

#define RATE 44100
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static jt_patch bank[JT_PRESETS];
static struct jt_global G;
static struct jt_seq SEQ[JT_SEQS];

static void wav_write(const char *path, const int32_t *lr, uint32_t frames)
{
    FILE *f = fopen(path, "wb");
    uint32_t i, data = frames * 4;
    uint8_t h[44] = "RIFF....WAVEfmt \x10\0\0\0\1\0\2\0....\0\0\0\0\4\0\x10\0data....";
    if (!f) return;
#define PUT32(o, v) do { h[o] = (v) & 255; h[o + 1] = (v) >> 8 & 255; h[o + 2] = (v) >> 16 & 255; h[o + 3] = (v) >> 24 & 255; } while (0)
    PUT32(4, 36 + data); PUT32(24, RATE); PUT32(28, RATE * 4); PUT32(40, data);
    fwrite(h, 1, 44, f);
    for (i = 0; i < frames * 2; i++) {
        int16_t s = (int16_t)(lr[i] >> 8);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

/* render ms milliseconds in 64-frame blocks (as the device's audio task) */
static uint32_t render(int32_t *buf, uint32_t at, uint32_t ms, int32_t *peak)
{
    uint32_t n = ms * RATE / 1000, i;
    int32_t send[128];
    for (i = 0; i < n; i += 64) {
        uint32_t k = n - i < 64 ? n - i : 64, j;
        snd_fill(jt_render(buf + 2 * (at + i), send, k), buf + 2 * (at + i), send, k);
        for (j = 0; j < 2 * k; j++) {
            int32_t a = abs(buf[2 * (at + i) + j]);
            if (a > *peak) *peak = a;
        }
    }
    return at + n;
}

static void setup(void)
{
    jt_engine_init(RATE);
    jt_global_defaults(&G);
    for (int i = 0; i < JT_SEQS; i++) jt_seq_clear(&SEQ[i]);
    jt_player_init(&G, SEQ);
    jt_engine_master(100);
}

static void test_presets(void)
{
    static int32_t buf[2 * RATE * 6];
    static const int ph[] = { 48, 55, 60, 64, 67, 72 };
    for (int p = 0; p < JT_PRESETS; p++) {
        char name[12], path[64];
        uint32_t at = 0;
        int32_t peak = 0;
        double rms = 0;
        setup();
        jt_engine_patch(&bank[p]);
        jt_name_get(&bank[p], name);
        for (int k = 0; k < 6; k++) {                 /* phrase */
            jt_post(JC_KEY_ON, ph[k]);
            at = render(buf, at, 220, &peak);
            jt_post(JC_KEY_OFF, ph[k]);
            at = render(buf, at, 60, &peak);
        }
        jt_post(JC_KEY_ON, 48); jt_post(JC_KEY_ON, 55); jt_post(JC_KEY_ON, 64);   /* chord */
        at = render(buf, at, 1200, &peak);
        jt_post(JC_ALL_OFF, 0);
        at = render(buf, at, 1500, &peak);
        for (uint32_t i = 0; i < 2 * at; i++) rms += (double)buf[i] * buf[i];
        rms = sqrt(rms / (2 * at)) / 0x7fffff;
        snprintf(path, sizeof path, "out/%02d_%s.wav", p + 1, name);
        for (char *c = path; *c; c++) if (*c == '\'' || *c == ' ') *c = '_';
        wav_write(path, buf, at);
        printf("%-10s peak %5.1f%%  rms %5.1f dBFS\n", name, peak * 100.0 / 0x7fffff, 20 * log10(rms + 1e-9));
        CHECK(peak > 0x7fffff / 50 || !strcmp(name, "WIND"), "%s too quiet", name);   /* WIND: 10 s attack */
        CHECK(rms < 0.6, "%s too loud", name);
    }
}

static void test_syx(void)
{
    static uint8_t buf[JT_SYX_ALL_SIZE + 16];
    static jt_patch b2[JT_PRESETS];
    int n = jt_syx_bank(bank, buf), k;
    uint32_t s = 0;
    CHECK(n == JT_SYX_ALL_SIZE, "bank syx size %d", n);
    for (k = 1; k < n - 1; k++) CHECK(buf[k] < 0x80, "bank syx byte %d = %02x", k, buf[k]);
    for (k = 7; k < n - 1; k++) s += buf[k];
    CHECK((s & 0x7f) == 0, "bank checksum");
    CHECK(jt_syx_parse(buf, n, b2) == JT_PRESETS && !memcmp(b2, bank, sizeof b2), "bank round trip");
    n = jt_syx_one(&bank[5], buf);
    CHECK(n == JT_SYX_ONE_SIZE, "one syx size %d", n);
    CHECK(jt_syx_parse(buf, n, b2) == 1 && !memcmp(&b2[0], &bank[5], sizeof b2[0]), "single round trip");
    /* the JT's own FATSAW: balance byte 0 (out of range) reads as centre */
    jt_patch f;
    memset(&f, 0, sizeof f);
    f.b[0] = 5; f.b[2] = 52; f.b[4] = 12; f.b[16] = 99; f.b[20] = 99;
    jt_validate(&f);
    CHECK(jt_get(&f, JP_BALANCE) == 31 && jt_get(&f, JP_OSC1_WAVE) == W1_SUPSAW, "JT FATSAW record");
    CHECK(jt_param_of_cc(74) == JP_CUTOFF && jt_param_of_cc(25) == JP_OSC2_WAVE && jt_param_of_cc(22) < 0, "CC map");
    jt_from_cc(&f, JP_CUTOFF, 127);
    CHECK(jt_get(&f, JP_CUTOFF) == 99, "CC scaling");
    /* Tune +-24: the JT's bytes (0..24 = -12..+12) unchanged, the rest as int8 */
    {
        char t[16];
        CHECK(f.b[JO_OSC1_COARSE] == 12 && jt_get(&f, JP_OSC1_COARSE) == 24, "tune 0");
        jt_set(&f, JP_OSC1_COARSE, 0); jt_fmt(&f, JP_OSC1_COARSE, t, sizeof t);
        CHECK(!strcmp(t, "-24 st") && jt_coarse_st(f.b[JO_OSC1_COARSE]) == -24, "tune -24: %s", t);
        jt_validate(&f);
        CHECK(jt_get(&f, JP_OSC1_COARSE) == 0, "tune -24 survives validate");
        jt_set(&f, JP_OSC2_COARSE, 99); jt_fmt(&f, JP_OSC2_COARSE, t, sizeof t);
        CHECK(!strcmp(t, "+24 st") && f.b[JO_OSC2_COARSE] == 36, "tune +24: %s", t);
        jt_jt_compatible(&f);
        CHECK(f.b[JO_OSC1_COARSE] == 0 && f.b[JO_OSC2_COARSE] == 24, "tune clamped for a JT");
    }
}

static void test_pitch(void)
{
    dsp_pitch_init(RATE);
    for (int n = 21; n <= 108; n += 7) {
        double hz = 440 * pow(2, (n - 69) / 12.0), want = hz / RATE * 4294967296.0;
        uint32_t inc = dsp_pitch_inc(n << 16);
        double ct = 1200 * log2(inc / want);
        CHECK(fabs(ct) < 0.2, "note %d: %.3f cents", n, ct);
    }
    CHECK(dsp_pitch_inc(200 << 16) == 0x7fffffffu, "nyquist clamp");
}

/* arp + sequencer + modes, for listening; timing check on the arp */
static void test_play(void)
{
    static int32_t buf[2 * RATE * 12];
    int32_t peak = 0;
    uint32_t at = 0, i, onsets = 0, last = 0;
    setup();
    static jt_patch pl;                              /* a pluck: clear onsets */
    jt_init_patch(&pl);
    jt_set(&pl, JP_AENV_D, 25); jt_set(&pl, JP_AENV_S, 0); jt_set(&pl, JP_AENV_R, 10);
    jt_set(&pl, JP_CUTOFF, 60); jt_set(&pl, JP_FENV_AMT, 50); jt_set(&pl, JP_FENV_D, 25); jt_set(&pl, JP_FENV_S, 0);
    jt_engine_patch(&pl);
    G.arp_on = 1; G.arp_mode = AM_UPDOWN; G.arp_oct = 2; G.arp_rate = RT_16; G.bpm = 120;
    jt_post(JC_KEY_ON, 48); jt_post(JC_KEY_ON, 52); jt_post(JC_KEY_ON, 55);
    at = render(buf, at, 4000, &peak);
    jt_post(JC_ALL_OFF, 0);
    at = render(buf, at, 500, &peak);
    /* count onsets: 16ths at 120 bpm = 8 per second (energy per 256 frames jumps) */
    {
        double prev = 0;
        for (i = 0; i + 256 <= at && i < RATE * 4; i += 256) {
            double e = 0;
            for (uint32_t j = i; j < i + 256; j++) e += fabs((double)buf[2 * j]);
            if (e > 2.5 * prev && e > 256.0 * 0x7fffff / 100 && i - last > 2048) { onsets++; last = i; }
            prev = e;
        }
    }
    wav_write("out/arp.wav", buf, at);
    CHECK(onsets >= 28 && onsets <= 34, "arp onsets in 4 s: %u (32 expected)", onsets);
    /* sequencer: acid line, mono, glide */
    setup();
    jt_engine_patch(&bank[21]);                      /* SYNBASS */
    G.voice_mode = VM_MONO;
    static const uint8_t line[16] = { 36, 36, 48, SQ_TIE, 39, 0, 36, 51, 36, 0, 46, SQ_TIE, 36, 48, 43, 39 };
    memcpy(SEQ[0].step, line, 16);
    SEQ[0].acc[2] = SEQ[0].acc[7] = SEQ[0].acc[13] = 1;
    jt_set(&bank[21], JP_PORTA_AMT, 12);
    G.bpm = 130;
    at = 0; peak = 0;
    jt_post(JC_SEQ_PLAY, 0);
    at = render(buf, at, 7400, &peak);
    jt_post(JC_SEQ_STOP, 0);
    at = render(buf, at, 600, &peak);
    wav_write("out/seq_acid.wav", buf, at);
    CHECK(peak > 0x7fffff / 20, "seq silent");
    /* unison supersaw */
    setup();
    jt_engine_patch(&bank[0]);
    G.voice_mode = VM_UNISON; G.voices = 4; G.uni_detune = 40; G.spread = 80;
    at = 0; peak = 0;
    jt_post(JC_KEY_ON, 45); at = render(buf, at, 900, &peak);
    jt_post(JC_KEY_ON, 52); at = render(buf, at, 900, &peak);
    jt_post(JC_KEY_OFF, 52); at = render(buf, at, 900, &peak);
    jt_post(JC_ALL_OFF, 0); at = render(buf, at, 1000, &peak);
    wav_write("out/unison.wav", buf, at);
    CHECK(peak < 0x7fffff, "unison clips");
    /* self-oscillating filter stays bounded */
    setup();
    jt_patch p;
    jt_init_patch(&p);
    jt_set(&p, JP_RESO, 99); jt_set(&p, JP_CUTOFF, 50); jt_set(&p, JP_FENV_AMT, 60); jt_set(&p, JP_FENV_D, 60);
    jt_set(&p, JP_FENV_S, 0);
    jt_engine_patch(&p);
    at = 0; peak = 0;
    jt_post(JC_KEY_ON, 36); jt_post(JC_KEY_ON, 43); at = render(buf, at, 2000, &peak);
    jt_post(JC_ALL_OFF, 0); at = render(buf, at, 500, &peak);
    wav_write("out/reso.wav", buf, at);
    CHECK(peak <= 0x7fffff, "reso");
    /* release ends the voices */
    struct jt_engine_stats st;
    at = render(buf, 0, 300, &peak);
    jt_engine_stats(&st);
    CHECK(st.voices == 0, "voices left: %d", st.voices);
    /* stereo: mono centred; poly by the key (low left, high right) */
    {
        static int32_t sb[2 * RATE];
        double l = 0, r = 0;
        setup();
        G.voice_mode = VM_MONO; G.spread = 99;
        jt_engine_patch(&bank[0]);
        jt_post(JC_KEY_ON, 40);
        render(sb, 0, 300, &peak);
        for (int i = 0; i < 2 * RATE * 3 / 10; i += 2) { l += fabs((double)sb[i]); r += fabs((double)sb[i + 1]); }
        CHECK(l > 0 && fabs(l - r) < 1e-6 * l, "mono centred: L %.0f R %.0f", l, r);
        jt_post(JC_ALL_OFF, 0);
        setup();
        G.voice_mode = VM_POLY; G.spread = 99;
        jt_engine_patch(&bank[0]);
        jt_post(JC_KEY_ON, 36);
        render(sb, 0, 300, &peak);
        l = r = 0;
        for (int i = 0; i < 2 * RATE * 3 / 10; i += 2) { l += fabs((double)sb[i]); r += fabs((double)sb[i + 1]); }
        CHECK(r < 0.05 * l, "poly C2 at the left: L %.0f R %.0f", l, r);
        jt_post(JC_ALL_OFF, 0);
    }
    /* 16 voices */
    setup();
    G.voice_mode = VM_POLY; G.voices = JT_MAXV;
    jt_engine_patch(&bank[0]);
    for (int k = 0; k < JT_MAXV; k++) jt_post(JC_KEY_ON, 40 + k);
    at = render(buf, 0, 200, &peak);
    jt_engine_stats(&st);
    CHECK(st.voices == JT_MAXV, "%d voices of %d", st.voices, JT_MAXV);
    jt_post(JC_ALL_OFF, 0);
}

int main(void)
{
    jt_factory(bank);
    test_pitch();
    test_syx();
    test_presets();
    test_play();
    {   /* bank file as the device writes it */
        static uint8_t b[JT_SYX_ALL_SIZE];
        int n = jt_syx_bank(bank, b);
        FILE *f = fopen("out/BANK.SYX", "wb");
        if (f) { fwrite(b, 1, n, f); fclose(f); }
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
