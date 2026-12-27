/* SPDX-License-Identifier: MIT
 * cfint.h: ColdFire (MCF5249) intrinsics in C, for every port on this kernel.
 *
 * The arithmetic a port needs per sample, written as the chip does it best,
 * with a portable C model of each one (the host build, the reference):
 *
 *   64-bit products without 64-bit types. On the ColdFire, a (u)int64_t product
 *   is a call to __muldi3 (64 x 64, ~40 instructions, its arguments through the
 *   stack: SDRAM). These give the same bits from four mulu.w, inline:
 *     cf_umul64(a, b, &hi, &lo)  cf_smul64(a, b, &hi, &lo)   the whole product
 *     cf_umulh(a, b)             (uint32_t)(((uint64_t)a * b) >> 32)
 *     cf_smulh(a, b)             (int32_t)(((int64_t)a * b) >> 32)
 *     cf_umulsh(a, b, s)         (uint32_t)(((uint64_t)a * b) >> s)        s 0..63
 *     cf_smulsh(a, b, s)         (int32_t)(((int64_t)a * b) >> s)          a, b signed
 *     cf_usmulsh(a, b, s)        (int32_t)(((int64_t)(uint64_t)a * b) >> s) a unsigned, b signed
 *     cf_sge(a, b, c, d)         (int64_t)a * b >= (int64_t)c * d
 *   64-bit sums of products as two words (h, l: an int64_t's halves; start them at 0, or at a constant's):
 *     cf_smac64(a, b, &h, &l)    (h:l) += (int64_t)a * b
 *     cf_add64(c, &h, &l)        (h:l) += c (a 32-bit signed c: the rounding constant)
 *     cf_sh64(h, l, s)           (int32_t)((h:l) >> s), s 1..31
 *   Only the low 32 bits of the shifted result are kept, as the casts do.
 *
 *   64 / 32 division without __udivmoddi4 (a call, its 64-bit arguments on the stack): two divu.l on 16-bit
 *   digits (Hacker's Delight divlu, kernel 1.56):
 *     q = cf_udiv64(hi, lo, d, &r)   (hi:lo) / d and its remainder (r may be 0), for hi < d (a 32-bit quotient)
 *
 *   Q15 without overflow:
 *     cf_mulq15(x, g)            floor(x g / 2^15), |g| <= 2^15, any x (integer only)
 *
 *   The EMAC (fractional mode, MACSR 0x20: truncation, no saturation): one
 *   instruction for a Q31 product. Inside cf_emac_frac() .. cf_emac_restore():
 *     uint32_t m = cf_emac_frac();   (the mode for the block; m: the old MACSR)
 *     y = cf_q31(a, b);              floor(a b / 2^31)
 *     cf_q31p(a, b, c, d, &y0, &y1)  y0 = cf_q31(a, b), y1 = cf_q31(c, d) on ACC0 and ACC2: two independent
 *                                    chains (two filters, two modes) side by side, the second MAC issued before
 *                                    the first read waits
 *     y = cf_q31x2(a, b, c, d);      (a b + c d) / 2^31: each product floored at 2^-8 of the result's
 *                                    LSB, then the sum floored (the chip's way: 1 below the exact floor
 *                                    at most, cf_q31x2_c is that)
 *     y = cf_q15(x, g);              floor(x g / 2^15), |g| < 2^15, the result in 32 bits
 *     y = cf_q30(a, b);              floor(a b / 2^30), |a b| < 2^61: cf_q31 doubled plus bit 30 of mul.l.
 *                                    A Q28 product: cf_q30(a << 2, b), exact while a << 2 fits.  Faster when an
 *                                    operand has room: cf_q31(a << 1, b) for |a| < 2^30.
 *                                    NOT the scale factor (mac.l ..,<<,..): on the MCF5249 the fractional
 *                                    mac with << disagrees with emacsim's model (CPU.LOG "cfint BAD q30370",
 *                                    kernel 1.56's form); cf_q30sf keeps it for the boot log's probe only
 *
 *   SDRAM blocks by lines (kernel 1.57): the SDRAM bursts a 16-byte line a movem.l covers whole, both ways (a long
 *   read alone 24 cycles; 4 by movem 36, stored 30; across a line 92 and 73: usbprobe EMUCAL, PORTING.md rule 25).
 *   An engine brings its window of a sample, loop or delay line into SRAM, works there, and puts it back:
 *     cf_lines(dst, src, n16)        copy n16 lines of 16 bytes; dst and src 16-aligned (SRAM or SDRAM), inline in
 *                                    the hot code (memcpy is a call, its code in SDRAM)
 *   and the 64-bit products, exact, in ~5 instructions (kernel 1.56): the EMAC gives floor(a b / 2^31), mul.l
 *   the low word; any a, b but a = b = -2^31:
 *     cf_esmul64(a, b, &hi, &lo)     = cf_smul64
 *     cf_esmulsh(a, b, s)            = cf_smulsh, s 0..63 (a constant: one shift)
 *     cf_esmulh(a, b)                = cf_smulh
 *     cf_esmulshz(a, b, s)           = cf_smulshz: (a b) >> s rounded towards zero (C's / 2^s), s 1..32: the
 *                                    floor plus one when the product is negative and its low s bits not 0
 *                                    (mul.l's low word, the one cf_esmulsh reads anyway)
 *     cf_esmac64(a, b, &h, &l)       = cf_smac64
 *     cf_esdot2(a, b, c, d, k, s)    (int32_t)(((int64_t)a * b + (int64_t)c * d + k) >> s)
 *     (cf_esdot3 and cf_esdot_*: below)
 *     cf_esdot3(a, b, c, d, e, f, k, s)   the same with + (int64_t)e * f; s 1..31, 0 <= k <= 2^30 (a rounding
 *                                    constant). One accumulator, one read: the EMAC sums floor(p / 2^23) of each
 *                                    product, the low words (mul.l) give the dropped bits back, exact
 *   a sum of any number (<= 127) of products, the same way, on ACC1 (to mix with the forms above, on ACC0):
 *     cf_esdot_t d; cf_esdot_begin(&d);  cf_esdot_mac(&d, a, b) ...;  y = cf_esdot_end(&d, k, s);
 *     cf_emac_restore(m);
 *   The EMAC in integer mode (MACSR 0: the products' low words, as C's int32 arithmetic wraps), for 32-bit
 *   filters (an SVF: two sums of two products a sample). Inside cf_emac_int() .. cf_emac_restore(m):
 *     cf_imac2x2(a, b, c, d, e, f, g, h, &y0, &y1)   y0 = a b + c d, y1 = e f + g h (int32, wrapping), ACC0 / ACC1:
 *                                    four MAC (1 cycle each) and two reads, for four muls.l (~5 each)
 *     cf_imac2s(a, x, b, y, c, &y0, &y1)   y0 = a x + b y, y1 = b x + c y: the same with the operands an SVF
 *                                    shares (Simper's: a1 ic1 + a2 v3, a2 ic1 + a3 v3), in fewer registers
 *     cf_imul2(a, b, c, d, &y0, &y1)        y0 = a b, y1 = c d (int32, wrapping): two independent products (two
 *                                    channels' feedback), ACC0 / ACC1: the second issued before the first read waits
 *     cf_imulx2(x, g0, g1, &y0, &y1)        y_k = x g_k (int32, wrapping): one signal by several gains (a
 *     cf_imulx3(x, g0, g1, g2, &y0, &y1, &y2)   pan, the sends), each on its own accumulator: the MACs issue
 *                                    back to back, the reads wait once
 *   The fractional forms use ACC0 (cf_esdot_* ACC1). The kernel saves the EMAC state at each task switch
 *   (port/portasm.S) and no interrupt uses it, so a task may use them freely,
 *   but not across a call to an EMAC loop of its own that leaves a different
 *   MACSR (the loops in this repo restore it). Results out of 32 bits wrap.
 *
 *   Small helpers: cf_abs, cf_min, cf_max, cf_clamp, cf_sat16; (k2.1) cf_sat16r8, cf_pack16, cf_pack_dac (the
 *   DAC's word from a 24-bit pair).
 *
 * Checks (PORTING.md, the EMAC rule):
 *   qemu   kernel/tools/cfint/check.sh: every intrinsic against its C model
 *          (the EMAC ones on tools/emacsim, the manual's EMAC).
 *   unit   cf_check(runs) at boot: the EMAC forms against the C models on the
 *          chip; log the count, and build with -DCF_NO_EMAC if it is not 0
 *          (then cf_q31 / cf_q31x2 / cf_q15 are the C models).
 *
 * Build: C files that include this need -Wa,-I<kernel>/dsplib (emac.inc). Under
 * qemu, -Wa,--defsym,EMAC_SIM=1 and tools/emacsim/emac_sim.c run the EMAC model.
 */
