/* SPDX-License-Identifier: MIT
 * LOOPER: the audio task's part (lp.h): the transport, the tracks, the take coming in, the monitor, the click.
 *
 * lp_render  the commands, then pieces of at most LP_BLK frames cut at the beats (so a take starts, a loop closes and
 *            the cycle wraps on their exact frame, whatever the block): each track's frames of the piece become spans
 *            (cut at the loop's end and at the card's blocks); then the spans are mixed, dry and send, by the kernel's
 *            stereo EMAC loops (mixspan.h: 1:1, or between two frames at another tempo) from SRAM, where DMA3 brings each
 *            one while the one before is mixed.
 * lp_input   the pair with its gains, no DC, as recorded: into the monitor's ring and into the take.
 * lp_post    the click and the master level, straight into the converter's words. */
#include <string.h>
#include "lp.h"
#include "lpsec.h"
#include "cfint.h"
#include "tune.h"
#include "mixspan.h"
#include "dsplib.h"
#include "silence.h"
#include "mfx.h"
#include "mfxcf.h"

#ifndef AUDIO_PACKED
#define AUDIO_PACKED 2
#endif

lp_trk_t lp_t[LP_TR] LP_FAST;
lp_eng_t lp_e LP_FAST;
static lp_ply_t ply[LP_PLY] LP_FAST;
#define T lp_t
#define G lp_e

/* ------------------------------------------------------------------ small helpers */
INL int32_t iabs(int32_t x) { return x < 0 ? -x : x; }
INL uint32_t umin(uint32_t a, uint32_t b) { return a < b ? a : b; }
INL void zero32(int32_t *d, uint32_t n) { while (n--) *d++ = 0; }
INL void copy32(int32_t *d, const int32_t *s, uint32_t n) { while (n--) *d++ = *s++; }
INL void barrier(void) { __asm volatile("" ::: "memory"); }

static void (*kick_fn)(void) LP_FAST;
void lp_kick(void (*fn)(void)) { kick_fn = fn; }
INL void kick(void) { if (kick_fn) kick_fn(); }
static uint32_t (*lock_fn)(void);
static void (*unlock_fn)(uint32_t);
void lp_locks(uint32_t (*lock)(void), void (*unlock)(uint32_t)) { lock_fn = lock, unlock_fn = unlock; }
uint32_t lp_lock(void) { uint32_t s = lock_fn ? lock_fn() : 0; barrier(); return s; }
void lp_unlock(uint32_t s) { barrier(); if (unlock_fn) unlock_fn(s); }

/* ------------------------------------------------------------------ the windows by DMA */
static struct {
    lp_pf_start_fn start;
    lp_pf_wait_fn wait;
    int16_t *buf[2];
    uint32_t cap;
} pf LP_FAST;
void lp_prefetch(lp_pf_start_fn start, lp_pf_wait_fn wait, int16_t *b0, int16_t *b1, uint32_t cap)
{
    pf.start = 0;
    barrier();
    pf.wait = wait, pf.buf[0] = b0, pf.buf[1] = b1, pf.cap = cap;
    barrier();
    pf.start = start;
}

/* ------------------------------------------------------------------ a call's spans */
#define NSPAN 72u                          /* 8 tracks x a call's pieces (a beat, a start) x a loop's end, a block's edge */
typedef struct {
    const int16_t *src;                    /* 0: ed */
    uint16_t at, n;
    uint32_t fr, step;                     /* 16.16: the place of the first from src on, what a frame moves */
    int32_t g[4], dg[4];                   /* dry L R, send L R: Q31 before the first frame, their steps */
    int16_t ed[4];                         /* two frames that are not side by side in memory: a block's edge, the loop's end */
    uint32_t next;                         /* the next one to the same place: NSPAN none */
} span_t;
static span_t sp[NSPAN] LP_S1H;
static struct { uint8_t first, last; } bus[LP_TR + 1] LP_FAST;   /* where they go: 0 the mix, 1 + t track t's insert */
static uint32_t nsp LP_FAST;
static uint8_t sp_send LP_FAST;            /* one of them has a send */
#define NPC 8u
static uint32_t pc[NPC] LP_FAST, npc LP_FAST;   /* the call's pieces, their frames: the inserts' gains move by the same steps */

/* ------------------------------------------------------------------ the input's ring, the click */
#define IN_RING   1024u                    /* frames: the monitor's, and the threshold's look back */
#define IN_PIECE  64u
#define IN_MARGIN 24
#define IN_LAG0   384u
#define IN_MEAS   (LP_SR / 4u)
#define IN_WIN    LP_SR
#define DC_SH     11                       /* 3.4 Hz */
static struct { const int16_t *x; se_ring_t *ring; uint32_t n, pos; int32_t g; volatile uint8_t on, stop; } pv;
static int16_t *hist;                      /* the last LP_HIST frames of input (SDRAM), and each 64's peak */
static uint16_t env[LP_HIST / IN_PIECE] LP_S1H;
static int16_t in_ring[2 * IN_RING + 2] LP_S1;   /* (the mixing loop looks one frame past its last) */
static int16_t stg[2 * IN_PIECE] LP_S1H;
static int16_t line[2 * IN_PIECE + 16] LP_S1H;
static uint32_t in_w LP_FAST;
static int32_t dc[2] LP_FAST;
enum { MO_OFF, MO_MEASURE, MO_RUN };
static struct { uint32_t r, t; int32_t worst, jump, g[4]; uint8_t st; } mo LP_FAST;
static struct { int8_t cap; uint8_t r, w, q[4]; } cq LP_FAST;     /* the take coming in, the next ones */

/* the tracks' inserts (insfx.c) */
static struct { uint8_t type, on; volatile uint8_t rq; int16_t v[MFX_NPAR]; uint32_t age; } ins[LP_TR];   /* lp_insert's; rq: to be worked out */
static struct {
    int32_t ig;                            /* its loop's level into it, Q31: it plays or not */
    uint32_t alone, quiet;                 /* frames with nothing coming in; of them with nothing coming out */
    uint32_t join;                         /* just loaded: it has not sounded yet */
} iv[LP_TR] LP_FAST;
static uint32_t insm LP_FAST;              /* the ones that run in this call, a bit each */
static struct { uint32_t beat, inc, bar, hot, stamp; } ic LP_FAST;   /* their clock; lp_busy's count */
static int32_t ibus[2 * LP_BLK] LP_S1X, iscr[MFXR_SCRATCH / 4u] LP_S1X;
#define ONE 0x7fffffff
#define XF  (ONE / 2048)                   /* two loops into the same insert, crossfaded: 46 ms */

/* the loop being swapped in: read (the disk task), then run along silent until it is all there, then faded in */
enum { SW_NONE, SW_LOAD, SW_RUN, SW_FADE };
static struct {
    lp_ply_t *volatile p;                  /* always one that no track has */
    volatile uint8_t st, rq;               /* rq: asked, not begun */
    uint8_t t;
    uint32_t ok;                           /* pieces in a row with all of it there */
    uint32_t go;                           /* enough: the fade from the next call on */
    int32_t cur[4], xf;                    /* xf: XF's, both into the insert */
    uint32_t len, bars, id;                /* OP_SWAP's */
} sh LP_FAST;

/* the tempo's changes, for the input, that comes in later: from output frame f on, bars of `bar` frames */
#define TVN 32u
static struct { uint8_t r, w; uint32_t bar; struct { uint32_t f, bar; } q[TVN]; } tv;

#define CK_N 1323u                         /* 30 ms */
static int16_t ck_pcm[2][CK_N];
static struct { const int16_t *p; uint32_t left; int32_t at; uint8_t acc; } ck LP_FAST;

/* the blocks nobody has; everybody's (a byte read a span: the SDRAM will do) */
static uint8_t blk_free[LP_MAXMEM], blk_map[LP_PLY][LP_MAXMEM];

/* ------------------------------------------------------------------ commands */
#define CMDN 32u
static struct { volatile uint8_t w, r; uint8_t op[CMDN], arg[CMDN]; } cmd LP_FAST;
int lp_cmd(int op, int arg)
{
    uint8_t w = cmd.w;
    if ((uint8_t)(w - cmd.r) >= CMDN) return -1;
    cmd.op[w % CMDN] = (uint8_t)op;
    cmd.arg[w % CMDN] = (uint8_t)arg;
    barrier();
    cmd.w = (uint8_t)(w + 1);
    return 0;
}

/* ------------------------------------------------------------------ set-up (UI) */
void lp_init(int16_t *mem, uint32_t n, int16_t *pre)
{
    uint32_t i, k;
    memset(T, 0, sizeof lp_t);
    memset(&G, 0, sizeof G);
    memset(&mo, 0, sizeof mo);
    memset(&cq, 0, sizeof cq);
    memset(&cmd, 0, sizeof cmd);
    memset(in_ring, 0, sizeof in_ring);
    memset(stg, 0, sizeof stg);
    memset(line, 0, sizeof line);
    memset(sp, 0, sizeof sp);
    memset(&ck, 0, sizeof ck);
    memset(&pv, 0, sizeof pv);
    memset(env, 0, sizeof env);
    memset(ply, 0, sizeof ply);
    memset(&sh, 0, sizeof sh);
    memset(&tv, 0, sizeof tv);
    memset(ins, 0, sizeof ins);
    memset(iv, 0, sizeof iv);
    memset(&ic, 0, sizeof ic);
    mfxr_init(iscr);
    hist = pre + LP_PLY * LP_PRESTR * 2u;
    memset(hist, 0, LP_HIST * 4u);
    dc[0] = dc[1] = 0;
    in_w = 0;
    nsp = 0;
    cq.cap = -1;
    ck.at = -1;
    if (n > LP_MAXMEM) n = LP_MAXMEM;
    G.mem = mem;
    G.mem_n = G.mem_free = n;
    for (i = 0; i < n; i++) blk_free[i] = (uint8_t)(n - 1u - i);
    G.io_b = LP_MAXMEM;
    G.master = 32767;
    G.io_lat = LP_IOLAT;
    tn_init();
    G.in_gain[0] = G.in_gain[1] = 1 << 27;
    G.mon_g = 0x7fff0000;
    G.click_g = 12000;
    G.click = CLICK_ON;
    G.countin = 1;
    G.monitor = MON_AUTO;
    G.armed = G.rec = -1;
    G.min_left = 0x7fffffff;
    for (i = 0; i < LP_PLY; i++) {
        lp_ply_t *p = &ply[i];
        p->no = (uint8_t)i;
        p->map = blk_map[i];
        p->ring = 1;
        p->pre = pre + i * LP_PRESTR * 2u;
        p->lead = LP_SEAM;
        p->cur_b = -1;
        p->next_b = p->sb = p->nb = LP_HEAD;
        if (i < LP_TR) T[i].p = p, T[i].maxb = LP_MAXBARS;
        else sh.p = p;
    }
    for (i = 0; i < 2; i++)                /* the click: 1 kHz; the first beat 2 kHz and louder */
        for (k = 0; k < CK_N; k++) {
            int32_t env = (int32_t)(CK_N - k) * 32767 / (int32_t)CK_N, s;
            env = env * env >> 15;
            s = dsp_sin(k * (i ? 2000u : 1000u) * (0xffffffffu / LP_SR));
            ck_pcm[i][k] = (int16_t)((s * env >> 15) * (i ? 4 : 2) / 4);
        }
    lp_tempo(1200, 4);
}

uint32_t lp_more_mem(int16_t *mem, uint32_t bytes)
{
    uint32_t d = (uint32_t)((uintptr_t)mem - (uintptr_t)G.mem), b = (d + LP_BBYTES - 1u) / LP_BBYTES, k = 0;
    for (; b < LP_MAXMEM && (b + 1u) * LP_BBYTES <= d + bytes; b++, k++) blk_free[G.mem_free++] = (uint8_t)b;
    G.mem_n += k;
    return k;
}

