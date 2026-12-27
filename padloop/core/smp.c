/* PADLOOP: what is done to a sample's data (smp.h). */
#include <string.h>
#include "smp.h"

static int32_t frame_abs(const int16_t *pcm, int stereo, uint32_t i)
{
    int32_t l, r;
    if (!stereo) return pcm[i] < 0 ? -pcm[i] : pcm[i];
    l = pcm[2 * i];
    r = pcm[2 * i + 1];
    l = l < 0 ? -l : l;
    r = r < 0 ? -r : r;
    return l > r ? l : r;
}

void smp_peaks(const int16_t *pcm, int stereo, uint32_t a, uint32_t b, uint8_t *out, int w, uint32_t reads)
{
    uint32_t len = b > a ? b - a : 0;
    int c;
    for (c = 0; c < w; c++) {
        uint32_t s = a + (uint32_t)((len / (uint32_t)w) * (uint32_t)c + (len % (uint32_t)w) * (uint32_t)c / (uint32_t)w);
        uint32_t e = a + (uint32_t)((len / (uint32_t)w) * (uint32_t)(c + 1) + (len % (uint32_t)w) * (uint32_t)(c + 1) / (uint32_t)w);
        uint32_t st = (e - s) / reads + 1u, i;
        int32_t pk = 0;
        for (i = s; i < e; i += st) {
            int32_t v = frame_abs(pcm, stereo, i);
            if (v > pk) pk = v;
        }
        out[c] = (uint8_t)(pk >> 7);
    }
}

uint32_t smp_normalize(int16_t *pcm, uint32_t samples)
{
    uint32_t i, pk = 1, g;
    for (i = 0; i < samples; i++) {
        uint32_t v = (uint32_t)(pcm[i] < 0 ? -pcm[i] : pcm[i]);
        if (v > pk) pk = v;
    }
    g = (31651u << 12) / pk;              /* -0.3 dBFS, Q12 */
    if (g > 64u << 12) g = 64u << 12;     /* +36 dB at most */
    if (g <= 4096u) return 4096u;
    for (i = 0; i < samples; i++) {
        int32_t v = ((int32_t)pcm[i] * (int32_t)g) >> 12;
        pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return g;
}

uint32_t smp_bpm_guess(uint32_t frames)
{
    uint32_t bars;
    if (frames < PL_SR / 4u) return 0;
    for (bars = 1; bars <= 8; bars *= 2) {
        /* bpm x 10 = 4 bars beats x 60 x 10 / seconds */
        uint32_t b10 = (uint32_t)(2400u * bars) * (PL_SR / 10u) / (frames / 10u);
        if (b10 >= 700 && b10 < 1400) return b10;
    }
    return 0;
}

void smp_chop_equal(uint32_t a, uint32_t b, int n, uint32_t *at)
{
    uint32_t len = b - a;
    int i;
    for (i = 0; i <= n; i++)
        at[i] = a + (len / (uint32_t)n) * (uint32_t)i + (len % (uint32_t)n) * (uint32_t)i / (uint32_t)n;
}

/* an attack: the short envelope (~3 ms) rising over the long one (~60 ms) by a ratio, above a floor, and at
 * least 60 ms after the last one; the cut a few ms before the rise, at a zero crossing */
int smp_chop_attacks(const int16_t *pcm, int stereo, uint32_t a, uint32_t b, int sens, uint32_t *at, int max)
{
    int32_t fast = 0, slow = 0, ratio = 4096 * 3 - sens * 4096 * 2 / 100;   /* 3x .. 1x (Q12) */
    uint32_t i, last = a, gap = PL_SR * 6u / 100u, ka = PL_SR / 330u, ks = PL_SR / 16u;
    int n = 0;
    if (max < 1) return 0;
    at[n++] = a;
    for (i = a; i < b && n < max; i++) {
        int32_t v = frame_abs(pcm, stereo, i) << 8;
        fast += (v - fast) / (int32_t)ka;
        slow += (v - slow) / (int32_t)ks;
        if (i - last > gap && fast > 300 << 8 && (fast >> 6) > ((slow >> 6) * ratio >> 12) + (60 << 2)) {
            uint32_t c = i > a + PL_SR / 200u ? i - PL_SR / 200u : a;   /* 5 ms before */
            c = smp_zero_near(pcm, stereo, c, b, PL_SR / 400u);
            if (c > last + gap / 2u) {
                at[n++] = c;
                last = c;
            }
            slow = fast;                  /* (the new level: no second trigger on the same rise) */
        }
    }
    return n;
}

int smp_chop_level(const int16_t *pcm, int stereo, uint32_t a, uint32_t b, int32_t lvl, uint32_t *at, int max)
{
    uint32_t i, quiet = 0, gap = PL_SR / 20u;
    int n = 0;
    if (max < 1) return 0;
    at[n++] = a;
    for (i = a; i < b && n < max; i++) {
        if (frame_abs(pcm, stereo, i) < lvl) { quiet++; continue; }
        if (quiet >= gap && i > a) {
            uint32_t c = smp_zero_near(pcm, stereo, i, b, PL_SR / 400u);
            if (c > at[n - 1]) at[n++] = c;
        }
        quiet = 0;
    }
    return n;
}

uint32_t smp_zero_near(const int16_t *pcm, int stereo, uint32_t p, uint32_t lim, uint32_t w)
{
    uint32_t d;
    for (d = 0; d < w; d++) {
        uint32_t q[2] = { p + d, p >= d ? p - d : p };
        int k;
        for (k = 0; k < 2; k++) {
            uint32_t j = q[k];
            int32_t x0, x1;
            if (j == 0 || j >= lim) continue;
            x0 = stereo ? pcm[2 * (j - 1)] + pcm[2 * (j - 1) + 1] : pcm[j - 1];
            x1 = stereo ? pcm[2 * j] + pcm[2 * j + 1] : pcm[j];
            if ((x0 <= 0 && x1 >= 0) || (x0 >= 0 && x1 <= 0)) return j;
        }
    }
    return p;
}