#ifndef CFINT_H
#define CFINT_H

#include <stdint.h>

#define CF_INLINE static inline __attribute__((always_inline, unused))

#if defined(__mcoldfire__) && !defined(CF_NO_EMAC)
#define CF_EMAC 1
/* emac.inc's macros, once per assembly file (the first asm that runs this defines them) */
#define CF_EMAC_INC ".ifndef cf_emac_inc\n.set cf_emac_inc, 1\n.include \"emac.inc\"\n.endif\n"
#else
#define CF_EMAC 0
#endif

/* ---- 64-bit products from 16-bit pieces ---- */
CF_INLINE void cf_umul64(uint32_t a, uint32_t b, uint32_t *hi, uint32_t *lo)
{
    uint32_t al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    uint32_t ll = al * bl, lh = al * bh, hl = ah * bl;
    uint32_t mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    *lo = (ll & 0xFFFFu) | (mid << 16);
    *hi = ah * bh + (lh >> 16) + (hl >> 16) + (mid >> 16);
}
CF_INLINE void cf_smul64(int32_t a, int32_t b, int32_t *hi, uint32_t *lo)
{
    uint32_t h;
    cf_umul64((uint32_t)a, (uint32_t)b, &h, lo);
    h -= (a < 0 ? (uint32_t)b : 0u) + (b < 0 ? (uint32_t)a : 0u);
    *hi = (int32_t)h;
}
CF_INLINE uint32_t cf_shr64_(uint32_t hi, uint32_t lo, unsigned s, int sgn)
{
    if (s == 0)
        return lo;
    if (s >= 32)
        return sgn ? (uint32_t)((int32_t)hi >> (s - 32u)) : hi >> (s - 32u);
    return (hi << (32u - s)) | (lo >> s);
}
CF_INLINE uint32_t cf_umulh(uint32_t a, uint32_t b)
{
    uint32_t hi, lo;
    cf_umul64(a, b, &hi, &lo);
    return hi;
}
CF_INLINE int32_t cf_smulh(int32_t a, int32_t b)
{
    int32_t hi;
    uint32_t lo;
    cf_smul64(a, b, &hi, &lo);
    return hi;
}
CF_INLINE uint32_t cf_umulsh(uint32_t a, uint32_t b, unsigned s)
{
    uint32_t hi, lo;
    cf_umul64(a, b, &hi, &lo);
    return cf_shr64_(hi, lo, s, 0);
}
CF_INLINE int32_t cf_smulsh(int32_t a, int32_t b, unsigned s)
{
    int32_t hi;
    uint32_t lo;
    cf_smul64(a, b, &hi, &lo);
    return (int32_t)cf_shr64_((uint32_t)hi, lo, s, 1);
}
CF_INLINE int32_t cf_usmulsh(uint32_t a, int32_t b, unsigned s)
{
    uint32_t hi, lo;
    cf_umul64(a, (uint32_t)b, &hi, &lo);
    hi -= b < 0 ? a : 0u;
    return (int32_t)cf_shr64_(hi, lo, s, 1);
}
/* floor (a b / 2^s) -> towards zero, s 1..32: + 1 when a b < 0 and its low s bits are not all 0 */
CF_INLINE int32_t cf_tz_(int32_t r, int32_t a, int32_t b, unsigned s)
{
    uint32_t lo = (uint32_t)a * (uint32_t)b;
    return r + (int32_t)((a ^ b) < 0 && (s >= 32u ? lo : lo << (32u - s)) != 0u);
}
CF_INLINE int32_t cf_smulshz(int32_t a, int32_t b, unsigned s) { return cf_tz_(cf_smulsh(a, b, s), a, b, s); }
CF_INLINE int cf_sge(int32_t a, int32_t b, int32_t c, int32_t d)
{
    int32_t h1, h2;
    uint32_t l1, l2;
    cf_smul64(a, b, &h1, &l1);
    cf_smul64(c, d, &h2, &l2);
    return h1 > h2 || (h1 == h2 && l1 >= l2);
}

