/* PADLOOP: the stream reader (strm.h, pl.h).  The disk task (ui/disk.c) calls pl_strm_service: one card read for the
 * slot whose ring holds the least, in the voice's play order.
 *
 * The card (OPTIMIZATIONS.md 6): a read is one cluster (PL_SS_RB) at a cluster boundary of the file, whole sectors;
 * FatFs never reads across a cluster, and a fast-seek map makes a seek read nothing (ui/sfile.c).  The int16 values
 * come byte-swapped by the SD receive loop (sd_read_le16).  A forward read at a cluster boundary goes straight into
 * the ring (z lines the reads up at index 0 or the middle); the first read after a jump, and every read going down,
 * go through one buffer (a reverse copy).
 *
 * The play order (the engine's whole-sample voice, in frames): the first pass [a, b) up, or down from b - 1 with
 * REVERSE; LOOP then [l, b) again the same way; forward and back turns at the ends with the end frame twice (b - 1,
 * b - 1 / l, l), between l and b - 1.  A play that ends is followed by PL_PADF zero frames (the interpolation's).
 * Our files only (16-bit, data_off a multiple of the frame): a frame never straddles a sector. */
#include <string.h>
#include "strm.h"
#include "plsec.h"

pl_ss_t pl_ss[PL_STREAMS] PL_FAST;        /* SRAM: the render reads them every block */
void (*pl_ss_kick)(void);

static pl_read_fn rd_fn;
static uint32_t (*us_fn)(void);
static int16_t *bounce;                   /* one read, 16-aligned */
static volatile uint8_t hold, busy;
static pl_strm_stats_t ss;

void pl_strm_setup(void *mem, pl_read_fn rd, uint32_t (*us)(void))
{
    uint32_t i;
    rd_fn = rd;
    us_fn = us;
    for (i = 0; i < PL_STREAMS; i++) {
        pl_ss[i].want = 0;
        pl_ss[i].state = SS_FREE;
        pl_ss[i].ring = mem ? (int16_t *)((uint8_t *)mem + i * PL_SS_SLOT) : 0;
    }
    bounce = mem ? (int16_t *)((uint8_t *)mem + PL_STREAMS * PL_SS_SLOT) : 0;
}

int pl_strm_ready(void) { return bounce != 0; }
void pl_strm_kick(void (*fn)(void)) { pl_ss_kick = fn; }
void pl_strm_stats(pl_strm_stats_t *s) { *s = ss; }

void pl_strm_hold(int on) { hold = (uint8_t)(on != 0); }
int pl_strm_busy(void) { return busy; }
int pl_strm_active(void) { return ss.active; }

/* slots still on s; held (the reader stopped), the ones let go are set free here */
int pl_strm_uses(const pl_smp_t *s)
{
    int i, n = 0;
    for (i = 0; i < PL_STREAMS; i++) {
        pl_ss_t *d = &pl_ss[i];
        if (d->smp != s || (!d->want && d->state == SS_FREE)) continue;
        if (!d->want && (hold || !bounce)) { d->state = SS_FREE; continue; }
        n++;
    }
    return n;
}

static uint32_t now(void) { return us_fn ? us_fn() : 0; }

/* storage frames [si, si + n) were written (no wrap): the guard's copy of them */
static void guard(pl_ss_t *d, uint32_t si, uint32_t n)
{
    uint32_t ch = d->ch, e;
    if (si >= PL_SS_GUARD) return;
    e = si + n < PL_SS_GUARD ? si + n : PL_SS_GUARD;
    memcpy(d->ring + (d->mask + 1u + si) * ch, d->ring + si * ch, (e - si) * ch * 2u);
}

/* n frames (src: up, or down from src with rev) to ring frames [wr, wr + n) */
static void put(pl_ss_t *d, const int16_t *src, uint32_t n, int rev)
{
    uint32_t ch = d->ch, rf = d->mask + 1u, si = (d->z + d->wr) & d->mask, k, part;
    for (part = 0; n; part++) {
        k = rf - si < n ? rf - si : n;
        if (!src)
            memset(d->ring + si * ch, 0, k * ch * 2u);
        else if (!rev) {
            memcpy(d->ring + si * ch, src, k * ch * 2u);
            src += k * ch;
        } else if (ch == 2) {
            uint32_t *o = (uint32_t *)(void *)(d->ring + si * 2u), i;
            const uint32_t *p = (const uint32_t *)(const void *)src;
            for (i = 0; i < k; i++) o[i] = *p--;
            src = (const int16_t *)(const void *)p;
        } else {
            int16_t *o = d->ring + si;
            uint32_t i;
            for (i = 0; i < k; i++) o[i] = *src--;
        }
        guard(d, si, k);
        n -= k;
        si = 0;
    }
}