uint32_t lp_bar_frames(uint32_t bpm10, uint32_t beats) { return (LP_SR * 600u * beats + bpm10 / 2u) / bpm10; }

uint32_t lp_fit_bars(uint32_t frames, uint32_t bar)
{
    uint32_t n = frames / bar, b = n ? 1 : 0;
    while (b && b * 2u <= n && b < LP_MAXBARS) b <<= 1;
    return b;
}

int lp_empty(void)
{
    int i;
    if (G.rec >= 0) return 0;
    for (i = 0; i < LP_TR; i++)
        if (T[i].st != LP_EMPTY || T[i].tk != TK_NONE) return 0;
    return 1;
}

#define POSMAX (1u << 30)                  /* pos never goes over it: a loop of hours at a very slow tempo */
static int fits(uint32_t bar) { return G.cyc_bars <= POSMAX / bar && (G.bar < 0 || (uint32_t)G.bar < POSMAX / bar); }

static volatile struct { uint32_t bar_fr, beats, bpm10; volatile uint8_t on; } tq;
int lp_tempo(uint32_t bpm10, uint32_t beats)
{
    if (bpm10 < LP_BPM_MIN) bpm10 = LP_BPM_MIN;
    if (bpm10 > LP_BPM_MAX) bpm10 = LP_BPM_MAX;
    if (beats < 1) beats = 1;
    if (beats > LP_MAXBEATS) beats = LP_MAXBEATS;
    if (G.bar_fr && ((beats != (tq.on ? tq.beats : G.beats) && !lp_empty()) || !fits(lp_bar_frames(bpm10, beats)))) return -1;
    tq.on = 0;
    barrier();
    tq.bar_fr = lp_bar_frames(bpm10, beats), tq.beats = beats, tq.bpm10 = bpm10;
    barrier();
    tq.on = 1;
    if (!G.bar_fr) {                       /* (the first: lp_init, no audio yet) */
        uint32_t i;
        tv.bar = G.bar_fr = tq.bar_fr, G.beats = beats, G.bpm10 = bpm10;
        G.max_bars = lp_fit_bars(LP_MAXFR, G.bar_fr);
        for (i = 0; i <= beats; i++) G.beat_at[i] = i * G.bar_fr / beats;
        tq.on = 0;
    }
    return 0;
}

/* level (v / 127)^2, the pan a balance, the send after the fader */
void lp_gains(int t, int vol, int pan, int send)
{
    int32_t v = vol * vol * 2 + vol * vol / 32, s = send * send * 2 + send * send / 32, l, r, g[4];
    int i, p = pan - 64;
    if (v > 32767) v = 32767;
    if (s > 32767) s = 32767;
    if (p > 0 && p < 2) p = 0;             /* (the knob's centre) */
    l = p > 0 ? v * (63 - p) / 63 : v;
    r = p < 0 ? v * (64 + p) / 64 : v;
    g[0] = l, g[1] = r, g[2] = l * s >> 15, g[3] = r * s >> 15;
    for (i = 0; i < 4; i++) T[t].tgt[i] = T[t].mute ? 0 : g[i] << 16;
}

int lp_load(int t, uint32_t id, uint32_t len, uint32_t bars)
{
    if (T[t].tk != TK_NONE || !len || G.rec == t) return -1;
    T[t].new_id = id;
    T[t].new_len = len;
    T[t].new_bars = (uint16_t)bars;
    return lp_cmd(OP_LOAD, t);
}
void lp_insert(int t, int type, int on, const int16_t *v)
{
    int i;
    for (i = 0; i < MFX_NPAR; i++) ins[t].v[i] = v[i];
    if (on && !ins[t].on) ins[t].age = ++ic.stamp;
    ins[t].type = (uint8_t)type;
    ins[t].on = on && type;
    barrier();
    ins[t].rq = 1;
    if (G.ins_cut) {                       /* (there may be room now) */
        for (i = 0; i < LP_TR; i++) if (G.ins_cut >> i & 1u) ins[i].rq = 1;
        G.ins_cut = 0;
    }
}
uint32_t lp_ins_need(int t) { return mfxr_need(t); }
uint32_t lp_ins_have(int t) { return mfxr_have(t); }
void lp_ins_mem(int t, void *mem, uint32_t bytes) { mfxr_mem(t, mem, bytes); }

int lp_swapping(void) { return sh.st != SW_NONE || sh.rq; }
int lp_swap(int t, uint32_t id, uint32_t len, uint32_t bars)
{
    if (lp_swapping() || !len || !bars) return -1;
    sh.id = id, sh.len = len, sh.bars = bars;
    barrier();
    sh.rq = 1;
    if (!lp_cmd(OP_SWAP, t)) return 0;
    sh.rq = 0;
    return -1;
}
lp_ply_t *lp_shadow(int *t)
{
    if (sh.st == SW_NONE) return 0;
    *t = sh.t;
    return sh.p;
}

/* ------------------------------------------------------------------ the transport */
/* the ring's blocks from b on, asked of the disk task */
static LP_HOT void round_at(lp_ply_t *p, uint32_t b)
{
    p->sb = b;
    p->seq = 0;
    p->gen++;
    kick();
}

static LP_HOT void rewind_trk(lp_trk_t *t)
{
    lp_ply_t *p = t->p;
    if (t->st == LP_LOOP && !p->res && (p->cur_b >= 0 || p->next_b != LP_HEAD)) round_at(p, LP_HEAD);
    p->cur_b = -1;
    p->next_b = LP_HEAD;
    p->ph = p->fr = 0;
}

/* its frames an output frame, at this tempo (up to 2^-32 more: a bar's last place is never before its end) */
static LP_COOL void rate(lp_ply_t *p)
{
    uint32_t r;
    if (!p->bar) return;
    p->ri = p->bar / G.bar_fr;
    p->rf = cf_udiv64(p->bar % G.bar_fr, 0, G.bar_fr, &r);
    if (r && !++p->rf) p->ri++;
}

#define NOWHERE 0x40000000u                /* p->ph: where the bar says, at once */
/* p becomes the loop in file id: nothing of it in memory yet */
static LP_COOL void now_is(lp_ply_t *p, uint32_t id, uint32_t len, uint32_t bars)
{
    p->id = id;
    p->wet = id & LP_WET ? 1 : 0;
    p->len = len;
    p->bars = (uint16_t)bars;
    p->bar = bars ? len / bars : 0;
    p->nblk = (len + LP_BFR - 1u) >> LP_BSH;
    p->res = 0;                            /* (its memory: share, before this call ends) */
    G.share = 1;
    p->lead = LP_SEAM;
    p->cur_b = -1;
    p->next_b = p->sb = LP_HEAD;
    p->seq = 0;
    p->ready = 0;
    p->ld_b = 0;
    p->ph = NOWHERE;
    p->fr = 0;
    rate(p);
    p->gen++;                              /* (a block of another on its way: not this one's) */
}

/* ------------------------------------------------------------------ the blocks: whose they are (the audio task's work, all of it) */
static LP_COOL void give(lp_ply_t *p, uint32_t n)      /* p keeps n */
{
    while (p->own > n) blk_free[G.mem_free++] = p->map[--p->own];
}
static LP_COOL void get(lp_ply_t *p, uint32_t n)       /* p has n.  Not the one the card's driver may still be writing to, for whom had it */
{
    while (p->own < n) {
        uint32_t i = G.mem_free;
        while (i && blk_free[i - 1u] == G.io_b) i--;
        if (!i) return;
        p->map[p->own++] = blk_free[i - 1u];
        blk_free[i - 1u] = blk_free[--G.mem_free];
    }
}
INL void owns(lp_ply_t *p) { p->ring = p->own > LP_HEAD ? p->own - LP_HEAD : 1u; }

/* the blocks of p's round in memory, from the one playing (or the next to) on */
static LP_COOL uint32_t live(const lp_ply_t *p)
{
    int32_t n = p->fgen == p->gen ? (int32_t)(p->fill - p->seq) : 0;
    return n > 0 ? umin((uint32_t)n, p->nblk - LP_HEAD) : 0;
}
/* p, a loop longer than LP_HEAD that plays or may at once, with n blocks: what is in memory from its place on stays, and
 * with all of it there it is a loop in memory (res) */
static LP_COOL void resize(lp_ply_t *p, uint32_t n)
{
    static uint8_t m[LP_MAXMEM];
    uint32_t r = p->nblk - LP_HEAD, cur, have, k = p->own - LP_HEAD, j, b;
    if (p->res) {                          /* (its round is not kept while it is) */
        b = p->ph < p->len ? p->ph >> LP_BSH : 0;
        p->cur_b = b < LP_HEAD ? -1 : (int32_t)b;
        p->next_b = b >= LP_HEAD && b + 1u < p->nblk ? b + 1u : LP_HEAD;
    }
    cur = p->cur_b >= 0 ? (uint32_t)p->cur_b : p->next_b;
    if (p->res) {
        have = r;
        for (j = 0, b = cur; j < r; j++) m[j] = p->map[b], b = b + 1u < p->nblk ? b + 1u : LP_HEAD;
        for (; j < k; j++) m[j] = p->map[LP_HEAD + j];
    } else {
        have = live(p);
        for (j = 0, b = p->seq % p->ring; j < k; j++) m[j] = p->map[LP_HEAD + b], b = b + 1u < k ? b + 1u : 0;
    }
    for (j = 0; j < k; j++) p->map[LP_HEAD + j] = m[j];
    give(p, n);
    get(p, n);
    owns(p);
    if (have > p->ring) have = p->ring;
    p->res = have >= r;
    if (p->res) {                          /* each block in its place */
        for (j = 0; j < r; j++) m[j] = p->map[LP_HEAD + j];
        for (j = 0, b = cur; j < r; j++) p->map[b] = m[j], b = b + 1u < p->nblk ? b + 1u : LP_HEAD;
        p->cur_b = -1;
        p->next_b = LP_HEAD;
        have = 0;
        cur = LP_HEAD;
    }
    p->seq = 0;
    p->sb = cur;
    p->fill = have;
    p->nb = LP_HEAD + (cur - LP_HEAD + have) % r;
    p->fgen = ++p->gen;
}

static LP_COOL void takes_more(void)       /* what is over LP_MIN for each of them, the takes cannot give back */
{
    uint32_t i, n = LP_MINMEM;
    for (i = 0; i < LP_TR; i++)
        if ((T[i].tk == TK_REC || T[i].tk == TK_TAIL) && T[i].p->own > LP_MIN) n += T[i].p->own - LP_MIN;
    G.mem_more = n < G.mem_n ? umin(G.mem_n - n, G.mem_free) : 0;
}

/* Who has how many.  A take what it has got, a loop up to LP_MIN, an armed track and a take about to begin LP_MIN, and up to
 * LP_GOOD; then whole loops, the shortest first: each spares the card the same, and more of them fit; then the others up to
 * LP_GOOD.  Those that give, before those that
 * get.  Always enough: only takes hold what they cannot give, and takes_more leaves everybody else LP_MIN */
