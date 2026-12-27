/* SPDX-License-Identifier: MIT
 * sedit.c: a sample made to loop (sedit.h).  Nothing here is per sample of the audio task: it runs in the UI's or a
 * background task, from the SDRAM. */
#include <string.h>
#include "sedit.h"
#include "cfint.h"
#include "rsdot.h"

#define INL static inline __attribute__((always_inline))
INL uint32_t mn(uint32_t a, uint32_t b) { return a < b ? a : b; }
INL int32_t hi16(uint32_t v) { return (int32_t)v >> 16; }
INL int32_t lo16(uint32_t v) { return (int16_t)v; }
INL uint32_t pack(int32_t l, int32_t r) { return (uint32_t)l << 16 | ((uint32_t)r & 0xffffu); }
static uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h, l;
    cf_umul64(a, b, &h, &l);
    return h >= c ? 0xffffffffu : cf_udiv64(h, l, c, 0);
}

/* ---------------------------------------------------------------- the loop */
void se_defaults(se_par_t *p, uint32_t frames, uint32_t bars)
{
    memset(p, 0, sizeof *p);
    p->b = (int32_t)frames;
    p->bars = (uint16_t)bars;
    p->join = 5;
}

/* n frames from any place: silence outside the sample */
static int raw(const se_src_t *s, int32_t pos, uint32_t n, uint32_t *d)
{
    while (n) {
        uint32_t k = n;
        if (pos < 0) memset(d, 0, (k = mn(n, (uint32_t)-pos)) * 4u);
        else if ((uint32_t)pos >= s->frames) memset(d, 0, k * 4u);
        else if (s->get(s->ctx, (uint32_t)pos, k = mn(n, s->frames - (uint32_t)pos), d)) return -1;
        pos += (int32_t)k, d += k, n -= k;
    }
    return 0;
}

/* where the loop is not the sample as it is: x frames at its end (a > 0), or at its start.  0: nowhere */
static uint32_t joint(const se_src_t *s, const se_par_t *p)
{
    uint32_t x = mn(p->join * s->rate / 1000u, (uint32_t)(p->b - p->a) / 2u);
    if (p->a > 0) return mn(x, (uint32_t)p->a);
    return p->b < (int32_t)s->frames ? x : 0;
}

int se_joined(const se_src_t *s, const se_par_t *p) { return joint(s, p) != 0; }

int se_read(const se_src_t *s, const se_par_t *p, uint32_t pos, uint32_t n, uint32_t *d)
{
    uint32_t x = joint(s, p), len = (uint32_t)(p->b - p->a), from = p->a > 0 ? len - x : 0, i, step, t[64];
    if (raw(s, p->a + (int32_t)pos, n, d)) return -1;
    if (!x || pos + n <= from || pos >= from + x) return 0;
    if (pos < from) d += from - pos, n -= from - pos, pos = from;
    n = mn(n, from + x - pos);
    step = 32768u / x;
    while (n) {
        uint32_t k = mn(n, 64u), u = (pos - from) * step + step / 2u;
        if (raw(s, (int32_t)(pos - from) + (p->a > 0 ? p->a - (int32_t)x : p->b), k, t)) return -1;
        for (i = 0; i < k; i++, u += step) {
            int32_t g = (int32_t)u, h = 32768 - g;
            if (p->a > 0) d[i] = pack((hi16(d[i]) * h + hi16(t[i]) * g) >> 15, (lo16(d[i]) * h + lo16(t[i]) * g) >> 15);
            else d[i] = pack(cf_sat16(hi16(d[i]) + (hi16(t[i]) * h >> 15)), cf_sat16(lo16(d[i]) + (lo16(t[i]) * h >> 15)));
        }
        pos += k, d += k, n -= k;
    }
    return 0;
}

