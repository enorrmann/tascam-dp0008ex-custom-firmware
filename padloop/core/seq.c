/* PADLOOP: a pattern's events (seq.h). */
#include <string.h>
#include "seq.h"

const uint8_t QZ_TICKS[QZ_N] = { 1, 12, 16, 24, 32, 48, 64, 96, 24, 48 };
/* the SP-404MKII's names (RECORD SETTING QTZ): GRID n = 1/n notes, n.3 = their triplets */
const char *const QZ_NAME[QZ_N] = { "Off", "GRID 32", "GRID 16.3", "GRID 16", "GRID 8.3", "GRID 8", "GRID 4.3", "GRID 4",
                                        "SHUFFLE 16", "SHUFFLE 8" };

/* to the nearest grid line (strength 0..100 % of the way), the odd grid lines shuffle % of a grid late; wraps at len */
uint32_t seq_quantize(uint32_t tick, int qz, int shuffle, int strength, uint32_t len)
{
    uint32_t g, k, t;
    int32_t d;
    if (qz <= QZ_OFF || qz >= QZ_N || !len) return len ? tick % len : tick;
    g = QZ_TICKS[qz];
    k = (tick + g / 2u) / g;              /* the nearest line */
    t = k * g;
    if (qz < QZ_S16) shuffle = 0;
    else strength = 100;
    shuffle = shuffle > 50 ? 50 : shuffle < -50 ? -50 : shuffle;
    if (k & 1u) t = (uint32_t)((int32_t)t + (int32_t)g * shuffle / 100);
    d = (int32_t)t - (int32_t)tick;
    if (strength < 100) d = d * (strength < 0 ? 0 : strength) / 100;
    t = (uint32_t)((int32_t)tick + d);
    return t % len;
}

static int grow(pl_pat_t *p, uint32_t need)
{
    pl_ev_t *n;
    uint32_t cap = p->cap ? p->cap : 64u;
    if (need <= p->cap) return 0;
    while (cap < need) cap *= 2u;
    if (cap > 0xffffu) return -1;
    if (!(n = (pl_ev_t *)seq_mem(cap * sizeof *n))) return -1;
    if (p->ev && p->n) memcpy(n, p->ev, p->n * sizeof *n);
    if (p->ev) seq_mem_free(p->ev);
    p->ev = n;
    p->cap = (uint16_t)cap;
    return 0;
}

int seq_insert(pl_pat_t *p, const pl_ev_t *e)
{
    uint32_t lo = 0, hi = p->n;
    if (grow(p, (uint32_t)p->n + 1u)) return -1;
    while (lo < hi) {                     /* the first event after e's tick */
        uint32_t mid = (lo + hi) / 2u;
        if (p->ev[mid].tick <= e->tick) lo = mid + 1u;
        else hi = mid;
    }
    memmove(p->ev + lo + 1, p->ev + lo, (p->n - lo) * sizeof *e);
    p->ev[lo] = *e;
    p->n++;
    return (int)lo;
}

