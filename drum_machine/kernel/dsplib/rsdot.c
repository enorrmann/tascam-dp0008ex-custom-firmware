/* The resamplers' dot product (rsdot.h; PADLOOP's, in the kernel since LOOPER).  On the unit in SRAM1's top: it runs
 * between the render's blocks, which empty the I-cache.  Eight taps a turn (four coefficient words). */
#include "rsdot.h"
#include "cfint.h"
#if defined(__mcoldfire__)
#define RS_HOT __attribute__((section(".sram1.text"), noinline, optimize("O2")))
#else
#define RS_HOT __attribute__((noinline))
#endif

void rs_dot_c(const uint32_t *x, const int16_t *c, uint32_t n, int32_t *l, int32_t *r)
{
    int32_t a = 0, b = 0;
    uint32_t i;
    for (i = 0; i < n; i++) {
        a += ((int32_t)x[i] >> 16) * c[i];
        b += (int32_t)(int16_t)x[i] * c[i];
    }
    *l = a;
    *r = b;
}

int32_t rs_corr_c(const int16_t *a, const int16_t *b, uint32_t n)
{
    int32_t s = 0;
    while (n--) s += *a++ * *b++;
    return s;
}

static inline __attribute__((always_inline)) const int16_t *rs_step(rs_walk_t *w)   /* this frame's row; then the next frame's place */
{
    uint32_t p = w->ph, r = p, q;
    if (w->P) {
        q = p + w->dr;
        if (q >= w->P) q -= w->P, w->idx++;
    } else {
        r = p + (1u << (w->sh - 1u));
        r = r < p ? 1u << (32u - w->sh) : r >> w->sh;
        q = p + w->dr;
        if (q < p) w->idx++;
    }
    w->ph = q;
    w->idx += w->dq;
    return w->tab + r * w->st;
}
uint32_t rs_frames_c(rs_walk_t *w, uint32_t *y, uint32_t n)
{
    uint32_t m = n;
    for (; m && w->idx <= w->top; m--) {
        const uint32_t *x = w->x + w->idx;
        const int16_t *c = rs_step(w);
        int32_t a, b;
        rs_dot_c(x, c, w->st, &a, &b);
        *y++ = cf_pack16(cf_sat16((a + 8192) >> 14), cf_sat16((b + 8192) >> 14));
    }
    return n - m;
}

#if CF_EMAC
/* a coefficient word (two taps): x in d4, the next one loaded beside the first product */
#define RS_C2(c) "EM_MACWLD %%d4, u, " c ", u, %[x], %%d5, 0\n\t" \
                 "EM_MACW %%d4, l, " c ", u, 1\n\t"               \
                 "EM_MACWLD %%d5, u, " c ", l, %[x], %%d4, 0\n\t" \
                 "EM_MACW %%d5, l, " c ", l, 1\n\t"
RS_HOT uint32_t rs_frames(rs_walk_t *w, uint32_t *y, uint32_t n)
{
    uint32_t old, m = n;
    __asm__ volatile(CF_EMAC_INC "EM_RDMACSR %0\n\tEM_MACSRI 0" : "=d"(old));
    for (; m && w->idx <= w->top; m--) {
        const uint32_t *x = w->x + w->idx;
        const int16_t *c = rs_step(w);
        uint32_t k = w->st >> 3;
        int32_t a, b;
        __asm__ volatile(CF_EMAC_INC
                         "EM_TOACCI 8192, 0\n\tEM_TOACCI 8192, 1\n\t"
                         "move.l (%[x])+,%%d4\n"
                         "1:\tmovem.l (%[c]),%%d0-%%d3\n\t"
                         "lea 16(%[c]),%[c]\n\t"
                         RS_C2("%%d0") RS_C2("%%d1") RS_C2("%%d2") RS_C2("%%d3")
                         "subq.l #1,%[k]\n\t"
                         "bne.s 1b\n\t"
                         "EM_MOVCLR 0, %%d0\n\tEM_MOVCLR 1, %%d1\n\t"
                         "move.l %%d0,%[a]\n\tmove.l %%d1,%[b]"
                         : [x] "+a"(x), [c] "+a"(c), [k] "+d"(k), [a] "=r"(a), [b] "=r"(b) : : "d0", "d1", "d2", "d3", "d4", "d5", "cc", "memory");
        *y++ = cf_pack16(cf_sat16(a >> 14), cf_sat16(b >> 14));
    }
    __asm__ volatile(CF_EMAC_INC "EM_MACSR %0" : : "d"(old));
    return n - m;
}
#undef RS_C2
#define RS_4 "EM_MACWLD %%d0, u, %%d1, u, %[a], %%d2, 0\n\t" \
             "EM_MACWLD %%d0, l, %%d1, l, %[b], %%d3, 0\n\t" \
             "EM_MACWLD %%d2, u, %%d3, u, %[a], %%d0, 0\n\t" \
             "EM_MACWLD %%d2, l, %%d3, l, %[b], %%d1, 0\n\t"