/* the end of a run: where the play goes on; 0 = it ends */
static int turn(pl_ss_t *d)
{
    if (!d->loopm) return 0;
    if (d->dir > 0) {
        if (d->loopm == PL_LOOP_PP) { d->dir = -1; d->x = d->b - 1; d->lo = d->l; }
        else d->x = d->l;
    } else {
        if (d->loopm == PL_LOOP_PP) { d->dir = 1; d->x = d->lo; }
        else { d->x = d->b - 1; d->lo = d->l; }
    }
    return 1;
}

static void start(pl_ss_t *d)
{
    uint32_t fb = d->ch * 2u, rbf = PL_SS_RB / fb, byte, n0;
    d->eof = 0;
    d->lo = d->a;
    d->z = 0;
    if (d->rev0) {
        d->dir = -1;
        d->x = d->b - 1 - (int32_t)d->skip;
    } else {
        d->dir = 1;
        d->x = d->a + (int32_t)d->skip;
        byte = d->smp->data_off + (uint32_t)d->x * fb;
        n0 = (PL_SS_RB - (byte & (PL_SS_RB - 1u))) / fb;   /* the first read's frames: the next ones line up */
        d->z = (rbf - n0 % rbf) % rbf;
    }
}

static void fill(pl_ss_t *d)
{
    const pl_smp_t *s = d->smp;
    uint32_t fb = d->ch * 2u, n, byte, a, len, t0, us;
    int32_t left = d->dir > 0 ? d->b - d->x : d->x - d->lo + 1;
    int got, direct = 0;
    const int16_t *src;
    if (left <= 0) {
        if (!turn(d)) {                   /* the end: zeros for the interpolation, then nothing */
            put(d, 0, PL_PADF, 0);
            __asm volatile("" ::: "memory");
            d->wr += PL_PADF;
            d->eof = 1;
            return;
        }
        left = d->dir > 0 ? d->b - d->x : d->x - d->lo + 1;
    }
    byte = s->data_off + (uint32_t)d->x * fb;
    a = byte & ~(PL_SS_RB - 1u);
    if (d->dir > 0) {                     /* up: from x to the cluster's end (or the run's) */
        uint32_t end = s->data_off + (uint32_t)d->b * fb, si = (d->z + d->wr) & d->mask;
        len = a + PL_SS_RB > end ? (end - a + 511u) & ~511u : PL_SS_RB;
        n = (a + len - byte) / fb;
        if (n > (uint32_t)left) n = (uint32_t)left;
        direct = byte == a && si + len / fb <= d->mask + 1u;
        t0 = now();
        got = rd_fn(s->fh, a, direct ? (void *)(d->ring + si * d->ch) : (void *)bounce, len);
    } else {                              /* down: the cluster's start to x */
        uint32_t f0 = a > s->data_off ? (a - s->data_off) / fb : 0u;
        int32_t lo = d->lo > (int32_t)f0 ? d->lo : (int32_t)f0;
        len = (byte + fb - a + 511u) & ~511u;
        n = (uint32_t)(d->x - lo + 1);
        t0 = now();
        got = rd_fn(s->fh, a, bounce, len);
    }
    us = now() - t0;
    if (got != (int)len) { ss.errors++; d->eof = 1; return; }
    ss.reads++;
    ss.kbytes += len >> 10;
    ss.rd_us += us;
    if (us > ss.max_us) ss.max_us = us;
    src = (const int16_t *)(const void *)((const uint8_t *)bounce + (byte - a));
    if (direct) {
        guard(d, (d->z + d->wr) & d->mask, n);
        ss.direct++;
    } else {
        put(d, src, n, d->dir < 0);
        ss.bounced++;
    }
    d->x += d->dir > 0 ? (int32_t)n : -(int32_t)n;
    __asm volatile("" ::: "memory");      /* the frames before the count */
    d->wr += n;
}

int pl_strm_service(void)
{
    pl_ss_t *best = 0;
    uint32_t best_have = 0;
    int i, act = 0;
    if (!bounce) return 0;
    busy = 1;                             /* (before hold: pl_strm_hold waits for it) */
    if (hold) { busy = 0; return 0; }
    for (i = 0; i < PL_STREAMS; i++) {
        pl_ss_t *d = &pl_ss[i];
        uint32_t have;
        if (d->state == SS_RUN && !d->want) d->state = SS_FREE;
        if (d->want && d->state == SS_FREE) {
            start(d);
            __asm volatile("" ::: "memory");
            d->state = SS_RUN;
        }
        if (d->state != SS_RUN) continue;
        act++;
        have = d->wr - d->rd;
        if (d->eof || d->mask + 1u - have < PL_SS_RB / (d->ch * 2u)) continue;   /* (room for a whole read) */
        if (!best || have < best_have) { best = d; best_have = have; }
    }
    ss.active = (uint8_t)act;
    if (act > ss.peak) ss.peak = (uint8_t)act;
    if (best) fill(best);
    busy = 0;
    return best != 0;
}
