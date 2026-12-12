/* eng/xdsp.c (fixed point) against the SDK's dsp.c (float), block by block */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "jt_dsp.h"
#include "xdsp.h"

void jt_rand_reset(void);
static int fails;
static double toF(int32_t q) { return q / 16777216.0; }

/* SNR of a fixed-point run against the float one */
static void check(const char *name, const float *ref, const int32_t *got, int n, double min_db)
{
    double s = 0, e = 0;
    for (int i = 0; i < n; i++) { double r = ref[i], d = r - toF(got[i]); s += r * r; e += d * d; }
    double db = e > 0 ? 10 * log10(s / e) : 200;
    printf("%-22s %6.1f dB %s\n", name, db, db >= min_db ? "ok" : "FAIL");
    if (db < min_db) fails++;
}

#define N 32000
static float rf[N];
static int32_t gx[N];

int main(void)
{
    /* sine, softclip, exp2 */
    for (int i = 0; i < N; i++) { rf[i] = jt_sin(i / (float)N); gx[i] = xd_sin((uint32_t)((double)i / N * 4294967296.0)); }
    check("sin", rf, gx, N, 70);
    for (int i = 0; i < N; i++) { float x = -1.5f + 3.0f * i / N; rf[i] = jt_softclip(x); gx[i] = xd_softclip(XF(x)); }
    check("softclip", rf, gx, N, 80);
    for (int i = 0; i < N; i++) { float x = -8.0f + 14.0f * i / N; rf[i] = jt_exp2(x) / 128; gx[i] = xd_exp2(XF(x)) / 128; }
    check("exp2", rf, gx, N, 60);
    for (int i = 0; i < N; i++) { float n = 20 + 100.0f * i / N; rf[i] = jt_note_hz(n) / 20000; gx[i] = (int32_t)((int64_t)xd_note_hz(XF(n)) * 256 / 20000); }
    check("note_hz", rf, gx, N, 70);
    /* oscillators at a few notes */
    for (int w = 0; w < 4; w++) for (int note = 30; note <= 100; note += 35) {
        jt_osc_t a = {0, jt_note_hz(note) / 32000.0f, (uint8_t)w};
        struct xd_osc b = {0, xd_note_inc(XF(note)), (uint8_t)w};
        char nm[32];
        for (int i = 0; i < 3200; i++) { rf[i] = jt_osc_next(&a); gx[i] = xd_osc_next(&b); }
        snprintf(nm, sizeof nm, "osc %d note %d", w, note);
        check(nm, rf, gx, 3200, note > 90 && w < 2 ? 25 : 40);   /* the float phase drifts at high notes */
    }
    /* envelope */
    {
        jt_env_t a = {0};
        struct xd_env b = {0};
        jt_env_set(&a, 32000, 5, 300, 0.4f, 800);
        xd_env_set(&b, 5 << 8, 300 << 8, XF(0.4), 800 << 8);
        jt_env_gate(&a, 1); xd_env_gate(&b, 1);
        for (int i = 0; i < N; i++) {
            if (i == N / 2) { jt_env_gate(&a, 0); xd_env_gate(&b, 0); }
            rf[i] = jt_env_next(&a); gx[i] = xd_env_next(&b);
        }
        check("env", rf, gx, N, 60);
    }
    /* svf: noise through it, a few settings */
    for (int k = 0; k < 3; k++) {
        static const float HZ[3] = {200, 2000, 9000}, RS[3] = {0.2f, 0.8f, 0.95f};
        jt_svf_t a = {0};
        struct xd_svf b = {0};
        char nm[32];
        jt_svf_set(&a, HZ[k], RS[k], 32000);
        xd_svf_set(&b, (int32_t)(HZ[k] * 65536), XF(RS[k]));
        jt_rand_reset(); xd_seed = 0x1234ABCD;
        for (int i = 0; i < N; i++) {
            float x = jt_rand() * 0.5f;
            int32_t y = xd_rand() / 2;
            rf[i] = jt_svf_next(&a, x); gx[i] = xd_svf_next(&b, y);
        }
        snprintf(nm, sizeof nm, "svf %g Hz r %.2f", HZ[k], RS[k]);
        check(nm, rf, gx, N, 45);
    }
    /* tape + reverb + gate on a decaying tone */
    {
        static int16_t ta[4096], tb[4096];
        jt_tape_t a; struct xd_tape b;
        jt_reverb_t ra = {.decay = 0.7f, .damp = 0.4f};
        struct xd_reverb rb = {.decay = XF(0.7), .damp = XF(0.4)};
        jt_tape_init(&a, ta, 4096); xd_tape_init(&b, tb, 4096);
        for (int i = 0; i < N; i++) {
            float x = (i < 3000) ? jt_sin(fmodf(i * 0.013f, 1.0f)) * 0.6f : 0;
            int32_t y = (i < 3000) ? xd_sin((uint32_t)(fmod(i * 0.013f, 1.0) * 4294967296.0)) * 6 / 10 : 0;
            jt_tape_write(&a, x); xd_tape_write(&b, y);
            float d = jt_tape_read(&a, 1234.5f); int32_t e = xd_tape_read(&b, (int32_t)(1234.5 * 65536));
            rf[i] = d; gx[i] = e;
        }
        check("tape", rf, gx, N, 60);
        jt_tape_init(&a, ta, 4096); xd_tape_init(&b, tb, 4096);
        for (int i = 0; i < N; i++) {
            float x = (i < 3000) ? jt_sin(fmodf(i * 0.013f, 1.0f)) * 0.6f : 0;
            int32_t y = (i < 3000) ? xd_sin((uint32_t)(fmod(i * 0.013f, 1.0) * 4294967296.0)) * 6 / 10 : 0;
            rf[i] = jt_reverb_next(&ra, x); gx[i] = xd_reverb_next(&rb, y);
        }
        check("reverb", rf, gx, N, 35);
    }
    {
        jt_gate_t a = {.hold = 0.15f, .release = 0.05f, .depth = 1.0f, .shape = JT_GATE_NONLIN};
        struct xd_gate b = {.hold = XF(0.15), .release = XF(0.05), .depth = X1, .shape = XG_NONLIN};
        jt_gate_set(&a, 32000); xd_gate_set(&b, 32000);
        for (int i = 0; i < N; i++) {
            if (i % 8000 == 0) { jt_gate_trigger(&a); xd_gate_trigger(&b); }
            rf[i] = jt_gate_next(&a, 0, 0.5f); gx[i] = xd_gate_next(&b, 0, X1 / 2);
        }
        check("gate", rf, gx, N, 40);
    }
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
