/* Small helpers for DSP effect modules (header only, no libc). */
#ifndef FXLIB_H
#define FXLIB_H
#include <stdint.h>
#include "fxapi.h"

static inline int32_t sat16(int32_t x)
{
    if ((int16_t)x != x) x = x < 0 ? -32768 : 32767;   /* (ext.l, cmp: one test, not taken while in range) */
    return x;
}

/* x * g >> 15, |x| < 2^16, g Q15 (0..32768) */
static inline int32_t mq15(int32_t x, int32_t g)
{
    return (x * g) >> 15;
}

/* percent 0..100 -> Q15 (100 = 32800, ~1.0) */
static inline int32_t pctq(int32_t p)
{
    return p * 328;
}

/* ms -> samples at 44100 / div (ms <= 10000) */
static inline uint32_t ms_samples(uint32_t ms, uint32_t div)
{
    uint32_t s = ms * 44 + ((ms * 6554u) >> 16);   /* ms * 44.1 */
    return FX_DIVD(s, div);
}

/* the cores' (rev_core.h, dly_core.h) cold functions: their parameters' updates, init.  A module short of room in
 * its slot defines it, before the includes, as __attribute__((optimize("Os"))) */
#ifndef FX_COLD
#define FX_COLD
#endif

/* n / d without a divide instruction (shift-subtract), d != 0 */
static inline uint32_t udiv(uint32_t n, uint32_t d)
{
    uint32_t q = 0, r = 0;
    int i;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1u << i; }
    }
    return q;
}

/* xorshift32 */
static inline uint32_t rnd32(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}

/* random 0..x-1 (x <= 65536), no divide */
static inline uint32_t rnd_below(uint32_t *s, uint32_t x)
{
    return ((rnd32(s) >> 16) * x) >> 16;
}

/* 2^(n/12) in Q16 for n = -24..24 */
static const uint32_t semi_q16[49] = {
    16384, 17358, 18390, 19484, 20643, 21870, 23170, 24548, 26008, 27554, 29193, 30929,
    32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858,
    65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715,
    131072, 138866, 147123, 155872, 165140, 174960, 185364, 196386, 208064, 220436, 233544, 247431,
    262144,
};

/* one-pole low-pass coefficient a = 1 - e^(-2 pi f / fs), Q15, for
 * fs = 44100 / div; no divide: e^-x = (e^(-x/16))^16, Taylor for e^(-x/16) */
static inline int32_t lp1_coef(uint32_t hz, uint32_t div)
{
    uint32_t x = hz * div * 9561u >> 10;           /* 2 pi f / 44100, Q16 (f*div <= 80000) */
    int32_t y = (int32_t)(x >> 5), e, i;           /* x / 16, Q15 */
    int32_t y2, y3, y4;
    if (hz * div >= 22050) return 32768;           /* at / above Nyquist: no filter */
    y2 = (y * y) >> 15; y3 = (y2 * y) >> 15; y4 = (y3 * y) >> 15;
    e = 32768 - y + (y2 >> 1) - ((y3 * 5461) >> 15) + ((y4 * 1365) >> 15);
    if (e < 0) e = 0;
    for (i = 0; i < 4; i++) e = (e * e) >> 15;     /* ^16 */
    return 32768 - e;
}

#endif
