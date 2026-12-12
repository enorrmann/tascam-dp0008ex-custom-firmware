/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: port/slk.h's loops against their models (port/slk_c.c), on random blocks inside the
 * ranges the core gives them (and their ends).  At boot on the chip (slk_select: the EMAC forms used only if every
 * run agrees, else the integer forms), and under qemu with the EMAC model (tools/emac/check.sh).
 */
#include <stdint.h>
#include "slk.h"

slk_fns_t slk = {0, 0, 0, 0, 0};
const char *slk_status = "int";

static uint32_t ck_s = 12345;
static uint32_t rnd(void) { ck_s ^= ck_s << 13; ck_s ^= ck_s >> 17; ck_s ^= ck_s << 5; return ck_s; }
static int32_t rr(int32_t lo, int32_t hi)              /* lo .. hi, the ends more often */
{
    uint32_t k = rnd() % 16u;
    if (k == 0) return lo;
    if (k == 1) return hi;
    return (int32_t)((uint32_t)lo + rnd() % ((uint32_t)hi - (uint32_t)lo + 1u));
}
static int same(const int32_t *x, const int32_t *y, uint32_t n)
{
    uint32_t k;
    for (k = 0; k < n; k++) if (x[k] != y[k]) return 0;
    return 1;
}

static const int16_t *t_sine, *t_steps, *t_tanh;
static const int8_t *t_idxt;
void slk_tables(const int16_t *sine, const int16_t *steps, const int8_t *idxt, const int16_t *tanh)
{
    t_sine = sine, t_steps = steps, t_idxt = idxt, t_tanh = tanh;
}

static int same_smp(const slk_smp_t *a, const slk_smp_t *b)
{
    return a->pos == b->pos && a->frac == b->frac && a->pred == b->pred && a->idx == b->idx && a->s2 == b->s2 &&
           a->s3 == b->s3 && a->lpz == b->lpz && a->ended == b->ended;
}

void slk_check(const slk_fns_t *f, uint32_t runs, uint32_t bad[5])
{
    static int32_t o1[SLK_N], o2[SLK_N], in[SLK_N];
    static uint8_t data[512];
    const int16_t *sine = t_sine;
    uint32_t t, k;
    for (k = 0; k < 5; k++) bad[k] = 0;
    for (t = 0; t < runs; t++) {
        slk_op_t a, b;
        slk_vo_t va, vb;
        int32_t g2;
        /* an operator: gains 0 .. 2^30 (fm6_exp2), modulation up to a few cycles (Q24) */
        a.sine = sine;
        a.phase = (int32_t)rnd();
        a.freq = rr(0, 1 << 23);
        a.g = rr(0, (1 << 30) - 1);
        g2 = rr(0, (1 << 30) - 1);
        a.dg = (g2 - a.g + 16) >> 5;
        a.y0 = rr(-(1 << 29), 1 << 29);
        a.y = rr(-(1 << 29), 1 << 29);
        a.sh = rr(1, 17);
        a.add = (int32_t)(rnd() & 1u);
        for (k = 0; k < SLK_N; k++) {
            in[k] = rr(-(1 << 27), 1 << 27);
            o1[k] = o2[k] = rr(-(1 << 28), 1 << 28);
        }
        a.in = in;
        b = a;
        a.out = o1, b.out = o2;
        if (!a.add && (rnd() & 1u)) a.in = b.in = o1, b.in = o2;   /* (out = in: the modulator's own bus) */
        f->op(&a), slk_models.op(&b);
        a.in = b.in = in;
        a.add = b.add = (int32_t)(rnd() & 1u);
        if (!same(o1, o2, SLK_N)) bad[0]++;
        f->op0(&a), slk_models.op0(&b);
        a.add = b.add = (int32_t)(rnd() & 1u);
        if (!same(o1, o2, SLK_N)) bad[1]++;
        f->fb(&a), slk_models.fb(&b);
        if (!same(o1, o2, SLK_N) || a.y0 != b.y0 || a.y != b.y) bad[2]++;
        /* a voice into its part: the bus a sum of carriers, the amplitude Q15 x VOICE_FS */
        for (k = 0; k < SLK_N; k++) {
            in[k] = rr(-(1 << 28), 1 << 28);
            o1[k] = o2[k] = rr(-(1 << 28), 1 << 28);
        }
        va.bus = vb.bus = in;
        va.dc = vb.dc = rr(-(1 << 27), 1 << 27);
        va.a = vb.a = rr(0, 65535);
        va.da = vb.da = (rr(0, 65535) - va.a) >> 5;
        va.out = o1, vb.out = o2;
        f->vout(&va), slk_models.vout(&vb);
        if (!same(o1, o2, SLK_N) || va.dc != vb.dc) bad[3]++;
        /* a SAMPLE voice: any ADPCM, a zone of up to 1000 samples, looped or not, near its end, up to 8 source
         * samples an output sample, BITS, DRIVE, the tone, a level ramp */
        {
            slk_smp_t sa, sb;
            for (k = 0; k < sizeof data; k++) data[k] = (uint8_t)rnd();
            for (k = 0; k < SLK_N; k++) o1[k] = o2[k] = rr(-(1 << 24), 1 << 24);
            sa.out = o1, sa.data = data, sa.steps = t_steps, sa.idxt = t_idxt, sa.tanh = t_tanh;
            sa.zn = (uint32_t)rr(1, 1000);
            sa.le = (uint32_t)rr(0, (int32_t)sa.zn - 1);
            sa.ls = (uint32_t)rr(0, (int32_t)sa.le);
            sa.pos = (uint32_t)rr((int32_t)sa.zn - 40 > 0 ? (int32_t)sa.zn - 40 : 0, (int32_t)sa.zn);
            if (rnd() & 1u) sa.pos = (uint32_t)rr(0, (int32_t)sa.zn);
            sa.frac = (uint32_t)rr(0, 65535);
            sa.stepq = (uint32_t)rr(1, 8 << 16);
            sa.pred = rr(-32768, 32767), sa.idx = rr(0, (rnd() & 7u) ? 88 : 95);
            sa.s2 = rr(-32768, 32767), sa.s3 = rr(-32768, 32767), sa.lpz = rr(-32768, 32767);
            sa.loop = (int32_t)(rnd() & 1u), sa.zpred = rr(-32768, 32767), sa.zidx = rr(0, 88);
            sa.sh = (rnd() & 1u) ? 0 : rr(0, 12);
            sa.drv = (rnd() & 1u) ? 0 : rr(0, 127) * 150;
            sa.lp = rr(0, 32767);
            sa.amp0 = rr(0, 32767), sa.damp = rr(0, 32767) - sa.amp0;
            sa.n = (uint32_t)rr(1, SLK_N), sa.ended = 0;
            sb = sa;
            sb.out = o2;
            f->smp(&sa), slk_models.smp(&sb);
            if (!same(o1, o2, SLK_N) || !same_smp(&sa, &sb)) bad[4]++;
        }
    }
}

