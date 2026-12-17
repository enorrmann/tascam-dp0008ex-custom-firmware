/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: a set of the per-sample loops (core/fxk.h's
 * fxk_fns) against their C models, on the unit at boot in a CHECK=1 build
 * (ef_emac_check: qemu's EMAC differs, the chip tells; a mismatch stops the
 * app), and under qemu on the EMAC model (tools/bench/bootcheck.sh).  Random blocks of each stage inside the ranges the engine gives
 * them (and their edges), as tools/bench/fx_check.c and grain_check.c.
 * Boot only: its buffers are in SDRAM.  The tape line is filled once and
 * then kept (what in writes, 64 random words a block): it is compared where
 * in wrote each block, and whole every 32 blocks and at the end (a stray
 * write stays until then).  Was 5.9 s of the boot, refilled and compared
 * whole each block with a divide a word (OPTIMIZATIONS.md §2b).
 */
#include <stdint.h>
#include "fxk.h"

static uint32_t ck_s = 12345;
#define CK_INL static inline __attribute__((always_inline))   /* (a call: ~200 cycles, the state in the SDRAM) */
CK_INL uint32_t rnd(void) { uint32_t x = ck_s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; ck_s = x; return x; }
CK_INL uint32_t below(uint32_t n)                      /* 0 .. n - 1 with no divide (divu.l: 35 cycles) */
{
    uint32_t m = n - 1, v;
    if (!n) return rnd();
    m |= m >> 1; m |= m >> 2; m |= m >> 4; m |= m >> 8; m |= m >> 16;
    do v = rnd() & m; while (v >= n);                  /* < 2 tries on average */
    return v;
}
CK_INL int32_t rr(int32_t lo, int32_t hi)              /* lo .. hi, the ends more often */
{
    uint32_t k = rnd() & 15u;
    if (k == 0) return lo;
    if (k == 1) return hi;
    return lo + (int32_t)below((uint32_t)(hi - lo) + 1u);
}
static int32_t L1[64], R1[64], L2[64], R2[64], tb1[2048], tb2[2048], rp[64], agv[64], t1[128], lr1[128], lr2[128],
               sd1[128], sd2[128];
static int16_t gc[258];

static int same(const int32_t *x, const int32_t *y, uint32_t n)
{
    uint32_t k;
    for (k = 0; k < n; k++) if (x[k] != y[k]) return 0;
    return 1;
}
static int same_state(const struct fxk *a, const struct fxk *b)
{
    return a->gg == b->gg && a->tw == b->tw && a->dcx[0] == b->dcx[0] && a->dcx[1] == b->dcx[1] &&
           a->dcy[0] == b->dcy[0] && a->dcy[1] == b->dcy[1] && a->lpz[0] == b->lpz[0] && a->lpz[1] == b->lpz[1] &&
           a->hz[0] == b->hz[0] && a->hz[1] == b->hz[1] && a->hrng == b->hrng;
}
static void bus(int32_t amp)
{
    uint32_t k;
    for (k = 0; k < 64; k++) {
        L1[k] = L2[k] = rr(-amp, amp);
        R1[k] = R2[k] = rr(-amp, amp);
    }
}

