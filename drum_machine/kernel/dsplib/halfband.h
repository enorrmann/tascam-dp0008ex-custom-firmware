/* SPDX-License-Identifier: MIT
 * The kernel's half-rate stage (audio.c fill_half, kernel 1.55): 22.05 kHz back up to 44.1 kHz with a half-band
 * FIR, 31 taps, of which the odd phase's 8 symmetric pairs (Q14: flat to 8.6 kHz, -1.4 dB at 10 kHz, the images
 * under -55 dB).  The history is packed stereo, as the DAC takes it: (L << 16) | (R & 0xffff), 16 bits each.
 *
 *   hb_pack(l, r)          a 24-bit mix sample pair to the packed 16 bits (rounded, saturated)
 *   hb_up_c(dst, h, m)     the C model: m input frames h[HB_H .. HB_H + m - 1], h[0 .. HB_H - 1] the frames
 *                          before them; 2 m output frames: dst[2i] = h[i + HB_N - 1], dst[2i + 1] between
 *                          h[i + HB_N - 1] and h[i + HB_N]
 *   hb_up_emac(dst, h, m)  the same on the EMAC (kernel 1.56): both channels at once with MAC.W on the packed
 *                          words' halves, 32 MACs a frame where the C does 16 32-bit multiplies; integer mode
 *                          for the call, the caller's MACSR restored, ACC0 / ACC1 used
 *   hb_check(runs)         the EMAC form against the model (0 = the same); the kernel runs it at boot and keeps
 *                          the C model if it is not 0
 *
 * Checks (PORTING.md, the EMAC rule): kernel/tools/halfband/check.sh (qemu, on tools/emacsim: the EMAC form, the
 * model and the kernel's 1.55 code on separate channels, word for word); hb_check on the unit.
 */
#ifndef HALFBAND_H
#define HALFBAND_H
#include <stdint.h>
#include "cfint.h"

#define HB_N     8                               /* odd-phase pairs */
#define HB_H     (2 * HB_N - 1)                  /* history kept between calls */

/* the odd phase, sum x 2 = 16384 */
#define HB_C0 10349
#define HB_C1 (-3199)
#define HB_C2 1652
#define HB_C3 (-934)
#define HB_C4 522
#define HB_C5 (-274)
#define HB_C6 127
#define HB_C7 (-50)

CF_INLINE uint32_t hb_pack(int32_t l, int32_t r)
{
    l = cf_sat16((l + 0x80) >> 8);
    r = cf_sat16((r + 0x80) >> 8);
    return ((uint32_t)l << 16) | ((uint32_t)r & 0xffffu);
}

CF_INLINE int32_t hb_round(int32_t a) { return cf_sat16((a + 8192) >> 14); }

/* the odd output from one channel's 16 samples x[0..15] (between x[7] and x[8]) */
#define HB_ODD(x) hb_round(HB_C0 * (x(7) + x(8)) + HB_C1 * (x(6) + x(9)) + HB_C2 * (x(5) + x(10)) + \
                           HB_C3 * (x(4) + x(11)) + HB_C4 * (x(3) + x(12)) + HB_C5 * (x(2) + x(13)) + \
                           HB_C6 * (x(1) + x(14)) + HB_C7 * (x(0) + x(15)))

static inline void hb_up_c(uint32_t *dst, const uint32_t *h, uint32_t m)
{
    uint32_t i;
    for (i = 0; i < m; i++, h++) {
#define HB_L(k) ((int32_t)h[k] >> 16)
#define HB_R(k) ((int32_t)(int16_t)h[k])
        int32_t l = HB_ODD(HB_L), r = HB_ODD(HB_R);
#undef HB_L
#undef HB_R
        dst[2 * i] = h[HB_N - 1];
        dst[2 * i + 1] = ((uint32_t)l << 16) | ((uint32_t)r & 0xffffu);
    }
}

#if CF_EMAC
/* one tap: the next packed word, its upper half (L) into ACC0, its lower (R) into ACC1, times coefficient c */
#define HB_TAP(c, hc) "move.l (%[p])+,%%d0\n\t" \
                      "EM_MACW %%d0, u, %[" #c "], " #hc ", 0\n\t" \
                      "EM_MACW %%d0, l, %[" #c "], " #hc ", 1\n\t"
