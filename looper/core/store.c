/* SPDX-License-Identifier: MIT
 * LOOPER: the disk task's part (lp.h): one block (32 KB) a step, the most urgent first:
 *   a take coming in: its next whole block to its file, before the input comes round to that slot again
 *   a take closed: its end crossfaded with what came in before its start (the seam), the rest written
 *   a loop longer than its memory: the next block of its round, ahead of the play position
 *   a loop being loaded, or to be swapped in: its first blocks (all of them when they fit)
 * The audio task may come in between any two instructions here: a block counts once it is whole, and only if the round
 * it was read for is still the one that plays (gen / fgen). */
#include "lp.h"
#include "lpsec.h"
#include "cfint.h"

#define T lp_t
#define G lp_e
INL void barrier(void) { __asm volatile("" ::: "memory"); }
#define NEVER 0x7fffffff

static uint32_t slot_of(const lp_ply_t *p, uint32_t b) { return b < p->own ? b : LP_HEAD + (b - LP_HEAD) % p->ring; }   /* a take's */
static uint32_t frames_of(const lp_ply_t *p, uint32_t b)
{
    uint32_t left = p->len - b * LP_BFR;
    return left < LP_BFR ? left : LP_BFR;
}

/* the loop's end faded into the frames that came in before its start (p->lead of them), so frame len - 1 leads into
 * frame 0.  In the
 * slots: the take's last blocks are still there (a stop keeps at most a quarter of a beat past the end) */
static void seam(lp_trk_t *t)
{
    uint32_t len = t->tlen, lead = t->p->lead, i, first = (len - lead) >> LP_BSH, k;
#if CF_EMAC
    uint32_t m = cf_emac_frac();
#endif
    for (i = 0; i < lead; i++) {
        uint32_t f = len - lead + i;
        const int16_t *p = t->p->pre + 2u * (LP_PRE - lead + i);
        int16_t *d = lp_at(t->p, slot_of(t->p, f >> LP_BSH)) + 2u * (f & (LP_BFR - 1u));
        int32_t up = (int32_t)(i * (32768u / LP_SEAM)), dn = 32767 - up;
        if (i >= LP_SEAM) *(int32_t *)(void *)d = *(const int32_t *)(const void *)p;
        else for (k = 0; k < 2; k++) d[k] = (int16_t)cf_sat16(cf_q15(d[k], dn) + cf_q15(p[k], up));
    }
#if CF_EMAC
    cf_emac_restore(m);
#endif
    if (t->done > first) t->done = first;  /* (those blocks again) */
}

/* the disk task's side of a round: as the audio task asked it last, and never behind the play position */
static void resync(lp_ply_t *p)
{
    uint32_t g, s;
    if (p->fgen != p->gen) {
        g = p->gen;
        barrier();
        p->fill = 0;
        p->nb = p->sb;
        barrier();
        p->fgen = g;
    }
    for (s = p->seq; (int32_t)(s - p->fill) > 0;) {   /* (late: the blocks already passed are not read) */
        p->nb = p->nb + 1u < p->nblk ? p->nb + 1u : LP_HEAD;
        barrier();
        p->fill++;
    }
}

/* output frames that n of p last */
static int32_t lasts(const lp_ply_t *p, int32_t n)
{
    uint32_t h, l, b = p->bar, o = G.bar_fr;
    if (b == o || !b || n <= 0) return n;
    cf_umul64((uint32_t)n, o, &h, &l);
    return (int32_t)cf_udiv64(h, l, b, 0);
}

/* frames before p, a loop that plays, needs the card */
static int stream(lp_ply_t *p, int32_t *left)
{
    uint32_t ahead = 0, ph, k = lp_lock();     /* (its round may be made another at any time: engine.c resize) */
    int more = 0, it = 0;
    if (!p->res && p->nblk > LP_HEAD && p->own > LP_HEAD) {
        resync(p);
        ahead = p->fill - p->seq;
        ph = p->ph;
        *left = (int32_t)(ahead * LP_BFR);
        if (p->cur_b >= 0) *left -= (int32_t)(ph & (LP_BFR - 1u));
        else if (ph < LP_HEAD * LP_BFR) *left += (int32_t)(LP_HEAD * LP_BFR - ph);
        more = ahead < p->ring;
        it = 1;
    }
    lp_unlock(k);
    if (it) *left = lasts(p, *left);
    if (more && ahead >= LP_MIN - LP_HEAD) *left = NEVER;   /* (the rest of a loop going into memory: after all the others) */
    return more;
}

