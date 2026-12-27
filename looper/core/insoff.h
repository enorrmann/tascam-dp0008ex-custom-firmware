/* SPDX-License-Identifier: MIT
 * LOOPER: a loop through its track's insert, off line: what FREEZE writes (insoff.c; ui/import.c runs it). */
#ifndef INSOFF_H
#define INSOFF_H
#include <stdint.h>
#include "sample.h"

uint32_t io_need(int type, const int16_t *v);     /* bytes of memory the effect asks for, 0 none */
/* s, a loop of `bars` bars of `beats` beats, through effect `type` (mfx.h) with v, as it sounds going round: what was still
 * sounding of its end is in its start.  Half its level (LP_WET, lp.h), 16 bits with dither, s->frames of them to d; its last
 * LP_SEAM frames crossfaded into what sounded before its first.  mem: io_need bytes.  0 ok, -1 a read or a write failed */
int io_render(const sm_src_t *s, const sm_dst_t *d, int type, const int16_t *v, uint32_t bars, uint32_t beats, void *mem);
#endif
