/* SPDX-License-Identifier: MIT
 * The import resampler's kernel (rstab.c, made by tools/gen_rstab.py): a windowed sinc, one side, RS_NZ zero crossings
 * of RS_NPC points each (linear interpolation between them at run time), Q15; Kaiser beta 7.86 (~80 dB), cutoff 0.92
 * of the lower rate's Nyquist.  (k2.1) In the kernel: the drum machine's import (wavconv.c) and PADLOOP's (ui/wav.c)
 * read the same table. */
#ifndef RSTAB_H
#define RSTAB_H
#include <stdint.h>
#define RS_NZ   32
#define RS_NPC  128
#define RS_N    (RS_NZ * RS_NPC)
extern const int16_t rs_kernel[RS_N + 1];
#endif