/* frames before track i (LP_TR: the loop being swapped in) needs the card, and what for */
enum { J_NONE, J_PLAY, J_TAKE, J_TAIL, J_LOAD };
static int job(int i, int32_t *left)
{
    lp_trk_t *t = &T[i];
    lp_ply_t *p;
    uint8_t tk, st, g;
    int w;
    if (i == LP_TR) {
        if (!(p = lp_shadow(&w))) return J_NONE;
        if (p->ready) return stream(p, left) ? J_PLAY : J_NONE;
        *left = NEVER - 1;
        return J_LOAD;
    }
    p = t->p;
    tk = t->tk, st = t->st, g = t->tgen;
    if (t->dgen != g) {                    /* it started, or started again (a block on its way was the last start's) */
        t->done = 0;
        barrier();
        t->dgen = g;
    }
    if (tk == TK_REC) {
        uint32_t n = t->n, lim = t->done > LP_HEAD ? t->done + p->ring : p->own;
        if ((n >> LP_BSH) <= t->done) return J_NONE;
        if (G.wait && (n >> LP_BSH) + 6u < p->own + G.mem_more) return J_NONE;   /* (it may start again: from memory while it fits) */
        *left = (int32_t)(lim * LP_BFR - n);
        return J_TAKE;
    }
    if (tk == TK_TAIL) {
        uint32_t ph = p->ph;
        *left = p->res ? NEVER - 2 : ph < LP_HEAD * LP_BFR ? (int32_t)(LP_HEAD * LP_BFR - ph) : 0;
        if (!t->patched && *left > (int32_t)LP_BFR) *left = (int32_t)LP_BFR;   /* (the seam before its end plays) */
        return J_TAIL;
    }
    if (st == LP_LOAD && !p->ready) {
        *left = NEVER - 1;
        return J_LOAD;
    }
    return st == LP_LOOP && stream(p, left) ? J_PLAY : J_NONE;
}

int32_t lp_disk_slack(void)
{
    int32_t best = NEVER, l;
    int i;
    for (i = 0; i < LP_TR; i++) {
        lp_trk_t *t = &T[i];
        l = NEVER;
        if (t->tk == TK_REC || t->tk == TK_TAIL || (t->st == LP_LOOP && !t->p->res)) job(i, &l);
        if (l < best) best = l;
    }
    return best;
}

/* p's block n is about to be read into: nobody gets it till that is over, whatever becomes of p (engine.c get) */
static int16_t *into_block(const lp_ply_t *p, uint32_t n) { G.io_b = p->map[n]; return lp_at(p, n); }
static void blank(int16_t *d, uint32_t n) { int32_t *w = (int32_t *)(void *)d; while (n--) *w++ = 0; }

int lp_disk_step(const lp_io_t *io)
{
    int i, best = -1, what = J_NONE, r;
    int32_t bl = NEVER;
    lp_trk_t *t;
    lp_ply_t *p;
    uint32_t b, g, n, k;
    int16_t *d;
    for (i = 0; i <= LP_TR; i++) {
        int32_t l = NEVER - 1;
        int w = job(i, &l);
        if (w == J_NONE) continue;
        if ((w == J_TAKE || (w == J_TAIL && T[i].patched && T[i].done < T[i].p->nblk)) && !io->wr_ok(i)) continue;
        if (w == J_PLAY && G.run && i < LP_TR && l < G.min_left) G.min_left = l;
        if (best < 0 || l < bl) best = i, bl = l, what = w;
    }
    if (best < 0) return 0;
    if (best < LP_TR) p = T[best].p;
    else if (!(p = lp_shadow(&best))) return 1;   /* (it took its track's place just now) */
    t = &T[best];
    switch (what) {
    case J_TAIL:
        if (!t->patched) {
            seam(t);
            t->patched = 1;
            return 1;
        }
        if (t->done >= p->nblk) {
            barrier();
            t->tk = TK_DONE;
            G.share = 1;                   /* (its memory is not only its own any more) */
            return 1;
        }
        /* fall through */
    case J_TAKE:
        b = t->done;
        n = what == J_TAIL ? frames_of(p, b) : LP_BFR;
        r = io->wr(best, b, lp_at(p, slot_of(p, b)), n);
        if (r) G.io_err++;
        G.wr_n++;
        barrier();
        t->done = b + 1u;
        return 1;
    case J_PLAY:
        k = lp_lock();
        g = p->gen;
        b = p->nb;
        n = LP_HEAD + p->fill % p->ring;
        if (p->res || p->fgen != g || b >= p->nblk || n >= p->own) { lp_unlock(k); return 1; }   /* (cleared, or all of it here, just now) */
        d = into_block(p, n);
        lp_unlock(k);
        n = frames_of(p, b);
        r = n <= LP_BFR ? io->rd(best, p, b, d, n) : -1;
        if (r) G.io_err++, blank(d, LP_BFR);
        G.rd_n++;
        k = lp_lock();
        G.io_b = LP_MAXMEM;
        if (p->gen == g) {
            p->nb = b + 1u < p->nblk ? b + 1u : LP_HEAD;
            p->fill++;
            if (p->own >= p->nblk && p->fill - p->seq >= p->nblk - LP_HEAD) G.share = 1;   /* all of it is in memory */
        }
        lp_unlock(k);
        return 1;
    case J_LOAD:
        k = lp_lock();
        g = p->gen;
        b = p->ld_b;
        n = p->res ? p->nblk : LP_HEAD;
        if (p->own < n) { lp_unlock(k); return 0; }
        d = b < n ? into_block(p, b) : 0;
        lp_unlock(k);
        if (b < n) {
            r = io->rd(best, p, b, d, frames_of(p, b));
            if (r) G.io_err++, blank(d, LP_BFR);
            G.rd_n++;
            G.io_b = LP_MAXMEM;
            if (p->gen != g) return 1;     /* (asked for another meanwhile: from its first block) */
            if (!b && !r && io->lead) io->lead(best, p);
            p->ld_b = ++b;
        }
        if (b >= n && p->gen == g) {
            barrier();
            p->ready = 1;
        }
        return 1;
    }
    return 0;
}

void lp_take_saved(int i)
{
    if (T[i].tk == TK_DONE) T[i].tk = TK_NONE;
}
