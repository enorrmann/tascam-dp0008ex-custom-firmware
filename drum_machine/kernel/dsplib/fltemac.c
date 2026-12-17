/* EMAC filter loops: C model and checks (see fltemac.h).  No 64-bit
 * types: the unit's toolchain has no libgcc for ColdFire, so the 48-bit
 * accumulator is modelled with two 32-bit words. */
#include <string.h>
#include "fltemac.h"

#if defined(__mcoldfire__) && !defined(CF_NO_EMAC)   /* (CF_NO_EMAC: the qemu benches' C-model runs) */
flt_ladder_fn flt_ladder = flt_ladder_emac;   /* the EMAC loops (fltemac_cf.S), checked on the chip: OPTIMIZATIONS.md §2c */
flt_mix_fn flt_mix = flt_mix_emac;
flt_svf_fn flt_svf = flt_svf_emac;
#else
flt_ladder_fn flt_ladder = flt_ladder_c;   /* PC: the model */
flt_mix_fn flt_mix = flt_mix_c;
flt_svf_fn flt_svf = flt_svf_c;
#endif

typedef struct { uint32_t lo; int32_t hi; } acc_t;   /* signed 64-bit, 1/256 units */
#define NEG_THIRD ((int32_t)-715827883)                 /* -1/3, Q31 */

/* exact signed 32 x 32 -> 64.  The acc_* helpers are inlined: the accumulator stays in registers (a call each was
 * ~640 cycles, its acc_t on the SDRAM stack; the boot check spent 0.4 s in them: OPTIMIZATIONS.md §2b) */
#define ACC_INL static inline __attribute__((always_inline))
ACC_INL void smul(int32_t a, int32_t b, acc_t *r)
{
    uint32_t ua = a < 0 ? 0u - (uint32_t)a : (uint32_t)a, ub = b < 0 ? 0u - (uint32_t)b : (uint32_t)b;
    uint32_t a0 = ua & 0xffff, a1 = ua >> 16, b0 = ub & 0xffff, b1 = ub >> 16;
    uint32_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint32_t mid = (p00 >> 16) + (p01 & 0xffff) + (p10 & 0xffff);
    uint32_t lo = (p00 & 0xffff) | (mid << 16), hi = p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
    if ((a < 0) != (b < 0)) {
        lo = ~lo + 1;
        hi = ~hi + (lo == 0);
    }
    r->lo = lo;
    r->hi = (int32_t)hi;
}

ACC_INL void acc_mac(acc_t *acc, int32_t a, int32_t b)   /* += floor(a b / 2^23) */
{
    acc_t p;
    uint32_t lo;
    int32_t hi;
    smul(a, b, &p);
    lo = (p.lo >> 23) | ((uint32_t)p.hi << 9);
    hi = p.hi >> 23;
    acc->lo += lo;
    acc->hi += hi + (acc->lo < lo);
}

ACC_INL void acc_load(acc_t *acc, int32_t v)
{
    acc->lo = (uint32_t)v << 8;
    acc->hi = v >> 24;
}

ACC_INL int32_t acc_clr(acc_t *acc)                      /* floor(ACC / 256), cleared */
{
    int32_t r = (int32_t)((acc->lo >> 8) | ((uint32_t)acc->hi << 24));
    acc->lo = 0;
    acc->hi = 0;
    return r;
}


/* the soft clip of both loops: |u| >= L: +-2L/3, else u - u^3/(3L^2) */
static int32_t clip_m(int32_t u, int sh)
{
    int32_t L = (int32_t)1 << (31 - sh), w, tt, t3;
    acc_t a, b = { 0, 0 }, c = { 0, 0 };
    if (u >= L) return (int32_t)((2u << (31 - sh)) / 3);
    if (u <= -L) return -(int32_t)((2u << (31 - sh)) / 3);
    w = (int32_t)((uint32_t)u << sh);
    acc_load(&a, w);
    acc_mac(&b, w, w);
    acc_mac(&c, w, NEG_THIRD);
    tt = acc_clr(&b);
    t3 = acc_clr(&c);
    acc_mac(&a, tt, t3);
    return acc_clr(&a) >> sh;
}

