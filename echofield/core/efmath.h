/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: fixed-point helpers for the engine's control rate
 * (the FM-1's fm_exp2f / fm_powf / fm_sqrtf ... without an FPU), and the
 * per-sample products.  No 64-bit arithmetic (no libgcc on the ColdFire):
 * the wide products go through dsp_umulh (kernel dsplib). */
#ifndef EFMATH_H
#define EFMATH_H
#include <stdint.h>
#include "dsplib.h"

#define EFI static inline __attribute__((always_inline))

/* log2 constants, Q16 */
#define L2_12_5   238804                  /* log2 12.5 (1500 / 120) */
#define L2_10     217706
#define L2_4_167  134932                  /* log2 (2.5 / 0.6) */
#define L2_20     283242
#define L2_12     234944
#define L2_600    604820
#define L2_800    632020
#define L2_24     300480
#define L2_0_02   (-369876)
#define L2_0_12   (-200468)
#define L2_30     321578
#define LOG2E_Q16 94548                   /* log2(e) */

/* signed (a * b) >> s, s 1..31, any a, b (rounds towards zero) */
EFI int32_t smul(int32_t a, int32_t b, int s)
{
    int neg = (a ^ b) < 0;
    uint32_t ua = a < 0 ? (uint32_t)-(uint32_t)a : (uint32_t)a, ub = b < 0 ? (uint32_t)-(uint32_t)b : (uint32_t)b;
    uint32_t hi = dsp_umulh(ua, ub), lo = ua * ub, r = (hi << (32 - s)) | (lo >> s);
    return neg ? -(int32_t)r : (int32_t)r;
}
#define M16(a, b) smul((a), (b), 16)      /* Q16 x Q16 */

/* x * g >> 15 for any x, |g| <= 32768 (two short products) */
EFI int32_t mq15(int32_t x, int32_t g)
{
    return (x >> 15) * g + (((x & 0x7fff) * g) >> 15);
}
/* x * g >> 16 for any x, |g| < 32768 */
EFI int32_t mq16(int32_t x, int32_t g)
{
    return (x >> 16) * g + (((x & 0xffff) * g) >> 16);
}

EFI int32_t clampi(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }
EFI int32_t mini(int32_t a, int32_t b) { return a < b ? a : b; }
EFI int32_t maxi(int32_t a, int32_t b) { return a > b ? a : b; }
EFI int32_t absi(int32_t a) { return a < 0 ? -a : a; }

/* 2^(x / 65536), Q16; saturates near 2^15 */
EFI int32_t ex2(int32_t x)
{
    int32_t i = x >> 16, sh;
    uint32_t m;
    if (i >= 15) return 0x7fffffff;
    sh = 15 - i;
    if (sh >= 32) return 0;
    m = dsp_exp2_frac((uint32_t)x & 0xffff);   /* 2^frac * 2^31 */
    return (int32_t)(m >> sh);
}

/* log2(u / 65536), Q16; u > 0 */
extern const uint16_t ef_lg2_tab[65];
EFI int32_t lg2(uint32_t u)
{
    int n = 31;
    uint32_t f, i, fr;
    if (!u) return -32 * 65536;
    while (!(u & 0x80000000u)) { u <<= 1; n--; }
    f = (u >> 15) & 0xffff;               /* the mantissa's fraction, Q16 */
    i = f >> 10;
    fr = f & 1023;
    return (n - 16) * 65536 + ef_lg2_tab[i] + (int32_t)((((int32_t)ef_lg2_tab[i + 1] - ef_lg2_tab[i]) * (int32_t)fr) >> 10);
}

/* x^y, x > 0, both Q16 */
EFI int32_t powq(int32_t x, int32_t y) { return ex2(M16(lg2((uint32_t)x), y)); }
/* base^y with the base's log2 given (L2_*) */
EFI int32_t powb(int32_t l2base, int32_t y) { return ex2(M16(l2base, y)); }
/* 2^(st / 12) for st semitones Q16 */
EFI int32_t semis(int32_t st) { return ex2(smul(st, 87381, 20)); }   /* st / 12 (87381 / 2^20) */
/* e^(-x), x Q16 >= 0 */
EFI int32_t expn(int32_t x) { return ex2(-M16(x, LOG2E_Q16)); }

EFI uint32_t isqrt(uint32_t x)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > x) b >>= 2;
    while (b) {
        if (x >= r + b) { x -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}
/* sqrt of a Q16 value, Q16 */
EFI int32_t sqrtq(int32_t x)
{
    if (x <= 0) return 0;
    if (x < 65536) return (int32_t)isqrt((uint32_t)x << 16);
    if (x < (1 << 24)) return (int32_t)isqrt((uint32_t)x << 8) << 4;
    return (int32_t)isqrt((uint32_t)x) << 8;
}

/* one-pole coefficient 1 - e^(-2 pi hz / sr), Q16 */
EFI int32_t onepole(int32_t hz, int32_t sr)
{
    int32_t x = (int32_t)((((uint32_t)hz * 25736u) / (uint32_t)sr) << 4);   /* 2 pi hz / sr, Q16 (hz < 166000) */
    return 65536 - expn(x);
}

/* sine of a 32-bit phase, Q15 */
EFI int32_t sinp(uint32_t ph) { return dsp_sin(ph); }
/* sine of a turn fraction Q16 */
EFI int32_t sin_turns(int32_t t) { return dsp_sin((uint32_t)t << 16); }

/* soft clip: x - 4/27 x^3 on [-1.5, 1.5], +-1 beyond (the FM-1's tanh_fast), Q15 in and out */
EFI int32_t tanhq(int32_t x)
{
    int32_t x2;
    if (x >= 49152) return 32768;
    if (x <= -49152) return -32768;
    x2 = ((x >> 1) * (x >> 1)) >> 13;     /* x^2, Q15 (x < 1.5: (x/2)^2 < 2^29) */
    return x - (((x2 * 4855) >> 15) * x >> 15);   /* 4/27 = 4855 / 32768 */
}

#endif