/* floor(x g / 2^15) for |g| <= 2^15: x split at bit 15, no overflow for any x */
CF_INLINE int32_t cf_mulq15(int32_t x, int32_t g)
{
    return (x >> 15) * g + (((x & 0x7FFF) * g) >> 15);
}

/* ---- 64-bit sums of products ---- */
CF_INLINE void cf_add64(int32_t c, int32_t *h, uint32_t *l)
{
    uint32_t o = *l;
    *l = o + (uint32_t)c;
    *h += (c >> 31) + (*l < o);
}
CF_INLINE void cf_smac64(int32_t a, int32_t b, int32_t *h, uint32_t *l)
{
    int32_t ph;
    uint32_t pl;
    cf_smul64(a, b, &ph, &pl);
    *l += pl;
    *h += ph + (*l < pl);
}
CF_INLINE int32_t cf_sh64(int32_t h, uint32_t l, unsigned s) { return (int32_t)(((uint32_t)h << (32 - s)) | (l >> s)); }
CF_INLINE int32_t cf_dot_c(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, uint32_t k, unsigned s)
{
    int32_t h = 0;
    uint32_t l = k;
    cf_smac64(a, b, &h, &l);
    cf_smac64(c, d, &h, &l);
    cf_smac64(e, f, &h, &l);
    return cf_sh64(h, l, s);
}

/* ---- 64 / 32 division ---- */
CF_INLINE uint32_t cf_udiv64(uint32_t u1, uint32_t u0, uint32_t v, uint32_t *r)
{
    const uint32_t b = 65536u;
    uint32_t vn1, vn0, q1, q0, un32, un21, un10, un1, un0, rhat;
    unsigned s = 0;
    if (!(v >> 16))                               /* normalise: the divisor's top bit set (ISA_A has no ff1) */
        v <<= 16, s += 16;
    if (!(v >> 24))
        v <<= 8, s += 8;
    if (!(v >> 28))
        v <<= 4, s += 4;
    if (!(v >> 30))
        v <<= 2, s += 2;
    if (!(v >> 31))
        v <<= 1, s += 1;
    vn1 = v >> 16;
    vn0 = v & 0xFFFFu;
    un32 = s ? (u1 << s) | (u0 >> (32 - s)) : u1;
    un10 = u0 << s;
    un1 = un10 >> 16;
    un0 = un10 & 0xFFFFu;
    q1 = un32 / vn1;
    rhat = un32 - q1 * vn1;
    while (q1 >= b || q1 * vn0 > b * rhat + un1) {
        q1--;
        rhat += vn1;
        if (rhat >= b)
            break;
    }
    un21 = un32 * b + un1 - q1 * v;
    q0 = un21 / vn1;
    rhat = un21 - q0 * vn1;
    while (q0 >= b || q0 * vn0 > b * rhat + un0) {
        q0--;
        rhat += vn1;
        if (rhat >= b)
            break;
    }
    if (r)
        *r = (un21 * b + un0 - q0 * v) >> s;
    return q1 * b + q0;
}

/* ---- the EMAC, fractional ---- */
/* the C models (the host build, and the reference of the checks) */
CF_INLINE int32_t cf_q31_c(int32_t a, int32_t b) { return cf_smulsh(a, b, 31); }
/* (the EMAC adds each product as floor(p / 2^23), 40 bits; the read takes the sum's bits 39..8: the sum of two can
 * be 1 below floor((a b + c d) / 2^31), so the model follows the chip, not the exact sum) */
