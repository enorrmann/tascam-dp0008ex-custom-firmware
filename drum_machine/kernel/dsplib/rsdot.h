/* The samplers' import (PADLOOP ui/wav.c, LOOPER core/sample.c: the windowed sinc, OPTIMIZATIONS.md 6a) does one dot
 * product a frame: n packed stereo frames x[i] = (L << 16) | (R & 0xffff) times n Q14 coefficients c[i], both
 * channels at once:  *l = sum L(x[i]) c[i],  *r = sum R(x[i]) c[i]  (int32; the caller keeps 32768 sum|c| < 2^31).
 *   rs_dot_c   the model
 *   rs_dot     on the unit the EMAC (MAC.W on the packed halves, L into ACC0, R into ACC1; integer mode for the
 *              call, the caller's MACSR restored; c 4-aligned, n even); on the PC the model
 * Checks: pl_rsdot_check (padloop/core/plcheck.c) at boot in CHECK=1 builds and in padloop/tools/bench/span_check.sh (the emulated
 * chip's EMAC). */
#ifndef RSDOT_H
#define RSDOT_H
#include <stdint.h>

/* (k2.4) The import's whole loop: frames made one after another from a window x (SRAM) with a table of rows (phases), as
 * many as the window has (idx <= top; it reads x[idx .. idx + st]).  The row of a frame: ph itself (P > 0: ph steps by dr
 * modulo P), or ph (2^-32) rounded to 2^(32 - sh) rows, the last one the next frame's phase 0.  Q14 rows, rounded,
 * saturated.  Each row is read from the SDRAM where it is, a line (8 taps) a movem: until then it was copied to SRAM first,
 * and each frame's two calls had their stack in the SDRAM (LOOPER's import on the unit: 3,700 cycles a frame).
 *   rs_frames_c  the model
 *   rs_frames    on the unit the EMAC (integer mode for the call); on the PC the model.  tab and st: whole lines */
typedef struct {
    const uint32_t *x;
    const int16_t *tab;
    uint32_t st, idx, top, ph, dq, dr, P, sh;
} rs_walk_t;
uint32_t rs_frames_c(rs_walk_t *w, uint32_t *y, uint32_t n);   /* the frames made */
uint32_t rs_frames(rs_walk_t *w, uint32_t *y, uint32_t n);

/* n (a multiple of 8) 16-bit values against n others: sum a[i] b[i], 32 bits (the caller's levels).  a 4-aligned; a word
 * past the end of each is read (LOOPER's splices) */
int32_t rs_corr_c(const int16_t *a, const int16_t *b, uint32_t n);
int32_t rs_corr(const int16_t *a, const int16_t *b, uint32_t n);

void rs_dot_c(const uint32_t *x, const int16_t *c, uint32_t n, int32_t *l, int32_t *r);
void rs_dot(const uint32_t *x, const int16_t *c, uint32_t n, int32_t *l, int32_t *r);

#endif
