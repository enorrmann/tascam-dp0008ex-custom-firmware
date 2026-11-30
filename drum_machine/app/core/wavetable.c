/* Wavetable tables: in-between frames + per-octave mipmaps (see wavetable.h). */
#include <string.h>
#include "wavetable.h"
#include "dmio.h"

extern const int16_t wt_sin_q[1025];      /* wttab.c: quarter sine, 4096 per turn */

uint32_t wt_want_frames(int code)
{
    return code <= 0 ? 0 : 32u << code;   /* 1 = 64, 2 = 128, 3 = 256 */
}

void wt_region(const struct kit_slot *ks, uint32_t *st, uint32_t *en)
{
    const struct sample *s = ks->smp;
    uint32_t total = s ? s->loaded : 0;
    *st = ks->start < total ? ks->start : 0;
    *en = ks->end && ks->end <= total ? ks->end : total;
    if (*en <= *st) { *st = 0; *en = total; }
}

uint32_t wt_frame_size(const struct kit_slot *ks)
{
    const struct sample *s = ks->smp;
    uint32_t st, en, n = ks->p.wt_size ? 128u << (ks->p.wt_size - 1) : (s && s->wt_frame ? s->wt_frame : 2048);
    wt_region(ks, &st, &en);
    if (n > en - st) n = en - st;
    return n;
}

/* ---------------------------------------------------------------- */
/* integer FFT, radix 2, in place; |input| < 2^15 * n / 2^k after k stages
 * fits: n <= 4096, values stay below 2^28 */
static int32_t wsin(uint32_t i)               /* sin(2 pi i / 4096), Q15 */
{
    i &= 4095;
    if (i <= 1024) return wt_sin_q[i];
    if (i <= 2048) return wt_sin_q[2048 - i];
    if (i <= 3072) return -wt_sin_q[i - 2048];
    return -wt_sin_q[4096 - i];
}

static int32_t mq15(int32_t x, int32_t w)     /* x * w / 32768, x up to 2^30 */
{
    return (x >> 15) * w + (((x & 0x7fff) * w) >> 15);
}