static LP_COOL void share(void)
{
    struct { lp_ply_t *p; uint32_t want, key; } w[LP_PLY];
    uint32_t left = G.mem_n - 1u, i, j, in = 0;
    G.share = 0;
    for (i = 0; i < LP_PLY; i++) {
        lp_trk_t *t = i < LP_TR ? &T[i] : 0;
        lp_ply_t *p = w[i].p = t ? t->p : sh.p;
        uint32_t n = umin(p->nblk, LP_MIN);
        w[i].key = 0;
        if (t ? t->st == LP_EMPTY : sh.st == SW_NONE) n = 0;
        else if (t && !t->rel && (t->tk == TK_REC || t->tk == TK_TAIL)) {
            if (t->st == LP_REC && !t->n) {
                n = LP_MIN;
                in |= 1u << i;
                for (j = 0; j < LP_MIN && j < p->own; j++)   /* (what is on its way from the card for the loop before: last) */
                    if (p->map[j] == G.io_b) { p->map[j] = p->map[p->own - 1u]; p->map[p->own - 1u] = (uint8_t)G.io_b; break; }
            } else n = p->own;
        } else if (p->nblk > LP_MIN)       /* (as long as each other: the one that is there stays; one about to go does not) */
            w[i].key = p->nblk << 2 | (p->own < p->nblk) | (t && sh.st != SW_NONE && sh.t == i ? 2u : 0);
        if (t && G.armed == (int)i && n <= LP_MIN) n = LP_MIN, in |= 1u << i;
        w[i].want = n;
        left -= umin(n, left);
    }
    for (i = 0; i < LP_TR; i++) if (in >> i & 1u) j = umin(left, LP_GOOD - LP_MIN), w[i].want += j, left -= j;
    for (;;) {
        for (i = 0, j = LP_PLY; i < LP_PLY; i++) if (w[i].key && (j == LP_PLY || w[i].key < w[j].key)) j = i;
        if (j == LP_PLY || w[j].p->nblk - w[j].want > left) break;
        left -= w[j].p->nblk - w[j].want;
        w[j].want = w[j].p->nblk;
        w[j].key = 0;
    }
    for (j = LP_MIN; j < LP_GOOD; j++)
        for (i = 0; i < LP_PLY; i++) if (left && w[i].key && w[i].want == j && w[i].want < w[i].p->nblk) w[i].want++, left--;
    for (j = 0; j < 2; j++)
        for (i = 0; i < LP_PLY; i++) {
            lp_ply_t *p = w[i].p;
            uint32_t n = w[i].want;
            int plays = i < LP_TR ? T[i].st == LP_LOOP || (T[i].st == LP_LOAD && p->ready) : sh.st != SW_NONE && p->ready;
            if (n < p->own ? j : !j) continue;
            if (!plays || (p->res && n >= p->nblk) || p->nblk <= LP_HEAD) {
                give(p, n);
                get(p, n);
                owns(p);
                if (!plays) p->res = p->nblk && p->nblk <= umin(n, LP_MIN);   /* (a longer one: its first blocks, the others as it plays) */
            } else if (n != p->own || live(p) >= p->nblk - LP_HEAD) resize(p, n);
        }
    takes_more();
    kick();
}
/* one more for a take */
static LP_COOL void more_take(lp_ply_t *p)
{
    if (!G.mem_more) return;
    get(p, p->own + 1u);
    owns(p);
    takes_more();
}

static LP_COOL void cycle(void)            /* the longest loop, and pos inside it */
{
    uint32_t i, c = 0, b = 0;
    for (i = 0; i < LP_TR; i++)
        if (T[i].st == LP_LOOP && !T[i].rel && T[i].p->bars > b) b = T[i].p->bars;
    G.cyc = c = b * G.bar_fr;
    G.cyc_bars = b;
    if (c && G.rec < 0 && G.pos >= (int32_t)c) {
        uint32_t m = (uint32_t)G.pos / c;
        G.pos -= (int32_t)(m * c);
        G.bar -= (int32_t)(m * b);
    }
}

static LP_COOL void released(lp_trk_t *t)  /* faded out: what it was asked to become */
{
    uint8_t st = (uint8_t)(t->rel - 1);
    t->rel = 0;
    if (st == LP_LOAD) now_is(t->p, t->new_id, t->new_len, t->new_bars);
    else now_is(t->p, 0, 0, 0);
    barrier();
    t->st = st;
    cycle();
    if (st == LP_LOAD) kick();
}
static LP_COOL void release(lp_trk_t *t, int st)
{
    if (sh.st != SW_NONE && t == &T[sh.t]) sh.st = SW_NONE, sh.p->gen++, G.share = 1;   /* (what was to take its place: not any more) */
    t->rel = (uint8_t)(st + 1);
    if (!G.run || t->st != LP_LOOP) released(t);
}

/* track i starts from nothing: its loop's level, or what goes into its insert (which may still ring) */
static LP_COOL void from_zero(int i)
{
    if (insm >> i & 1u) iv[i].ig = 0;
    else T[i].cur[0] = T[i].cur[1] = T[i].cur[2] = T[i].cur[3] = 0;
}

static LP_COOL void swap_in(int i)         /* OP_SWAP */
{
    lp_trk_t *t = &T[i];
    if (sh.rq && sh.st == SW_NONE && t->st == LP_LOOP && t->tk == TK_NONE && !t->rel) {
        now_is(sh.p, sh.id, sh.len, sh.bars);
        sh.cur[0] = sh.cur[1] = sh.cur[2] = sh.cur[3] = 0;
        sh.t = (uint8_t)i;
        sh.ok = sh.go = 0;
        sh.xf = 0;
        barrier();
        sh.st = SW_LOAD;
        kick();
    }
    sh.rq = 0;
}
static LP_COOL void swapped(void)          /* the track is the new one's, the old one's memory the next one's */
{
    lp_trk_t *t = &T[sh.t];
    lp_ply_t *old = t->p;
    int j, into = insm >> sh.t & 1u && !sh.p->wet;
    if (!into || old->wet)                 /* (both into the insert: its gains stay) */
        for (j = 0; j < 4; j++) t->cur[j] = sh.cur[j];
    if (into) iv[sh.t].ig = G.run ? ONE : 0;
    ins[sh.t].rq = 1;
    t->p = sh.p;
    old->gen++;
    sh.p = old;
    barrier();
    sh.st = SW_NONE;
    G.share = 1;
    if (!G.run) rewind_trk(t);
    G.swaps++;
    cycle();
}

INL uint32_t room_bars(const lp_trk_t *t) { return umin(t->maxb, lp_fit_bars(LP_MAXFR, t->tb)); }
INL void close_at(lp_trk_t *t, uint32_t bars) { t->tbars = bars; t->tlen = bars * t->tb; }

/* output frames: how early for a bar 1 still counts as on it */
INL uint32_t grace(void) { return G.bar_fr / (4u * G.beats); }

/* the take's bar 1 is the frame rendered now */
static LP_COOL void take_from_here(lp_trk_t *t)
{
    t->a = G.now;
    t->tb = G.bar_fr;
    close_at(t, G.rec_bars ? umin(G.rec_bars, room_bars(t)) : 0);
    t->n = 0;
    t->tgen++;
    t->patched = 0;
    t->pre_n = 0;
    t->p->lead = LP_SEAM;
    G.rec_pos = G.pos;
    G.rec_bar = G.bar;
}

/* waiting for the threshold: how early a hit still belongs to the bar 1 after it (t->pre has it whole) */
#define EARLY (LP_PRE - LP_SEAM - 2u * IN_PIECE)

/* waiting for the threshold: the frames from one bar 1 the take could have to the next */
static LP_COOL uint32_t span(void)
{
    uint32_t l = T[G.rec].tbars;
    return (!G.cyc ? 1u : l && l < G.cyc_bars ? l : G.cyc_bars) * G.bar_fr;
}

static LP_COOL void start_rec(void)
{
    lp_trk_t *t = &T[G.armed];
    if (t->tk != TK_NONE || t->st == LP_LOAD) return;   /* (its last take still on its way to the card: the
                                                                     * next bar 1) */
    G.wait = G.thr && G.run && t->st == LP_EMPTY && !(G.hit_on && (int32_t)(G.hit + EARLY - G.now) >= 0);
    G.hit_on = 0;
    if (t->st == LP_LOOP) release(t, LP_REC);   /* (the loop it replaces fades out in this piece; the input is written
                                                 * over it ~500 frames later) */
    else {
        t->st = LP_REC;
        G.share = 1;
        from_zero(G.armed);
    }
    G.pos = 0;
    G.bar = 0;
    take_from_here(t);
    barrier();
    t->tk = TK_REC;
    cq.q[cq.w++ & 3u] = (uint8_t)G.armed;
    G.rec = G.armed;
    G.armed = -1;
    G.closing = G.stop_after = 0;
}

/* nothing over the threshold since its bar 1: its bar 1 is this one */
static LP_COOL void wait_on(void)
{
    lp_trk_t *t = &T[G.rec];
    if (!G.cyc) G.pos = 0, G.bar = 0;
    else if (G.pos >= (int32_t)G.cyc) G.pos -= (int32_t)G.cyc, G.bar -= (int32_t)G.cyc_bars;
    take_from_here(t);
    if (G.hit_on && (int32_t)(G.hit + EARLY - t->a) >= 0) G.wait = 0;
    G.hit_on = 0;
}

static LP_COOL void close_rec(void)        /* it plays from here: its first blocks are in memory */
{
    lp_trk_t *t = &T[G.rec];
    uint32_t lead = t->p->lead;
    now_is(t->p, 0, t->tlen, t->tbars);
    while (t->p->own < t->p->nblk && t->n <= t->p->own << LP_BSH) {   /* (its last frames are still to come in) */
        uint32_t k = t->p->own;
        more_take(t->p);
        if (t->p->own == k) break;
    }
    t->p->res = t->p->nblk <= t->p->own && t->n <= t->p->own << LP_BSH;   /* (it has not gone round) */
    t->p->lead = (uint16_t)lead;
    t->st = LP_LOOP;
    kick();
    G.rec = -1;
    G.closing = G.stop_after = 0;
    G.snap_ = 1;
    G.takes++;
    cycle();
}

static LP_COOL void drop_rec(void)
{
    lp_trk_t *t = &T[G.rec];
    if (!G.wait) G.aborted = (uint8_t)(G.rec + 1);
    G.wait = 0;
    t->tk = TK_NONE;
    t->rel = 0;
    now_is(t->p, 0, 0, 0);
    t->st = LP_EMPTY;
    G.rec = -1;
    G.closing = G.stop_after = 0;
    cycle();
}

/* the output frame the player hears now */
static LP_HOT uint32_t heard(void)
{
    return G.in_lock ? G.in_n + (uint32_t)G.in_off - (uint32_t)G.io_lat : G.now - 4u * LP_BLK;
}

uint32_t lp_pow2_bars(uint32_t x, uint32_t bar, uint32_t grace, uint32_t max)
{
    uint32_t b = 1;
    while (b < max && x > b * bar + grace) b <<= 1;
    return b;
}

static LP_COOL void finish(int key)        /* STOP or REC while a take comes in */
{
    lp_trk_t *t = &T[G.rec];
    int32_t x = G.pos - G.rec_pos - (int32_t)(G.now - heard());
    uint32_t bars;
    if (G.wait) { drop_rec(); G.stopping = (uint8_t)key; return; }
    if (G.closing) { if (key) G.stop_after = 1; return; }
    bars = lp_pow2_bars(x < 0 ? 0 : (uint32_t)x, G.bar_fr, grace(), room_bars(t));
    if (!t->tlen || bars < t->tbars) close_at(t, bars);
    G.closing = 1;
    if (G.pos - G.rec_pos >= (int32_t)(t->tbars * G.bar_fr)) close_rec();   /* (just past the bar: it keeps the bars before, plays from here) */
}