int32_t se_gain_q12(const se_par_t *p, uint32_t peak)
{
    static const uint16_t DB[SE_GAIN + 1] = { 4096, 4596, 5157, 5786, 6492, 7284, 8173, 9170, 10289, 11544, 12953, 14533, 16306 };
    if (p->gain == SE_AUTO) return peak < 1843u ? peak ? 64917 : 4096 : (int32_t)(29205u * 4096u / peak);   /* (+24 dB at most) */
    return p->gain >= 0 ? DB[p->gain] : (int32_t)(4096u * 4096u / DB[-p->gain]);
}
void se_gain(uint32_t *x, uint32_t n, int32_t g)
{
    if (g == 4096) return;
    for (; n; n--, x++) *x = pack(cf_sat16((hi16(*x) * g + 2048) >> 12), cf_sat16((lo16(*x) * g + 2048) >> 12));
}

uint32_t se_len(uint32_t rate, uint32_t bpm10, uint32_t beats, uint32_t bars)
{
    uint32_t h, l, r, q;
    cf_umul64(rate * 600u, beats * bars, &h, &l);
    q = cf_udiv64(h, l, bpm10, &r);
    return q + (r * 2u >= bpm10);
}
uint32_t se_bpm10(uint32_t rate, uint32_t beats, uint32_t bars, uint32_t len)
{
    uint32_t q = muldiv(rate * 1200u, beats * bars, len);          /* (doubled: to round it) */
    return q > 199998u ? 99999u : (q + 1u) >> 1;
}

/* ---------------------------------------------------------------- the levels */
void se_open(se_t *e, const se_src_t *s, se_blk_t *blk, uint32_t max)
{
    memset(e, 0, sizeof *e - sizeof e->tmp);
    e->s = *s;
    e->k = blk;
    for (e->sh = 6; (s->frames - 1u) >> e->sh >= max; e->sh++) ;
    e->n = ((s->frames - 1u) >> e->sh) + 1u;
}

int se_scan(se_t *e, uint32_t frames)
{
    uint32_t bl = 1u << e->sh, at = e->done << e->sh, end = mn(e->s.frames, at + ((frames + bl - 1u) & ~(bl - 1u)));
    if (e->err) return -1;
    while (at < end) {                    /* a block, by pieces */
        uint32_t left = mn(bl, e->s.frames - at), sum = 0, pk = 0;
        int32_t last = e->last;
        while (left) {
            uint32_t k = mn(left, SE_TMP), i, s2 = 0;
            const uint32_t *x = e->tmp;
            if (bl < SE_TMP) {            /* (many small ones a read) */
                uint32_t o = at & (SE_TMP - 1u);
                if (!o && raw(&e->s, (int32_t)at, SE_TMP, e->tmp)) return e->err = -1;
                x += o;
            } else if (raw(&e->s, (int32_t)at, k, e->tmp)) return e->err = -1;
            for (i = k; i; i--) {
                uint32_t v = *x++;
                int32_t l = hi16(v), r = lo16(v), m = (l + r) >> 1;
                s2 += (uint32_t)cf_abs(m - last);
                last = m;
                l = cf_abs(l), r = cf_abs(r);
                if ((uint32_t)l > pk) pk = (uint32_t)l;
                if ((uint32_t)r > pk) pk = (uint32_t)r;
            }
            sum += bl <= SE_TMP ? s2 : s2 / SE_TMP;
            at += k;
            left -= k;
        }
        e->last = last;
        e->k[e->done].pk = (uint16_t)pk;
        e->k[e->done].hf = (uint16_t)mn(65535u, bl <= SE_TMP ? sum >> e->sh : sum >> (e->sh - 10u));
        e->done++;
    }
    return at < e->s.frames;
}

uint32_t se_peak(const se_t *e, int32_t a, int32_t b)
{
    uint32_t i, pk = 0;
    if (a < 0) a = 0;
    if (b <= a) return 0;
    for (i = (uint32_t)a >> e->sh; i < e->done && i <= (uint32_t)(b - 1) >> e->sh; i++) if (e->k[i].pk > pk) pk = e->k[i].pk;
    return pk;
}

/* the sample's or the loop's frames, any place */
static int look(se_t *e, const se_par_t *p, int32_t pos, uint32_t n, uint32_t *d)
{
    int32_t len;
    if (!p) return raw(&e->s, pos, n, d);
    for (len = p->b - p->a; n;) {
        uint32_t k;
        while (pos < 0) pos += len;
        while (pos >= len) pos -= len;
        k = mn(n, (uint32_t)(len - pos));
        if (se_read(&e->s, p, (uint32_t)pos, k, d)) return -1;
        pos += (int32_t)k, d += k, n -= k;
    }
    return 0;
}