CF_INLINE void hb_up_emac(uint32_t *dst, const uint32_t *h, uint32_t m)
{
    /* the coefficients two to a register: (c0 c1) (c2 c3) (c4 c5) (c6 c7), upper : lower half */
    const uint32_t k01 = ((uint32_t)HB_C0 << 16) | ((uint32_t)HB_C1 & 0xffffu);
    const uint32_t k23 = ((uint32_t)HB_C2 << 16) | ((uint32_t)HB_C3 & 0xffffu);
    const uint32_t k45 = ((uint32_t)HB_C4 << 16) | ((uint32_t)HB_C5 & 0xffffu);
    const uint32_t k67 = ((uint32_t)HB_C6 << 16) | ((uint32_t)HB_C7 & 0xffffu);
    uint32_t old, i;
    __asm__ volatile(CF_EMAC_INC "EM_RDMACSR %0\n\tEM_MACSRI 0\n\tEM_TOACCI 0, 0\n\tEM_TOACCI 0, 1" : "=d"(old));
    for (i = 0; i < m; i++, h++) {
        const uint32_t *p = h;
        int32_t l, r;
        __asm__ volatile(CF_EMAC_INC
                         HB_TAP(k67, l) HB_TAP(k67, u) HB_TAP(k45, l) HB_TAP(k45, u)    /* x0..x3: c7 c6 c5 c4 */
                         HB_TAP(k23, l) HB_TAP(k23, u) HB_TAP(k01, l) HB_TAP(k01, u)    /* x4..x7: c3 c2 c1 c0 */
                         HB_TAP(k01, u) HB_TAP(k01, l) HB_TAP(k23, u) HB_TAP(k23, l)    /* x8..x11: c0 c1 c2 c3 */
                         HB_TAP(k45, u) HB_TAP(k45, l) HB_TAP(k67, u) HB_TAP(k67, l)    /* x12..x15: c4 c5 c6 c7 */
                         "EM_MOVCLR 0, %[l]\n\t"
                         "EM_MOVCLR 1, %[r]"
                         : [l] "=&d"(l), [r] "=&d"(r), [p] "+a"(p)
                         : [k01] "r"(k01), [k23] "r"(k23), [k45] "r"(k45), [k67] "r"(k67)
                         : "d0", "memory");
        l = hb_round(l);
        r = hb_round(r);
        dst[2 * i] = h[HB_N - 1];
        dst[2 * i + 1] = ((uint32_t)l << 16) | ((uint32_t)r & 0xffffu);
    }
    __asm__ volatile(CF_EMAC_INC "EM_MACSR %0" : : "d"(old));
}
#undef HB_TAP
#else
static inline void hb_up_emac(uint32_t *dst, const uint32_t *h, uint32_t m) { hb_up_c(dst, h, m); }
#endif

/* (1.59) Down: 44.1 kHz to 22.05 kHz (the codec's input at half rate, audio.c audio_input_*), the same filter
 * read the other way.  The taps in Q15: the centre 16384 (0.5), the odd ones the up's Q14 values (each half its
 * weight there), so the sum is 32768: unity at DC.  Packed stereo in and out, as the up.
 *
 *   hb_down_c(dst, h, m)     the C model: m output frames from h[0 .. 2 m + HB_DH - 1]; dst[i] is centred on
 *                            h[2 i + HB_DH / 2]: the input's 15 frames of delay (0.34 ms at 44.1 kHz).  The caller
 *                            keeps the last HB_DH frames (and an odd one left over) for the next call
 *   hb_down_emac(dst, h, m)  the same on the EMAC: MAC.W on the packed halves, L into ACC0 and R into ACC1, 17
 *                            MACs a channel; integer mode for the call, the caller's MACSR restored
 *   hb_down_check(runs)      the EMAC form against the model (0 = the same): BOOTCHECK at boot (CHECK=1 builds)
 *
 * The sum's bound: 32768 x (16384 + 2 x 17107) < 2^31, the same in the model's int32 and in the accumulator. */
#define HB_DH    (4 * HB_N - 2)                  /* input history before the new frames: 30 */
#define HB_DC    16384                           /* the centre tap, Q15 */

CF_INLINE int32_t hb_dround(int32_t a) { return cf_sat16((a + 16384) >> 15); }

/* one channel's output from x(0) .. x(30) */
#define HB_DOWN(x) hb_dround(HB_DC * x(15) + HB_C0 * (x(14) + x(16)) + HB_C1 * (x(12) + x(18)) + \
                             HB_C2 * (x(10) + x(20)) + HB_C3 * (x(8) + x(22)) + HB_C4 * (x(6) + x(24)) + \
                             HB_C5 * (x(4) + x(26)) + HB_C6 * (x(2) + x(28)) + HB_C7 * (x(0) + x(30)))

static inline void hb_down_c(uint32_t *dst, const uint32_t *h, uint32_t m)
{
    uint32_t i;
    for (i = 0; i < m; i++, h += 2) {
#define HB_L(k) ((int32_t)h[k] >> 16)
#define HB_R(k) ((int32_t)(int16_t)h[k])
        int32_t l = HB_DOWN(HB_L), r = HB_DOWN(HB_R);
#undef HB_L
#undef HB_R
        dst[i] = ((uint32_t)l << 16) | ((uint32_t)r & 0xffffu);
    }
}