static int leads(int i) { return T[i].st == LP_LOOP && T[i].p->lead > LP_SEAM && !T[i].rel && G.armed != i; }
/* output frames that n of a loop with `bar` a bar last */
static LP_COOL uint32_t lasts(uint32_t n, uint32_t bar)
{
    uint32_t h, l;
    if (bar == G.bar_fr) return n;
    cf_umul64(n, G.bar_fr, &h, &l);
    return cf_udiv64(h, l, bar, 0);
}
INL uint32_t lead_out(const lp_ply_t *p) { return lasts(p->lead, p->bar); }
static LP_COOL uint32_t longest_lead(void)
{
    uint32_t i, l, m = 0;
    for (i = 0; i < LP_TR; i++) if (leads((int)i) && (l = lead_out(T[i].p)) > m) m = l;
    return m;
}

static LP_COOL void command(int op, int a)
{
    lp_trk_t *t = &T[a & (LP_TR - 1)];
    uint32_t i;
    switch (op) {
    case OP_PLAY:
        if (G.run) return;
        i = G.armed >= 0 ? G.countin : 0;
        G.bar = -(int32_t)i;
        G.pos = G.bar * (int32_t)G.bar_fr;
        G.rem = 0;
        G.beat = 0;
        G.tick_ = 1;
        G.snap_ = 1;
        G.run = 1;
        if (!i && (i = longest_lead())) {  /* a first hit from before bar 1: from its start */
            G.pos = -(int32_t)i;
            G.bar = -1;
            G.beat = G.beats - 1u;
            G.tick_ = 0;
            G.early = 1;
        }
        return;
    case OP_STOP:
        if (!G.run) return;
        if (G.rec >= 0) { finish(1); return; }
        if (G.thr) G.armed = -1;           /* (or the next sound would start it again) */
        G.stopping = 1;
        return;
    case OP_FINISH: if (G.rec >= 0) finish(0); return;
    case OP_ARM:
        if (G.wait) drop_rec();
        if (G.rec == a) return;
        G.armed = (int8_t)a;
        G.hit_on = 0;
        G.thr_from = G.in_n + LP_SR * 35u / 100u;   /* (the key itself, in the mics) */
        G.share = 1;
        kick();                            /* (its file made) */
        return;
    case OP_DISARM: G.armed = -1; G.share = 1; return;
    case OP_ABORT:  if (G.rec >= 0) drop_rec(); return;
    case OP_CLEAR:
        if (G.rec == a || t->tk != TK_NONE) return;
        if (t->st != LP_EMPTY) release(t, LP_EMPTY);
        return;
    case OP_LOAD:
        if (G.rec == a || t->tk != TK_NONE) return;
        release(t, LP_LOAD);
        return;
    case OP_SWAP: swap_in(a); return;
    }
}

/* another tempo, from the frame rendered now on: the place in the bar kept (what is less than a frame: rem), and with it
 * the loops', the take's */
static LP_COOL void retempo(void)
{
    uint32_t i, f = 0, h, l, o = G.bar_fr, b = tq.bar_fr, beats = tq.beats, same = beats == G.beats;
    tq.on = 0;
    if ((!same && !lp_empty()) || !fits(b)) return;
    G.bpm10 = tq.bpm10;
    if (same && b == o) return;
    if (G.run) {                           /* (a bar: 2^20 frames at most) */
        cf_umul64((uint32_t)(G.pos - G.bar * (int32_t)o) << 12 | G.rem, b, &h, &l);
        f = cf_udiv64(h, l, o, 0);
        G.rem = f & 4095u;
        f >>= 12;
    }
    G.bar_fr = b;
    G.beats = beats;
    G.max_bars = lp_fit_bars(LP_MAXFR, b);
    for (i = 0; i <= beats; i++) G.beat_at[i] = i * b / beats;
    if (!G.run) ;
    else if (!same) {
        for (G.beat = 0; G.beat + 1u < beats && f >= G.beat_at[G.beat + 1u]; G.beat++) ;
        if (f != G.beat_at[G.beat]) G.tick_ = 0;
    } else {                               /* (the same beat: on it, if it has not sounded yet) */
        h = G.beat_at[G.beat], l = G.beat_at[G.beat + 1u] - 1u;
        if (G.tick_ || f < h) f = h, G.rem = 0;
        if (f > l) f = l;
    }
    G.pos = G.bar * (int32_t)b + (int32_t)f;
    if (G.rec >= 0) G.rec_pos = G.rec_bar * (int32_t)b;
    G.cyc = G.cyc_bars * b;
    for (i = 0; i < LP_PLY; i++) rate(&ply[i]);
    if ((uint8_t)(tv.w - tv.r) >= TVN) tv.w--;   /* (more than the input is behind: the last one counts) */
    tv.q[tv.w % TVN].f = G.now;
    tv.q[tv.w % TVN].bar = b;
    tv.w++;
    kick();                                /* (an armed track's file for the new bars) */
}

static LP_COOL void on_bar(void)
{
    if (G.pos < 0) return;                 /* the count-in */
    if (G.rec >= 0) {
        lp_trk_t *t = &T[G.rec];
        if (G.wait) {
            if (G.pos - G.rec_pos >= (int32_t)span()) wait_on();
            return;
        }
        if (!t->tlen && (uint32_t)(G.bar - G.rec_bar) + 1u >= room_bars(t)) close_at(t, room_bars(t));
        if (t->tlen && G.bar - G.rec_bar >= (int32_t)t->tbars) {
            int stop = G.stop_after;
            close_rec();
            if (stop) { G.stopping = 1; return; }
        }
    }
    if (G.rec >= 0) return;
    if (G.cyc && G.pos >= (int32_t)G.cyc) G.pos -= (int32_t)G.cyc, G.bar -= (int32_t)G.cyc_bars;
    if (G.armed >= 0 && (!G.pos || !G.cyc)) start_rec();
    else if (!G.cyc && G.bar >= 64) G.pos = 0, G.bar = 0;   /* (the metronome alone) */
}

static LP_HOT void on_beat(uint32_t at)
{
    int say;
    if (!G.beat) on_bar();
    if (G.stopping) return;
    say = G.click == CLICK_ON || (G.click == CLICK_REC && (G.pos < 0 || G.rec >= 0 || G.armed >= 0));
    if (say) ck.at = (int32_t)at, ck.acc = !G.beat;
}

/* ------------------------------------------------------------------ the tracks' spans */
/* where frame ph of p is in memory, and the frames from there in one piece; 0: not read yet */
static LP_HOT const int16_t *src_at(lp_ply_t *p, uint32_t ph, uint32_t *room)
{
    uint32_t b = ph >> LP_BSH, off = ph & (LP_BFR - 1u), r = LP_BFR - off, slot = b;
    if (p->len - ph < r) r = p->len - ph;
    *room = r;
    if (p->res) return lp_at(p, b) + 2u * off;
    if (b < LP_HEAD) {
        if (p->cur_b >= 0) p->cur_b = -1, p->seq++, kick();
    } else {
        if ((int32_t)b != p->cur_b) {
            if (p->cur_b >= 0) p->cur_b = -1, p->seq++, kick();
            if (b != p->next_b) round_at(p, b);   /* (it came in here: a loop loaded or closed on the way) */
            p->cur_b = (int32_t)b;
            p->next_b = b + 1u < p->nblk ? b + 1u : LP_HEAD;
        }
        if (p->fgen != p->gen || (int32_t)(p->fill - p->seq) <= 0) return 0;
        slot = LP_HEAD + p->seq % p->ring;
    }
    return lp_at(p, slot) + 2u * off;
}
/* the frame after ph, the last one in its piece of memory (src_at has just been there); 0: not read yet */
static LP_COOL const int16_t *after(const lp_ply_t *p, uint32_t ph)
{
    uint32_t b = (ph + 1u) >> LP_BSH, q;
    if (ph + 1u >= p->len) return lp_at(p, 0);
    if (p->res || b < LP_HEAD) return lp_at(p, b) + 2u * ((ph + 1u) & (LP_BFR - 1u));
    q = p->cur_b >= 0 ? p->seq + 1u : p->seq;
    if (p->fgen != p->gen || p->next_b != b || (int32_t)(p->fill - q) <= 0) return 0;
    return lp_at(p, LP_HEAD + q % p->ring);
}

INL span_t *span_add(uint32_t to, const int16_t *src, uint32_t at, uint32_t n, const int32_t *g, const int32_t *dg, uint32_t off)
{
    span_t *s;
    int j;
    if (nsp >= NSPAN) return 0;
    if (bus[to].first == NSPAN) bus[to].first = (uint8_t)nsp;
    else sp[bus[to].last].next = nsp;
    bus[to].last = (uint8_t)nsp;
    s = &sp[nsp++];
    s->next = NSPAN;
    s->src = src, s->at = (uint16_t)at, s->n = (uint16_t)n;
    s->fr = 0, s->step = 0x10000u;
    for (j = 0; j < 4; j++) s->g[j] = g[j] + dg[j] * (int32_t)off, s->dg[j] = dg[j];
    if (s->g[2] | s->g[3] | s->dg[2] | s->dg[3]) sp_send = 1;
    return s;
}
/* the frames, of n, that a window of SRAM has room for at this step */
#define WINFR 480u
INL uint32_t win_n(uint32_t fr, uint32_t step, uint32_t n)
{
    return ((fr + (n - 1u) * step) >> 16) + 2u <= WINFR ? n : ((WINFR - 3u) << 16) / step;
}

/* the gains over k frames towards tg: a quarter of the way a piece (fader steps, mutes), or all of it.  0 = silent */
static LP_HOT int ramp(int32_t *cur, const int32_t *tg, uint32_t k, int fast, int32_t *g, int32_t *dg)
{
    int32_t any = 0;
    int j;
    for (j = 0; j < 4; j++) {
        int32_t c = cur[j], d = tg[j] - c;
        g[j] = c;
        dg[j] = 0;
        if (d) {
            if (!fast && iabs(d) > 1 << 22) {
                dg[j] = (d >> 2) / (int32_t)k;
                cur[j] = c + dg[j] * (int32_t)k;
            } else {
                dg[j] = d / (int32_t)k;
                cur[j] = tg[j];
            }
        }
        any |= c | d;
    }
    return any != 0;
}

/* k frames of p, the ones pos is at, into spans.  Where it goes to: the place the bar gives for the piece's end; it gets there
 * from where it was by an even step (its samples as they are, when that is one a frame).  The frames it did not have */