int se_view(se_t *e, const se_par_t *p, int32_t from, uint32_t len, int16_t *lo, int16_t *hi, uint32_t cols)
{
    uint32_t c, have = 0, at = 0;          /* tmp: have frames from from + at on */
    if (len / cols >= 1u << e->sh) {       /* the table */
        for (c = 0; c < cols; c++) {
            int32_t x = from + (int32_t)muldiv(len, c, cols), y = from + (int32_t)muldiv(len, c + 1u, cols);
            uint32_t k;
            if (p) {
                int32_t n = p->b - p->a, o = y - x;
                while (x < 0) x += n;
                while (x >= n) x -= n;
                x += p->a, y = x + o;
            }
            k = se_peak(e, x, y);
            hi[c] = (int16_t)mn(k, 32767u);
            lo[c] = (int16_t)-hi[c];
        }
        return 0;
    }
    for (c = 0; c < cols; c++) {           /* its frames, and the one before them: a line from column to column */
        uint32_t x = muldiv(len, c, cols), y = muldiv(len, c + 1u, cols);
        int32_t l = 32767, h = -32768;
        if (y == x) y++;
        for (; x <= y; x++) {              /* (x is one more than the frame) */
            uint32_t v;
            if (x < at || x >= at + have) {
                at = x;
                have = mn(SE_TMP, len + 2u - x);
                if (look(e, p, from + (int32_t)x - 1, have, e->tmp)) return -1;
            }
            v = e->tmp[x - at];
            l = cf_min(l, cf_min(hi16(v), lo16(v)));
            h = cf_max(h, cf_max(hi16(v), lo16(v)));
        }
        lo[c] = (int16_t)l, hi[c] = (int16_t)h;
    }
    return 0;
}

/* ---------------------------------------------------------------- where the loop is */
int32_t se_attack(se_t *e, int32_t at, uint32_t reach)
{
    enum { W = 32, H = 8 };                /* 32 frames against the 8 x 32 before */
    int32_t from = at - (int32_t)reach - H * W, best = at, last = 0;
    uint32_t n = 2u * reach / W + H, i, j, h[H] = { 0 }, sum = 0, top = 0;
    if (from + (int32_t)(n * W) > (int32_t)e->s.frames) n = (int32_t)e->s.frames > from ? (uint32_t)((int32_t)e->s.frames - from) / W : 0;
    for (i = 0; i < n; i++) {
        uint32_t v = 0, o = i % (SE_TMP / W) * W, r;
        if (!o && raw(&e->s, from + (int32_t)(i * W), mn(SE_TMP, (n - i) * W), e->tmp)) return at;
        for (j = 0; j < W; j++) {
            int32_t m = (hi16(e->tmp[o + j]) + lo16(e->tmp[o + j])) >> 1;
            v += (uint32_t)cf_abs(m - last) + ((uint32_t)cf_abs(m) >> 2);
            last = m;
        }
        r = v > sum / 2u ? v - sum / 2u : 0;       /* (4 times what there was, on the mean, is not one) */
        if (i >= H && r > top && v > W * 24u) top = r, best = from + (int32_t)(i * W);
        sum += v - h[i % H];
        h[i % H] = v;
    }
    if (top && !raw(&e->s, best - W, 3u * W, e->tmp)) {            /* the frame: the first over 1/16 of what comes */
        int32_t pk = 0;
        for (i = 0; i < 3u * W; i++) pk = cf_max(pk, cf_abs((hi16(e->tmp[i]) + lo16(e->tmp[i])) >> 1));
        for (i = 0; i < 2u * W && cf_abs((hi16(e->tmp[i]) + lo16(e->tmp[i])) >> 1) <= pk >> 4; i++) ;
        best += (int32_t)i - W - 4;
    }
    return best;
}

/* log2, 32 an octave */
static uint32_t lg(uint32_t v)
{
    uint32_t n = 0;
    while (v >> (n + 6u)) n++;
    return n * 32u + (v >> n);             /* (32 .. 63: near enough to the curve; under 32 as it is) */
}

