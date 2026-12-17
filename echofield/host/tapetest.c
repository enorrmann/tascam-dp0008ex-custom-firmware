/* The tape stage alone (engine.c's fx_chain, the filter bypassed): a sine
 * through it, its pitch deviation in cents (the wow: the deviation smoothed
 * over 60 ms; the flutter: what is left), the level against the input
 * (the saturation's gain) and the wear's dips.
 *   tapetest [hz=440] [amp=0.25] [secs=8] [out=file.wav] [key=value ...]
 * key=value: the parameters by PI[].key (tape, tape_wow, tape_flutter,
 * tape_age, tape_noise, mode ...), as test_ef. */
#include "../core/engine.c"
#include "params.h"
#include "common.h"
#include <math.h>

const char *__asan_default_options(void) { return "detect_leaks=0"; }   /* (the buffers live to the end) */

int main(int argc, char **argv)
{
    double hz = 440, amp = 0.25, secs = 8, ph = 0, sumin = 0, sumout = 0;
    const char *wav = 0;
    int32_t v[P_COUNT], lr[2 * SUB];
    uint32_t total, done = 0, i, nz = 0, cap;
    double *y, *zc, *cents, prev = 0;
    int16_t *o16;
    int k, j;
    pdefaults(v);
    for (k = 1; k < argc; k++) {
        char *e = strchr(argv[k], '=');
        if (!e) continue;
        *e++ = 0;
        if (!strcmp(argv[k], "hz")) hz = atof(e);
        else if (!strcmp(argv[k], "amp")) amp = atof(e);
        else if (!strcmp(argv[k], "secs")) secs = atof(e);
        else if (!strcmp(argv[k], "out")) wav = e;
        else {
            for (j = 0; j < P_COUNT; j++)
                if (!strcmp(PI[j].key, argv[k])) break;
            if (j == P_COUNT) { fprintf(stderr, "no parameter %s\n", argv[k]); return 2; }
            v[j] = pclamp(j, (int32_t)(atof(e) * 65536.0));
        }
    }
    for (j = 0; j < P_COUNT; j++) ctl.p[j] = v[j];
    ctl.dbg_bypass = 2u;                   /* the filter and the drive off: the bus after the tape */
    ef_init();
    total = (uint32_t)(secs * EF_SR);
    y = calloc(total, sizeof *y);
    o16 = calloc(2u * total, sizeof *o16);
    cap = (uint32_t)(secs * hz * 2 + 16);
    zc = calloc(cap, sizeof *zc);
    cents = calloc(cap, sizeof *cents);
    while (done < total) {
        uint32_t m = total - done < SUB ? total - done : SUB;
        fx_values(sm[P_MODE] >> 16, m);
        for (i = 0; i < m; i++) {
            double x = amp * sin(ph);
            ph += 2 * M_PI * hz / EF_SR;
            busL[i] = busR[i] = (int32_t)lrint(x * 32768);
            if (done + i >= EF_SR) sumin += x * x;
        }
        fx_chain(m, 16384, 0, lr, 0);
        for (i = 0; i < m; i++) {
            double l = lr[2 * i] / 8388608.0 / (fp.master / 16384.0);   /* the level (MASTER) out */
            y[done + i] = l;
            if (done + i >= EF_SR) sumout += l * l;
            o16[2 * (done + i)] = clip16(lr[2 * i] >> 8);
            o16[2 * (done + i) + 1] = clip16(lr[2 * i + 1] >> 8);
        }
        done += m;
    }
    /* rising zero crossings, interpolated, after the first second */
    for (i = (uint32_t)EF_SR; i < total; i++) {
        if (y[i - 1] < 0 && y[i] >= 0 && nz < cap)
            zc[nz++] = i - 1 + y[i - 1] / (y[i - 1] - y[i]);
    }
    if (nz < 4) { printf("no signal out\n"); return 1; }
    for (i = 1; i < nz; i++)
        cents[i - 1] = 1200 * log2(EF_SR / (zc[i] - zc[i - 1]) / hz);
    {
        uint32_t n = nz - 1, w = (uint32_t)(0.06 * hz) | 1u;   /* 60 ms of periods */
        double mean = 0, wmax = 0, wrms = 0, fmax = 0, frms = 0;
        for (i = 0; i < n; i++) mean += cents[i];
        mean /= n;
        for (i = w / 2; i + w / 2 < n; i++) {
            double s = 0, d;
            for (j = -(int)(w / 2); j <= (int)(w / 2); j++) s += cents[i + j];
            s = s / w - mean;
            d = cents[i] - mean - s;
            if (fabs(s) > wmax) wmax = fabs(s);
            if (fabs(d) > fmax) fmax = fabs(d);
            wrms += s * s;
            frms += d * d;
            prev = s;
        }
        wrms = sqrt(wrms / (n - w));
        frms = sqrt(frms / (n - w));
        printf("tape %.2f wow %.2f flutter %.2f age %.2f hiss %.2f mode %d: wow %.1f cents peak (%.1f rms), "
               "flutter %.1f peak (%.1f rms), mean %+.1f; level %+.1f dB\n",
               v[P_TAPE] / 65536.0, v[P_TAPE_WOW] / 65536.0, v[P_TAPE_FLUTTER] / 65536.0, v[P_TAPE_AGE] / 65536.0,
               v[P_TAPE_NOISE] / 65536.0, v[P_MODE] >> 16, wmax, wrms, fmax, frms, mean,
               10 * log10(sumout / (sumin + 1e-30) + 1e-30));
    }
    {
        /* the wear: 20 ms RMS windows more than 3 dB under the median one */
        uint32_t wn = (uint32_t)(0.02 * EF_SR), nw = (total - EF_SR) / wn, dips = 0;
        double *r = calloc(nw, sizeof *r), *s = calloc(nw, sizeof *s), med;
        for (i = 0; i < nw; i++) {
            uint32_t a;
            for (a = 0; a < wn; a++) r[i] += y[EF_SR + i * wn + a] * y[EF_SR + i * wn + a];
            s[i] = r[i];
        }
        for (i = 0; i < nw; i++)
            for (k = (int)i + 1; k < (int)nw; k++)
                if (s[k] < s[i]) { double t = s[i]; s[i] = s[k]; s[k] = t; }
        med = s[nw / 2];
        for (i = 0; i < nw; i++)
            if (r[i] < med * 0.5 && (!i || r[i - 1] >= med * 0.5)) dips++;
        printf("wear: %u dips under -3 dB in %.1f s\n", dips, (total - EF_SR) / (double)EF_SR);
    }
    if (wav) {
        /* (at the engine's rate, each frame twice: 44.1 kHz) */
        int16_t *o2 = calloc(4u * total, sizeof *o2);
        for (i = 0; i < total; i++)
            for (k = 0; k < 2; k++) {
                o2[4 * i + (uint32_t)k] = o16[2 * i + (uint32_t)k];
                o2[4 * i + 2 + (uint32_t)k] = o16[2 * i + (uint32_t)k];
            }
        wav_write(wav, o2, EF_SR == 22050 ? 2u * total : total);
    }
    (void)prev;
    return 0;
}