static LP_HOT uint32_t play(lp_ply_t *p, uint32_t to, uint32_t at, uint32_t k, int on, const int32_t *g, const int32_t *dg)
{
    uint32_t ph = p->ph, fr = p->fr, in = (uint32_t)(G.pos - G.bar * (int32_t)G.bar_fr) + k, e, ef = 0, off = 0, room, m, step, miss = 0;
    int32_t d, x = (int32_t)(k * ((p->ri << 16) + (p->rf >> 16)));
    const int16_t *s;
    span_t *q;
    e = ((uint32_t)G.bar & (p->bars - 1u)) * p->bar;
    if (in >= G.bar_fr) e += p->bar;       /* (a piece ends with its bar, at most) */
    else {
        uint32_t h, l;
        cf_umul64(in, p->rf, &h, &l);
        e += in * p->ri + h;
        ef = l >> 16;
    }
    if (e < ph && ph - e > p->len >> 1 && ph < p->len) e += p->len;
    d = (int32_t)(((e - ph) << 16) + ef - fr);
    if ((uint32_t)(e - ph + 16u) > 4096u || iabs(d - x) > (int32_t)((p->ri + 2u) << 16) ||
        (fr && p->ri == 1u && !p->rf && iabs(d - x) < 256)) {   /* somewhere else: there at once (or at its tempo again: on its samples) */
        uint32_t o = (uint32_t)x >> 16, l = (uint32_t)x & 0xffffu;
        d = x;
        ph = e - o - (ef < l);
        fr = (ef - l) & 0xffffu;
        if ((int32_t)ph < 0) ph = fr = 0;
    }
    if (ph >= p->len) ph -= p->len;
    if (d == (int32_t)(k << 16) && !fr)
        while (off < k) {
            s = src_at(p, ph, &room);
            m = umin(room, k - off);
            if (!s) miss += m;
            else if (on) span_add(to, s, at + off, m, g, dg, off);
            off += m;
            ph += m;
            if (ph >= p->len) ph = 0;
        }
    else {
        step = d <= 0 ? 0 : k == LP_BLK ? (uint32_t)d >> 7 : (uint32_t)d / k;
        while (off < k) {
            uint32_t lim;                  /* the places before it have their next frame in this piece of memory */
            s = src_at(p, ph, &room);
            m = k - off;
            lim = ((room > 1u ? room - 1u : 1u) << 16) - fr;
            if ((m - 1u) * step >= lim) m = (lim + step - 1u) / step;
            m = win_n(fr, step, m);
            if (!s) miss += m;
            else if (on && (q = span_add(to, s, at + off, m, g, dg, off))) {
                q->fr = fr, q->step = step;
                if (room < 2u) {
                    const int16_t *a = after(p, ph);
                    q->ed[0] = s[0], q->ed[1] = s[1];
                    if (!a) a = s;
                    q->ed[2] = a[0], q->ed[3] = a[1];
                    q->src = 0;
                }
            }
            off += m;
            fr += m * step;
            ph += fr >> 16;
            fr &= 0xffffu;
            if (ph >= p->len) ph -= p->len;
        }
    }
    p->ph = ph;
    p->fr = fr;
    return miss;
}

static const int32_t zero[4] LP_FAST = { 0, 0, 0, 0 };
/* p with these gains into the mix.  A file at half its level (wet): twice the gain, or, over what a gain holds, twice */
static LP_HOT uint32_t direct(lp_ply_t *p, uint32_t at, uint32_t k, int on, int32_t *g, int32_t *dg)
{
    uint32_t a = nsp, b, i, miss;
    int j, two = 0;
    if (p->wet && on) {
        for (j = 0; j < 4; j++) two |= (g[j] | (g[j] + dg[j] * (int32_t)k)) >> 30;
        if (!two) for (j = 0; j < 4; j++) g[j] <<= 1, dg[j] <<= 1;
    }
    miss = play(p, 0, at, k, on, g, dg);
    for (b = nsp, i = a; two && i < b; i++) {
        span_t *q = span_add(0, sp[i].src, sp[i].at, sp[i].n, sp[i].g, sp[i].dg, 0);
        if (!q) break;
        q->fr = sp[i].fr, q->step = sp[i].step;
        for (j = 0; j < 4; j++) q->ed[j] = sp[i].ed[j];
    }
    return miss;
}
/* p into track i's insert, its level moved to `to` over the piece */
static LP_HOT uint32_t into(int i, lp_ply_t *p, uint32_t at, uint32_t k, int32_t from, int32_t to)
{
    int32_t g[4], dg[4];
    g[0] = g[1] = from, g[2] = g[3] = 0;
    dg[0] = dg[1] = (to - from) / (int32_t)k, dg[2] = dg[3] = 0;
    return play(p, (uint32_t)i + 1u, at, k, (from | to) != 0, g, dg);
}
INL int32_t xf_next(uint32_t k) { return sh.xf > ONE - XF * (int32_t)k ? ONE : sh.xf + XF * (int32_t)k; }

/* a loop that comes in on its way: a whole block of it, or more, there past its place */
static LP_COOL int is_there(const lp_ply_t *p)
{
    int32_t a = p->fgen == p->gen ? (int32_t)(p->fill - p->seq) : 0;
    if (p->res) return 1;
    return p->ph < LP_HEAD * LP_BFR ? (p->ph >> LP_BSH) + 1u < LP_HEAD || a > 0 : a > 1;
}
static LP_HOT void track(int i, uint32_t at, uint32_t k, int fast)
{
    lp_trk_t *t = &T[i];
    int32_t g[4], dg[4];
    int out = t->rel || G.stopping, fade = sh.st == SW_FADE && i == sh.t, on;
    uint32_t miss;
    if (iv[i].join) {                      /* (silent till then; then faded in) */
        if (is_there(t->p)) iv[i].join = 0;
        else { from_zero(i); play(t->p, 0, at, k, 0, zero, zero); return; }
    }
    if (insm >> i & 1u && !t->p->wet) {    /* (what comes out of it has the track's gains: ins_out) */
        int32_t to = out ? 0 : fade && !sh.p->wet ? ONE - xf_next(k) : ONE;
        miss = into(i, t->p, at, k, iv[i].ig, to);
        iv[i].ig = to;
    } else {
        on = ramp(t->cur, out || fade ? zero : t->tgt, k, fast || out, g, dg);
        miss = direct(t->p, at, k, on, g, dg);
    }
    if (miss) G.under++, G.under_tr |= (uint8_t)(1u << i);
}

/* the one being swapped in: silent until a good while of it is there, then faded in while the track's is faded out */
static LP_HOT1 void shadow(uint32_t at, uint32_t k)
{
    lp_trk_t *t = &T[sh.t];
    lp_ply_t *p = sh.p;
    int32_t g[4], dg[4];
    int in = insm >> sh.t & 1u && !p->wet, fade = sh.st == SW_FADE;
    uint32_t miss, pieces = 4;
    if (in && t->p->wet) {                 /* out of a file with the effect in it: the insert gets the loop a while before */
        miss = into(sh.t, p, at, k, ONE, G.stopping ? 0 : ONE);
        pieces = mfxr_need(sh.t) ? 1024 : 512;   /* (3 s for what echoes, 1.5 s) */
    } else if (in) {
        int32_t to = G.stopping ? 0 : fade ? xf_next(k) : 0;
        miss = into(sh.t, p, at, k, sh.xf, to);
        sh.xf = to;
    } else miss = direct(p, at, k, ramp(sh.cur, fade && !G.stopping ? t->tgt : zero, k, G.stopping, g, dg), g, dg);
    if (sh.st == SW_RUN) {
        if (miss || (!p->res && (p->fgen != p->gen || (int32_t)(p->fill - p->seq) < 3))) sh.ok = 0;
        else if (++sh.ok >= pieces) sh.go = 1;   /* (from the next call on: its end of the fade and the insert's begin together) */
    } else {
        if (miss) G.under++, G.under_tr |= (uint8_t)(1u << sh.t);
        if (in && !t->p->wet ? sh.xf == ONE : !(t->cur[0] | t->cur[1] | t->cur[2] | t->cur[3])) swapped();
    }
}

/* what came in before a loop's bar 1, where it was played: p's frames before it, `left` output frames to go, x of them into
 * its lead.  Over the last frames of a take that has not closed yet, and before bar 1 when the loops start */
static LP_HOT1 void pre_roll(int i, const lp_ply_t *p, uint32_t left, uint32_t x, uint32_t at, uint32_t k)
{
    static const int32_t full[4] = { ONE, ONE, 0, 0 };
    uint32_t j, r = (p->ri << 16) + (p->rf >> 16), q = (LP_PRE << 16) - left * r, m, in = insm >> i & 1u && !p->wet, n = p->wet ? 2 : 1;
    const int32_t *to = in ? full : T[i].tgt;
    int32_t g[4], dg[4], any = 0;
    span_t *s;
    for (j = 0; j < 4; j++) {
        int32_t e;
        dg[j] = x < LP_SEAM ? to[j] / (int32_t)LP_SEAM : 0;
        g[j] = x < LP_SEAM ? dg[j] * (int32_t)x : to[j];
        e = x + k < LP_SEAM ? dg[j] * (int32_t)(x + k) : to[j];
        if (!in) T[i].cur[j] = e;
        else if (!j) iv[i].ig = e;
        any |= g[j] | dg[j];
    }
    for (j = 0; any && j < k; j += m, q += m * r) {
        uint32_t c;
        m = win_n(q & 0xffffu, r, k - j);
        for (c = 0; c < n; c++) {          /* (half its level: twice) */
            s = span_add(in ? (uint32_t)i + 1u : 0, p->pre + 2u * (q >> 16), at + j, m, g, dg, j);
            if (s) s->fr = q & 0xffffu, s->step = r;
        }
    }
}
/* a piece of k frames, x frames from a lead's start (negative: before it): cut where it starts and where it is all in */
INL uint32_t to_lead(int32_t x, uint32_t k)
{
    int32_t p = x < 0 ? -x : (int32_t)LP_SEAM - x;
    return p > 0 && (uint32_t)p < k ? (uint32_t)p : k;
}

/* the spans to one place into lr (and send), each brought into SRAM while the one before is mixed */
INL const int16_t *fetch(uint32_t i, uint32_t w)   /* (the 1:1 loop does not use the frame after its last) */
{
    const span_t *p = &sp[i];
    uint32_t n = p->step == 0x10000u && !p->fr ? p->n : ((p->fr + (p->n - 1u) * p->step) >> 16) + 2u;
    return pf.start && p->src ? pf.start(pf.buf[w & 1u], p->src, n * 4u) : p->src;
}
static LP_HOT void mix_spans(uint32_t to, int32_t *lr, int32_t *send)
{
    uint32_t i = bus[to].first, w = 0;
    const int16_t *s = i < NSPAN ? fetch(i, 0) : 0;
    while (i < NSPAN) {
        const span_t *p = &sp[i];
        const int16_t *src = p->src ? s : p->ed;
        mix_span_fn mix = p->step == 0x10000u && !p->fr ? mix_span_stereo_u : mix_span_stereo;
        if (pf.start && p->src) pf.wait();
        i = p->next;
        if (i < NSPAN) s = fetch(i, ++w);
        if (p->g[0] | p->g[1] | p->dg[0] | p->dg[1])
            mix(src, p->fr, p->step, lr + 2u * p->at, p->n, p->g[0], p->dg[0], p->g[1], p->dg[1]);
        if (send && (p->g[2] | p->g[3] | p->dg[2] | p->dg[3]))
            mix(src, p->fr, p->step, send + 2u * p->at, p->n, p->g[2], p->dg[2], p->g[3], p->dg[3]);
    }
}

/* ------------------------------------------------------------------ the inserts */
/* which of them run in this call; the words of the ones that changed (mfx.c: the parameters -> an algorithm's arguments) */
static LP_COOL void ins_words(int i)
{
    int wet = T[i].p->wet && !(sh.st >= SW_RUN && sh.t == i && !sh.p->wet), on = ins[i].on && !wet && !(G.ins_cut >> i & 1u);
    int16_t v[MFX_NPAR];
    int j;
    ins[i].rq = 0;                         /* (first: a change while it is read here comes again) */
    barrier();
    for (j = 0; j < MFX_NPAR; j++) v[j] = ins[i].v[j];
    mfx_wire(wet ? MFX_BYPASS : ins[i].type, on, v, mfxr_w + i * MFX_NW);   /* (off, it keeps its memory; not needed: not) */
    mfxr_new(i);
}
static LP_COOL void ins_change(uint32_t act)    /* some began, some have faded out */
{
    int i;
    for (i = 0; i < LP_TR; i++) {
        uint32_t b = 1u << i;
        if (!((act ^ insm) & b)) continue;
        if (act & b) {
            iv[i].ig = G.run && !G.stopping && G.pos >= 0 && T[i].st == LP_LOOP ? ONE : 0;
            iv[i].alone = iv[i].quiet = 0;
        } else if (!G.run) T[i].cur[0] = T[i].cur[1] = T[i].cur[2] = T[i].cur[3] = 0;
    }
    insm = act;
    G.ins_run = (uint8_t)act;
}
/* their clock: the beat at the call's first frame (2^32 = 48 of them), the frames a tick (96 a beat) */
static LP_COOL void ins_clock(uint32_t n)
{
    uint32_t h, l, b;
    if (ic.bar != G.bar_fr) {
        ic.bar = G.bar_fr;
        mfxr_w[MFX_W_FPT] = cf_udiv64(ic.bar >> 16, ic.bar << 16, G.beats * 96u, 0);
        ic.inc = cf_udiv64(G.beats, 0, 48u * ic.bar, 0);
    }
    if (G.run) {
        b = (uint32_t)(G.bar + 48 * 1024) % 48u * G.beats % 48u;
        cf_umul64((uint32_t)(G.pos - G.bar * (int32_t)G.bar_fr), G.beats, &h, &l);
        ic.beat = b * 89478485u + cf_udiv64(l, 0, 48u * ic.bar, 0);
    } else ic.beat += ic.inc * n;
    mfxr_w[MFX_W_BEAT] = ic.beat;
}