int seq_find_open(const pl_pat_t *p, int pad, uint32_t tick, uint8_t pass)
{
    int i, best = -1;
    uint32_t bd = 0xffffffffu, len = PL_PAT_TICKS(p);
    for (i = 0; i < p->n; i++) {
        const pl_ev_t *e = &p->ev[i];
        uint32_t d;
        if (e->pad != pad || e->len || (e->pass != pass && e->pass != 0xff)) continue;
        d = len ? (tick + len - e->tick % len) % len : 0;   /* how far back (it may be in the pass before) */
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

uint32_t seq_erase(pl_pat_t *p, int pad)
{
    uint32_t i, k = 0, n = p->n;
    if (pad < 0) {
        p->n = 0;
        return n;
    }
    for (i = 0; i < n; i++)
        if (p->ev[i].pad != pad) p->ev[k++] = p->ev[i];
    p->n = (uint16_t)k;
    return n - k;
}

int seq_copy(pl_pat_t *dst, const pl_pat_t *src)
{
    dst->n = 0;
    if (grow(dst, src->n)) return -1;
    if (src->n) memcpy(dst->ev, src->ev, src->n * sizeof *src->ev);
    dst->n = src->n;
    dst->bars = src->bars;
    dst->beats = src->beats;
    dst->bpm10 = src->bpm10;
    dst->ls = src->ls;
    dst->ll = src->ll;
    return 0;
}

void seq_free(pl_pat_t *p)
{
    if (p->ev) seq_mem_free(p->ev);
    p->ev = 0;
    p->n = p->cap = 0;
}

int seq_double(pl_pat_t *p)
{
    uint32_t i, n = p->n, len = PL_PAT_TICKS(p);
    if (p->bars > 32) return -1;
    if (grow(p, 2u * n)) return -1;
    for (i = 0; i < n; i++) {
        p->ev[n + i] = p->ev[i];
        p->ev[n + i].tick += len;
    }
    p->n = (uint16_t)(2u * n);
    p->bars = (uint8_t)(p->bars * 2u);
    return 0;
}

static void sort(pl_pat_t *p)             /* insertion, stable (few out of place) */
{
    uint32_t i, j;
    for (i = 1; i < p->n; i++) {
        pl_ev_t t = p->ev[i];
        for (j = i; j > 0 && p->ev[j - 1].tick > t.tick; j--) p->ev[j] = p->ev[j - 1];
        p->ev[j] = t;
    }
}

static int in_mask(const uint32_t *m, int pad) { return pad < PL_NPAD && (!m || (m[pad >> 5] >> (pad & 31) & 1u)); }

void seq_requantize(pl_pat_t *p, int qz, int shuffle, int strength, const uint32_t *mask, uint32_t a, uint32_t b)
{
    uint32_t i, len = PL_PAT_TICKS(p);
    for (i = 0; i < p->n; i++) {
        pl_ev_t *e = &p->ev[i];
        if (!in_mask(mask, e->pad) || e->tick < a || e->tick >= b) continue;
        e->tick = seq_quantize(e->tick, qz, shuffle, strength, len);
        e->rsv = 0;
    }
    sort(p);
}

void seq_remove(pl_pat_t *p, int i)
{
    if (i < 0 || i >= p->n) return;
    memmove(p->ev + i, p->ev + i + 1, (size_t)(p->n - i - 1) * sizeof *p->ev);
    p->n--;
}

/* the events keep() does not want out */
#define FILTER(p, want) do { \
        uint32_t i_, k_ = 0; \
        for (i_ = 0; i_ < (p)->n; i_++) { \
            const pl_ev_t *e = &(p)->ev[i_]; \
            if (want) (p)->ev[k_++] = *e; \
        } \
        (p)->n = (uint16_t)k_; \
    } while (0)

uint32_t seq_purge(pl_pat_t *p)
{
    uint32_t n = p->n;
    FILTER(p, e->pass != PL_PASS_GONE);
    return n - p->n;
}

int seq_crop(pl_pat_t *p)
{
    uint32_t bar = (uint32_t)p->beats * PL_PPQN, a, b, i, l;
    if (p->ls >= p->bars) return -1;
    l = p->ll && p->ll < p->bars - p->ls ? p->ll : (uint32_t)(p->bars - p->ls);
    a = p->ls * bar;
    b = a + l * bar;
    FILTER(p, e->tick >= a && e->tick < b);
    for (i = 0; i < p->n; i++) p->ev[i].tick -= a;
    p->bars = (uint8_t)l;
    p->ls = p->ll = 0;
    return 0;
}

uint32_t seq_drop(pl_pat_t *p, int kind)
{
    uint32_t n = p->n;
    FILTER(p, e->pad != kind);
    return n - p->n;
}

uint32_t seq_cut(pl_pat_t *p, const uint32_t *mask, uint32_t a, uint32_t b)
{
    uint32_t n = p->n;
    FILTER(p, !in_mask(mask, e->pad) || e->tick < a || e->tick >= b);
    return n - p->n;
}

void seq_keep(pl_pat_t *p, const uint32_t *mask)
{
    FILTER(p, e->pad >= PL_NPAD || in_mask(mask, e->pad));
}

int seq_home(const pl_pat_t *p, const pl_ev_t *e)
{
    uint32_t len = PL_PAT_TICKS(p);
    int32_t t = (int32_t)e->tick + (e->rsv ? 128 - (int32_t)e->rsv : (int32_t)(SEQ_STEP / 4));   /* (played: a bit early is its step) */
    if (!len) return 0;
    if (t < 0) t += (int32_t)len;
    return (int)((uint32_t)t % len / SEQ_STEP);
}

void seq_reshuffle(pl_pat_t *p, int from, int to)
{
    int32_t d = SEQ_STEP * to / 100 - SEQ_STEP * from / 100, len = (int32_t)PL_PAT_TICKS(p);
    uint32_t i;
    if (!d) return;
    for (i = 0; i < p->n; i++) {
        pl_ev_t *e = &p->ev[i];
        if (e->pad >= PL_NPAD || !e->rsv || !(seq_home(p, e) & 1)) continue;
        e->tick = (uint32_t)(((int32_t)e->tick + d + len) % len);
        e->rsv = (uint16_t)((int32_t)e->rsv + d);
    }
    sort(p);
}

uint32_t seq_count(const pl_pat_t *p, int pad)
{
    uint32_t i, k = 0;
    if (pad < 0) return p->n;
    for (i = 0; i < p->n; i++) k += p->ev[i].pad == pad;
    return k;
}
