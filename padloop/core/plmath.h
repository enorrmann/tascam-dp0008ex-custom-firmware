/* PADLOOP: the per-sample helpers of the kernel's dsplib with their products on the EMAC (cfint.h: call them inside
 * cf_emac_frac(), as pl_render / pl_post do) and their table in SRAM (PORTING rules 1, 2).
 *
 *   pl_sin(ph)            dsp_sin: the same words (each product floor(a b / 2^15), as the C's >> 15), the table
 *                         copied into SRAM1 (pl_sintab, by mfxr_init: dsp_sin_tab is in the SDRAM)
 *   pl_softclip(u, ls)    dsp_softclip: the same words
 *   pl_mulsh(x, g, s)     floor(x g / 2^s), |x| < 2^24, 0 <= g < 2^(7 + s): one product (an integer gain)
 */
#ifndef PLMATH_H
#define PLMATH_H
#include <stdint.h>
#include "cfint.h"

extern int16_t pl_sintab[1025];           /* dsp_sin_tab in SRAM1 (mfxcf.c) */

static inline __attribute__((always_inline)) int32_t pl_sin(uint32_t ph)
{
    uint32_t i = ph >> 22, f = (ph >> 7) & 0x7fff;
    int32_t a = pl_sintab[i], b = pl_sintab[i + 1];
    return a + cf_q15(b - a, (int32_t)f);
}

static inline __attribute__((always_inline)) int32_t pl_softclip(int32_t u, int ls)
{
    int32_t a = u >> (ls - 15), a2;
    if (a >= 32768) return (2 << ls) / 3;
    if (a <= -32768) return -((2 << ls) / 3);
    a2 = cf_q15(a, a);                    /* |a| < 2^15 */
    return u - cf_q15(cf_q15(a, a2), 10923) * (1 << (ls - 15));
}

#define pl_mulsh(x, g, s) cf_q31((int32_t)(x) << 7, (int32_t)(g) << (24 - (s)))

#endif