CF_INLINE int32_t cf_q31x2_c(int32_t a, int32_t b, int32_t c, int32_t d)
{
    int32_t h1, h2;
    uint32_t l1, l2, q1, q2, lo;
    cf_smul64(a, b, &h1, &l1);
    cf_smul64(c, d, &h2, &l2);
    q1 = ((uint32_t)h1 << 9) | (l1 >> 23), h1 >>= 23;
    q2 = ((uint32_t)h2 << 9) | (l2 >> 23), h2 >>= 23;
    lo = q1 + q2;
    h1 += h2 + (lo < q1);
    return (int32_t)(((uint32_t)h1 << 24) | (lo >> 8));
}
CF_INLINE int32_t cf_q15_c(int32_t x, int32_t g) { return cf_smulsh(x, g, 15); }
CF_INLINE int32_t cf_q30_c(int32_t a, int32_t b) { return cf_smulsh(a, b, 30); }
/* C models of cf_esdot2 / cf_esdot3 (cf_smac64 is defined below: these are macros of it) */
#define CF_DOT2_C(a, b, c, d, k, s) cf_dot_c((a), (b), (c), (d), 0, 0, (k), (s))
#define CF_DOT3_C(a, b, c, d, e, f, k, s) cf_dot_c((a), (b), (c), (d), (e), (f), (k), (s))

/* the 64-bit product from floor(a b / 2^31) (q) and its low word: hi = q >> 1; p >> s = q << (31 - s) | lo >> s
 * for s <= 31 (bit 31 of the product is in both), q >> (s - 31) above */
CF_INLINE int32_t cf_q31sh(int32_t q, uint32_t lo, unsigned s)
{
    return s <= 31 ? (int32_t)(((uint32_t)q << (31 - s) & -(uint32_t)(s > 0)) | (lo >> s)) : q >> (s - 31 > 31 ? 31 : s - 31);
}

#if CF_EMAC
CF_INLINE uint32_t cf_emac_frac(void)
{
    uint32_t m;
    __asm__ volatile(CF_EMAC_INC "EM_RDMACSR %0\n\tEM_MACSRI 0x20" : "=d"(m));
    return m;
}
CF_INLINE uint32_t cf_emac_int(void)
{
    uint32_t m;
    __asm__ volatile(CF_EMAC_INC "EM_RDMACSR %0\n\tEM_MACSRI 0" : "=d"(m));
    return m;
}
CF_INLINE void cf_imac2x2(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, int32_t g, int32_t h,
                          int32_t *y0, int32_t *y1)
{
    int32_t r0, r1;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %2, %3, 0\n\tEM_MAC %6, %7, 1\n\tEM_MAC %4, %5, 0\n\tEM_MAC %8, %9, 1\n\t"
                     "EM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %1"
                     : "=&d"(r0), "=&d"(r1) : "r"(a), "r"(b), "r"(c), "r"(d), "r"(e), "r"(f), "r"(g), "r"(h));
    *y0 = r0, *y1 = r1;
}
CF_INLINE void cf_imac2s(int32_t a, int32_t x, int32_t b, int32_t y, int32_t c, int32_t *y0, int32_t *y1)
{
    int32_t r0, r1;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %2, %3, 0\n\tEM_MAC %4, %3, 1\n\tEM_MAC %4, %5, 0\n\tEM_MAC %6, %5, 1\n\t"
                     "EM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %1"
                     : "=&d"(r0), "=&d"(r1) : "r"(a), "r"(x), "r"(b), "r"(y), "r"(c));
    *y0 = r0, *y1 = r1;
}
CF_INLINE void cf_imul2(int32_t a, int32_t b, int32_t c, int32_t d, int32_t *y0, int32_t *y1)
{
    int32_t r0, r1;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %2, %3, 0\n\tEM_MAC %4, %5, 1\n\tEM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %1"
                     : "=&d"(r0), "=&d"(r1) : "r"(a), "r"(b), "r"(c), "r"(d));
    *y0 = r0, *y1 = r1;
}
CF_INLINE void cf_imulx2(int32_t x, int32_t g0, int32_t g1, int32_t *y0, int32_t *y1)
{
    int32_t r0, r1;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %2, %3, 0\n\tEM_MAC %2, %4, 1\n\tEM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %1"
                     : "=&d"(r0), "=&d"(r1) : "r"(x), "r"(g0), "r"(g1));
    *y0 = r0, *y1 = r1;
}
CF_INLINE void cf_imulx3(int32_t x, int32_t g0, int32_t g1, int32_t g2, int32_t *y0, int32_t *y1, int32_t *y2)
{
    int32_t r0, r1, r2;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %3, %4, 0\n\tEM_MAC %3, %5, 1\n\tEM_MAC %3, %6, 2\n\t"
                     "EM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %1\n\tEM_MOVCLR 2, %2"
                     : "=&d"(r0), "=&d"(r1), "=&d"(r2) : "r"(x), "r"(g0), "r"(g1), "r"(g2));
    *y0 = r0, *y1 = r1, *y2 = r2;
}
CF_INLINE void cf_emac_restore(uint32_t m)
{
    __asm__ volatile(CF_EMAC_INC "EM_MACSR %0" : : "d"(m));
}
/* the four accumulators to 0. Every form above takes its accumulator as 0 (each read is a MOVCLR); at reset they
 * hold anything: a core that starts on its own (the effects DSP's runtime) clears them before the first product */
