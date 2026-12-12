/* core/fx_cf.S, and core/fx_emac.S (-DCHECK_EMAC, on the EMAC model),
 * against their C models (core/fxk.h), in qemu: random blocks
 * of every stage, inside the ranges the engine gives them (and their
 * edges), outputs and end states compared word for word.  ./fx_check.sh */
#include <stdint.h>
#include "fxk.h"
#ifdef CHECK_EMAC                         /* fx_emac.S, on the EMAC model (emacsim) */
void ef_fxk_in_e(struct fxk *p), ef_fxk_tape_e(struct fxk *p), ef_fxk_hiss_e(struct fxk *p), ef_fxk_out_e(struct fxk *p);
void ef_fxk_post_e(struct fxkp *p);
extern uint32_t emac_sim_unsupported;
#define ef_fxk_in ef_fxk_in_e
#define ef_fxk_tape ef_fxk_tape_e
#define ef_fxk_hiss ef_fxk_hiss_e
#define ef_fxk_out ef_fxk_out_e
#define ef_fxk_post ef_fxk_post_e
#define FXNAME "fx_emac.S"
#else
#define FXNAME "fx_cf.S"
#endif
void bench_puts(const char *s);
void bench_putu(uint32_t v);
static uint32_t s = 12345;
static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
static int32_t rr(int32_t lo, int32_t hi)              /* lo .. hi, the ends more often */
{
    uint32_t k = rnd() % 16u;
    if (k == 0) return lo;
    if (k == 1) return hi;
    return lo + (int32_t)(rnd() % (uint32_t)(hi - lo + 1));
}
static int32_t L1[64], R1[64], L2[64], R2[64], tb1[2048], tb2[2048], rp[64], agv[64], t1[128], t2[128];
static int32_t lr1[128], lr2[128], sd1[128], sd2[128];
static uint32_t bad[6];

static void fill(struct fxk *a, uint32_t m, int32_t amp)
{
    uint32_t k;
    for (k = 0; k < 64; k++) {
        L1[k] = L2[k] = rr(-amp, amp);
        R1[k] = R2[k] = rr(-amp, amp);
    }
    a->m = m;
}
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

int main(void)
{
    uint32_t t, k, m;
    for (t = 0; t < 4000; t++) {
        struct fxk a, b;
        struct fxkp pa, pb;
        int32_t ge;
        for (k = 0; k < sizeof a / 4; k++) ((uint32_t *)&a)[k] = 0;
        m = 1 + rnd() % 64u;
        /* in */
        fill(&a, m, (int32_t)(rnd() % 4u) ? 1 << 21 : 1 << 29);
        a.gg = rr(0, 16384);
        ge = rr(0, 16384);
        a.dgg = (ge - a.gg) / (int32_t)m;
        a.dcx[0] = rr(-131071, 131071); a.dcx[1] = rr(-131071, 131071);
        a.dcy[0] = rr(-(1 << 27), 1 << 27); a.dcy[1] = rr(-(1 << 27), 1 << 27);
        a.tw = rnd() & FXK_TAPE_MASK8;
        for (k = 0; k < 2048; k++) tb1[k] = tb2[k] = rr(-(1 << 18), 1 << 18);
        b = a;
        a.L = L1; a.R = R1; a.tb = tb1; b.L = L2; b.R = R2; b.tb = tb2;
        ef_fxk_in(&a); fxk_in_c(&b);
        if (!same(L1, L2, 64) || !same(R1, R2, 64) || !same(tb1, tb2, 2048) || !same_state(&a, &b)) bad[0]++;
        /* tape */
        for (k = 0; k < 64; k++) {
            rp[k] = (int32_t)rnd();
            agv[k] = rr(1, 32768);
            L1[k] = L2[k] = rr(-(1 << 18), 1 << 18);
            R1[k] = R2[k] = rr(-(1 << 18), 1 << 18);
        }
        a.rp = b.rp = rp;
        a.agv = b.agv = (rnd() & 1u) ? agv : 0;
        a.sat12 = b.sat12 = rr(4096, 16384);
        a.satn14 = b.satn14 = rr(8192, 20000);
        a.tone_a = b.tone_a = rr(0, 32768);
        a.mixw = b.mixw = rr(0, 32768);
        a.lpz[0] = b.lpz[0] = rr(-40000, 40000);
        a.lpz[1] = b.lpz[1] = rr(-40000, 40000);
        ef_fxk_tape(&a); fxk_tape_c(&b);
        if (!same(L1, L2, 64) || !same(R1, R2, 64) || !same_state(&a, &b)) bad[1]++;
        /* hiss */
        a.hiss = b.hiss = rr(0, 2000);
        a.hz[0] = b.hz[0] = rr(-32768, 32767);
        a.hz[1] = b.hz[1] = rr(-32768, 32767);
        a.hrng = b.hrng = rnd();
        ef_fxk_hiss(&a); fxk_hiss_c(&b);
        if (!same(L1, L2, 64) || !same(R1, R2, 64) || !same_state(&a, &b)) bad[2]++;
        /* t */
        for (k = 0; k < 64; k++) {
            L1[k] = L2[k] = rr(-(1 << 20), 1 << 20);
            R1[k] = R2[k] = rr(-(1 << 20), 1 << 20);
        }
        a.t = t1; b.t = t2;
        for (k = 0; k < 128; k++) t1[k] = t2[k] = 0;
        ef_fxk_t(&a); fxk_t_c(&b);
        if (!same(t1, t2, 128)) bad[3]++;
        /* out */
        for (k = 0; k < 128; k++) {
            t1[k] = t2[k] = rr(-(1 << 25), 1 << 25);
            lr1[k] = lr2[k] = sd1[k] = sd2[k] = 0;
        }
        a.lr = lr1; a.send = sd1; b.lr = lr2; b.send = sd2;
        a.drive12 = b.drive12 = rr(4096, 28672);
        a.driven = b.driven = rr(0, 32768);
        a.master = b.master = rr(0, 26214);
        a.dry = b.dry = rr(0, 32768);
        a.width = b.width = rr(6553, 19661);
        ef_fxk_out(&a); fxk_out_c(&b, 1);
        if (!same(lr1, lr2, 128) || !same(sd1, sd2, 128)) bad[4]++;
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
        ef_fxk_post(&pa); fxk_post_c(&pb);
        if (!same(lr1, lr2, 128) || pa.agc != pb.agc || pa.sumsq != pb.sumsq || pa.dx[0] != pb.dx[0] ||
            pa.dx[1] != pb.dx[1] || pa.dy[0] != pb.dy[0] || pa.dy[1] != pb.dy[1] || pa.lim != pb.lim ||
            pa.pk != pb.pk || pa.limiting != pb.limiting) bad[5]++;
    }
    {
        static const char *const N[6] = {"in", "tape", "hiss", "t", "out", "post"};
        uint32_t tot = 0;
        for (k = 0; k < 6; k++) {
            bench_puts(N[k]); bench_puts(": "); bench_putu(bad[k]); bench_puts(bad[k] ? " DIFFER\n" : " ok\n");
            tot += bad[k];
        }
#ifdef CHECK_EMAC
        if (emac_sim_unsupported) { bench_puts("EMAC model: unsupported operations\n"); tot++; }
#endif
        bench_puts(FXNAME);
        bench_puts(tot ? " DIFFERS from fxk.h\n" : " = fxk.h, 4000 blocks of each\n");
        return tot != 0;
    }
}