void fxk_check(const struct fxk_fns *f, uint32_t blocks, uint32_t bad[6])
{
    uint32_t t, k, m;
    for (k = 0; k < 6; k++) bad[k] = 0;
    for (t = 0; t < blocks; t++) {
        struct fxk a, b;
        struct fxkp pa, pb;
        int32_t ge;
        for (k = 0; k < sizeof a / 4; k++) ((uint32_t *)&a)[k] = 0;
        a.m = m = 1 + rnd() % 64u;
        /* in */
        bus((int32_t)(rnd() % 4u) ? 1 << 21 : 1 << 29);
        a.gg = rr(0, 16384);
        ge = rr(0, 16384);
        a.dgg = (ge - a.gg) / (int32_t)m;
        a.dcx[0] = rr(-131071, 131071); a.dcx[1] = rr(-131071, 131071);
        a.dcy[0] = rr(-(1 << 27), 1 << 27); a.dcy[1] = rr(-(1 << 27), 1 << 27);
        a.tw = rnd() & FXK_TAPE_MASK8;
        if (!t)
            for (k = 0; k < 2048; k++) tb1[k] = tb2[k] = rr(-(1 << 18), 1 << 18);
        else
            for (k = 0; k < 64; k++) { uint32_t i = rnd() & 2047u; tb1[i] = tb2[i] = rr(-(1 << 18), 1 << 18); }
        b = a;
        a.L = L1; a.R = R1; a.tb = tb1; b.L = L2; b.R = R2; b.tb = tb2;
        f->in(&a); fxk_in_c(&b);
        {
            uint32_t w = b.tw, ok = same(L1, L2, 64) && same(R1, R2, 64) && same_state(&a, &b);
            if ((t & 31u) == 31u || t + 1 == blocks)
                ok = ok && same(tb1, tb2, 2048);
            else
                for (k = 0; k < m && ok; k++) {        /* the frames in wrote, back from its end */
                    w = (w - 8u) & FXK_TAPE_MASK8;
                    ok = tb1[w >> 2] == tb2[w >> 2] && tb1[(w >> 2) + 1] == tb2[(w >> 2) + 1];
                }
            if (!ok) {
                bad[0]++;
                for (k = 0; k < 2048; k++) tb1[k] = tb2[k];
            }
        }
        /* tape (from equal inputs, whatever in gave) */
        for (k = 0; k < 64; k++) rp[k] = (int32_t)rnd(), agv[k] = rr(1, 32768);
        bus(1 << 18);
        a = b;
        a.L = L1; a.R = R1; a.tb = b.tb;
        a.rp = b.rp = rp;
        a.agv = b.agv = (rnd() & 1u) ? agv : 0;
        a.sat12 = b.sat12 = rr(4096, 16384);
        a.satn14 = b.satn14 = rr(4096, 20000);   /* 1 / sat: 4096 at TAPE 1 */
        a.tone_a = b.tone_a = rr(0, 32768);
        a.mixw = b.mixw = rr(0, 32768);
        a.lpz[0] = b.lpz[0] = rr(-40000, 40000);
        a.lpz[1] = b.lpz[1] = rr(-40000, 40000);
        f->tape(&a); fxk_tape_c(&b);
        if (!same(L1, L2, 64) || !same(R1, R2, 64) || !same_state(&a, &b)) bad[1]++;
        /* hiss */
        a = b;
        a.L = L1; a.R = R1;
        bus(1 << 18);
        a.hiss = b.hiss = rr(0, 2000);
        a.hz[0] = b.hz[0] = rr(-32768, 32767);
        a.hz[1] = b.hz[1] = rr(-32768, 32767);
        a.hrng = b.hrng = rnd();
        f->hiss(&a); fxk_hiss_c(&b);
        if (!same(L1, L2, 64) || !same(R1, R2, 64) || !same_state(&a, &b)) bad[2]++;
        /* out */
        for (k = 0; k < 128; k++) {
            t1[k] = rr(-(1 << 25), 1 << 25);
            lr1[k] = lr2[k] = sd1[k] = sd2[k] = 0;
        }
        a.t = b.t = t1;
        a.lr = lr1; a.send = sd1; b.lr = lr2; b.send = sd2;
        a.drive12 = b.drive12 = rr(4096, 28672);
        a.driven = b.driven = rr(0, 32768);
        a.master = b.master = rr(0, 26214);
        a.dry = b.dry = rr(0, 32768);
        a.width = b.width = rr(6553, 19661);
        f->out(&a); fxk_out_c(&b, 1);
        if (!same(lr1, lr2, 128) || !same(sd1, sd2, 128)) bad[3]++;
        /* post */
        for (k = 0; k < sizeof pa / 4; k++) ((uint32_t *)&pa)[k] = 0;
        pa.n = m;
        for (k = 0; k < 128; k++) lr1[k] = lr2[k] = (rnd() & 3u) ? rr(-(1 << 23), 1 << 23) : rr(-(1 << 26), 1 << 26);
        pa.agc = rr(2048 << 8, 16384 << 8);
        pa.agt = rr(2048 << 8, 16384 << 8);
        pa.sumsq = rnd() >> 4;
        pa.dx[0] = rr(-262143, 262143); pa.dx[1] = rr(-262143, 262143);
        pa.dy[0] = rr(-(1 << 27), 1 << 27); pa.dy[1] = rr(-(1 << 27), 1 << 27);
        pa.lim = rr(1 << 18, 1 << 24);
        pa.pk = rr(0, 32767);
        pa.limiting = (int32_t)(rnd() & 1u);
        pa.gain = rr(0, 32440);
        pb = pa;
        pa.lr = lr1; pb.lr = lr2;
        f->post(&pa); fxk_post_c(&pb);
        if (!same(lr1, lr2, 128) || pa.agc != pb.agc || pa.sumsq != pb.sumsq || pa.dx[0] != pb.dx[0] ||
            pa.dx[1] != pb.dx[1] || pa.dy[0] != pb.dy[0] || pa.dy[1] != pb.dy[1] || pa.lim != pb.lim ||
            pa.pk != pb.pk || pa.limiting != pb.limiting) bad[4]++;
        /* grains: ten runs of a random kind */
        for (k = 0; k < 10; k++) {
            struct grun ga, gb;
            int tone = (int)(below(3u)), rev = (int)(rnd() & 1u);
            uint32_t q;
            for (q = 0; q < 258; q += 2) { uint32_t v = rnd(); gc[q] = (int16_t)v; gc[q + 1] = (int16_t)(v >> 16); }
            ga.m = 1 + rnd() % 8u;
            ga.inc = (int32_t)(rnd() % (8u << 16)) + 1;   /* STEP_MAX at 22.05 kHz: 8.0 */
            if (rev) {
                ga.p = (ga.m - 1u) * (uint32_t)ga.inc + below((256u << 16) - (ga.m - 1u) * (uint32_t)ga.inc);
                ga.inc = -ga.inc;
            } else
                ga.p = below((256u << 16) - (ga.m - 1u) * (uint32_t)ga.inc);
            ga.gl = (int32_t)(below(31131u)); ga.gr = (int32_t)(below(31131u));
            ga.dgl = ((int32_t)(below(31131u)) - ga.gl) / (int32_t)ga.m;
            ga.dgr = ((int32_t)(below(31131u)) - ga.gr) / (int32_t)ga.m;
            ga.z = (int32_t)(rnd() % 65536u) - 32768; ga.ta = (int32_t)(below(16385u));
            for (q = 0; q < 8; q++) L1[q] = L2[q] = (int32_t)rnd() >> 12, R1[q] = R2[q] = (int32_t)rnd() >> 12;
            gb = ga;
            ga.c = gb.c = gc; ga.L = L1; ga.R = R1; gb.L = L2; gb.R = R2;
            f->grain[tone](&ga);
            grain_run_c(&gb, tone);
            if (!same(L1, L2, 8) || !same(R1, R2, 8) || ga.p != gb.p || ga.z != gb.z) { bad[5]++; break; }
        }
    }
}
