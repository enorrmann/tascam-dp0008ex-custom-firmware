/*
 * The JT-4000 engines' own effects as DSP modules (drum_machine/dsp/fx:
 * fxapi.h, fxlib.h): the helpers they share.  The engines' float scale
 * (1.0) is 32767 here; no divide, no 64-bit (fxapi.h's rules).
 */
#ifndef JTFX_H
#define JTFX_H
#include "fxlib.h"
#include "cfint.h"

/* x * g >> 15 for any x, |g| <= 32768 */
static inline int32_t mulq(int32_t x, int32_t g)
{
    return (x >> 15) * g + (((x & 0x7fff) * g) >> 15);
}

/* mulq on the EMAC (fractional mode: cf_emac_frac() around the loop): the same words for |g| < 2^15 */
static inline int32_t mulqe(int32_t x, int32_t g)
{
    return cf_q15(x, g);
}

/* x * c >> 30, c Q30 (|c| < 2^30): coefficients near 1 */
static inline int32_t mul30(int32_t x, int32_t c)
{
    return mulq(x, c >> 15) + (mulq(x, c & 0x7fff) >> 15);
}
/* mul30 on the EMAC (fractional mode): its two halves in one go, the same words */
static inline int32_t mul30e(int32_t x, int32_t c)
{
    int32_t a, b;
    cf_q31p(x, (c >> 15) << 16, x, (c & 0x7fff) << 16, &a, &b);
    return a + (b >> 15);
}
#define C30(f) ((int32_t)((f) * 1073741824.0 + 0.5))

/* the SDK's parabola sine (jt_sin), Q15 */
static inline int32_t sin15(uint32_t ph)
{
    int32_t x = (int32_t)(ph ^ 0x80000000u) >> 16, ax = x < 0 ? -x : x, y, ay;
    y = ((x * (32768 - ax)) >> 15) * 4;
    ay = y < 0 ? -y : y;
    y += (((y * ay) >> 15) - y) * 7373 >> 15;
    return -y;
}

/* x (1.5 - 0.5 x^2) within -1..1 (jt_softclip), 1.0 = 32768 */
static inline int32_t sclip(int32_t x)
{
    if (x >= 32768) return 32768;
    if (x <= -32768) return -32768;
    return (x * (49152 - ((x * x) >> 16))) >> 15;
}

/* a rate-dependent constant from its table for div 1..4 */
#define BY_DIV(t, div) ((t)[((div) < 1 ? 1 : (div) > 4 ? 4 : (div)) - 1])

#endif