CF_INLINE void cf_emac_clear(void)
{
    int32_t t;
    __asm__ volatile(CF_EMAC_INC "EM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %0\n\tEM_MOVCLR 2, %0\n\tEM_MOVCLR 3, %0" : "=d"(t));
    (void)t;
}
CF_INLINE int32_t cf_q31(int32_t a, int32_t b)
{
    int32_t y;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %1, %2, 0\n\tEM_MOVCLR 0, %0" : "=d"(y) : "d"(a), "d"(b));
    return y;
}
CF_INLINE void cf_q31p(int32_t a, int32_t b, int32_t c, int32_t d, int32_t *y0, int32_t *y1)
{
    int32_t r0, r1;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %2, %3, 0\n\tEM_MAC %4, %5, 2\n\tEM_MOVCLR 0, %0\n\tEM_MOVCLR 2, %1"
                     : "=&d"(r0), "=&d"(r1) : "r"(a), "r"(b), "r"(c), "r"(d));
    *y0 = r0, *y1 = r1;
}
CF_INLINE int32_t cf_q31x2(int32_t a, int32_t b, int32_t c, int32_t d)
{
    int32_t y;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %1, %2, 0\n\tEM_MAC %3, %4, 0\n\tEM_MOVCLR 0, %0"
                     : "=d"(y) : "d"(a), "d"(b), "d"(c), "d"(d));
    return y;
}
CF_INLINE int32_t cf_q15(int32_t x, int32_t g) { return cf_q31(x, g << 16); }
CF_INLINE int32_t cf_q30(int32_t a, int32_t b)
{
    return (int32_t)(((uint32_t)cf_q31(a, b) << 1) | (((uint32_t)a * (uint32_t)b) >> 30 & 1u));
}
CF_INLINE int32_t cf_q30sf(int32_t a, int32_t b)   /* the scale factor's form: a probe, wrong on the chip */
{
    int32_t y;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %1, %2, 0, sl\n\tEM_MOVCLR 0, %0" : "=d"(y) : "d"(a), "d"(b));
    return y;
}
CF_INLINE void cf_esmul64(int32_t a, int32_t b, int32_t *hi, uint32_t *lo)
{
    *lo = (uint32_t)a * (uint32_t)b;
    *hi = cf_q31(a, b) >> 1;
}
/* sum of floor(p_i / 2^23) (the EMAC's accumulator; g: its bits 39..8) and the low words l_i: the sum S of the
 * products is g 2^31 + T, T = ((L - R) & 0x7F800000) + R (L: the sum of the l_i, R: of their bits 22..0, the
 * parts the EMAC drops), so (S + k) >> s = g << (31 - s) + (T + k) >> s */