/* does track i's insert sound in this call: something goes in, or it still rings (8 s at most: some make a noise of their
 * own).  1: into its send too */
#define I_QUIET 256                        /* 24 bits: -90 dB */
INL int ins_rings(int i)
{
    if (bus[i + 1].first < NSPAN) { iv[i].alone = iv[i].quiet = 0; return 1; }
    return iv[i].quiet < LP_SR * 3u / 2u && (iv[i].alone < LP_SR * 8u || T[i].cur[0] | T[i].cur[1] | T[i].cur[2] | T[i].cur[3]);
}
/* track i's loop through its insert, with the track's gains into the mix */
static LP_HOT1 void ins_out(int i, int32_t *lr, int32_t *send, uint32_t n)
{
    lp_trk_t *t = &T[i];
    int sw = sh.st >= SW_RUN && sh.t == i, fade = sh.st == SW_FADE && sh.t == i;
    int32_t *cur = !t->p->wet ? t->cur : sw && !sh.p->wet ? sh.cur : 0, g[4], dg[4], pk = 0;
    const int32_t *to = !t->p->wet ? (fade && sh.p->wet) || iv[i].alone >= LP_SR * 8u ? zero : t->tgt : fade ? t->tgt : zero;
    const int32_t *x = ibus;
    uint32_t j, k, m;
    zero32(ibus, 2u * n);
    mix_spans((uint32_t)i + 1u, ibus, 0);
    mfxr_run(i, ibus, n);
    if (bus[i + 1].first == NSPAN) {
        for (j = 0; j < 2u * n; j++) { int32_t a = iabs(x[j]); if (a > pk) pk = a; }
        iv[i].alone += n;
        iv[i].quiet = pk < I_QUIET ? iv[i].quiet + n : 0;
    }
    if (!cur) return;
    for (k = 0; k < npc; k++, lr += 2u * m, send += send ? 2u * m : 0, x += 2u * m) {
        const int32_t *s = x;
        int32_t *d;
        m = pc[k];
        if (!ramp(cur, to, m, 0, g, dg)) continue;
        for (d = lr, j = m; j; j--, s += 2, d += 2) {
            int32_t l, r;
            g[0] += dg[0], g[1] += dg[1];
            cf_q31p(s[0], g[0], s[1], g[1], &l, &r);
            d[0] += l, d[1] += r;
        }
        if (!send || !(g[2] | g[3] | dg[2] | dg[3])) continue;
        for (s = x, d = send, j = m; j; j--, s += 2, d += 2) {
            int32_t l, r;
            g[2] += dg[2], g[3] += dg[3];
            cf_q31p(s[0], g[2], s[1], g[3], &l, &r);
            d[0] += l, d[1] += r;
        }
    }
}

/* The CPU's guard (audio task): the inserts take what they take, and over the block's time the output breaks; the card's
 * reads (16 % with every loop from it), the kernel and the input need the rest.  Over 11/16 of it for 90 ms (sooner when over
 * all of it) the last one turned on goes off, dry, and the UI says so */
void lp_busy(uint32_t part)
{
    int i, k = -1;
    if (part < 44u) { if (ic.hot) ic.hot--; return; }
    ic.hot += part >= 64u ? 4u : 1u;
    if (ic.hot < 32u) return;
    ic.hot = 0;
    for (i = 0; i < LP_TR; i++)
        if (insm >> i & 1u && ins[i].on && !(G.ins_cut >> i & 1u) && (k < 0 || (int32_t)(ins[i].age - ins[k].age) > 0)) k = i;
    if (k < 0) return;
    G.ins_cut |= (uint8_t)(1u << k);
    ins[k].rq = 1;
}

/* ------------------------------------------------------------------ the monitor (PADLOOP's: its lag measured) */
static LP_HOT void mo_restart(void)
{
    mo.r = in_w - IN_LAG0;
    mo.g[0] = mo.g[1] = mo.g[2] = mo.g[3] = 0;
    mo.jump = 0;
    mo.worst = 0x7fffffff;
    mo.t = 0;
    mo.st = MO_MEASURE;
}

/* n frames of the input into the mix; 0 = nothing */
static LP_HOT int monitor(int32_t *lr, int32_t *send, uint32_t n, int look)
{
    int want = G.monitor == MON_ON || (G.monitor == MON_AUTO && (G.armed >= 0 || G.rec >= 0)), on, j;
    int32_t avail, slack, tg[4], g[4], dg[4];
    uint32_t off, r, m;
    if (look) return mo.st != MO_OFF ? (mo.g[0] | mo.g[2] | (want ? 1 : 0)) != 0 : want;
    if (mo.st == MO_OFF) {
        if (!want) return 0;
        mo_restart();
    }
    if (!mo.g[0] && !mo.g[2]) {
        if (!want) { mo.st = MO_OFF; return 0; }
        if (mo.jump) {
            mo.r += (uint32_t)mo.jump;
            mo.jump = 0;
            mo.worst = 0x7fffffff;
            mo.t = 0;
        }
    }
    avail = (int32_t)(in_w - mo.r);
    slack = avail - (int32_t)n;
    if (slack < 0 || avail > (int32_t)IN_RING) {
        G.mon_cuts++;
        mo_restart();
        return 0;
    }
    if (slack < mo.worst) mo.worst = slack;
    mo.t += n;
    if (mo.t >= (mo.st == MO_MEASURE ? IN_MEAS : IN_WIN)) {
        if (mo.st == MO_MEASURE || mo.worst > IN_MARGIN + 64 || mo.worst < IN_MARGIN / 2) {
            mo.jump = mo.worst - IN_MARGIN;
            G.mon_jumps++;
            mo.st = MO_RUN;
        }
        mo.worst = 0x7fffffff;
        mo.t = 0;
    }
    want = want && mo.st == MO_RUN && !mo.jump;
    tg[0] = tg[1] = want ? G.mon_g : 0;
    tg[2] = tg[3] = want ? G.mon_send : 0;
    on = ramp(mo.g, tg, n, 0, g, dg);
    for (off = 0; on && off < n; off += m) {
        r = (mo.r + off) & (IN_RING - 1u);
        m = umin(IN_RING - r, n - off);
        for (j = 0; j < 4 && off; j++) g[j] += dg[j] * (int32_t)m;
        mix_span_stereo_u(in_ring + 2u * r, 0, 0x10000u, lr + 2u * off, m, g[0], dg[0], g[1], dg[1]);
        if (send) mix_span_stereo_u(in_ring + 2u * r, 0, 0x10000u, send + 2u * off, m, g[2], dg[2], g[3], dg[3]);
    }
    mo.r += n;
    return on;
}

/* ------------------------------------------------------------------ render */
static LP_HOT void loads_in(void)          /* the disk task has a loop's first blocks in memory */
{
    int i;
    for (i = 0; i < LP_TR; i++) {
        lp_trk_t *t = &T[i];
        if (t->st != LP_LOAD || !t->p->ready) continue;
        from_zero(i);
        ins[i].rq = 1;
        iv[i].join = 1;
        t->st = LP_LOOP;
        round_at(t->p, LP_HEAD);
        cycle();
    }
    if (sh.st == SW_LOAD && sh.p->ready) sh.st = SW_RUN, ins[sh.t].rq = 1;
    if (sh.st == SW_RUN && sh.go) sh.st = SW_FADE;
    if (sh.st >= SW_RUN && !G.run) swapped();
}

#define PV_G 0x60000000
void lp_preview(const int16_t *x, uint32_t n)
{
    if (!x) { pv.stop = 1; return; }
    pv.x = x, pv.ring = 0, pv.n = n, pv.pos = 0, pv.g = 0, pv.stop = 0;
    barrier();
    pv.on = 1;
}
int lp_previewing(void) { return pv.on; }
void lp_preview_ring(se_ring_t *r)
{
    if (!r) { pv.stop = 1; return; }
    pv.ring = r, pv.g = 0, pv.stop = 0;
    barrier();
    pv.on = 1;
}
static LP_COOL void preview_ring(uint32_t n)   /* what is written of it; run dry: silence until there is more */
{
    se_ring_t *q = pv.ring;
    uint32_t at, k;
    for (at = 0; at < n && pv.on; at += k) {
        uint32_t left = q->w - q->r, o = q->r & (q->n - 1u);
        int32_t g[4] = { 0 }, dg[4] = { 0 }, to;
        k = umin(umin(n - at, LP_BLK), umin(left, q->n - o));
        if (!k) { pv.g = 0; if (pv.stop) pv.on = 0; return; }
        to = pv.stop || left - k < LP_BLK ? 0 : PV_G;
        g[0] = g[1] = pv.g;
        dg[0] = dg[1] = (to - pv.g) / (int32_t)k;
        span_add(0, q->x + 2u * o, at, k, g, dg, 0);
        pv.g = to;
        q->r += k;
        if (pv.stop) pv.on = 0;
    }
}
static LP_COOL void preview(uint32_t n)
{
    uint32_t at, k;
    for (at = 0; at < n && pv.on; at += k) {
        int32_t g[4] = { 0 }, dg[4] = { 0 }, to;
        k = umin(umin(n - at, LP_BLK), pv.n - pv.pos);
        to = pv.stop || pv.n - pv.pos <= LP_BLK ? 0 : PV_G;
        g[0] = g[1] = pv.g;
        dg[0] = dg[1] = (to - pv.g) / (int32_t)k;
        span_add(0, pv.x + 2u * pv.pos, at, k, g, dg, 0);
        pv.g = to;
        pv.pos += k;
        if (!to) pv.on = 0;
    }
}