RS_HOT int32_t rs_corr(const int16_t *a, const int16_t *b, uint32_t n)
{
    uint32_t old;
    int32_t r;
    __asm__ volatile(CF_EMAC_INC
                     "EM_RDMACSR %[o]\n\tEM_MACSRI 0\n\tEM_TOACCI 0, 0\n\t"
                     "lsr.l #3,%[n]\n\t"
                     "move.l (%[a])+,%%d0\n\tmove.l (%[b])+,%%d1\n"
                     "1:\t" RS_4 RS_4
                     "subq.l #1,%[n]\n\t"
                     "bne.s 1b\n\t"
                     "EM_MOVCLR 0, %%d0\n\tEM_MACSR %[o]\n\t"
                     "move.l %%d0,%[r]"
                     : [a] "+a"(a), [b] "+a"(b), [n] "+d"(n), [o] "=&d"(old), [r] "=r"(r) : : "d0", "d1", "d2", "d3", "cc", "memory");
    return r;
}
#undef RS_4
#define RS_TAP2 "move.l (%[c])+,%%d1\n\t"                     /* two taps: c[0] in the upper half, c[1] in the lower */ \
                "move.l (%[x])+,%%d0\n\t"                     \
                "EM_MACW %%d0, u, %%d1, u, 0\n\t"             \
                "EM_MACW %%d0, l, %%d1, u, 1\n\t"             \
                "move.l (%[x])+,%%d0\n\t"                     \
                "EM_MACW %%d0, u, %%d1, l, 0\n\t"             \
                "EM_MACW %%d0, l, %%d1, l, 1\n\t"
RS_HOT void rs_dot(const uint32_t *x, const int16_t *c, uint32_t n, int32_t *l, int32_t *r)
{
    uint32_t old;
    int32_t a, b;
    __asm__ volatile(CF_EMAC_INC "EM_RDMACSR %0\n\tEM_MACSRI 0\n\tEM_TOACCI 0, 0\n\tEM_TOACCI 0, 1" : "=d"(old));
    for (; n >= 8; n -= 8)
        __asm__ volatile(CF_EMAC_INC RS_TAP2 RS_TAP2 RS_TAP2 RS_TAP2
                         : [x] "+a"(x), [c] "+a"(c) : : "d0", "d1", "memory");
    for (; n >= 2; n -= 2)
        __asm__ volatile(CF_EMAC_INC
                         "move.l (%[c])+,%%d1\n\t"
                         "move.l (%[x])+,%%d0\n\t"
                         "EM_MACW %%d0, u, %%d1, u, 0\n\t"
                         "EM_MACW %%d0, l, %%d1, u, 1\n\t"
                         "move.l (%[x])+,%%d0\n\t"
                         "EM_MACW %%d0, u, %%d1, l, 0\n\t"
                         "EM_MACW %%d0, l, %%d1, l, 1"
                         : [x] "+a"(x), [c] "+a"(c) : : "d0", "d1", "memory");
    if (n)
        __asm__ volatile(CF_EMAC_INC
                         "move.w (%[c]),%%d1\n\t"
                         "move.l (%[x]),%%d0\n\t"
                         "EM_MACW %%d0, u, %%d1, l, 0\n\t"
                         "EM_MACW %%d0, l, %%d1, l, 1"
                         : : [x] "a"(x), [c] "a"(c) : "d0", "d1", "memory");
    __asm__ volatile(CF_EMAC_INC "EM_MOVCLR 0, %0\n\tEM_MOVCLR 1, %1\n\tEM_MACSR %2"
                     : "=&d"(a), "=&d"(b) : "d"(old));
    *l = a;
    *r = b;
}
#undef RS_TAP2
#else
uint32_t rs_frames(rs_walk_t *w, uint32_t *y, uint32_t n) { return rs_frames_c(w, y, n); }
int32_t rs_corr(const int16_t *a, const int16_t *b, uint32_t n) { return rs_corr_c(a, b, n); }
void rs_dot(const uint32_t *x, const int16_t *c, uint32_t n, int32_t *l, int32_t *r) { rs_dot_c(x, c, n, l, r); }
#endif