#ifndef SLK_NO_SELECT
#include "cfint.h"
void klog(const char *fmt, ...);
void slk_select(void)
{
    static char st[128];
    static const char *const gn[CF_G_N] = {CF_G_NAMES};
    uint32_t bad[5], n, k = 0, i, g[CF_G_N];
    uint32_t cfb = cf_check_g(300, g);
    slk_check(&slk_emac, 300, bad);
    n = bad[0] + bad[1] + bad[2] + bad[3] + bad[4];
    slk = n ? slk_ints : slk_emac;
    if (n) {
        const char *h = "int (emac bad ";
        for (i = 0; h[i]; i++) st[k++] = h[i];
        for (i = 0; i < 5; i++) {
            uint32_t x = bad[i] > 999u ? 999u : bad[i], d = 100;
            for (; d; d /= 10) if (x >= d || d == 1) st[k++] = (char)('0' + x / d % 10);
            st[k++] = i < 4 ? '/' : ')';
        }
        st[k] = 0;
        slk_status = st;
    } else {
        const char *h = cfb ? "emac, cfint BAD" : "emac, cfint ok";   /* (kernel dsplib/cfint.h's EMAC intrinsics) */
        for (i = 0; h[i]; i++) st[k++] = h[i];
        for (i = 0; i < CF_G_N && cfb; i++) {          /* the groups that disagree: name and count */
            uint32_t x = g[i] > 999u ? 999u : g[i], d = 100, j;
            if (!x)
                continue;
            st[k++] = ' ';
            for (j = 0; gn[i][j]; j++) st[k++] = gn[i][j];
            for (; d; d /= 10) if (x >= d || d == 1) st[k++] = (char)('0' + x / d % 10);
        }
        {                                               /* the probe: the chip's fractional mac with << (cfint.h
                                                         * cf_q30sf) on 2^28 2^28, 2^30 2^30, -3 2^28, 0x1234567 0x7654321;
                                                         * the model's floor(a b / 2^30): 4000000 40000000 ffffffff 21a872 */
            static const int32_t pa[4] = {1 << 28, 1 << 30, -3, 0x1234567}, pb[4] = {1 << 28, 1 << 30, 1 << 28, 0x7654321};
            uint32_t m = cf_emac_frac();
            st[k++] = ' ', st[k++] = 's', st[k++] = 'f';
            for (i = 0; i < 4; i++) {
                uint32_t x = (uint32_t)cf_q30sf(pa[i], pb[i]);
                int sh;
                st[k++] = ' ';
                for (sh = 28; sh >= 0; sh -= 4) st[k++] = "0123456789abcdef"[(x >> sh) & 15u];
            }
            cf_emac_restore(m);
        }
        st[k] = 0;
        slk_status = st;
    }
    klog("slk: %s (op %u op0 %u fb %u vout %u smp %u bad; cfint %u)", slk_status, (unsigned)bad[0], (unsigned)bad[1],
         (unsigned)bad[2], (unsigned)bad[3], (unsigned)bad[4], (unsigned)cfb);
}
#endif