void flt_svf_c(int32_t *t, uint32_t m, int32_t *st, const struct flt_svf *k, int type)
{
    int32_t s1 = st[0], s2 = st[1];
    acc_t a = { 0, 0 };
    for (; m; m--, t += 2) {
        int32_t x = (int32_t)((uint32_t)*t << 2), hp, bp, lp, w;
        acc_mac(&a, x, k->ax);
        acc_mac(&a, s1, k->a1);
        acc_mac(&a, s2, k->a2);
        hp = (int32_t)((uint32_t)acc_clr(&a) << 2);
        acc_mac(&a, hp, k->g4);
        w = (int32_t)((uint32_t)acc_clr(&a) << 2) + 2;   /* + 2: the floor's mean bias */
        bp = w + s1;
        s1 = w + bp;
        if (type == FSVF_SCREAM) s1 = clip_m(s1, FSVF_SH_SCREAM);
        acc_mac(&a, bp, k->g4);
        w = (int32_t)((uint32_t)acc_clr(&a) << 2) + 2;
        lp = w + s2;
        s2 = w + lp;
        switch (type) {
        case FSVF_HPF: *t = hp >> 4; break;
        case FSVF_BPF: acc_mac(&a, bp, k->ob); *t = acc_clr(&a); break;
        case FSVF_PEAK: acc_mac(&a, bp, k->ob); *t = (x >> 4) + acc_clr(&a); break;
        default: *t = lp >> 4; break;
        }
    }
    st[0] = s1; st[1] = s2;
}

void flt_ladder_c(int32_t *t, uint32_t m, int32_t *st, const struct flt_lad *k, uint32_t *nz, int acid)
{
    int32_t s1 = st[0], s2 = st[1], s3 = st[2], s4 = st[3];
    int sh = acid ? FLAD_SH_ACID : FLAD_SH_LADDER;
    uint32_t n = *nz;
    acc_t a = { 0, 0 };
    for (; m; m--, t += 2) {
        int32_t u, w, d, y, y3;
        acc_mac(&a, *t, k->ax);
        acc_mac(&a, s1, k->c1);
        acc_mac(&a, s2, k->c2);
        acc_mac(&a, s3, k->c3);
        acc_mac(&a, s4, k->c4);
        n ^= n << 13; n ^= n >> 17; n ^= n << 5;
        u = clip_m((int32_t)((uint32_t)acc_clr(&a) << 7) + ((int32_t)n >> 21), sh);
#define STAGE(in, s) do { d = (in) - s; acc_mac(&a, d, k->g); w = acc_clr(&a); y = w + s; s = y + w; } while (0)
        STAGE(u, s1);
        STAGE(y, s2);
        STAGE(y, s3);
        y3 = y;
        STAGE(y, s4);
#undef STAGE
        *t = (acid ? y3 : y) >> 6;
    }
    st[0] = s1; st[1] = s2; st[2] = s3; st[3] = s4;
    *nz = n;
}

void flt_mix_c(const int32_t *t, int32_t *mix, uint32_t m, int stereo,
               int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    acc_t a = { 0, 0 };
    for (; m; m--, t += 2, mix += 2) {
        int32_t l = t[0], r = stereo ? t[1] : l;
        gl += dgl;
        gr += dgr;
        acc_mac(&a, (int32_t)((uint32_t)l << 2), gl);
        mix[0] += acc_clr(&a);
        acc_mac(&a, (int32_t)((uint32_t)r << 2), gr);
        mix[1] += acc_clr(&a);
    }
}

/* ---------------------------------------------------------------- */
static uint32_t ck_rng = 12345;
ACC_INL uint32_t ck_rand(void)                         /* xorshift32: good low bits, for ck_below's mask; inlined, one load and
                                                         * one store of the state (a call was ~200 cycles from the SDRAM) */
{
    uint32_t x = ck_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    ck_rng = x;
    return x;
}
ACC_INL uint32_t ck_below(uint32_t n)                    /* 0 .. n - 1 with no divide (divu.l: 35 cycles) */
{
    uint32_t m = n - 1, v;
    if (!n) return ck_rand();
    m |= m >> 1; m |= m >> 2; m |= m >> 4; m |= m >> 8; m |= m >> 16;
    do v = ck_rand() & m; while (v >= n);              /* < 2 tries on average */
    return v;
}
ACC_INL int32_t ck_range(int32_t lim)                    /* -lim .. lim */
{
    return (int32_t)ck_below(2u * (uint32_t)lim + 1) - lim;
}

#define CK_N 32
static int32_t ck_a[2 * CK_N], ck_b[2 * CK_N], ck_ma[2 * CK_N], ck_mb[2 * CK_N];

