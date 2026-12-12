/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the 64-bit arithmetic gcc calls (the m68k libgcc of the distribution is 68020 code: it
 * does not run on the ColdFire).  The audio's 64-bit products go through dsp_umulh-style 16-bit pieces here; the hot
 * ones are rewritten in core/ (port/README) so these stay off the per-sample path. */
#include <stdint.h>
#include "cfint.h"

typedef union { uint64_t u; struct { uint32_t hi, lo; } w; } u64_t;   /* big-endian */

/* the 64-bit product of two 32-bit numbers, from 16-bit pieces (mulu.w: 16 x 16 -> 32) */
static inline uint64_t mul32x32(uint32_t a, uint32_t b)
{
    uint32_t al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    uint32_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint32_t mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    u64_t r;
    r.w.lo = (ll & 0xFFFFu) | (mid << 16);
    r.w.hi = hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
    return r.u;
}

uint64_t __muldi3(uint64_t a, uint64_t b);
uint64_t __muldi3(uint64_t a, uint64_t b)
{
    u64_t x, y, r;
    x.u = a, y.u = b;
    r.u = mul32x32(x.w.lo, y.w.lo);
    r.w.hi += x.w.lo * y.w.hi + x.w.hi * y.w.lo;
    return r.u;
}

/* shift-subtract, a 32-bit quotient when the divisor fits it and the quotient does (the common case) */
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem);
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem)
{
    uint64_t q = 0, bit = 1;
    if (!d) {
        if (rem)
            *rem = 0;
        return ~0ull;
    }
    if (!(n >> 32) && !(d >> 32)) {               /* 32 / 32: the hardware divide */
        uint32_t a = (uint32_t)n, b = (uint32_t)d;
        if (rem)
            *rem = a % b;
        return a / b;
    }
    if (!(d >> 32)) {                             /* (DP-008EX) 64 / 32: two long-division steps of 32 bits, each
                                                   * by cf_udiv64 (the shift-subtract below took ~1000 instructions:
                                                   * PHYS's filters divide so per mode per block) */
        uint32_t v = (uint32_t)d, hi = (uint32_t)(n >> 32), lo = (uint32_t)n, qh = hi / v, r, ql;
        ql = cf_udiv64(hi - qh * v, lo, v, &r);       /* (kernel dsplib/cfint.h) */
        if (rem)
            *rem = r;
        return ((uint64_t)qh << 32) | ql;
    }
    while (d < n && !(d >> 63)) {
        d <<= 1;
        bit <<= 1;
    }
    while (bit) {
        if (n >= d) {
            n -= d;
            q |= bit;
        }
        d >>= 1;
        bit >>= 1;
    }
    if (rem)
        *rem = n;
    return q;
}

uint64_t __udivdi3(uint64_t n, uint64_t d);
uint64_t __udivdi3(uint64_t n, uint64_t d) { return __udivmoddi4(n, d, 0); }
uint64_t __umoddi3(uint64_t n, uint64_t d);
uint64_t __umoddi3(uint64_t n, uint64_t d)
{
    uint64_t r;
    __udivmoddi4(n, d, &r);
    return r;
}
int64_t __divdi3(int64_t n, int64_t d);
int64_t __divdi3(int64_t n, int64_t d)
{
    int neg = (n < 0) != (d < 0);
    uint64_t q = __udivmoddi4(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, 0);
    return neg ? -(int64_t)q : (int64_t)q;
}
int64_t __moddi3(int64_t n, int64_t d);
int64_t __moddi3(int64_t n, int64_t d)
{
    uint64_t r;
    __udivmoddi4(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r);
    return n < 0 ? -(int64_t)r : (int64_t)r;
}
