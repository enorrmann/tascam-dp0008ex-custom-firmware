/* SPDX-License-Identifier: MIT
 * A model of the MCF5249 EMAC (ColdFire Family Programmer's Reference
 * Manual Rev. 3, ch. 1.4 and 6: MACSR, Figures 1-10 / 1-11, MAC, MSAC,
 * MOVE to ACC, MOVCLR), called by dsplib/emac.inc's macros when the
 * assembly is built with --defsym EMAC_SIM=1 for qemu-m68k (qemu's own
 * EMAC is wrong: qemu_probe.sh).  README.md says how to use it.
 *
 * Modelled: signed integer (MACSR 0x00) and signed fractional (0x20)
 * modes, truncation, no saturation; MAC / MSAC .l and .w, with scale
 * factor none, << 1 or >> 1 (kernel 1.56), MAC with load; MOVE to / from
 * ACC, MOVCLR; MACSR.
 * Anything else (unsigned, rounding, saturation: S/U, R/T, OMC) counts in
 * emac_sim_unsupported and the result is not to be trusted.
 *
 * The accumulator is 48 bits (ACC[47:0] = extension word + ACCx):
 *   fractional: value * 256 (ACC[39:8] is the register image), MAC adds
 *     the product << 1, upper 40 bits: floor(a * b / 2^23)
 *   integer:    ACC[31:0] is the register image, MAC adds the product's
 *     lower 40 bits, sign-extended
 * No 64-bit C types: the m68k libgcc is 68020 code (its __muldi3 uses
 * mulu.l 64), so 64-bit values are {lo, hi} pairs.
 */
#include <stdint.h>

typedef struct { uint32_t lo; int32_t hi; } em64;

static em64 acc[4];
static uint32_t macsr;
uint32_t emac_sim_unsupported;

static em64 em_smul(int32_t a, int32_t b)          /* exact signed 32 x 32 */
{
    uint32_t ua = a < 0 ? 0u - (uint32_t)a : (uint32_t)a, ub = b < 0 ? 0u - (uint32_t)b : (uint32_t)b;
    uint32_t a0 = ua & 0xffff, a1 = ua >> 16, b0 = ub & 0xffff, b1 = ub >> 16;
    uint32_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint32_t mid = (p00 >> 16) + (p01 & 0xffff) + (p10 & 0xffff);
    em64 r;
    r.lo = (p00 & 0xffff) | (mid << 16);
    r.hi = (int32_t)(p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16));
    if ((a < 0) != (b < 0)) {
        r.lo = ~r.lo + 1;
        r.hi = (int32_t)(~(uint32_t)r.hi + (r.lo == 0));
    }
    return r;
}

static em64 em_sar(em64 v, int n)                  /* arithmetic >> n, 0 < n < 32 */
{
    em64 r;
    r.lo = (v.lo >> n) | ((uint32_t)v.hi << (32 - n));
    r.hi = v.hi >> n;
    return r;
}

static em64 em_sext(em64 v, int bits)              /* keep the low bits (33..63), sign-extend */
{
    int s = 64 - bits;
    v.hi = (int32_t)((uint32_t)v.hi << s) >> s;
    return v;
}

static em64 em_add(em64 a, em64 b)
{
    em64 r;
    r.lo = a.lo + b.lo;
    r.hi = (int32_t)((uint32_t)a.hi + (uint32_t)b.hi + (r.lo < a.lo));
    return r;
}

static em64 em_neg(em64 a)
{
    em64 r;
    r.lo = ~a.lo + 1;
    r.hi = (int32_t)(~(uint32_t)a.hi + (r.lo == 0));
    return r;
}

static int frac(void) { return (macsr >> 5) & 1; }

static void check_mode(void)
{
    if (macsr & 0xd0)                             /* OMC, S/U, R/T */
        emac_sim_unsupported++;
}

static em64 em_shl1(em64 v)
{
    v.hi = (int32_t)((uint32_t)v.hi << 1 | v.lo >> 31);
    v.lo <<= 1;
    return v;
}

/* the product as it enters the accumulator (the extended product); sf: the scale factor, 0 none, 1 << 1,
 * 2 >> 1 (CFPRM 1.5.1.2: the product shifted before the add; truncated) */