CF_INLINE int32_t cf_dotfix(int32_t g, uint32_t l1, uint32_t l2, uint32_t l3, uint32_t k, unsigned s)
{
    uint32_t L = l1 + l2 + l3, R = (l1 & 0x7FFFFFu) + (l2 & 0x7FFFFFu) + (l3 & 0x7FFFFFu);
    uint32_t T = ((L - R) & 0x7F800000u) + R;
    return (int32_t)(((uint32_t)g << (31 - s)) + ((T + k) >> s));
}
typedef struct { uint32_t L, R; } cf_esdot_t;   /* the low words' sum and their bits 22..0's */
CF_INLINE void cf_esdot_begin(cf_esdot_t *d)
{
    d->L = d->R = 0;
    __asm__ volatile(CF_EMAC_INC "EM_TOACCI 0, 1");
}
CF_INLINE void cf_esdot_mac(cf_esdot_t *d, int32_t a, int32_t b)
{
    uint32_t l = (uint32_t)a * (uint32_t)b;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %0, %1, 1" : : "d"(a), "d"(b));
    d->L += l;
    d->R += l & 0x7FFFFFu;
}
CF_INLINE int32_t cf_esdot_end(const cf_esdot_t *d, uint32_t k, unsigned s)
{
    int32_t g;
    uint32_t T = ((d->L - d->R) & 0x7F800000u) + d->R;
    __asm__ volatile(CF_EMAC_INC "EM_MOVCLR 1, %0" : "=d"(g));
    return (int32_t)(((uint32_t)g << (31 - s)) + ((T + k) >> s));
}
CF_INLINE int32_t cf_esdot2(int32_t a, int32_t b, int32_t c, int32_t d, uint32_t k, unsigned s)
{
    int32_t g;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %1, %2, 0\n\tEM_MAC %3, %4, 0\n\tEM_MOVCLR 0, %0"
                     : "=d"(g) : "d"(a), "d"(b), "d"(c), "d"(d));
    return cf_dotfix(g, (uint32_t)a * (uint32_t)b, (uint32_t)c * (uint32_t)d, 0, k, s);
}
CF_INLINE int32_t cf_esdot3(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, uint32_t k, unsigned s)
{
    int32_t g;
    __asm__ volatile(CF_EMAC_INC "EM_MAC %1, %2, 0\n\tEM_MAC %3, %4, 0\n\tEM_MAC %5, %6, 0\n\tEM_MOVCLR 0, %0"
                     : "=d"(g) : "d"(a), "d"(b), "d"(c), "d"(d), "d"(e), "d"(f));
    return cf_dotfix(g, (uint32_t)a * (uint32_t)b, (uint32_t)c * (uint32_t)d, (uint32_t)e * (uint32_t)f, k, s);
}
CF_INLINE int32_t cf_esmulsh(int32_t a, int32_t b, unsigned s)
{
    if (s > 31)
        return cf_q31(a, b) >> (s - 31 > 31 ? 31 : s - 31);
    if (s == 31)
        return cf_q31(a, b);
    return cf_q31sh(cf_q31(a, b), (uint32_t)a * (uint32_t)b, s);
}
#else
CF_INLINE uint32_t cf_emac_frac(void) { return 0; }
CF_INLINE void cf_emac_restore(uint32_t m) { (void)m; }
CF_INLINE void cf_emac_clear(void) {}
CF_INLINE uint32_t cf_emac_int(void) { return 0; }
CF_INLINE void cf_imac2x2(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, int32_t g, int32_t h,
                          int32_t *y0, int32_t *y1)
{
    *y0 = (int32_t)((uint32_t)a * (uint32_t)b + (uint32_t)c * (uint32_t)d);
    *y1 = (int32_t)((uint32_t)e * (uint32_t)f + (uint32_t)g * (uint32_t)h);
}
CF_INLINE void cf_imac2s(int32_t a, int32_t x, int32_t b, int32_t y, int32_t c, int32_t *y0, int32_t *y1)
{
    cf_imac2x2(a, x, b, y, b, x, c, y, y0, y1);
}
CF_INLINE void cf_imul2(int32_t a, int32_t b, int32_t c, int32_t d, int32_t *y0, int32_t *y1)
{
    *y0 = (int32_t)((uint32_t)a * (uint32_t)b), *y1 = (int32_t)((uint32_t)c * (uint32_t)d);
}
CF_INLINE void cf_imulx2(int32_t x, int32_t g0, int32_t g1, int32_t *y0, int32_t *y1)
{
    *y0 = (int32_t)((uint32_t)x * (uint32_t)g0), *y1 = (int32_t)((uint32_t)x * (uint32_t)g1);
}
CF_INLINE void cf_imulx3(int32_t x, int32_t g0, int32_t g1, int32_t g2, int32_t *y0, int32_t *y1, int32_t *y2)
{
    cf_imulx2(x, g0, g1, y0, y1);
    *y2 = (int32_t)((uint32_t)x * (uint32_t)g2);
}
CF_INLINE int32_t cf_q31(int32_t a, int32_t b) { return cf_q31_c(a, b); }
CF_INLINE int32_t cf_q31x2(int32_t a, int32_t b, int32_t c, int32_t d) { return cf_q31x2_c(a, b, c, d); }
CF_INLINE void cf_q31p(int32_t a, int32_t b, int32_t c, int32_t d, int32_t *y0, int32_t *y1)
{
    *y0 = cf_q31_c(a, b), *y1 = cf_q31_c(c, d);
}
CF_INLINE int32_t cf_q15(int32_t x, int32_t g) { return cf_q15_c(x, g); }
CF_INLINE int32_t cf_q30(int32_t a, int32_t b) { return cf_q30_c(a, b); }
CF_INLINE int32_t cf_q30sf(int32_t a, int32_t b) { return cf_q30_c(a, b); }
CF_INLINE void cf_esmul64(int32_t a, int32_t b, int32_t *hi, uint32_t *lo) { cf_smul64(a, b, hi, lo); }
CF_INLINE int32_t cf_esmulsh(int32_t a, int32_t b, unsigned s) { return cf_smulsh(a, b, s); }
#define cf_esdot2 CF_DOT2_C
#define cf_esdot3 CF_DOT3_C
typedef struct { int32_t h; uint32_t l; } cf_esdot_t;
CF_INLINE void cf_esdot_begin(cf_esdot_t *d) { d->h = 0, d->l = 0; }
CF_INLINE void cf_esdot_mac(cf_esdot_t *d, int32_t a, int32_t b) { cf_smac64(a, b, &d->h, &d->l); }
CF_INLINE int32_t cf_esdot_end(const cf_esdot_t *d, uint32_t k, unsigned s)
{
    int32_t h = d->h;
    uint32_t l = d->l;
    cf_add64((int32_t)k, &h, &l);
    return cf_sh64(h, l, s);
}
#endif
CF_INLINE int32_t cf_esmulh(int32_t a, int32_t b) { return cf_esmulsh(a, b, 32); }
CF_INLINE int32_t cf_esmulshz(int32_t a, int32_t b, unsigned s) { return cf_tz_(cf_esmulsh(a, b, s), a, b, s); }

CF_INLINE void cf_esmac64(int32_t a, int32_t b, int32_t *h, uint32_t *l)
{
    int32_t ph;
    uint32_t pl;
    cf_esmul64(a, b, &ph, &pl);
    *l += pl;
    *h += ph + (*l < pl);
}

/* ---- small helpers ---- */
CF_INLINE int32_t cf_abs(int32_t x) { return x < 0 ? -x : x; }
CF_INLINE int32_t cf_min(int32_t a, int32_t b) { return a < b ? a : b; }
CF_INLINE int32_t cf_max(int32_t a, int32_t b) { return a > b ? a : b; }
CF_INLINE int32_t cf_clamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }
CF_INLINE int32_t cf_sat16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

/* (k2.1) the DAC's word from a 24-bit mix pair (audio.c pack, halfband.h hb_pack): each channel rounded to 16 bits
 * and saturated with one compare (the value against its own low word: no 32-bit immediates), the two joined by
 * swap + move.w.  The same bits as cf_sat16((x + 0x80) >> 8) and (l << 16) | (r & 0xffff) (tools/cfint/check.sh) */
