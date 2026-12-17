/* SPDX-License-Identifier: MIT
 * dsplib/halfband.h in qemu (cfv4e): hb_up_emac (on tools/emacsim, the manual's EMAC) against the model hb_up_c,
 * and the model against the kernel's 1.55 half-band (separate 32-bit channel histories, coefficients in a table),
 * word for word; (1.59) the same for the down (hb_down_emac / hb_down_c, the model against a plain 31-tap FIR).
 * ./check.sh */
#include "halfband.h"
void bench_puts(const char *s);
extern unsigned emac_sim_unsupported;

static uint32_t st = 12345;
static uint32_t rnd(void) { st ^= st << 13; st ^= st >> 17; st ^= st << 5; return st; }
static void put_u(const char *pre, uint32_t v)
{
    char b[16];
    int i = 15;
    b[i] = 0;
    do b[--i] = (char)('0' + v % 10u), v /= 10u; while (v);
    bench_puts(pre);
    bench_puts(b + i);
}

/* kernel 1.55 (audio.c): s16 per channel, the odd phase from a coefficient table */
static const int16_t hb_c[HB_N] = { 10349, -3199, 1652, -934, 522, -274, 127, -50 };
static int32_t s16(int32_t x) { x = (x + 0x80) >> 8; return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
static int32_t hb_odd(const int32_t *h)
{
    int32_t a = 0, t;
    for (t = 0; t < HB_N; t++)
        a += hb_c[t] * (h[HB_N - 1 - t] + h[HB_N + t]);
    a = (a + 8192) >> 14;
    return a > 32767 ? 32767 : a < -32768 ? -32768 : a;
}

/* the down as a plain FIR: 31 taps in a table, the even ones 0 but the centre */
static int32_t fir31(const int32_t *x)
{
    static int32_t t[31];
    int32_t a = 0, j;
    if (!t[15]) {
        t[15] = HB_DC;
        for (j = 0; j < HB_N; j++)
            t[15 - (2 * j + 1)] = t[15 + (2 * j + 1)] = hb_c[j];
    }
    for (j = 0; j < 31; j++)
        a += t[j] * x[j];
    a = (a + 16384) >> 15;
    return a > 32767 ? 32767 : a < -32768 ? -32768 : a;
}

int main(void)
{
    static int32_t mix[2 * 32], hl[HB_H + 32], hr[HB_H + 32];
    static uint32_t hp[HB_H + 32], a[64], b[64];
    uint32_t n, i, m, bad = 0, runs = 20000;
    for (n = 0; n < runs; n++) {
        m = 1u + rnd() % 32u;
        for (i = 0; i < HB_H; i++) {                       /* the history, as the last call left it */
            int32_t l = (int32_t)rnd() >> (n & 7u ? 7 : 4), r = (int32_t)rnd() >> (n & 7u ? 7 : 4);
            hl[i] = s16(l), hr[i] = s16(r), hp[i] = hb_pack(l, r);
        }
        for (i = 0; i < 2u * m; i++)                       /* a 24-bit mix, over full scale at times */
            mix[i] = (int32_t)rnd() >> (n & 7u ? 7 : 4);
        for (i = 0; i < m; i++) {
            hl[HB_H + i] = s16(mix[2 * i]), hr[HB_H + i] = s16(mix[2 * i + 1]);
            hp[HB_H + i] = hb_pack(mix[2 * i], mix[2 * i + 1]);
        }
        for (i = 0; i < m; i++) {                          /* 1.55 */
            a[2 * i] = ((uint32_t)hl[i + HB_N - 1] << 16) | ((uint32_t)hr[i + HB_N - 1] & 0xffff);
            a[2 * i + 1] = ((uint32_t)hb_odd(hl + i) << 16) | ((uint32_t)hb_odd(hr + i) & 0xffff);
        }
        hb_up_c(b, hp, m);
        for (i = 0; i < 2u * m; i++)
            bad += a[i] != b[i];
    }
    put_u("halfband.h hb_up_c = kernel 1.55, ", runs);
    put_u(" runs: differ ", bad);
    bench_puts("\n");
    bad = hb_check(runs);
    put_u("halfband.h hb_up_emac (EMAC model) = hb_up_c, hb_check(", runs);
    put_u("): differ ", bad);
    put_u(", unsupported ", emac_sim_unsupported);
    bench_puts("\n");
    bad = 0;
    for (n = 0; n < runs; n++) {                           /* the down: hb_down_c against the plain FIR */
        static uint32_t hd[HB_DH + 64];
        static int32_t dl[HB_DH + 64], dr[HB_DH + 64];
        m = 1u + rnd() % 32u;
        for (i = 0; i < HB_DH + 2u * m; i++) {
            uint32_t v = rnd();
            if (!(n & 7u)) v = (n & 8u ? 0x80008000u : 0x7fff7fffu) ^ (v & 0x00030003u);   /* the extremes */
            hd[i] = v, dl[i] = (int32_t)v >> 16, dr[i] = (int16_t)v;
        }
        hb_down_c(b, hd, m);
        for (i = 0; i < m; i++)
            bad += b[i] != (((uint32_t)fir31(dl + 2 * i) << 16) | ((uint32_t)fir31(dr + 2 * i) & 0xffff));
    }
    put_u("halfband.h hb_down_c = 31-tap FIR, ", runs);
    put_u(" runs: differ ", bad);
    bench_puts("\n");
    bad = hb_down_check(runs);
    put_u("halfband.h hb_down_emac (EMAC model) = hb_down_c, hb_down_check(", runs);
    put_u("): differ ", bad);
    put_u(", unsupported ", emac_sim_unsupported);
    bench_puts("\n");
    return 0;
}
