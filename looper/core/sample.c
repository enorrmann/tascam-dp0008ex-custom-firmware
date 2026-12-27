/* SPDX-License-Identifier: MIT
 * LOOPER: a sample made into a loop (sample.h).  Two stages, each pulls from the one before: the source's frames, in
 * order or spliced (ws_*), then the sinc when the rate changes (rs_*). */
#include <string.h>
#include "sample.h"
#include "lp.h"
#include "lpsec.h"
#include "cfint.h"
#include "rsdot.h"
#include "rstab.h"

#define BLK    256u                        /* frames a step */
#define TMAX   272u                        /* the sinc's taps at 4 : 1 */
#define WIN    512u
#define HOP    1024u                       /* a piece, at most */
#define OV     512u                        /* a splice */
#define XF     64u                         /* one at an attack; and at the loop's end */
#define REACH  512u                        /* a splice is looked for this far to each side */
#define DRIFT  441                         /* a piece goes on by itself until it is 10 ms off */
#define DEC    4u

static uint32_t win[WIN + TMAX + 8] LP_S1;
static int16_t td[OV / DEC + 2] LP_S1, sd[(2 * REACH + OV) / DEC + 4] LP_S1;

typedef struct {
    uint32_t on[SM_NON];                   /* the attacks, from the range's start */
    uint32_t tail[OV + 8], seg[HOP + 2 * REACH + OV + 16], fifo[HOP + 8], y[2 * BLK + 8];
    int16_t tab[136u * 1024u];
} work_t;

static struct {
    const sm_src_t *src;
    const sm_par_t *p;
    work_t *w;
    uint32_t S, len;                       /* the range; the frames there are of it (SM_CUT: S may be longer) */
    int wrap, err;
    /* splicing */
    int on;
    uint32_t M, at, non, k;                /* frames to make, made; the attacks; the next one */
    int32_t c, last_on;                    /* the source frame that goes on; the last attack's */
    uint32_t fn, fr;                       /* fifo: frames, read */
    uint32_t seq;                          /* no splicing: the next frame */
} g;

static uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t hi, lo;
    cf_umul64(a, b, &hi, &lo);
    return cf_udiv64(hi, lo, c, 0);
}
INL uint32_t mn(uint32_t a, uint32_t b) { return a < b ? a : b; }
INL int32_t hi16(uint32_t v) { return (int32_t)v >> 16; }
INL int32_t lo16(uint32_t v) { return (int16_t)v; }
INL uint32_t pack(int32_t l, int32_t r) { return (uint32_t)l << 16 | ((uint32_t)r & 0xffffu); }

/* n frames of the range from pos on, any pos: round the loop, or silence outside it (SM_CUT) */
static void view(int32_t pos, uint32_t n, uint32_t *d)
{
    while (n) {
        uint32_t k, i, q;
        if (!g.wrap && (pos < 0 || (uint32_t)pos >= g.len)) {
            k = pos < 0 ? mn(n, (uint32_t)-pos) : n;
            for (i = 0; i < k; i++) d[i] = 0;
        } else {
            while (pos < 0) pos += (int32_t)g.len;
            q = (uint32_t)pos;
            if (q >= g.len) q %= g.len;
            pos = (int32_t)q;
            k = mn(n, g.len - q);
            if (g.p->rev) {
                uint32_t a = g.p->a + g.len - q - k;
                if (g.src->get(g.src->ctx, a, k, d)) g.err = -1;
                for (i = 0; i < k / 2u; i++) { uint32_t t = d[i]; d[i] = d[k - 1u - i]; d[k - 1u - i] = t; }
            } else if (g.src->get(g.src->ctx, g.p->a + q, k, d)) g.err = -1;
            if (g.err) for (i = 0; i < k; i++) d[i] = 0;
        }
        pos += (int32_t)k;
        d += k;
        n -= k;
    }
}

/* ---------------------------------------------------------------- the attacks, the peak */
/* 64 frames at a time: the sum of |x[n] - x[n - 1]| (the highs: a hit has them, what rings does not).  An attack: three
 * times what the 8 before had, 50 ms after the last one at least; its place: 32 frames before those 64.
 * It goes on as far as it is asked, a little ahead of the splices: the file is read once for both */