CF_INLINE int32_t cf_sat16r8(int32_t x)
{
    x = (x + 0x80) >> 8;
    if ((int32_t)(int16_t)x != x)
        x = 0x7fff ^ (x >> 31);
    return x;
}
CF_INLINE uint32_t cf_pack16(int32_t hi, int32_t lo)
{
#ifdef __mcoldfire__
    uint32_t w = (uint32_t)hi;
    __asm__("swap %0\n\tmove.w %1,%0" : "+&d"(w) : "d"(lo));   /* (&: with hi == lo gcc gave both one register, swapped
                                                                  * before lo was read: LOOPER's engine_check, 2026-12-23) */
    return w;
#else
    return ((uint32_t)hi << 16) | ((uint32_t)lo & 0xffffu);
#endif
}
CF_INLINE uint32_t cf_pack_dac(int32_t l, int32_t r) { return cf_pack16(cf_sat16r8(l), cf_sat16r8(r)); }

/* the 64-bit EMAC forms against the C ones: the product, s, 16, 28, 30, 31, 32 and 40 */
/* the groups of the boot check (cf_check_g's g[]): which forms disagree with their models */
enum { CF_G_Q31, CF_G_Q30, CF_G_E64, CF_G_DOT, CF_G_DOTN, CF_G_INT, CF_G_N };
#define CF_G_NAMES "q31", "q30", "e64", "dot", "dotn", "int"

/* the 64-bit EMAC forms against the C ones: the product, s, 16, 28, 30, 31, 32 and 40; the dots */
CF_INLINE void cf_echeck(int32_t a, int32_t b, uint32_t s, uint32_t *g)
{
    int32_t h1, h2;
    uint32_t l1, l2;
    s &= 63u;
    cf_esmul64(a, b, &h1, &l1);
    cf_smul64(a, b, &h2, &l2);
    g[CF_G_E64] += h1 != h2 || l1 != l2;
    g[CF_G_E64] += cf_esmulsh(a, b, s) != cf_smulsh(a, b, s);
    g[CF_G_E64] += cf_esmulsh(a, b, 16) != cf_smulsh(a, b, 16);
    g[CF_G_E64] += cf_esmulsh(a, b, 28) != cf_smulsh(a, b, 28);
    g[CF_G_E64] += cf_esmulsh(a, b, 30) != cf_smulsh(a, b, 30);
    g[CF_G_E64] += cf_esmulsh(a, b, 31) != cf_smulsh(a, b, 31);
    g[CF_G_E64] += cf_esmulh(a, b) != cf_smulh(a, b);
    g[CF_G_E64] += cf_esmulsh(a, b, 40) != cf_smulsh(a, b, 40);
    g[CF_G_E64] += cf_esmulshz(a, b, 16) != cf_smulshz(a, b, 16);
    g[CF_G_E64] += cf_esmulshz(a, b, 1u + s % 32u) != cf_smulshz(a, b, 1u + s % 32u);
    h1 = h2 = (int32_t)s - 31, l1 = l2 = (uint32_t)a ^ (uint32_t)b;
    cf_esmac64(a, b, &h1, &l1), cf_esmac64(b, (int32_t)(l2 >> 1), &h1, &l1);   /* (>> 1: not -2^31 twice) */
    cf_smac64(a, b, &h2, &l2), cf_smac64(b, (int32_t)(((uint32_t)a ^ (uint32_t)b) >> 1), &h2, &l2);
    g[CF_G_E64] += h1 != h2 || l1 != l2;
    {                                             /* the dots: s 1..31, k = 2^(s-1) or 0 */
        unsigned sh = 1u + s % 31u;
        uint32_t k = (s & 32u) ? 1u << (sh - 1u) : 0u;
        int32_t c = (int32_t)(l2 * 2654435761u) >> (s & 15u), d = (int32_t)(l2 ^ 0x5A5A5A5Au) >> 1;
        g[CF_G_DOT] += cf_esdot3(a, b, c, d, b, a >> 1, k, sh) != cf_dot_c(a, b, c, d, b, a >> 1, k, sh);
        g[CF_G_DOT] += cf_esdot2(a, b, d, c, k, sh) != cf_dot_c(a, b, d, c, 0, 0, k, sh);
        {                                         /* 12 terms (cf_esdot_*), with a cf_q31 on ACC0 between */
            cf_esdot_t de;
            int32_t h = 0, x = a, y = b, j;
            uint32_t l = k;
            cf_esdot_begin(&de);
            for (j = 0; j < 12; j++) {
                cf_esdot_mac(&de, x, y);
                cf_smac64(x, y, &h, &l);
                x = cf_q31(x, 0x7FFFFFFF) ^ (int32_t)(l2 << j);
                y = (y >> 1) ^ (int32_t)(l2 * (uint32_t)j);
            }
            g[CF_G_DOTN] += cf_esdot_end(&de, k, sh) != cf_sh64(h, l, sh);
        }
    }
}

/* ---- the boot check: the EMAC forms against their C models on this chip; returns the mismatches (0: use
 * them), g[CF_G_N] by group (CF_G_NAMES). runs: random cases of each (300 is plenty, a few ms). Edge values
 * first: 0, +-1, +-2^31, +-2^15 ---- */
