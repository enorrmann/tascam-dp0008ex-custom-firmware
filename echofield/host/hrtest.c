/* echofx.c (the DSP module, integer) against the FM-1's half_rate (float,
 * extracted from its engine.c at build time): the same input, the outputs
 * compared sample by sample.  hrtest [space size damp shimmer dmix fb time ping] */
#include <math.h>
#include "common.h"
#include "fxapi.h"
#define INL static inline __attribute__((always_inline))
#define HSR 22050.0f
#define DLY_LEN 22080u
#define SHIM_LEN 2048u
#define SHIM_W 1024.0f
#define NFDN 8u
#define FDN_ROOM 16u
#define TWOPI 6.28318531f
#define P_DLY_TIME 0
static float sm[1];
INL float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
INL float tanh_fast(float x) { x = clampf(x, -1.5f, 1.5f); return x - 0.148148148f * x * x * x; }
INL float onepole(float hz, float sr) { return 1.0f - expf(-TWOPI * hz / sr); }
static float fm_sin_turns(float t) { return sinf(TWOPI * t); }
static float fm_flush(float x) { return fabsf(x) < 1e-20f ? 0.0f : x; }
static float fm_fabsf(float x) { return fabsf(x); }
static float fm_floorf(float x) { return floorf(x); }
static const uint16_t FDN_BASE[NFDN] = {1499, 1889, 2381, 2803, 3191, 3607, 4027, 4513};
static const uint16_t AP_BASE[4] = {142, 107, 379, 277};
static struct {
    float dly_time_smooth, dly_lp[2], rev_ph1, rev_ph2, mod1, mod5, fdn_lp[NFDN], shim_ph, shim_lp, shim_dx, shim_dy, shim_fb;
    uint32_t dly_w, ap_w[4], ap_len[4], mod_k, fdn_w[NFDN], fdn_len[NFDN], fdn_cap[NFDN], fdn_off[NFDN], shim_w;
} fx;
static int16_t dly[2][DLY_LEN];
static float shim[SHIM_LEN], fdn_mem[30000], ap[4][176];
#include "out/hr_ref.inc"   /* the FM-1 engine.c half_rate, extracted by the Makefile */

char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module;
static uint32_t ua, ub;
static void *al(uint32_t n) { n = (n + 3) & ~3u; if (ub + n <= 17408) { ub += n; return calloc(1, n); } if (ua + n <= 73728) { ua += n; return calloc(1, n); } return 0; }
static uint32_t av(void) { return 73728 - ua; }