#define SCB 128u
static uint32_t scx[SCB] LP_S1;
static struct {
    uint32_t a, len, pos, *on, max;        /* the range; how far; the attacks (0: the peak alone) */
    uint32_t h[8], sum, b, n, last, pk;
    int32_t pl;
} sc;
static void scan_from(uint32_t a, uint32_t len, uint32_t *on, uint32_t max)
{
    memset(&sc, 0, sizeof sc);
    sc.a = a, sc.len = len, sc.on = on, sc.max = max;
}
static LP_COOL void scan_to(uint32_t end)
{
    uint32_t sum = sc.sum, b = sc.b, pk = sc.pk, i;
    int32_t pl = sc.pl;
    if (end > sc.len) end = sc.len;
    while (sc.pos < end && !g.err) {
        uint32_t k = mn(SCB, sc.len - sc.pos), j;
        const uint32_t *x = scx;
        if (g.src->get(g.src->ctx, sc.a + sc.pos, k, scx)) { g.err = -1; break; }
        for (j = 0; j < k; j += 64u, b++) {
            uint32_t e = 0, m = mn(64u, k - j), *h = &sc.h[b & 7u];
            for (i = m; i; i--) {
                uint32_t v = *x++;
                int32_t l = hi16(v), r = lo16(v), s = (l + r) >> 1;
                e += (uint32_t)cf_abs(s - pl);
                pl = s;
                l = cf_abs(l), r = cf_abs(r);
                if ((uint32_t)l > pk) pk = (uint32_t)l;
                if ((uint32_t)r > pk) pk = (uint32_t)r;
            }
            i = sc.pos + j;
            if (sc.on && b >= 1u && e > 64u * 24u && e * 8u > 3u * sum && (!sc.n || i - sc.last >= 2205u) && sc.n < sc.max) {
                sc.last = i;
                sc.on[sc.n++] = i > 32u ? i - 32u : 0;
            }
            sum += e - *h;
            *h = e;
        }
        sc.pos += k;
    }
    sc.sum = sum, sc.b = b, sc.pk = pk, sc.pl = pl;
}

uint32_t sm_attack(const sm_src_t *s, uint32_t a, void *work)
{
    uint32_t f = a > 1100u ? a - 1100u : 0, n = mn(s->frames - f, 1100u + (a - f)), on[4], i, best = a, d = 0xffffffffu;
    memset(&g, 0, sizeof g);
    g.src = s;
    g.w = (work_t *)work;
    scan_from(f, n, on, 4);
    scan_to(n);
    for (i = 0; i < sc.n; i++) {
        uint32_t q = f + on[i], e = q > a ? q - a : a - q;
        if (e <= 530u && e < d) d = e, best = q;
    }
    sc.on = 0;
    return best;
}

/* ---------------------------------------------------------------- the splices */
INL int32_t mono(uint32_t v) { return (hi16(v) + lo16(v)) >> 1; }

/* where in x[0 .. range + OV) its frames match tail best: normalised correlation, every 4th place at a quarter of the
 * rate, then each one around it */
static LP_COOL uint32_t match(const uint32_t *tail, const uint32_t *x, uint32_t range)
{
    uint32_t i, j, n = range / DEC, best = 0, sh = 0, bc = 0, be = 1, en = 0;
    int32_t m = 0;
    for (i = 0; i < OV / DEC; i++) {
        int32_t v = 0;
        for (j = 0; j < DEC; j++) v += mono(tail[i * DEC + j]);
        td[i] = (int16_t)(v >> 2);
        m |= cf_abs(v >> 2);
    }
    for (i = 0; i < n + OV / DEC; i++) {
        int32_t v = 0;
        for (j = 0; j < DEC; j++) v += mono(x[i * DEC + j]);
        sd[i] = (int16_t)(v >> 2);
        m |= cf_abs(v >> 2);
    }
    while (m >> sh > 2047) sh++;           /* (128 products of 11 bits: 29) */
    for (i = 0; i < OV / DEC; i++) td[i] = (int16_t)(td[i] >> sh);
    for (i = 0; i < n + OV / DEC; i++) sd[i] = (int16_t)(sd[i] >> sh);
    for (i = 0; i < OV / DEC; i++) en += (uint32_t)(sd[i] * sd[i]);
    for (i = 0; i <= n; i++) {
        int32_t c = rs_corr(td, sd + i, OV / DEC);
        if (c > 0) {                       /* c^2 / en the largest */
            uint32_t q = (uint32_t)c >> 14, e = (en >> 13) + 1u, h0, l0, h1, l1;
            cf_umul64(q * q, be, &h0, &l0);
            cf_umul64(bc, e, &h1, &l1);
            if (h0 > h1 || (h0 == h1 && l0 > l1)) bc = q * q, be = e, best = i;
        }
        if (i < n) en += (uint32_t)(sd[i + OV / DEC] * sd[i + OV / DEC]) - (uint32_t)(sd[i] * sd[i]);
    }
    best *= DEC;
    {
        uint32_t lo = best > 3u ? best - 3u : 0, hi = mn(best + 3u, range), at = best, dm = 0xffffffffu;
        for (i = lo; i <= hi; i++) {       /* the least difference */
            uint32_t d = 0;
            for (j = 0; j < OV; j += 3u) d += (uint32_t)cf_abs(mono(tail[j]) - mono(x[i + j]));
            if (d < dm) dm = d, at = i;
        }
        best = at;
    }
    return best;
}