static em64 em_prod(int32_t y, int32_t x, int word, int sf)
{
    em64 p;
    if (word) {                                   /* 16-bit operands */
        if (frac())                               /* Q15 x Q15: at bits 31..16 each */
            p = em_smul(y, x), p.hi = (int32_t)((uint32_t)p.hi << 9 | p.lo >> 23), p.lo <<= 9;
        else
            p = em_smul(y, x);
        if (sf)                                   /* (not measured on the chip) */
            emac_sim_unsupported++;
        if (sf == 1) p = em_shl1(p);
        if (sf == 2) p = em_sar(p, 1);
        return em_sext(p, 48);
    }
    p = em_smul(y, x);
    if (sf == 2 || (sf && !frac()))               /* not measured on the chip yet: the manual's reading, flagged */
        emac_sim_unsupported++;
    if (frac())                                   /* << 1, upper 40 bits: floor(/2^23).  sf <<: the MCF5249 does not
                                                   * shift (CPU.LOG probe "sf 02000000 20000000 ffffffff 0010d439"
                                                   * for 2^28 2^28, 2^30 2^30, -3 2^28, 0x1234567 0x7654321: floor(/2^31),
                                                   * the manual's floor(/2^30) is twice that); >>: /2^24 */
        return em_sar(p, sf == 2 ? 24 : 23);
    if (sf == 1) p = em_shl1(p);
    if (sf == 2) p = em_sar(p, 1);
    return em_sext(p, 40);                        /* the lower 40 bits */
}

static int32_t half(uint32_t r, int upper) { return (int32_t)(int16_t)(upper ? r >> 16 : r); }

void emac_sim_op(uint32_t d, int32_t extra, uint32_t *rg)
{
    uint32_t op = d & 15, n = (d >> 4) & 3, ry = (d >> 8) & 15, rx = (d >> 12) & 15, rw = (d >> 16) & 15;
    uint32_t md = (d >> 20) & 15, an = (d >> 24) & 15;
    em64 v;
    switch (op) {
    case 1: case 2: case 10: {                    /* MAC, MSAC, MAC.W */
        int32_t y = (int32_t)rg[ry], x = (int32_t)rg[rx];
        check_mode();
        if (op == 10) {
            y = half(rg[ry], (d >> 28) & 1);
            x = half(rg[rx], (d >> 29) & 1);
        }
        v = em_prod(y, x, op == 10, (int)(d >> 30));
        if (op == 2) v = em_neg(v);
        acc[n] = em_sext(em_add(acc[n], v), 48);
        if (md) {                                 /* with load: after the operands are read */
            uint32_t a = rg[an];
            if (md == 3) a -= 4, rg[an] = a;
            if (md == 4) a += (uint32_t)extra;
            rg[rw] = *(const uint32_t *)a;
            if (md == 2) rg[an] = a + 4;
        }
        break;
    }
    case 3: case 4: {                             /* MOVE.L Ry / #imm, ACCx */
        int32_t y = op == 3 ? (int32_t)rg[ry] : extra;
        check_mode();
        v.lo = (uint32_t)y;
        v.hi = y < 0 ? -1 : 0;
        if (frac()) {                             /* ACC[39:8] = Ry, ACC[7:0] = 0 */
            v.hi = (int32_t)((uint32_t)v.hi << 8 | v.lo >> 24);
            v.lo <<= 8;
        }
        acc[n] = em_sext(v, 48);
        break;
    }
    case 5: case 6:                               /* MOVCLR, MOVE.L ACCx, Rx */
        check_mode();
        v = acc[n];
        rg[rx] = frac() ? (v.lo >> 8) | ((uint32_t)v.hi << 24) : v.lo;
        if (op == 5) acc[n].lo = 0, acc[n].hi = 0;
        break;
    case 7: macsr = rg[ry] & 0xff; break;
    case 8: macsr = (uint32_t)extra & 0xff; break;
    case 9: rg[rx] = macsr & 0xf0; break;         /* flags (N Z V EV) not modelled: read 0 */
    default: emac_sim_unsupported++; break;
    }
}
