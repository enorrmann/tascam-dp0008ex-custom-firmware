/* bpmdet.c: tempo detection (bpmdet.h) */
#include "bpmdet.h"
#include "cfint.h"

void bpmdet_init(struct bpmdet *d, uint32_t rate, uint16_t *env, uint32_t cap)
{
    d->env = env;
    d->cap = cap;
    d->n = d->fill = 0;
    d->rate = rate;
    d->hop = rate / BPMDET_HZ;
    d->lp = d->lp2 = 0;
    d->sum[0] = d->sum[1] = 0;
    d->lev[0][0] = d->lev[0][1] = d->lev[1][0] = d->lev[1][1] = 0x7fff;   /* (no rise at the very first step) */
}

static int32_t log2_q8(uint32_t x)        /* log2(x) x 256, the fraction linear; x >= 1 */
{
    int e = 31;
    uint32_t m;
    while (!(x >> e)) e--;                /* (ISA_A: no ff1) */
    m = e >= 8 ? x >> (e - 8) : x << (8 - e);
    return e * 256 + (int32_t)(m & 0xffu);
}

static void step(struct bpmdet *d)
{
    uint32_t b, o = 0;
    for (b = 0; b < 2; b++) {
        /* the mean level over a floor (-60 dBFS: noise under it makes no attack), against two steps back */
        int32_t l = log2_q8(d->sum[b] / d->hop + 32u), r = l - d->lev[b][1];
        if (r > 0) {                      /* x how loud it gets, squared: a hat's rise counts less than a kick's */
            uint32_t h = l > 1280 ? (uint32_t)(l - 1280) : 0u;
            o += (uint32_t)r * (h * h >> 12) >> 10;
        }
        d->lev[b][1] = d->lev[b][0];
        d->lev[b][0] = l;
        d->sum[b] = 0;
    }
    if (d->n < d->cap) d->env[d->n++] = (uint16_t)(o > 4095u ? 4095u : o);
    d->fill = 0;
}

void bpmdet_feed(struct bpmdet *d, const int16_t *x, uint32_t n, int stereo)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t s = stereo ? (x[2 * i] + x[2 * i + 1]) >> 1 : x[i], lo, hi;
        d->lp += (s * 256 - d->lp) >> 6;     /* two one-pole low-passes at ~110 Hz (44.1 kHz) */
        d->lp2 += (d->lp - d->lp2) >> 6;
        lo = d->lp2 >> 8;
        hi = s - (d->lp >> 8);
        d->sum[0] += (uint32_t)(lo < 0 ? -lo : lo);
        d->sum[1] += (uint32_t)(hi < 0 ? -hi : hi);
        if (++d->fill == d->hop) step(d);
    }
}

/* the envelope (its mean taken off) against itself k steps later, a step's mean (|products| < 2^24: so is the mean;
 * 64 of them fit 32 bits, their sum in two words) */
static int32_t acf(const struct bpmdet *d, uint32_t mean, uint32_t k)
{
    int32_t h = 0;
    uint32_t l = 0, i, j, m, q;
    if (k >= d->n) return 0;
    m = d->n - k;
    for (i = 0; i < m; i = j) {
        int32_t a = 0;
        for (j = i; j < m && j < i + 64u; j++)
            a += ((int32_t)d->env[j] - (int32_t)mean) * ((int32_t)d->env[j + k] - (int32_t)mean);
        cf_add64(a, &h, &l);
    }
    if (h >= 0) return (int32_t)cf_udiv64((uint32_t)h, l, m, 0);
    q = cf_udiv64((uint32_t)(~h + (l == 0)), 0u - l, m, 0);
    return -(int32_t)q;
}

/* the best lag in [a, b], steps x 256 (a parabola through its neighbours); *v its value */
static uint32_t peak(const struct bpmdet *d, uint32_t mean, uint32_t a, uint32_t b, int32_t *v)
{
    int32_t best = -1, l = 0, r = 0, p, c, nx;
    uint32_t k, at = 0;
    p = a ? acf(d, mean, a - 1u) : 0;
    c = acf(d, mean, a);
    for (k = a; k <= b; k++) {
        nx = acf(d, mean, k + 1u);
        if (c > best) { best = c; at = k; l = p; r = nx; }
        p = c;
        c = nx;
    }
    *v = best;
    if (best <= 0) return 0;
    {
        int32_t den = 2 * best - l - r, num = r - l, off;
        while (num > 1 << 23 || num < -(1 << 23)) num /= 2, den /= 2;   /* (x 128 fits) */
        off = den > 0 ? num * 128 / den : 0;
        if (off > 128) off = 128;
        if (off < -128) off = -128;
        return (uint32_t)((int32_t)(at * 256u) + off);
    }
}

uint32_t bpmdet_run(const struct bpmdet *d, uint32_t lo, uint32_t hi)
{
    uint32_t i, mean = 0, er100, bpm, bestb = 0, beat, m, sum = 0;
    int32_t best = 0, v0 = 0;
    if (!d->n || lo < 20u || hi < lo || !d->hop) return 0;
    for (i = 0; i < d->n; i++) sum += d->env[i];
    mean = sum / d->n;
    /* steps a minute x 256: a beat's lag (x 256) = er100 / bpm */
    er100 = d->rate * 60u * 256u / d->hop;
    for (bpm = lo; bpm <= hi; bpm++) {        /* whole BPMs: each lag with its reach to the next one's */
        int32_t s = 0;
        int w = 0;
        for (m = 1; m <= 4; m *= 2) {
            uint32_t k = (er100 / bpm * m + 128u) >> 8, half = er100 / bpm * m / bpm / 512u, j;
            int32_t t = 0;
            if (k + 1u >= d->n * 3u / 4u) break;
            for (j = k - half; j <= k + half; j++) {
                int32_t a = acf(d, mean, j);
                if (a > t) t = a;
            }
            s += t;
            w++;
        }
        if (!w) continue;
        s = s * 4 / w;
        if (s > best) { best = s; bestb = bpm; }
    }
    if (!bestb) return 0;
    beat = er100 / bestb;
    for (m = 1; m <= 1024u; m *= 2) {         /* finer: the same peak, more beats away */
        uint32_t k = (beat * m + 128u) >> 8, half = m == 1u ? k / bestb + 1u : 2u, p, h, l;
        int32_t v;
        if (k + half + 1u >= d->n * 3u / 4u) break;
        p = peak(d, mean, k - half, k + half, &v);
        if (m == 1u) v0 = v;
        if (!p || (m > 1u && v * 3 < v0)) break;   /* (the beat is not steady that far) */
        beat = p / m;
        if (m == 1u && !beat) return 0;
        cf_umul64(er100 * 100u, m, &h, &l);   /* (er100 x 100 < 2^29) */
        l += p / 2u;
        h += l < p / 2u;
        bpm = h < p ? cf_udiv64(h, l, p, 0) : 0u;
    }
    if (bpm < 1000u) bpm = bestb * 100u;      /* (too short for the finer look) */
    if (bpm < lo * 100u) bpm = lo * 100u;
    if (bpm > hi * 100u + 99u) bpm = hi * 100u + 99u;
    return bpm;
}
