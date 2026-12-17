/* TRANCE port vs. the SDK's float trance (examples/trance/main.c compiled here):
 * same presets, same keys, 32 kHz (the SDK host's analog filter left out:
 * TRANCE has none).  Also writes WAVs of the port at 44.1 kHz. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#define main sdk_trance_main
#include "../engines/sdk/examples/trance/main.c"
#undef main
#include "../eng/xeng.h"

void trance_test_internal_fx(int on);

static void wav(const char *path, const int16_t *s, int n, int rate)
{
    FILE *f = fopen(path, "wb");
    uint32_t d = (uint32_t)n * 2, r = (uint32_t)rate, br = r * 2, sz = 36 + d;
    uint16_t one = 1, two = 2, bits = 16;
    if (!f) return;
    fwrite("RIFF", 1, 4, f); fwrite(&sz, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    sz = 16; fwrite(&sz, 4, 1, f); fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f);
    fwrite(&r, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&two, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f); fwrite(s, 2, (size_t)n, f); fclose(f);
}

#define SEC 3
static int16_t ref[32000 * SEC], mine[44100 * SEC];
static int32_t lr[2 * 64];

/* the port's supersaw at constant power (eng/trance.c tr_apply): the same on the SDK's gains */
static void sdk_power(void)
{
    if (P.side > 0.0f) {
        float g = 1.0f / sqrtf(P.centre * P.centre + 6.0f * P.side * P.side);
        P.centre *= g;
        P.side *= g;
    }
}

static void sdk_run(int pre, int key, int play_off)
{
    int i, b;
    memset(voice, 0, sizeof voice);
    memset(&seq, 0, sizeof seq);
    for (i = 0; i < VOICES; i++) {
        voice[i].key = -1;
        for (int k = 0; k < SAWS; k++) voice[i].saw[k].phase = 0.5f + 0.5f * jt_rand();
    }
    jt_tape_init(&tape, tape_buf, TAPE);
    load_preset(pre);
    if (play_off) { V[PLAY] = PLAY_OFF; apply(); }
    sdk_power();
    for (b = 0; b < 32000 * SEC / 64; b++) {
        if (b == 0) key_down(key, 100);
        if (b == 500 * 2) key_up(key);              /* 2 s */
        render(ref + b * 64, 64);
    }
}

static int mine_run(int rate, int pre, int key, int play_off, int16_t *out)
{
    const struct xeng *e = &xeng_trance;
    int b, i, blocks = rate * SEC / 64, peak = 0;
    trance_test_internal_fx(1);                       /* the SDK's own delay / reverb, to compare */
    e->init((uint32_t)rate);
    e->preset(pre);
    if (play_off) { e->vals[PLAY] = PLAY_OFF; e->apply(); }
    for (b = 0; b < blocks; b++) {
        if (b == 0) e->post(XC_KEY_ON, key, 100);
        if (b == rate * 2 / 64) e->post(XC_KEY_OFF, key, 0);
        e->render(lr, 0, 64);
        for (i = 0; i < 64; i++) {
            int v = lr[2 * i] >> 8;
            out[b * 64 + i] = (int16_t)v;
            if (abs(v) > peak) peak = abs(v);
        }
    }
    return peak;
}

/* one case in a child process: both engines keep static state (as on the JT),
 * so each run starts from a fresh copy of the program */
/* sample-exact for the first 300 ms (riffs then drift apart slowly: the
 * SDK's float phase accumulators round at 2^-24, the port's u32 ones don't),
 * same level over the whole run, and for held notes close over 3 s.
 * Riffs: the first 200 ms only.  The port's amp envelope steps every 8
 * samples, so a voice whose release ends stops its oscillators up to 7
 * samples after the SDK's: once reused, its saws start from other phases
 * (free running either way) and the waves no longer match sample by sample. */