uint32_t flt_ladder_check(flt_ladder_fn f, uint32_t cases)
{
    uint32_t bad = 0, c;
    for (c = 0; c < cases; c++) {
        struct flt_lad k;
        int32_t sa[4], sb[4], big = c & 1 ? 1 << 23 : 1 << 12;
        uint32_t na, nb, m = 1 + ck_below(CK_N), i;
        int acid = (int)(c >> 1 & 1);
        k.g = (int32_t)(ck_below(1700000000u)) + 3000000;     /* G 0.0014 .. 0.79 */
        k.ax = (int32_t)(ck_below(1480000000u)) + 100000000;  /* A/8 0.05 .. 0.74 */
        k.c4 = -(int32_t)(ck_below(76000000u));               /* -KB/128 0 .. -0.035 */
        k.c3 = (k.c4 / 32768) * (k.g / 65536);                   /* ~ c4 G, c4 G^2, c4 G^3 */
        k.c2 = (k.c3 / 32768) * (k.g / 65536);
        k.c1 = (k.c2 / 32768) * (k.g / 65536);
        for (i = 0; i < 4; i++) sa[i] = sb[i] = ck_range(c & 2 ? 1 << 28 : 1 << 20);
        na = nb = ck_rand() | 1;
        for (i = 0; i < 2 * CK_N; i++) ck_a[i] = ck_b[i] = ck_range(big);
        flt_ladder_c(ck_a, m, sa, &k, &na, acid);
        f(ck_b, m, sb, &k, &nb, acid);
        if (memcmp(ck_a, ck_b, sizeof ck_a) || memcmp(sa, sb, sizeof sa) || na != nb) bad++;
    }
    return bad;
}

uint32_t flt_mix_check(flt_mix_fn f, uint32_t cases)
{
    uint32_t bad = 0, c, i;
    for (c = 0; c < cases; c++) {
        uint32_t m = 1 + ck_below(CK_N);
        int st = (int)(c & 1);
        int32_t gl = (int32_t)(ck_rand() & 0x7fffffff), gr = (int32_t)(ck_rand() & 0x7fffffff);
        int32_t dgl = ck_range(1 << 20), dgr = ck_range(1 << 20);
        if (gl > 0x7fffffff - (1 << 26)) gl -= 1 << 26;
        if (gr > 0x7fffffff - (1 << 26)) gr -= 1 << 26;
        if (gl < (1 << 26)) gl += 1 << 26;
        if (gr < (1 << 26)) gr += 1 << 26;
        for (i = 0; i < 2 * CK_N; i++) {
            ck_a[i] = ck_range(1 << 24);
            ck_ma[i] = ck_mb[i] = ck_range(1 << 28);
        }
        flt_mix_c(ck_a, ck_ma, m, st, gl, dgl, gr, dgr);
        f(ck_a, ck_mb, m, st, gl, dgl, gr, dgr);
        if (memcmp(ck_ma, ck_mb, sizeof ck_ma)) bad++;
    }
    return bad;
}

uint32_t flt_svf_check(flt_svf_fn f, uint32_t cases)
{
    uint32_t bad = 0, c, i;
    for (c = 0; c < cases; c++) {
        struct flt_svf k;
        int32_t sa[2], sb[2], big = c & 8 ? 1 << 23 : 1 << 12;
        uint32_t m = 1 + ck_below(CK_N);
        int type = (int)(c % 5);
        int32_t h = (int32_t)(ck_below(32000u)) + 700;            /* Q15 */
        k.ax = h << 14;
        k.a2 = -(h << 14);
        k.a1 = -(int32_t)(ck_below((1u << 30)));                  /* -h (k + g) / 4: to -1/2 */
        k.g4 = (int32_t)(ck_below(2000000000u)) + 3000000;
        k.ob = (int32_t)(ck_below(805000000u));
        for (i = 0; i < 2; i++) sa[i] = sb[i] = ck_range(c & 16 ? 1 << 27 : 1 << 16);
        for (i = 0; i < 2 * CK_N; i++) ck_a[i] = ck_b[i] = ck_range(big);
        flt_svf_c(ck_a, m, sa, &k, type);
        f(ck_b, m, sb, &k, type);
        if (memcmp(ck_a, ck_b, sizeof ck_a) || memcmp(sa, sb, sizeof sa)) bad++;
    }
    return bad;
}