/* the next piece to the fifo */
static LP_COOL void piece(void)
{
    work_t *w = g.w;
    int32_t p = (int32_t)muldiv(g.at, g.S, g.M), q = g.c, o = 0x7fffffff;
    uint32_t t = 0xffffffffu, h, ov = 0, i;
    if (sc.on) {                           /* the attacks up to what this piece may see: the next one's, and its reach */
        scan_to(muldiv(g.at + 2u * HOP + 4u * XF, g.S, g.M) + REACH + HOP);
        g.non = sc.n;
    }
    while (g.k <= g.non) {                 /* the next attack, and the loop's end as one: when it starts, XF before */
        uint32_t f = g.k < g.non ? w->on[g.k] : g.S;
        t = muldiv(f, g.M, g.S);
        if (f < XF || t < XF) { g.k++; t = 0xffffffffu; continue; }
        t -= XF;
        o = (int32_t)(f - XF);
        if (t < g.at) { g.k++; t = 0xffffffffu, o = 0x7fffffff; continue; }
        break;
    }
    if (t == g.at) {
        q = o;
        g.last_on = o;
        g.k++;
        ov = q == g.c ? 0 : XF;
        h = HOP;
        if (g.k <= g.non) {
            uint32_t f = g.k < g.non ? w->on[g.k] : g.S, u = muldiv(f, g.M, g.S);
            if (u > g.at + 2u * XF) h = mn(h, u - XF - g.at);
        }
    } else {
        int32_t d = p - g.c;
        h = mn(HOP, t - g.at);
        if (d > DRIFT || d < -DRIFT || g.c + (int32_t)h > o) {
            int32_t lo = p - (int32_t)REACH, hi = p + (int32_t)REACH;
            int32_t top = o == 0x7fffffff ? o : o - (int32_t)h;      /* (no attack before its time) */
            if (hi > top) hi = top;
            if (lo > hi - (int32_t)REACH) lo = hi - (int32_t)REACH;
            if (lo < g.last_on + (int32_t)(4u * XF) && g.last_on >= 0) lo = g.last_on + (int32_t)(4u * XF);   /* (nor one again) */
            if (hi < lo) hi = lo;
            hi = lo + (hi - lo) / (int32_t)DEC * (int32_t)DEC;
            view(g.c, OV, w->tail);
            view(lo, (uint32_t)(hi - lo) + OV, w->seg);
            q = lo + (int32_t)match(w->tail, w->seg, (uint32_t)(hi - lo));
            ov = q == g.c ? 0 : mn(OV, h);
            if (g.c + (int32_t)ov > o) ov = g.c + (int32_t)XF > o ? mn(XF, h) : (uint32_t)(o - g.c);   /* (what fades out stops before it too) */
        }
    }
    view(q, h, w->fifo);
    if (ov) {
        view(g.c, ov, w->tail);
        for (i = 0; i < ov; i++) {
            int32_t u = (int32_t)(i * (32768u / ov)), v = 32768 - u;
            w->fifo[i] = pack((hi16(w->tail[i]) * v + hi16(w->fifo[i]) * u) >> 15, (lo16(w->tail[i]) * v + lo16(w->fifo[i]) * u) >> 15);
        }
    }
    g.c = q + (int32_t)h;
    g.at += h;
    g.fn = h;
    g.fr = 0;
}

/* n frames of the first stage */
static void up(uint32_t *d, uint32_t n)
{
    if (!g.on) {
        view((int32_t)g.seq, n, d);
        g.seq += n;
        return;
    }
    while (n) {
        uint32_t k;
        if (g.fr == g.fn) piece();
        k = mn(n, g.fn - g.fr);
        memcpy(d, g.w->fifo + g.fr, k * 4u);
        g.fr += k;
        d += k;
        n -= k;
    }
}