LP_HOT int lp_render(int32_t *lr, int32_t *send, uint32_t n)
{
    uint32_t at = 0, m, i, ring = 0;
    int snd, mon;
#if CF_EMAC
    m = cf_emac_frac();
#else
    m = 0;
#endif
    nsp = npc = 0;
    for (i = 0; i <= LP_TR; i++) bus[i].first = NSPAN;
    sp_send = 0;
    ck.at = -1;
    G.blocks++;
    if (tq.on) retempo();
    while (cmd.r != cmd.w) {
        command(cmd.op[cmd.r % CMDN], cmd.arg[cmd.r % CMDN]);
        cmd.r++;
    }
    loads_in();
    if (G.share) share();
    for (i = 0; i < LP_TR; i++) if (ins[i].rq) ins_words((int)i);
    if (mfxr_act != insm) ins_change(mfxr_act);
    if (insm) ins_clock(n);
    while (at < n) {
        uint32_t k = umin(n - at, LP_BLK), next = 0, lead = 0;
        int32_t left = -1;
        int fast;
        if (!G.run) {
            G.now += k;
            at += k;
            pc[npc++] = k;                 /* (128 frames, or a call's last) */
            continue;
        }
        if (G.tick_ && !G.stopping) { G.tick_ = 0; on_beat(at); }
        fast = G.snap_;
        if (!G.stopping) {
            next = (uint32_t)(G.bar * (int32_t)G.bar_fr + (int32_t)G.beat_at[G.beat + 1u] - G.pos);
            if (next < k) k = next;
            left = -1;                     /* frames to the end of the take coming in, when it is near */
            if (G.rec >= 0 && T[G.rec].tlen && !G.wait) {
                left = (int32_t)(T[G.rec].tbars * G.bar_fr) - (G.pos - G.rec_pos);
                if (left > (int32_t)(8u * LP_PRE)) left = -1;
                else lead = lasts(T[G.rec].p->lead, T[G.rec].tb), k = to_lead((int32_t)lead - left, k);
            }
            if (G.pos < 0)
                for (i = 0; i < LP_TR; i++) if (leads((int)i)) k = to_lead(G.pos + (int32_t)lead_out(T[i].p), k);
            if (fast && k > 32u) k = 32u;
        }
        if (G.pos >= 0) {
            for (i = 0; i < LP_TR; i++) {
                lp_trk_t *t = &T[i];
                if (t->st == LP_LOOP && t->p->len) {
                    track((int)i, at, k, fast);
                    if (t->rel) released(t);
                }
            }
            if (sh.st >= SW_RUN) shadow(at, k);
            if (left > 0 && (int32_t)lead >= left && T[G.rec].pre_n >= LP_PRE) {
                lp_ply_t *p = T[G.rec].p;
                p->bar = T[G.rec].tb;
                rate(p);
                pre_roll(G.rec, p, (uint32_t)left, lead - (uint32_t)left, at, k);
            }
        } else
            for (i = 0; i < LP_TR; i++) {
                int32_t x = leads((int)i) ? G.pos + (int32_t)lead_out(T[i].p) : -1;
                if (x >= 0) pre_roll((int)i, T[i].p, (uint32_t)-G.pos, (uint32_t)x, at, k);
            }
        G.snap_ = 0;
        if (npc < NPC) pc[npc++] = k;
        else pc[NPC - 1u] += k;
        at += k;
        G.now += k;
        if (G.stopping) {
            G.stopping = G.run = 0;
            G.pos = 0;
            G.rem = 0;
            G.bar = 0;
            G.beat = 0;
            for (i = 0; i < LP_TR; i++) rewind_trk(&T[i]);
            continue;
        }
        G.pos += (int32_t)k;
        if (G.pos >= 0) G.early = 0;
        if (k == next) {
            if (++G.beat >= G.beats) G.beat = 0, G.bar++;
            G.tick_ = 1;
        }
    }
    if (pv.on) { if (pv.ring) preview_ring(n); else preview(n); }
    if (G.share) share();                  /* (before the disk task and the input: what this call's spans read is as it was till it ends) */
    G.spans += nsp;
    mon = monitor(0, 0, n, 1);
    for (i = 0; i < LP_TR; i++)
        if (insm >> i & 1u && (ins_rings((int)i) || !(mfxr_w[i * MFX_NW] >> 16 & 1u))) {   /* (turned off while it slept: till it says so) */
            ring |= 1u << i;
            if (T[i].cur[2] | T[i].cur[3] | T[i].tgt[2] | T[i].tgt[3]) sp_send = 1;
        }
    snd = nsp || mon || ring;
    if (snd) {
        int s = send && !G.fx_insert && (sp_send || (mon && (G.mon_send || mo.g[2])));
        zero32(lr, 2u * n);
        if (s) zero32(send, 2u * n);
        mix_spans(0, lr, s ? send : 0);
        for (i = 0; ring >> i; i++) if (ring >> i & 1u) ins_out((int)i, lr, s ? send : 0, n);
        for (i = 0; mon && i < n; i += LP_BLK) {
            uint32_t k = umin(n - i, LP_BLK);
            monitor(lr + 2u * i, s ? send + 2u * i : 0, k, 0);
        }
        if (send && G.fx_insert) {         /* an insert effect: the whole mix through it, the dry muted */
            copy32(send, lr, 2u * n);
            zero32(lr, 2u * n);
            s = 1;
        }
        snd = s ? 1 : AUDIO_DRY;
    }
#if CF_EMAC
    cf_emac_restore(m);
#else
    (void)m;
#endif
    return snd;
}

/* ------------------------------------------------------------------ post: the click, the master level */
static LP_HOT void click(int32_t *lr, uint32_t n)
{
    uint32_t i, at = 0;
    int32_t g = G.click_g;
    const int16_t *p;
    if (ck.at >= 0) {
        at = (uint32_t)ck.at;
        ck.p = ck_pcm[ck.acc];
        ck.left = CK_N;
        ck.at = -1;
    }
    n = at < n ? umin(n - at, ck.left) : 0;
    p = ck.p;
    lr += 2u * at;
    for (i = 0; i < n; i++) {
        int32_t s = cf_q15((int32_t)*p++ << 8, g);
        *lr++ += s;
        *lr++ += s;
    }
    ck.p = p;
    ck.left -= n;
}

LP_HOT int lp_post(int32_t *lr, uint32_t *out, uint32_t n, int sound)
{
    int32_t g = G.master << 16;
    uint32_t i, m;
#ifdef DM_RTSTATS
    int32_t pk = G.out_pk;
#endif
    if (!sound) {
        if (ck.at < 0 && !ck.left) return 0;
        zero32(lr, 2u * n);
    }
#if CF_EMAC
    m = cf_emac_frac();
#else
    m = 0;
#endif
    if (ck.at >= 0 || ck.left) click(lr, n);
    for (i = 0; i < n; i++) {
        int32_t l, r;
        cf_q31p(lr[2 * i], g, lr[2 * i + 1], g, &l, &r);
#ifdef DM_RTSTATS
        if (iabs(l) >> 8 > pk) pk = iabs(l) >> 8;
        if (iabs(r) >> 8 > pk) pk = iabs(r) >> 8;
#endif
        if (out) out[i] = cf_pack_dac(l, r);
        else lr[2 * i] = l, lr[2 * i + 1] = r;
    }
#ifdef DM_RTSTATS
    G.out_pk = pk;
#endif
#if CF_EMAC
    cf_emac_restore(m);
#else
    (void)m;
#endif
    return out ? AUDIO_PACKED : 1;
}

/* ------------------------------------------------------------------ the input */
INL void put2(int16_t *d, int32_t l, int32_t r)
{
#if defined(__mcoldfire__)
    *(uint32_t *)(void *)d = cf_pack16(l, r);
#else
    d[0] = (int16_t)l, d[1] = (int16_t)r;
#endif
}

/* k frames (at most IN_PIECE) into the SDRAM by whole lines (OPTIMIZATIONS.md: a line 30 cycles, a long alone 18) */
static LP_HOT void put_lines(int16_t *dst, const int16_t *src, uint32_t k)
{
    uintptr_t d = (uintptr_t)dst, lo = d & ~(uintptr_t)15u, hi = (d + 4u * k + 15u) & ~(uintptr_t)15u;
    uint32_t off = (uint32_t)(d - lo) >> 2, n = (uint32_t)(hi - lo) >> 4;
    if (!k) return;
    if (off) cf_lines(line, (const void *)lo, 1);
    if ((d + 4u * k) & 15u) cf_lines(line + 8u * (n - 1u), (const void *)(hi - 16u), 1);
    copy32((int32_t *)(void *)line + off, (const int32_t *)(const void *)src, k);
    cf_lines((void *)lo, line, n);
}

/* a take's start: what came in before it, from the input's history, a little with each piece that comes in (hist holds
 * twice LP_PRE).  Then, where its first hit began: the first 64 frames that come 12 dB over the quietest before them and
 * within 24 dB of the loudest around bar 1.  Something that sounded all along has none: the seam alone */
static LP_COOL void before(lp_trk_t *t, uint32_t k)
{
    uint32_t n = t->pre_n, w = (t->pre_w - LP_PRE + n) & (LP_HIST - 1u), q = umin(umin(LP_PRE - n, 2u * k), LP_HIST - w);
    uint32_t e = t->pre_w / IN_PIECE, b, v, hi = 0, lo = 0xffffu;
    copy32((int32_t *)(void *)t->p->pre + n, (const int32_t *)(const void *)hist + w, q);
    n += q;
    if (n >= LP_PRE) {
        copy32((int32_t *)(void *)t->p->pre + LP_PRE, (const int32_t *)(const void *)lp_at(t->p, 0), 1);
        for (b = 0; b < EARLY / IN_PIECE + 16u; b++) {
            v = env[(e + 16u - b) & (LP_HIST / IN_PIECE - 1u)];
            if (v > hi) hi = v;
        }
        for (b = EARLY / IN_PIECE; b; b--) {
            v = env[(e - b) & (LP_HIST / IN_PIECE - 1u)];
            if (v > 128u && v > hi / 16u && v > 4u * lo) {
                t->p->lead = (uint16_t)umin(t->pre_w - (e - b) * IN_PIECE + IN_PIECE + LP_SEAM, LP_PRE);
                break;
            }
            if (v < lo) lo = v;
        }
        barrier();
    }
    t->pre_n = (uint16_t)n;
}

/* m frames into the take's blocks.  0: it is given up (the card is behind) */
static LP_HOT int store(lp_trk_t *t, const int16_t *s, uint32_t m)
{
    while (m) {
        uint32_t b = t->n >> LP_BSH, off = t->n & (LP_BFR - 1u), q = umin(m, LP_BFR - off), slot = b;
        if (b == t->p->own && !off) more_take(t->p);
        if (b >= t->p->own) {              /* (once round, always: b does not come to own again) */
            if (!off && b >= (t->dgen == t->tgen ? t->done : 0) + t->p->ring) {      /* the block it goes over is not on the card yet */
                G.err = LPE_SLOW;
                G.late++;
                if (G.rec == cq.cap) drop_rec();
                else {                                /* (closed: it plays already) */
                    G.aborted = (uint8_t)(cq.cap + 1);
                    t->tk = TK_NONE;
                    release(t, LP_EMPTY);
                }
                return 0;
            }
            slot = LP_HEAD + (b - LP_HEAD) % t->p->ring;
        }
        put_lines(lp_at(t->p, slot) + 2u * off, s, q);
        barrier();
        t->n += q;
        s += 2u * q;
        m -= q;
        if (off + q == LP_BFR) kick();
    }
    return 1;
}
INL uint32_t to_come(const lp_trk_t *t, uint32_t m)   /* of m frames, those that are still the take's */
{
    return t->tlen ? umin(t->tlen > t->n ? t->tlen - t->n : 0, m) : m;
}

/* the tempo has moved since the take began: its frames are where its own bars have them, read between the input's (the
 * piece s of k frames, the first heard with output frame h) */
static LP_COOL void vari(lp_trk_t *t, uint32_t h, const int16_t *s, uint32_t k)
{
    static int16_t y[2 * IN_PIECE];
    uint32_t n, m;
    do {
        m = to_come(t, IN_PIECE);
        for (n = 0; n < m; n++) {
            int32_t j = (int32_t)(t->xi - h);           /* (-1: the last one of the piece before) */
            uint32_t f = t->xf >> 17, x = t->xf + t->sf;
            const int16_t *a = j < 0 ? t->last : s + 2 * j, *b = s + 2 * (j + 1);
            if (j + 1 >= (int32_t)k) break;
            y[2u * n] = (int16_t)mix_interp(a[0], b[0], (int32_t)f);
            y[2u * n + 1u] = (int16_t)mix_interp(a[1], b[1], (int32_t)f);
            t->xi += t->si + (x < t->xf);
            t->xf = x;
        }
    } while (n && store(t, y, n));
    t->last[0] = s[2u * k - 2u], t->last[1] = s[2u * k - 1u];
}
static LP_COOL void vari_step(lp_trk_t *t, uint32_t h)   /* from the input's frame heard with h on, at tv.bar */
{
    uint32_t r;
    if (!t->vs) {
        if (tv.bar == t->tb) return;
        t->vs = 1;
        t->xi = h;
        t->xf = 0;
    }
    t->si = tv.bar / t->tb;
    t->sf = cf_udiv64(tv.bar % t->tb, 0, t->tb, &r);
}