static void fft(int32_t *re, int32_t *im, int logn, int inverse)
{
    uint32_t n = 1u << logn, i, j, len;
    for (i = 1, j = 0; i < n; i++) {          /* bit reversal */
        uint32_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) {
            int32_t t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (len = 2; len <= n; len <<= 1) {
        uint32_t half = len >> 1, tstep = 4096 / len, k;
        for (k = 0; k < half; k++) {
            int32_t c = wsin(k * tstep + 1024), s = wsin(k * tstep);
            if (!inverse) s = -s;
            for (i = k; i < n; i += len) {
                uint32_t b = i + half;
                int32_t tr = mq15(re[b], c) - mq15(im[b], s);
                int32_t ti = mq15(re[b], s) + mq15(im[b], c);
                re[b] = re[i] - tr; im[b] = im[i] - ti;
                re[i] += tr;        im[i] += ti;
            }
        }
    }
}

/* ---------------------------------------------------------------- */
#define MIP_GAIN 27853                        /* 0.85: room for the Gibbs overshoot, undone at the end */

struct work {
    int32_t *xr, *xi, *yr, *yi;               /* spectrum of the frame, one level */
    int logn;
    int32_t peak;
};

/* the levels of one frame channel: x (stride ch) -> out[L] (stride ch) */
static void frame_levels(struct work *w, const struct wtable *t, const int16_t *x, int16_t **out)
{
    uint32_t n = t->len[0], i, k;
    int L, ch = t->ch;
    if (t->levels == 1) {                     /* no mipmap: the samples as they are */
        for (i = 0; i < n; i++) out[0][i * ch] = x[i * ch];
        return;
    }
    for (i = 0; i < n; i++) { w->xr[i] = x[i * ch]; w->xi[i] = 0; }
    fft(w->xr, w->xi, w->logn, 0);
    for (L = 0; L < t->levels; L++) {
        uint32_t m = t->len[L], h = m / 4;
        int sh = w->logn - 4;                 /* X / n with 4 more bits */
        int32_t rnd = 1 << (sh - 1);
        memset(w->yr, 0, m * sizeof *w->yr);
        memset(w->yi, 0, m * sizeof *w->yi);
        w->yr[0] = (w->xr[0] + rnd) >> sh;
        for (k = 1; k <= h; k++) {
            int32_t r = (w->xr[k] + rnd) >> sh, im = (w->xi[k] + rnd) >> sh;
            w->yr[k] = r;     w->yi[k] = im;
            w->yr[m - k] = r; w->yi[m - k] = -im;
        }
        fft(w->yr, w->yi, w->logn - L, 1);
        for (i = 0; i < m; i++) {
            int32_t v = (w->yr[i] + 8) >> 4;
            v = (v * MIP_GAIN) >> 15;
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            if ((v < 0 ? -v : v) > w->peak) w->peak = v < 0 ? -v : v;
            out[L][i * ch] = (int16_t)v;
        }
    }
}

/* frame j of every level = a * (1 - t) + b * t, t Q15 */
static void emit(struct wtable *t, uint32_t j, int16_t *const *a, int16_t *const *b, int32_t t15)
{
    int L;
    for (L = 0; L < t->levels; L++) {
        uint32_t cnt = t->len[L] * t->ch, i;
        int16_t *d = t->lv[L] + j * cnt;
        const int16_t *p = a[L], *q = b[L];
        if (!t15) { memcpy(d, p, cnt * 2); continue; }
        for (i = 0; i < cnt; i++)
            d[i] = (int16_t)(p[i] + (((int32_t)q[i] - p[i]) * t15 >> 15));
    }
}

static int log2u(uint32_t n)
{
    int l = 0;
    while ((1u << l) < n) l++;
    return (1u << l) == n ? l : -1;
}

struct wtable *wt_build(const struct sample *s, uint32_t st, uint32_t en, uint32_t n,
                        uint32_t want, int mip, const char **err)
{
    struct wtable *t;
    struct work w;
    int16_t *fb[2][WT_LEVELS], *fbuf = 0;
    uint32_t nf0, nf, per = 0, total = 0, k, jn = 0, i;
    int L, c, cur = 0, ln = log2u(n);
    char *mem;
    *err = "";
    if (!s || !s->data || s->sf || n < 2 || en <= st || en > s->loaded) { *err = "no sample"; return 0; }
    nf0 = (en - st) / n;
    if (!nf0) { *err = "region < frame"; return 0; }
    mip = mip && ln >= 5 && n <= WT_MIP_MAX;
    nf = want > nf0 && nf0 > 1 ? want : nf0;
    if (nf == nf0 && !mip) { *err = "nothing to do"; return 0; }
    memset(&w, 0, sizeof w);

    /* the table: header + levels in one block */
    {
        struct wtable h;
        memset(&h, 0, sizeof h);
        h.ch = s->channels;
        h.levels = mip ? (uint8_t)(ln - 4 + 1 > WT_LEVELS ? WT_LEVELS : ln - 4 + 1) : 1;
        for (L = 0; L < h.levels; L++) {
            h.len[L] = n >> L;
            per += h.len[L] * h.ch;
        }
        total = (sizeof h + 3) / 4 * 4 + nf * per * 2;
        mem = (char *)dm_alloc(total);
        if (!mem) { *err = "memory full"; return 0; }
        t = (struct wtable *)mem;
        *t = h;
        mem += (sizeof h + 3) / 4 * 4;
        for (L = 0; L < t->levels; L++) {
            t->lv[L] = (int16_t *)mem;
            mem += nf * t->len[L] * t->ch * 2;
        }
    }
    t->smp = s; t->sdata = s->data; t->st = st; t->en = en; t->n = n;
    t->want = (uint16_t)want; t->mip = (uint8_t)mip; t->nf = nf; t->bytes = total;

    /* work: two frames of levels (previous, current) + FFT buffers */
    fbuf = (int16_t *)dm_alloc(2 * per * 2 + (mip ? 4 * n * 4 : 0));
    if (!fbuf) { dm_free(t); *err = "memory full"; return 0; }
    {
        int16_t *p = fbuf;
        for (c = 0; c < 2; c++)
            for (L = 0; L < t->levels; L++) { fb[c][L] = p; p += t->len[L] * t->ch; }
        if (mip) {
            int32_t *q = (int32_t *)p;
            w.xr = q; w.xi = q + n; w.yr = q + 2 * n; w.yi = q + 3 * n;
            w.logn = ln;
        }
    }

    for (k = 0; k < nf0; k++) {
        const int16_t *x = s->data + (st + k * n) * t->ch;
        int16_t *o[WT_LEVELS];
        cur = (int)(k & 1);
        for (c = 0; c < t->ch; c++) {
            for (L = 0; L < t->levels; L++) o[L] = fb[cur][L] + c;
            frame_levels(&w, t, x + c, o);
        }
        /* expanded frames between original k-1 and k */
        while (k && jn < nf) {
            uint32_t q = jn * (nf0 - 1) / (nf - 1), r = jn * (nf0 - 1) % (nf - 1);
            if (q >= k) break;
            emit(t, jn++, fb[cur ^ 1], fb[cur], (int32_t)(r * 32768u / (nf - 1)));
        }
        if ((k & 7) == 7) dm_progress("Wavetable", k, nf0);
    }
    while (jn < nf) emit(t, jn++, fb[cur], fb[cur], 0);   /* the last original */

    /* mipmaps were made at 0.85: back to full level where the peaks allow */
    if (mip && w.peak) {
        uint32_t g = (32767u * 32768u) / (uint32_t)w.peak, cnt = nf * per;
        int16_t *d = t->lv[0];
        if (g > 38550) g = 38550;             /* 1 / 0.85 */
        if (g > 32768)
            for (i = 0; i < cnt; i++) d[i] = (int16_t)(((int32_t)d[i] * (int32_t)g) >> 15);
    }
    dm_free(fbuf);
    return t;
}

void wt_free(struct wtable *t)
{
    if (t) dm_free(t);
}

int wt_level(const struct wtable *t, uint32_t step0)
{
    int L = 0;
    if (!t || t->levels == 1) return 0;
    /* level L keeps harmonics up to (n >> L) / 4: under Nyquist while
     * step0 <= 2^(17 + L) */
    while (L + 1 < t->levels && step0 > (1u << (17 + L))) L++;
    return L;
}
