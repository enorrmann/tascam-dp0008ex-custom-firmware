/* SPDX-License-Identifier: MIT
 * LOOPER: FREEZE's render (insoff.h).  A second copy of the effects, one of them, apart from the ones the audio task runs
 * (their scratch, words and state are one set: mfxcf.c), below every other task. */
#include <string.h>
#include "lp.h"
#include "lpsec.h"
#include "insoff.h"
#undef MFX_INST
#define MFX_INST    1
#define MFXR_SECOND 1
#define mfxr_w      mfxo_w
#define mfxr_act    mfxo_act
#define mfxr_init   mfxo_init
#define mfxr_new    mfxo_new
#define mfxr_run    mfxo_run
#define mfxr_side   mfxo_side
#define mfxr_need   mfxo_need
#define mfxr_have   mfxo_have
#define mfxr_mem    mfxo_mem
#define PLSEC_H
#define PL_COOL LP_COOL
#define PL_FAST LP_FAST
#define PL_S1   LP_S1H
#define PL_S1H  LP_S1H
#include "../../padloop/core/mfxcf.c"
#include "mfx.h"

#define N 128u                             /* frames a time */
static int32_t scr_[MFXR_SCRATCH / 4u] LP_S1;
static int32_t x[2 * N];
static int32_t before[2 * LP_SEAM];        /* what sounds just before the first frame */

uint32_t io_need(int type, const int16_t *v)
{
    uint32_t w[MFX_NW];
    mfx_wire(type, 1, v, w);
    return need(w[0]);
}

static int read_loop(const sm_src_t *s, uint32_t pos, uint32_t *d)   /* N frames from pos, round it */
{
    uint32_t n = N, k;
    while (n) {
        k = s->frames - pos < n ? s->frames - pos : n;
        if (s->get(s->ctx, pos, k, d)) return -1;
        d += k, n -= k, pos += k;
        if (pos >= s->frames) pos = 0;
    }
    return 0;
}
INL int32_t half16(int32_t v, uint32_t *s)   /* 24 bits -> 16 at half the level, TPDF dither; silence stays silence */
{
    uint32_t q = *s;
    v >>= 1;
    if (!v) return 0;
    q ^= q << 13, q ^= q >> 17, q ^= q << 5;
    *s = q;
    return cf_sat16((v + (int32_t)(q & 0xffu) + (int32_t)((q >> 8) & 0xffu) - 255 + 128) >> 8);
}

int io_render(const sm_src_t *s, const sm_dst_t *d, int type, const int16_t *v, uint32_t bars, uint32_t beats, void *mem)
{
    static uint32_t f[N];
    uint32_t len = s->frames, bar = len / bars, bytes = io_need(type, v), pre, pos, i, n, m, dith = 0x2545f491u, tick = beats * 96u;
    int32_t at;
    /* it goes round before it is written: 8 s for what echoes, 1 s for the others to settle */
    pre = ((bytes ? 8u : 1u) * LP_SR + N - 1u) / N * N;
    pos = len - pre % len;
    if (pos == len) pos = 0;
    mfxo_init(scr_);
    mfxo_mem(0, bytes ? mem : 0, bytes);
    mfx_wire(type, 1, v, mfxo_w);
    mfxo_new(0);
    mfxo_w[MFX_W_FPT] = cf_udiv64(bar >> 16, bar << 16, tick, 0);
    for (at = -(int32_t)pre; at < (int32_t)len; at += (int32_t)N) {
        uint32_t b = pos / bar, h, l;
        if (read_loop(s, pos, f)) return -1;
        for (i = 0; i < N; i++) x[2 * i] = (int32_t)f[i] >> 16 << 8, x[2 * i + 1] = (int32_t)(int16_t)f[i] * 256;
        /* the beat here: 2^32 = 48 of them */
        cf_umul64(pos - b * bar, beats, &h, &l);
        mfxo_w[MFX_W_BEAT] = (b % 48u) * beats % 48u * 89478485u + cf_udiv64(l, 0, 48u * bar, 0);
        m = cf_emac_frac();
        mfxo_run(0, x, N);
        cf_emac_restore(m);
        pos += N;
        while (pos >= len) pos -= len;
        if (at < 0) {
            if (at >= -(int32_t)LP_SEAM) memcpy(before + 2 * ((int32_t)LP_SEAM + at), x, sizeof x);
            continue;
        }
        n = len - (uint32_t)at < N ? len - (uint32_t)at : N;
        for (i = 0; i < n; i++) {
            int32_t a = x[2 * i], c = x[2 * i + 1], j = (int32_t)((uint32_t)at + i + LP_SEAM - len);
            if (j >= 0) {
                a += ((before[2 * j] - a) >> 8) * (j + 1);
                c += ((before[2 * j + 1] - c) >> 8) * (j + 1);
            }
            a = half16(a, &dith);
            c = half16(c, &dith);
            f[i] = cf_pack16(a, c);
        }
        if (d->put(d->ctx, f, n)) return -1;
        if (d->progress && !((uint32_t)at & 8191u)) d->progress((uint32_t)at, len);
    }
    return 0;
}