/* the k frames of s (the first heard with output frame h) into the take they belong to */
static LP_HOT void capture(uint32_t h, const int16_t *s, uint32_t k, uint32_t at)   /* at: where s is in in_ring */
{
    uint32_t i = 0;
    for (;;) {
        lp_trk_t *t;
        if (cq.cap < 0) {
            if (cq.r == cq.w) return;
            cq.cap = (int8_t)cq.q[cq.r++ & 3u];
        }
        t = &T[(int)cq.cap];
        if (t->tk != TK_REC) { cq.cap = -1; continue; }   /* (given up) */
        if (!t->n) {
            int32_t d = (int32_t)(t->a - (h + i));
            if (d >= (int32_t)(k - i)) return;            /* not its bar 1 yet */
            if (d > 0) i += (uint32_t)d;
            t->pre_w = at + i;
            t->pre_n = 0;
            t->vs = 0;
            vari_step(t, h + i);
        }
        if (t->pre_n < LP_PRE) before(t, k - i);
        if (t->vs) vari(t, h + i, s + 2u * i, k - i);     /* (another take's may be in the same frames) */
        else {
            uint32_t m = to_come(t, k - i);
            if (store(t, s + 2u * i, m)) i += m;
        }
        if (t->tk != TK_REC) continue;
        if (t->tlen && t->n >= t->tlen) {                 /* all of it in: the disk task finishes it */
            t->n = t->tlen;
            barrier();
            t->tk = TK_TAIL;
            cq.cap = -1;
            kick();
            if (i < k) continue;
        }
        return;
    }
}
/* the same, cut where the tempo changes */
static LP_HOT void take_in(uint32_t h, const int16_t *s, uint32_t k, uint32_t at)
{
    while (tv.r != tv.w) {
        int32_t d = (int32_t)(tv.q[tv.r % TVN].f - h);
        if (d >= (int32_t)k) break;
        if (d > 0) {
            capture(h, s, (uint32_t)d, at);
            h += (uint32_t)d, s += 2 * d, k -= (uint32_t)d, at += (uint32_t)d;
        }
        tv.bar = tv.q[tv.r++ % TVN].bar;
        if (cq.cap >= 0 && T[(int)cq.cap].tk == TK_REC && T[(int)cq.cap].n) vari_step(&T[(int)cq.cap], h);
    }
    capture(h, s, k, at);
}

/* the threshold: k frames of the input, the first of them played hearing output frame h */
#define LEAD 256u                          /* frames kept before the one that goes over it: its attack */
static LP_COOL void listen(uint32_t h, uint32_t k)
{
    uint32_t i, a, f;
    int32_t thr = G.thr;
    if ((int32_t)(G.in_n - G.thr_from) < 0 || !G.in_lock) return;
    for (i = 0; i < 2u * k && iabs(stg[i]) < thr; i++) ;
    if (i >= 2u * k) return;
    G.hit = h + i / 2u;
    G.hit_on = 1;
    if (G.wait) {
        int32_t d = (int32_t)(G.hit - T[G.rec].a), g = (int32_t)EARLY;
        if (d >= -g && d < (int32_t)span() - g) G.wait = 0, G.hit_on = 0, kick();
        return;
    }
    if (G.run || G.stopping || T[G.armed].tk != TK_NONE || T[G.armed].st == LP_LOAD) return;
    a = G.hit - LEAD;                      /* stopped: bar 1 is here, already heard: the transport comes in after it */
    if (G.now - a > G.bar_fr / G.beats / 2u) return;
    i = (uint32_t)G.armed;
    start_rec();
    if (G.share) share();                  /* (its first frames are written from here) */
    if (G.rec != (int)i) return;
    T[i].a = a;
    G.pos = (int32_t)(G.now - a);
    G.beat = 0;
    G.tick_ = 0;
    G.snap_ = 1;
    G.run = 1;
    for (f = a; (int32_t)(h - f) > 0;) {   /* what came in since */
        uint32_t w = in_w - (h - f), q = umin(umin(h - f, IN_PIECE), IN_RING - (w & (IN_RING - 1u)));
        capture(f, in_ring + 2u * (w & (IN_RING - 1u)), q, w);
        f += q;
    }
}

LP_HOT void lp_input(const int32_t *lr, uint32_t n, uint32_t queued)
{
    uint32_t i, m;
    int32_t pa = 0, pb = 0, ga = G.in_gain[0], gb = G.in_gain[1];
#if CF_EMAC
    m = cf_emac_frac();
#else
    m = 0;
#endif
    {                                      /* the output frame heard, against the input's count */
        int32_t obs = (int32_t)(G.now - queued - (G.in_n + n)), d = obs - G.in_off;
        if (!G.in_lock || ((d > 2048 || d < -2048) && cq.cap < 0)) G.in_off = obs, G.in_dev = 0, G.in_lock = 1;
        else {
            if (d > 2048) d = 2048;
            if (d < -2048) d = -2048;
            G.in_dev += ((d << 6) - G.in_dev) >> 6;
            if (cq.cap < 0 && G.rec < 0 && iabs(G.in_dev >> 6) > 8) G.in_off += G.in_dev >> 6, G.in_dev = 0;
        }
    }
    if (G.tune != G.tune_rq && cq.cap < 0 && G.rec < 0) {
        G.io_lat += ((G.tune_rq == TN_CORRECT) - (G.tune == TN_CORRECT)) * (int32_t)TN_DELAY;
        G.tune = G.tune_rq;
        tn_start();
    }
    while (n) {
        uint32_t k = umin(n, IN_PIECE - (in_w & (IN_PIECE - 1u))), w = in_w & (IN_RING - 1u), h;
        int32_t qa = 0, qb = 0;
        const int32_t *s = lr;
        int16_t *d = stg;
        int32_t da = dc[0], db = dc[1];
        for (i = k; i; i--) {
            int32_t l = *s++, r = *s++;
            da += ((l << 6) - da) >> DC_SH;
            db += ((r << 6) - db) >> DC_SH;
            cf_q31p((l - (da >> 6)) << 4, ga, (r - (db >> 6)) << 4, gb, &l, &r);
            l = cf_sat16r8(l);
            r = cf_sat16r8(r);
            put2(d, l, r);
            d += 2;
            if (l < 0) l = -l;
            if (r < 0) r = -r;
            if (l > qa) qa = l;
            if (r > qb) qb = r;
        }
        if (qa > pa) pa = qa;
        if (qb > pb) pb = qb;
        if (qb > qa) qa = qb;
        dc[0] = da, dc[1] = db;
        if (G.fmt)                         /* one channel, or both as one */
            for (i = 0, d = stg; i < k; i++, d += 2) {
                int32_t l = d[0], r = d[1];
                l = G.fmt == FMT_A ? l : G.fmt == FMT_B ? r : (l + r) >> 1;
                put2(d, l, l);
            }
        if (G.tune) {
            tn_run(stg, k, G.tune);
            if (G.tune == TN_CORRECT)      /* (what comes out of it is TN_DELAY older) */
                for (i = 0, qa = 0; i < 2u * k; i++) { int32_t v = stg[i]; if (v < 0) v = -v; if (v > qa) qa = v; }
        }
        i = in_w / IN_PIECE & (LP_HIST / IN_PIECE - 1u);
        if (!(in_w & (IN_PIECE - 1u)) || qa > env[i]) env[i] = (uint16_t)qa;
        i = umin(k, IN_RING - w);
        copy32((int32_t *)(void *)in_ring + w, (const int32_t *)(const void *)stg, i);
        if (i < k) copy32((int32_t *)(void *)in_ring, (const int32_t *)(const void *)stg + i, k - i);
        put_lines(hist + 2u * (in_w & (LP_HIST - 1u)), stg, k);
        h = G.in_n + (uint32_t)G.in_off - (uint32_t)G.io_lat;
        if (G.thr && (G.wait || G.armed >= 0)) listen(h, k);
        take_in(h, stg, k, in_w);
        G.in_n += k;
        in_w += k;
        lr += 2 * k;
        n -= k;
    }
    if (pa > G.in_pk[0]) G.in_pk[0] = pa;
    if (pb > G.in_pk[1]) G.in_pk[1] = pb;
    if (pa > G.mt_pk[0]) G.mt_pk[0] = pa;
    if (pb > G.mt_pk[1]) G.mt_pk[1] = pb;
#if CF_EMAC
    cf_emac_restore(m);
#else
    (void)m;
#endif
}

/* ------------------------------------------------------------------ what is heard now (UI) */
void lp_view(lp_view_t *v)
{
    lp_eng_t e;
    uint32_t i, inb, lag;
    int32_t p, q;                          /* in the cycle; in the take, while one comes in */
    memset(v, 0, sizeof *v);
    do {                                   /* (again if the audio task came in between) */
        e = G;
        barrier();
    } while (e.now != *(volatile uint32_t *)&G.now);
    v->run = e.run;
    v->rec = e.rec;
    v->armed = e.armed;
    v->closing = e.closing;
    v->stop_after = e.stop_after;
    v->cyc_bars = e.cyc_bars;
    if (e.wait) v->armed = e.rec, v->rec = e.rec = -1;
    v->wait = e.wait || (e.thr && e.armed >= 0 && !e.run);
    if (e.rec >= 0) v->rec_bars = T[(int)e.rec].tbars;
    if (!e.run) return;
    lag = e.in_lock ? e.now - (e.in_n + (uint32_t)e.in_off - (uint32_t)e.io_lat) : 4u * LP_BLK;
    if (lag > 4096u) lag = 4u * LP_BLK;
    p = e.pos - (int32_t)lag;
    q = e.rec >= 0 ? p - e.rec_pos : p;
    if (q < 0) {
        uint32_t left = ((uint32_t)-q + e.bar_fr - 1u) / e.bar_fr;
        inb = left * e.bar_fr - (uint32_t)-q;
        if (e.pos < 0 && !e.early) v->countin = (uint8_t)left;
        else v->bar = e.cyc && e.rec < 0 ? (int32_t)(e.cyc_bars - 1u) : 0;
    } else {
        v->bar = (int32_t)((uint32_t)q / e.bar_fr);
        inb = (uint32_t)q % e.bar_fr;
    }
    for (i = 0; i + 1u < e.beats && inb >= e.beat_at[i + 1u]; i++) ;
    v->beat = i;
    v->in_beat = (inb - e.beat_at[i]) * 16u / (e.beat_at[i + 1u] - e.beat_at[i]);
    if (e.armed >= 0 && e.pos >= 0) {
        if (e.rec >= 0) v->to_start = v->rec_bars > (uint32_t)v->bar ? v->rec_bars - (uint32_t)v->bar : 0;
        else v->to_start = e.cyc ? e.cyc_bars - (uint32_t)v->bar : 1u;
    }
    for (i = 0; i < LP_TR && e.pos >= 0; i++) {
        uint32_t len = T[i].p->bars * e.bar_fr;
        if (T[i].st != LP_LOOP || !len) continue;
        v->prog[i] = (p < 0 ? len - 1u : (uint32_t)p % len) / (len / 16u + 1u);
    }
}