typedef struct {
    int16_t *o;                            /* the attacks: how much a hop is over the two before it, less the mean */
    uint32_t n, hop, sh, m;                /* hops; one's frames, log2; the mean */
    int32_t *ac;                           /* the autocorrelation, lags 0 .. nac - 1, for the frames there are */
    uint32_t nac, z;
} at_t;

static int32_t corr(const at_t *t, uint32_t lag)
{
    int32_t v;
    if (lag >= t->n) return 0;
    if (lag < t->nac) return t->ac[lag];
    v = 0;
    {
        uint32_t k = (t->n - lag) & ~7u;
        if (k) v = rs_corr(t->o, t->o + lag, k);
        return k ? v / (int32_t)k * 16 + v % (int32_t)k * 16 / (int32_t)k : 0;   /* (a product a hop) */
    }
}

/* a beat of T hops (Q8) followed through its multiples, each one put right by the one before: how much of the sound repeats at
 * them; *T: the beat as the longest says it */
static int32_t comb(const at_t *t, uint32_t *T, uint32_t beats, uint32_t top, uint32_t *last)
{
    uint32_t k, w, all = 0, T8 = *T;
    int32_t s = 0;
    *last = 1;
    for (k = 1; k <= 32u; k++) {
        uint32_t c = (k * T8 + 128u) >> 8, j = c;
        int32_t v, l, r;
        if (c + 2u > top) break;
        v = corr(t, c), l = corr(t, c - 1u), r = corr(t, c + 1u);
        if (l > v && l > r) j = c - 1u, r = v, v = l, l = corr(t, j - 1u);
        else if (r > v) j = c + 1u, l = v, v = r, r = corr(t, j + 1u);
        w = k % beats ? 1u : 3u;
        s += v * (int32_t)w;
        all += w;
        if (v > 0 && v >= l && v >= r && (v - l) + (v - r) > 0) {     /* a peak: its top, by a parabola */
            int32_t f = (r - l) * 128 / ((v - l) + (v - r));
            T8 = (j * 256u + (uint32_t)f + k / 2u) / k;
            *last = k;
        }
    }
    *T = T8;
    return all ? s / (int32_t)all : 0;
}

/* the attacks that lie on a grid of T hops (Q8) from the hop at on, their mean */
static uint32_t grid(const at_t *t, uint32_t T, uint32_t at8)
{
    uint32_t s = 0, k = 0, p;
    for (p = at8; (p >> 8) + 1u < t->n; p += T, k++) {
        uint32_t i = (p + 128u) >> 8, j, v = 0;
        for (j = i ? i - 1u : 0; j <= i + 1u && j < t->n; j++) v = mn(255u, (uint32_t)cf_max((int32_t)v, t->o[j] + (int32_t)t->m));
        s += v;
    }
    return k ? s * 16u / k : 0;
}

uint32_t se_name_bpm10(const char *s)
{
    uint32_t only = 0, v, n, was = 0;
    const char *d;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') { was = 0; continue; }
        if (was) continue;                 /* (inside a longer number) */
        for (v = n = 0, d = s; *d >= '0' && *d <= '9'; d++, n++) v = n < 4u ? v * 10u + (uint32_t)(*d - '0') : 9999u;
        was = 1;
        if (n > 3u || v < 60u || v > 200u) continue;
        while (*d == ' ' || *d == '_' || *d == '-') d++;
        if ((d[0] | 32) == 'b' && (d[1] | 32) == 'p' && (d[2] | 32) == 'm') return v * 10u;
        only = only && only != v ? 9999u : v;
    }
    return only < 9999u ? only * 10u : 0;
}