CF_INLINE uint32_t cf_check_g(uint32_t runs, uint32_t *g)
{
    static const int32_t E[] = {0, 1, -1, 2, 32767, -32767, 32768, -32768, 0x40000000, -0x40000000,
                                0x7FFFFFFF, (int32_t)0x80000000u, 0x12345678, -0x12345678};
    uint32_t s = 0x9E3779B9u, bad = 0, i, j, m;
    for (i = 0; i < CF_G_N; i++)
        g[i] = 0;
    m = cf_emac_frac();
    for (i = 0; i < sizeof E / sizeof E[0]; i++)
        for (j = 0; j < sizeof E / sizeof E[0]; j++) {
            g[CF_G_Q31] += cf_q31(E[i], E[j]) != cf_q31_c(E[i], E[j]);
            g[CF_G_Q31] += cf_q31x2(E[i], E[j], E[j], E[i] >> 1) != cf_q31x2_c(E[i], E[j], E[j], E[i] >> 1);
            if (E[j] > -32768 && E[j] < 32768)
                g[CF_G_Q31] += cf_q15(E[i], E[j]) != cf_q15_c(E[i], E[j]);
            g[CF_G_Q30] += cf_q30(E[i] >> 2, E[j]) != cf_q30_c(E[i] >> 2, E[j]);   /* (|a b| < 2^61) */
            if (E[i] != (int32_t)0x80000000u || E[j] != (int32_t)0x80000000u)
                cf_echeck(E[i], E[j], i + j, g);
        }
    for (i = 0; i < runs; i++) {
        int32_t a, b, c, d;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, a = (int32_t)s;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, b = (int32_t)s;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, c = (int32_t)s;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, d = (int32_t)s;
        if (i & 1)
            a >>= s & 31u, d >>= (s >> 5) & 31u;
        g[CF_G_Q31] += cf_q31(a, b) != cf_q31_c(a, b);
        g[CF_G_Q31] += cf_q31x2(a, b, c, d) != cf_q31x2_c(a, b, c, d);
        {
            int32_t y0, y1;
            cf_q31p(a, b, c, d, &y0, &y1);
            g[CF_G_Q31] += y0 != cf_q31_c(a, b) || y1 != cf_q31_c(c, d);
        }
        g[CF_G_Q31] += cf_q15(a, (int16_t)c == -32768 ? 0 : (int16_t)c) != cf_q15_c(a, (int16_t)c == -32768 ? 0 : (int16_t)c);
        g[CF_G_Q30] += cf_q30(c >> 2, d) != cf_q30_c(c >> 2, d);
        cf_echeck(a, b, s >> 26, g);
    }
    cf_emac_int();                                /* integer mode: cf_imac2x2 / cf_imac2s against the wrapped C */
    for (i = 0; i < runs; i++) {
        int32_t a, b, c, d, y0, y1;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, a = (int32_t)s;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, b = (int32_t)s >> (s & 31u);
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, c = (int32_t)s;
        s ^= s << 13, s ^= s >> 17, s ^= s << 5, d = (int32_t)s >> (s & 15u);
        cf_imac2x2(a, b, c, d, d, a, b, c, &y0, &y1);
        g[CF_G_INT] += y0 != (int32_t)((uint32_t)a * (uint32_t)b + (uint32_t)c * (uint32_t)d);
        g[CF_G_INT] += y1 != (int32_t)((uint32_t)d * (uint32_t)a + (uint32_t)b * (uint32_t)c);
        cf_imac2s(a, b, c, d, b ^ c, &y0, &y1);
        g[CF_G_INT] += y0 != (int32_t)((uint32_t)a * (uint32_t)b + (uint32_t)c * (uint32_t)d);
        g[CF_G_INT] += y1 != (int32_t)((uint32_t)c * (uint32_t)b + (uint32_t)(b ^ c) * (uint32_t)d);
        {
            int32_t y2;
            cf_imulx3(a, b, c, d, &y0, &y1, &y2);
            g[CF_G_INT] += y0 != (int32_t)((uint32_t)a * (uint32_t)b) || y1 != (int32_t)((uint32_t)a * (uint32_t)c) ||
                           y2 != (int32_t)((uint32_t)a * (uint32_t)d);
            cf_imulx2(d, a, c, &y0, &y1);
            g[CF_G_INT] += y0 != (int32_t)((uint32_t)d * (uint32_t)a) || y1 != (int32_t)((uint32_t)d * (uint32_t)c);
            cf_imul2(b, c, a, d, &y0, &y1);
            g[CF_G_INT] += y0 != (int32_t)((uint32_t)b * (uint32_t)c) || y1 != (int32_t)((uint32_t)a * (uint32_t)d);
        }
    }
    cf_emac_restore(m);
    for (i = 0; i < CF_G_N; i++)
        bad += g[i];
    return bad;
}
CF_INLINE uint32_t cf_check(uint32_t runs)
{
    uint32_t g[CF_G_N];
    return cf_check_g(runs, g);
}

/* n16 lines of 16 bytes, dst and src 16-aligned (the C model: memcpy) */
CF_INLINE void cf_lines(void *dst, const void *src, uint32_t n16)
{
#if defined(__mcoldfire__)
    if (n16)
        __asm volatile ("1:\n\t"
                        "movem.l (%1),%%d0-%%d3\n\t"
                        "movem.l %%d0-%%d3,(%0)\n\t"
                        "lea 16(%1),%1\n\t"
                        "lea 16(%0),%0\n\t"
                        "subq.l #1,%2\n\t"
                        "bne.s 1b"
                        : "+a"(dst), "+a"(src), "+d"(n16) : : "d0", "d1", "d2", "d3", "cc", "memory");
#else
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t k;
    for (k = 0; k < 16u * n16; k++)
        d[k] = s[k];
#endif
}

#endif