/* ---------------------------------------------------------------- the sinc: fi frames in for fo out */
static struct {
    uint32_t hs, rho, T, stride, rows;     /* rows: phases in tab */
    int32_t L;
    uint32_t wn;                           /* win's frames */
} rs;
static rs_walk_t rk LP_S1X;                /* the point: its place in win, its phase, its steps (rsdot.h) */

static uint32_t gcd(uint32_t a, uint32_t b)
{
    while (b) { uint32_t t = a % b; a = b; b = t; }
    return a;
}

static LP_COOL void rs_row(int16_t *r, uint32_t k)   /* the taps of the phase k / rows */
{
    uint32_t p0 = muldiv(k, rs.hs, rs.rows), u, s;
    for (u = 0; u < rs.stride; u++) r[u] = 0;
    for (u = 0; u < (uint32_t)rs.L; u++) {
        uint32_t pp[2] = { p0 + u * rs.hs, rs.hs - p0 + u * rs.hs };
        for (s = 0; s < 2; s++) {
            uint32_t p = pp[s], i = p >> 16;
            int32_t co;
            if (i >= RS_N) continue;
            co = rs_kernel[i] + (((rs_kernel[i + 1] - rs_kernel[i]) * (int32_t)((p >> 1) & 0x7fffu)) >> 15);
            r[s ? (uint32_t)rs.L + u : (uint32_t)rs.L - 1u - u] = (int16_t)((co * (int32_t)rs.rho + 32768) >> 16);
        }
    }
}

static int rs_init(uint32_t fi, uint32_t fo)
{
    uint32_t d, k, n;
    memset(&rs, 0, sizeof rs);
    memset(&rk, 0, sizeof rk);
    if (fi / 4u > fo) return -2;
    rs.hs = fi > fo ? muldiv(fo, RS_NPC << 16, fi) : (uint32_t)RS_NPC << 16;
    rs.rho = fi > fo ? muldiv(fo, 32768u, fi) : 32768u;
    rs.L = (int32_t)(((uint32_t)RS_N << 16) / rs.hs) + 2;
    rs.T = 2u * (uint32_t)rs.L;
    rs.stride = (rs.T + 7u) & ~7u;
    if (rs.stride > TMAX) return -2;
    n = (uint32_t)(sizeof g.w->tab / 2u) / rs.stride - 1u;
    d = gcd(fi, fo);
    rk.x = win, rk.tab = g.w->tab, rk.st = rs.stride;
    rk.dq = fi / fo;
    if (fo / d <= n) {                     /* every phase there is: exact */
        rk.P = rs.rows = fo / d;
        rk.dr = (fi % fo) / d;
    } else {                               /* the nearest of 1024 (512, 256) */
        for (rs.rows = 1024u, rk.sh = 22u; rs.rows > n; rs.rows >>= 1) rk.sh++;
        rk.dr = cf_udiv64(fi % fo, 0, fo, 0);
    }
    for (k = 0; k <= rs.rows; k++) rs_row(g.w->tab + k * rs.stride, k);
    return 0;
}

static LP_COOL void rs_run(uint32_t *y, uint32_t n)
{
    while (n) {
        uint32_t k;
        if (rk.idx + rs.T + 8u > rs.wn) {  /* more in, what no point needs out */
            k = rs.wn - rk.idx;
            memmove(win, win + rk.idx, k * 4u);
            rs.wn = k;
            rk.idx = 0;
            k = mn(WIN, WIN + TMAX - k);
            up(win + rs.wn, k);
            rs.wn += k;
        }
        rk.top = rs.wn - rs.T - 8u;
        k = rs_frames(&rk, y, n);
        y += k;
        n -= k;
    }
}