int se_auto(se_t *e, se_par_t *p, uint32_t bpm10, uint32_t name10, uint32_t beats, void *work)
{
    at_t t;
    uint32_t r, i, j, F = e->s.frames, top, fl = 0, first, end, B, T = 0, last = 1, sum = 0, N, bpm, a = 0;
    int32_t best = 0, conf = 0, raw = 0;
    if (!beats) beats = 4;
    memset(&t, 0, sizeof t);
    t.o = (int16_t *)work;
    t.ac = (int32_t *)(void *)((uint8_t *)work + 32768u);
    t.sh = e->sh < 8u ? 8u : e->sh;
    t.hop = 1u << t.sh;
    j = t.sh - e->sh;
    t.n = mn(e->n >> j, 16384u - 8u);
    /* the first sound and the last one, 30 dB and 36 dB under the peak */
    for (i = 0; i < e->n; i++) if (e->k[i].pk > fl) fl = e->k[i].pk;
    for (first = 0; first < e->n && e->k[first].pk <= fl >> 5; first++) ;
    for (end = e->n; end > first && e->k[end - 1u].pk <= fl >> 6; end--) ;
    if (first >= e->n) return 0;
    first <<= e->sh;
    end = mn(end << e->sh, F);
    /* the attacks */
    for (i = 0, fl = 0; i < t.n; i++) {
        uint32_t k, v = 0;
        for (k = 0; k < 1u << j; k++) v += e->k[(i << j) + k].hf;
        ((uint16_t *)t.o)[i] = (uint16_t)(v >>= j);
        if (v > fl) fl = v;
    }
    fl = fl / 24u + 1u;
    {
        uint32_t p1 = lg(fl * 4u), p2 = p1;    /* (from silence: a sound at the very start is an attack) */
        for (i = 0; i < t.n; i++) {
            uint32_t v = lg((((uint16_t *)t.o)[i] + fl) * 4u), q = p1 > p2 ? p1 : p2;
            p2 = p1, p1 = v;
            v = v > q + 6u ? mn(v - q, 255u) : 0;
            t.o[i] = (int16_t)v;
            sum += v;
        }
    }
    t.m = t.n ? sum / t.n : 0;
    for (i = 0; i < t.n; i++) t.o[i] = (int16_t)(t.o[i] - (int32_t)t.m);
    for (; i < t.n + 8u; i++) t.o[i] = 0;
    top = t.n - t.n / 4u;
    if (t.n >= 64u) {                      /* the beat: 60 to 200 of them a minute */
        uint32_t lo = e->s.rate * 3u / 10u >> t.sh, hi = e->s.rate >> t.sh, c = cf_clamp((int32_t)(name10 ? name10 : bpm10), 750, 1600), b0 = 0;
        int32_t z = corr(&t, 0);
        j = mn(mn(16384u / 4u, top), 4u * beats * hi + 2u);
        for (i = 0; i < j; i++) t.ac[i] = 0;
        for (i = 0; i < j; i++) { int32_t v = corr(&t, i); t.ac[i] = v; t.nac = i + 1u; }
        for (i = 2u * lo; i <= 2u * hi; i++) {
            uint32_t x = i * 128u, l, oct;
            int32_t s = comb(&t, &x, beats, top, &l), d, sr;
            if (s <= 0 || x < lo * 240u || x > hi * 270u) continue;
            sr = s;
            oct = muldiv(e->s.rate * 60u, 25600u, x << t.sh) % 100u;
            if (oct <= 12u || oct >= 88u) s += s >> 4;              /* (a whole tempo: what a loop's is, before its 3/2 or 4/3) */
            oct = muldiv(e->s.rate * 10u, 60u * 256u, x << t.sh);      /* its tempo, tenths: how far from the song's */
            d = (int32_t)lg(oct * 4u) - (int32_t)lg(c * 4u);
            s = s * 8 / (8 + (d * d >> 7));                         /* (an octave: half as good) */
            if (s > best) best = s, b0 = x, last = l, raw = sr;
        }
        T = b0;
        conf = z > 0 && T ? best * 64 / z : 0;
    }
    e->conf = conf > 0 ? (uint32_t)conf : 0;
    /* the file is a loop as it is: 1, 2, 4 .. bars of a whole tempo to a few frames, and its attacks do not say otherwise */
    for (i = 1, N = 0, j = 0xffffffffu; i <= SE_MAXBARS; i <<= 1) {
        uint32_t q = (muldiv(e->s.rate * 6000u, beats * i, F) + 50u) / 100u, len = q >= 60u && q <= 200u ? se_len(e->s.rate, q * 10u, beats, i) : 0;
        uint32_t d = len > F ? len - F : F - len, x, l;
        if (d > 32u) continue;
        x = muldiv(len, 256u, beats * i) >> t.sh;
        if (d > 8u || conf >= 6) if (t.n < 64u || (comb(&t, &x, beats, top, &l) + 1) * 2 < raw) continue;
        l = cf_abs((int32_t)lg(q * 40u) - (int32_t)lg((name10 ? name10 : bpm10) * 4u));    /* (70 or 140: as the song) */
        if (l < j) j = l, N = i, B = len;
    }
    if (N) {
        p->a = 0;
        p->b = (int32_t)B;
        p->bars = (uint16_t)N;
        p->lock = 1;
        return 1;
    }
    r = 0;                                 /* the tempo, hundredths */
    if (conf >= 6) {
        uint32_t tol;
        bpm = muldiv(e->s.rate * 60u, 256u * 100u, T << t.sh);
        tol = bpm / (2u * last * (T >> 8)) + bpm / 400u;               /* (half a hop at its longest multiple; and a hand's) */
        r = (bpm + 50u) / 100u * 100u;
        if (r + tol < bpm || r > bpm + tol) r = bpm;                   /* a whole tempo, as nearly every loop has */
    }
    if (name10 && r != name10 * 10u) {
        uint32_t x = muldiv(e->s.rate * 600u, 256u, name10) >> t.sh, l;
        if (conf < 6 || (comb(&t, &x, beats, top, &l) + 1) * 2 > raw) r = name10 * 10u;
    }
    if (r) {
        uint32_t g, w;
        bpm = r;
        T = muldiv(e->s.rate * 6000u, 256u, bpm) >> t.sh;
        B = (T << t.sh) >> 4;              /* a beat's frames, Q4 */
        for (i = 0, g = 0; i << 8 < T; i++) { w = grid(&t, T, i << 8); if (w > g) g = w, a = i; }
        w = grid(&t, T, first >> (t.sh - 8u) & ~255u);
        if (3u * w >= g || first < e->s.rate / 40u) p->a = first < e->s.rate / 100u ? 0 : se_attack(e, (int32_t)first + (int32_t)(1u << e->sh) / 2, 256u + (1u << e->sh));
        else {                             /* the first sound is off the beat: the first beat from it on */
            uint32_t beat = B >> 4, x = a << t.sh;
            while (x + beat / 8u < first) x += beat;
            p->a = se_attack(e, (int32_t)x, 2u * t.hop);
        }
        {
            uint32_t beat = muldiv(e->s.rate, 6000u, bpm), bar = beat * beats, from = p->a > 0 ? (uint32_t)p->a : 0;
            for (N = 1; N < SE_MAXBARS && from + 2u * N * bar <= F + beat && end > from + N * bar + beat / 2u; N <<= 1) ;
            if (from + N * bar <= F + beat) {
                uint32_t len = muldiv(e->s.rate * 6000u, beats * N, bpm);
                if (from + len > F && len <= F && len + from - F <= bar) {         /* it goes over the end, and there is room before: */
                    uint32_t d = (from + len - F) % (beat / 4u), m = e->s.rate / 100u;       /* so many sixteenths before its first sound? */
                    if (d <= m || d + m >= beat / 4u) p->a = (int32_t)(F - len);
                }
                p->b = p->a + (int32_t)len;
                p->bars = (uint16_t)N;
                p->lock = 1;
                return 1;
            }
        }
    }
    p->a = first > e->s.rate / 100u ? se_attack(e, (int32_t)first + (int32_t)(1u << e->sh) / 2, 256u + (1u << e->sh)) : 0;
    p->b = (int32_t)(F - end > e->s.rate / 20u ? end : F);
    if (p->b < p->a + SE_MINLEN) p->a = 0, p->b = (int32_t)F;
    p->lock = 0;
    {
        uint32_t bar = se_len(e->s.rate, bpm10, beats, 1);
        for (N = 1; N < SE_MAXBARS && (uint32_t)(p->b - p->a) / N > bar + bar * 2u / 5u; N <<= 1) ;
        p->bars = (uint16_t)N;
    }
    return 0;
}