static int one(int pre, int po)
{
    double se = 0, ss = 0, se3 = 0, ss3 = 0, sm = 0, snr, snr3, lvl;
    int n = 32000 * SEC, n3 = 32000 * (po ? 3 : 2) / 10, i, md = 0, bad;
    char path[128];
    extern void jt_rand_reset(void);
    jt_rand_reset();
    sdk_run(pre, 57, po);
    mine_run(32000, pre, 57, po, mine);
    for (i = 0; i < n; i++) {
        double d = (double)mine[i] - ref[i];
        se += d * d; ss += (double)ref[i] * ref[i]; sm += (double)mine[i] * mine[i];
        if (i < n3) { se3 += d * d; ss3 += (double)ref[i] * ref[i]; }
        if (abs(mine[i] - ref[i]) > md) md = abs(mine[i] - ref[i]);
    }
    snr = 10 * log10(ss / (se + 1e-9));
    snr3 = ss3 > 0 ? 10 * log10(ss3 / (se3 + 1e-9)) : se3 > 0 ? -99 : 99;   /* silent in both: equal */
    lvl = 10 * log10((sm + 1) / (ss + 1));
    bad = snr3 < 40 || fabs(lvl) > 0.3 || (po && snr < 35);
    printf("%-7s %-6s rms %5.0f | first %d ms snr %5.1f dB | 3 s snr %5.1f dB, max diff %5d, level %+5.2f dB%s\n",
           PRESETS[pre].name, po ? "notes" : "riff", sqrt(ss / n), po ? 300 : 200, snr3, snr, md, lvl, bad ? "  FAIL" : "");
    if (!po) {
        snprintf(path, sizeof path, "out/trance_%s_sdk32k.wav", PRESETS[pre].name); wav(path, ref, n, 32000);
        snprintf(path, sizeof path, "out/trance_%s_port32k.wav", PRESETS[pre].name); wav(path, mine, n, 32000);
    }
    return bad;
}

static int one44(int pre)
{
    char path[128];
    int peak = mine_run(44100, pre, 57, 0, mine);
    snprintf(path, sizeof path, "out/trance_%s_port44k.wav", PRESETS[pre].name); wav(path, mine, 44100 * SEC, 44100);
    printf("%-7s 44.1 kHz: peak %d\n", PRESETS[pre].name, peak);
    return peak < 2000;
}

static int child(int (*f)(int, int), int a, int b)
{
    int st;
    pid_t pid;
    fflush(stdout);
    pid = fork();
    if (!pid) { int r = f(a, b); fflush(stdout); _exit(r); }
    waitpid(pid, &st, 0);
    return !WIFEXITED(st) || WEXITSTATUS(st);
}
static int one44w(int pre, int unused) { (void)unused; return one44(pre); }

/* a tracker chord (C E G B from track 0): chord = 1, one paraphonic voice;
 * chord = 0, four.  About the same level (the same oscillators, one filter
 * keyed by the lowest note), all released at the end */
static int chord_run(int chord, double *rms, int *sounding_on, int *sounding_off)
{
    static const int notes[4] = {60, 64, 67, 71};
    const struct xeng *e = &xeng_trance;
    double ss = 0;
    int b, i, k, n = 0;
    trance_test_internal_fx(0);                          /* dry: the send bus, no effect */
    e->init(44100);
    e->preset(0);
    e->post(XC_VOICES, 8, 0);
    e->render(lr, 0, 64);
    for (k = 0; k < 4; k++) e->trk_note(notes[k], 100, 0, chord ? k > 0 : 0);
    for (b = 0; b < 44100 * 2 / 64; b++) {
        if (b == 44100 / 64) {
            *sounding_on = xeng_sounding;
            for (k = 0; k < 4; k++) e->trk_note(notes[k], 0, 0, 0);
        }
        e->render(lr, 0, 64);
        if (b < 44100 / 64) for (i = 0; i < 64; i++, n++) ss += (double)(lr[2 * i] >> 8) * (lr[2 * i] >> 8);
    }
    *sounding_off = xeng_sounding;
    *rms = sqrt(ss / n);
    return 0;
}
static int chords(int unused1, int unused2)
{
    double rp, rc;
    int on_p, off_p, on_c, off_c, bad;
    (void)unused1; (void)unused2;
    chord_run(0, &rp, &on_p, &off_p);
    chord_run(1, &rc, &on_c, &off_c);
    bad = on_p != 4 || on_c != 1 || off_p || off_c || rc < rp * 0.7 || rc > rp * 1.4;
    printf("chord   poly: %d voices rms %5.0f | paraphonic: %d voice rms %5.0f | after release %d / %d%s\n",
           on_p, rp, on_c, rc, off_p, off_c, bad ? "  FAIL" : "");
    return bad;
}

int main(void)
{
    int pre, po, fails = 0;
    for (pre = 0; pre < PRESET_COUNT; pre++) {
        for (po = 0; po < 2; po++) fails += child(one, pre, po);
        fails += child(one44w, pre, 0);
    }
    fails += child(chords, 0, 0);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
