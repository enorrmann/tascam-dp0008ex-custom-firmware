/* PADLOOP: the SP-404MKII's effects on the ColdFire: INPUT FX, BUS 1 .. BUS 4 and the side chain (mfxcf.c).  mfx.c
 * (no hardware) turns an effect's parameters into MFX_NW words, mfx_wire.h: an algorithm and its arguments; five
 * instances run any of them.  In the render only (pl_render: the EMAC in fractional mode). */
#ifndef MFXCF_H
#define MFXCF_H

#include <stdint.h>
#include "mfx_wire.h"

extern uint32_t mfxr_w[MFX_NP];           /* the words: MFX_NW an effect, then MFX_W_BEAT, MFX_W_FPT */
extern volatile uint8_t mfxr_act;         /* bit k: effect k runs (on, or fading out) */

#define MFXR_SCRATCH 2080u                /* bytes of SRAM the effects work in, 16-aligned, theirs only during a call */
void mfxr_init(void *scratch);
void mfxr_new(int k);                     /* its words changed */
void mfxr_run(int k, int32_t *x, uint32_t n);   /* in place: stereo, 24-bit scale; n a multiple of PL_FXBLK */
/* the side chain at a bus's output (1 DRY, 2..5 BUS 1..4): src's level holds tgt down.  w: MFX_W_SC's word */
void mfxr_side(uint32_t at, uint32_t src, uint32_t tgt, uint32_t w, int32_t *x, uint32_t n);

/* the delay lines (the SDRAM): what the effect in k's words takes, bytes (0 none); given and taken by the UI task */
uint32_t mfxr_need(int k);
uint32_t mfxr_have(int k);
void     mfxr_mem(int k, void *mem, uint32_t bytes);

#endif