#if CF_EMAC
/* one tap: the packed word at frame k, its upper half (L) into ACC0, its lower (R) into ACC1, times c */
#define HB_DTAP(k, c, hc) "move.l " #k "*4(%[p]),%%d0\n\t" \
                          "EM_MACW %%d0, u, %[" #c "], " #hc ", 0\n\t" \
                          "EM_MACW %%d0, l, %[" #c "], " #hc ", 1\n\t"
CF_INLINE void hb_down_emac(uint32_t *dst, const uint32_t *h, uint32_t m)
{
    const uint32_t k01 = ((uint32_t)HB_C0 << 16) | ((uint32_t)HB_C1 & 0xffffu);
    const uint32_t k23 = ((uint32_t)HB_C2 << 16) | ((uint32_t)HB_C3 & 0xffffu);
    const uint32_t k45 = ((uint32_t)HB_C4 << 16) | ((uint32_t)HB_C5 & 0xffffu);
    const uint32_t k67 = ((uint32_t)HB_C6 << 16) | ((uint32_t)HB_C7 & 0xffffu);
    const uint32_t kc = (uint32_t)HB_DC << 16;
    uint32_t old, i;
    __asm__ volatile(CF_EMAC_INC "EM_RDMACSR %0\n\tEM_MACSRI 0\n\tEM_TOACCI 0, 0\n\tEM_TOACCI 0, 1" : "=d"(old));
    for (i = 0; i < m; i++, h += 2) {
        const uint32_t *p = h;
        int32_t l, r;
        __asm__ volatile(CF_EMAC_INC
                         HB_DTAP(0, k67, l) HB_DTAP(2, k67, u) HB_DTAP(4, k45, l) HB_DTAP(6, k45, u)
                         HB_DTAP(8, k23, l) HB_DTAP(10, k23, u) HB_DTAP(12, k01, l) HB_DTAP(14, k01, u)
                         HB_DTAP(15, kc, u)
                         HB_DTAP(16, k01, u) HB_DTAP(18, k01, l) HB_DTAP(20, k23, u) HB_DTAP(22, k23, l)
                         HB_DTAP(24, k45, u) HB_DTAP(26, k45, l) HB_DTAP(28, k67, u) HB_DTAP(30, k67, l)
                         "EM_MOVCLR 0, %[l]\n\t"
                         "EM_MOVCLR 1, %[r]"
                         : [l] "=&d"(l), [r] "=&d"(r)
                         : [p] "a"(p), [k01] "r"(k01), [k23] "r"(k23), [k45] "r"(k45), [k67] "r"(k67), [kc] "r"(kc)
                         : "d0", "memory");
        l = hb_dround(l);
        r = hb_dround(r);
        dst[i] = ((uint32_t)l << 16) | ((uint32_t)r & 0xffffu);
    }
    __asm__ volatile(CF_EMAC_INC "EM_MACSR %0" : : "d"(old));
}
#undef HB_DTAP
#else
static inline void hb_down_emac(uint32_t *dst, const uint32_t *h, uint32_t m) { hb_down_c(dst, h, m); }
#endif

/* the down's EMAC form against its model, random blocks and the extremes: the words that differ */
static inline uint32_t hb_down_check(uint32_t runs)
{
    static uint32_t h[HB_DH + 64], a[32], b[32];
    uint32_t s = 0x9E3779B9u, bad = 0, n, i, k;
    for (n = 0; n < runs; n++) {
        for (i = 0; i < HB_DH + 64; i++) {
            s ^= s << 13, s ^= s >> 17, s ^= s << 5;
            h[i] = (n & 3u) ? s : (n & 4u ? 0x80008000u : 0x7fff7fffu) ^ (s & 0x000f000fu);
        }
        k = 1u + n % 32u;
        hb_down_c(a, h, k);
        hb_down_emac(b, h, k);
        for (i = 0; i < k; i++)
            bad += a[i] != b[i];
    }
    return bad;
}

/* runs random blocks (full-scale and small values), the EMAC form against the model: the words that differ */
static inline uint32_t hb_check(uint32_t runs)
{
    static uint32_t h[HB_H + 32], a[64], b[64];
    uint32_t s = 0x2545F491u, bad = 0, n, i, k;
    for (n = 0; n < runs; n++) {
        for (i = 0; i < HB_H + 32; i++) {
            s ^= s << 13, s ^= s >> 17, s ^= s << 5;
            h[i] = (n & 3u) ? s : (n & 4u ? 0x80008000u : 0x7fff7fffu) ^ (s & 0x000f000fu);   /* (the extremes) */
        }
        k = 1u + n % 32u;
        hb_up_c(a, h, k);
        hb_up_emac(b, h, k);
        for (i = 0; i < 2u * k; i++)
            bad += a[i] != b[i];
    }
    return bad;
}

#endif
