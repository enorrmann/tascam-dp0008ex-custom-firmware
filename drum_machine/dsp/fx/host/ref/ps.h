/*
 * Pitch shifter (shared by the delay and reverb cores): two taps on a
 * short line read at 2^(n/12), half a window apart, triangular crossfade.
 */
#ifndef FX_PS_H
#define FX_PS_H
#include "fxlib.h"

#define PS_N 2048                      /* samples, power of two */
#define PS_W 1024                      /* window (taps W/2 apart) */
struct ps { int16_t *b; uint32_t w, p; int32_t step; };   /* p = tap delay, Q16, 0..W */

/* (1 - 2^(n/12)) Q16 per sample for n = -12..12 */
static const int32_t ps_steps[25] = {
    32768, 30820, 28755, 26568, 24251, 21796, 19195, 16439, 13520, 10427, 7150, 3678, 0,
    -3897, -8026, -12400, -17034, -21944, -27146, -32657, -38496, -44682, -51236, -58179, -65536,
};

static inline void ps_set(struct ps *s, int32_t semis)
{
    s->step = ps_steps[(semis < -12 ? -12 : semis > 12 ? 12 : semis) + 12];
}

static inline int32_t ps_tap(const struct ps *s, uint32_t d16)
{
    uint32_t di = d16 >> 16, fr = (d16 >> 8) & 255;
    int32_t a = s->b[(s->w - di) & (PS_N - 1)], b = s->b[(s->w - di - 1) & (PS_N - 1)];
    return a + (((b - a) * (int32_t)fr) >> 8);
}

static inline int32_t ps_run(struct ps *s, int32_t x)
{
    uint32_t d1 = s->p, d2 = d1 + ((uint32_t)PS_W << 15);
    int32_t t, g1, y;
    if (d2 >= ((uint32_t)PS_W << 16)) d2 -= (uint32_t)PS_W << 16;
    s->b[s->w] = (int16_t)sat16(x);
    t = (int32_t)(d1 >> 9) - 65536;    /* 2 d1 / W - 1, Q16 */
    if (t < 0) t = -t;
    g1 = (65536 - t) >> 1;             /* triangle, Q15 */
    y = (ps_tap(s, d1 + (2u << 16)) * g1 + ps_tap(s, d2 + (2u << 16)) * (32768 - g1)) >> 15;
    s->w = (s->w + 1) & (PS_N - 1);
    t = (int32_t)s->p + s->step;
    if (t < 0) t += PS_W << 16;
    else if (t >= PS_W << 16) t -= PS_W << 16;
    s->p = (uint32_t)t;
    return y;
}
#endif