int main(int argc, char **argv)
{
    float space = argc > 1 ? atof(argv[1]) : 0.7f, size = argc > 2 ? atof(argv[2]) : 0.78f, dampp = argc > 3 ? atof(argv[3]) : 0.5f;
    float shimmer = argc > 4 ? atof(argv[4]) : 0.25f, dmix = argc > 5 ? atof(argv[5]) : 0.3f, fbp = argc > 6 ? atof(argv[6]) : 0.45f;
    float tms = argc > 7 ? atof(argv[7]) : 400.0f;
    int ping = argc > 8 ? atoi(argv[8]) : 1;
    float rev_wet = powf(space, 1.2f) * 0.9f, t60 = 0.6f * powf(24.0f, size) * (0.7f + 0.6f * space), g[NFDN];
    float damp_hz = fminf(12000.0f * powf(0.12f, dampp), 10000.0f), damp_a = onepole(damp_hz, HSR), fb = fminf(fbp, 0.92f) * 0.98f;
    float dry = 1.0f - 0.35f * space, width = 1.0f;
    struct fx_host h = {0};
    uint32_t i, q, N = 22050 * 6;
    double e_ref = 0, e_dif = 0, ew_ref = 0;
    int16_t *wo = calloc(N, 8);
    for (i = 0; i < NFDN; i++) {
        fx.fdn_len[i] = (uint32_t)((float)FDN_BASE[i] * (HSR / 48000.0f));
        fx.fdn_cap[i] = fx.fdn_len[i] + FDN_ROOM;
        fx.fdn_off[i] = i ? fx.fdn_off[i - 1u] + fx.fdn_cap[i - 1u] : 0u;
    }
    for (i = 0; i < 4u; i++) fx.ap_len[i] = (uint32_t)((float)AP_BASE[i] * (HSR / 48000.0f)) + 1u;
    fx.dly_time_smooth = sm[0] = tms;
    for (q = 0; q < NFDN; q++) g[q] = exp2f(-3.0f * 3.3219281f * (float)fx.fdn_len[q] / (t60 * HSR));
    h.fs = 22050; h.div = 2; h.alloc = al; h.avail = av;
    if (fx_module.init(&h)) return 1;
    fx_module.set_param(0, (int)tms - (getenv("NOCOMP") ? 0 : 17));   /* the runtime subtracts its latency (FXF_TIMECOMP) */ fx_module.set_param(1, (int)(fb * 1000 + 0.5f)); fx_module.set_param(2, (int)(dmix * 1000 + 0.5f));
    fx_module.set_param(3, ping); fx_module.set_param(4, (int)(rev_wet * 1000 + 0.5f)); fx_module.set_param(5, (int)(t60 * 1000));
    fx_module.set_param(6, (int)damp_hz); fx_module.set_param(7, (int)(shimmer * 1000 + 0.5f)); fx_module.set_param(8, (int)(dry * 1000 + 0.5f));
    fx_module.set_param(9, 1000);
    for (i = 0; i < 22050; i++) { int32_t io[2] = {0, 0}; fx_module.process(io, io, 1); }   /* the smoothed gains settle */
    FILE *inf = getenv("HR_IN") ? fopen(getenv("HR_IN"), "rb") : 0;   /* a send stream (float L R at 22 050 Hz) */
    float gin = getenv("HR_GAIN") ? atof(getenv("HR_GAIN")) : 1.0f;
    srand(1);
    for (i = 0; i < N; i++) {
        float x = 0, x2, o[4], rl, rr, d2[2] = {0, 0};
        int32_t io[2];
        if (i < 22050 / 2) x = 0.25f * ((float)rand() / RAND_MAX * 2 - 1);   /* half a second of noise */
        x2 = x * 0.5f;
        if (inf) { if (fread(d2, 4, 2, inf) != 2) d2[0] = d2[1] = 0; x = d2[0] * gin; x2 = d2[1] * gin; }
        half_rate(x, x2, o, fb, dmix, ping, onepole(5000.0f, HSR), rev_wet, g, damp_a, shimmer);
        rl = o[0] * dry + o[2];
        rr = o[1] * dry + o[3];
        io[0] = (int32_t)(x * 32768.0f) >> 1;   /* the engine's send: at half */
        io[1] = (int32_t)(x2 * 32768.0f) >> 1;
        fx_module.process(io, io, 1);
        wo[4 * i] = clip16((int32_t)(rl * 32768)); wo[4 * i + 1] = clip16((int32_t)(rr * 32768));
        wo[4 * i + 2] = clip16(io[0]); wo[4 * i + 3] = clip16(io[1]);
        e_ref += rl * rl + rr * rr;
        if (i > 22050) ew_ref += rl * rl + rr * rr;
        e_dif += pow(io[0] / 32768.0 - rl, 2) + pow(io[1] / 32768.0 - rr, 2);
    }
    {   /* per half second: ref / port levels */
        uint32_t s;
        printf("level per 0.5 s (ref / port, dB):\n");
        for (s = 0; s < N; s += 11025) {
            double a = 0, b = 0;
            for (i = s; i < s + 11025; i++) { a += (double)wo[4 * i] * wo[4 * i]; b += (double)wo[4 * i + 2] * wo[4 * i + 2]; }
            printf("  %5.1f/%5.1f", 10 * log10(a / 11025 / 1073741824.0 + 1e-15), 10 * log10(b / 11025 / 1073741824.0 + 1e-15));
        }
        printf("\nerror vs signal: %.1f dB\n", 10 * log10(e_dif / e_ref));
    }
    { FILE *f = fopen("out/hr.raw", "wb"); fwrite(wo, 8, N, f); fclose(f); }
    return 0;
}