/* ---------------------------------------------------------------- all of it */
/* the last k frames of a loop and its first one: a step from the end to the start is ramped */
static LP_COOL void seam_to(uint32_t *y, uint32_t k, uint32_t first)
{
    int32_t st = 0, jl = cf_abs(hi16(first) - hi16(y[k - 1u])), jr = cf_abs(lo16(first) - lo16(y[k - 1u]));
    uint32_t i;
    for (i = k - 2u * XF; i < k; i++) {
        int32_t a = cf_abs(hi16(y[i]) - hi16(y[i - 1u])), b = cf_abs(lo16(y[i]) - lo16(y[i - 1u]));
        if (a > st) st = a;
        if (b > st) st = b;
    }
    if (jl <= 2 * st + 64 && jr <= 2 * st + 64) return;
    for (i = 0; i < 2u * XF; i++) {
        int32_t u = (int32_t)((i + 1u) * (32768u / (2u * XF))), v = 32768 - u;
        uint32_t *q = &y[k - 2u * XF + i];
        *q = pack((hi16(*q) * v + hi16(first) * u) >> 15, (lo16(*q) * v + lo16(first) * u) >> 15);
    }
}
static LP_COOL int run(uint32_t n, uint32_t fi, uint32_t fo, int32_t gain, int seam, const sm_dst_t *d)
{
    uint32_t done = 0, i, k, first = 0;
    uint32_t *y = g.w->y;
    int sinc = fi != fo, r;
    if (sinc) {
        if ((r = rs_init(fi, fo))) return r;
        /* the first point's left half: what comes before the start, round the loop */
        view(-(rs.L - 1), (uint32_t)rs.L - 1u, win);
        rs.wn = (uint32_t)rs.L - 1u;
    }
    while (done < n && !g.err) {
        k = mn(BLK, n - done);
        if (n - done - k < 2u * XF) k = n - done;                     /* (the last one: the seam's frames in it) */
        if (sinc) rs_run(y, k);
        else up(y, k);
        if (gain != 4096)
            for (i = 0; i < k; i++) y[i] = pack(cf_sat16((hi16(y[i]) * gain + 2048) >> 12), cf_sat16((lo16(y[i]) * gain + 2048) >> 12));
        if (!done) first = y[0];
        done += k;
        if (seam && done == n && k > 2u * XF) seam_to(y, k, first);
        if (d->put(d->ctx, y, k)) return -1;
        if (d->progress && !(done & 0x3fffu & ~(BLK - 1u))) d->progress(done, n);
    }
    return g.err;
}

/* 2^(n / 12) Q16, n = -12 .. 12 */
static const uint32_t SEMI[25] = { 32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65536,
                                   69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715, 131072 };
/* 10^(n / 20) Q12, n = 0 .. 24 */
static const uint16_t DB[25] = { 4096, 4596, 5157, 5786, 6492, 7284, 8173, 9170, 10289, 11544, 12953, 14533, 16306, 18296, 20529, 23034,
                                 25844, 28997, 32536, 36506, 40960, 45958, 51566, 57858, 64917 };

int sm_render(const sm_src_t *s, const sm_par_t *p, const sm_dst_t *d, void *work)
{
    uint32_t n = p->out, M = p->rate && p->rate != LP_SR ? muldiv(n, p->rate, LP_SR) : n, pk = 0, gain;
    memset(&g, 0, sizeof g);
    g.src = s;
    g.p = p;
    g.w = (work_t *)work;
    g.len = p->b - p->a;
    g.S = p->fit == SM_CUT ? M : g.len;    /* (M: the loop at the source's rate; the sinc takes it to 44.1) */
    g.wrap = p->fit != SM_CUT;
    g.last_on = -1;
    if (!g.len || p->b > s->frames || !n) return -1;
    if (p->fit != SM_REPITCH) {
        if (p->pitch) M = muldiv(M, SEMI[p->pitch + 12], 65536u);
        g.on = M != g.S;
        g.M = M;
    }
    scan_from(p->a, g.len, g.on && !p->rev ? g.w->on : 0, SM_NON);
    if (p->gain == SM_AUTO) {              /* (the peak: all of it first) */
        scan_to(g.len);
        if (g.err) return g.err;
        pk = sc.pk;
    }
    gain = p->gain != SM_AUTO ? (p->gain >= 0 ? DB[mn((uint32_t)p->gain, 24u)] : 4096u * 4096u / DB[mn((uint32_t)-p->gain, 24u)])
                              : pk < 1843u ? pk ? 64917u : 4096u : 29205u * 4096u / pk;
    if (p->fit == SM_REPITCH) return run(n, g.S, n, (int32_t)gain, !p->joined, d);
    if (!g.on && !p->pitch && M != n) return run(n, p->rate, LP_SR, (int32_t)gain, !p->joined, d);   /* (its rate alone: exact) */
    return run(n, M, n, (int32_t)gain, !p->joined, d);
}

int sm_convert(const sm_src_t *s, uint32_t fi, uint32_t fo, uint32_t n, const sm_dst_t *d, void *work)
{
    static const sm_par_t all;             /* (silence around it) */
    memset(&g, 0, sizeof g);
    g.src = s;
    g.p = &all;
    sc.on = 0;
    g.w = (work_t *)work;
    g.len = g.S = s->frames;
    return run(n, fi, fo, 4096, 0, d);
}
