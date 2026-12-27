/* SPDX-License-Identifier: MIT
 * PADLOOP: the SP-404MKII's effects as the user sees them (MFX List, pp. 143-157): names, parameters, ranges, and
 * what the DSP module "mfx" (kernel/dsp/fx/mfx, mfx_wire.h) is sent for them.  No hardware here: another device's
 * DSP takes the same words.  An effect's first three parameters are CTRL 1-3, the others its sub-parameters.
 */
#ifndef PL_MFX_H
#define PL_MFX_H
#include <stdint.h>
#include "mfx_wire.h"

enum {
    MFX_BYPASS, MFX_FILTDRV, MFX_RESO, MFX_SYNCDLY, MFX_ISO, MFX_LOOPER, MFX_SCATTER, MFX_DOWNER, MFX_HADOU,
    MFX_KODAMA, MFX_ZANZOU, MFX_TOGURO, MFX_SBF, MFX_STOPPER, MFX_TAPE, MFX_TCDLY, MFX_SUPER, MFX_WARM, MFX_V303,
    MFX_V404, MFX_CASS, MFX_LOFI, MFX_REVERB, MFX_CHORUS, MFX_JUNO, MFX_FLANGER, MFX_PHASER, MFX_WAH, MFX_SLICER,
    MFX_TREM, MFX_CHROMPS, MFX_HYPER, MFX_RING, MFX_CRUSH, MFX_OD, MFX_DIST, MFX_EQ, MFX_COMP, MFX_SXREV, MFX_SXDLY,
    MFX_CLOUD, MFX_SPIN, MFX_DJDLY, MFX_AUTOP, MFX_VOCODER, MFX_HARMONY, MFX_AMP, MFX_N
};
#define MFX_NPAR 6

const char *mfx_name(int t);
int  mfx_np(int t);                       /* its parameters, 0..6 */
const char *mfx_pname(int t, int i);
/* values are kept as int16, min..max; v[]: the effect's six (a rate's or a time's range follows its SYNC) */
void mfx_range(int t, int i, const int16_t *v, int *min, int *max);
int  mfx_def(int t, int i);
void mfx_pval(int t, int i, const int16_t *v, char *b, int n);     /* the value as text */
void mfx_pset(int t, int i, int16_t *v, int x);                    /* clamped; SYNC turned moves its time with it */
void mfx_check(int t, int16_t *v);
int  mfx_jog(int t, int i, const int16_t *v, int d);               /* the value d detents on */
/* effect t, on, with v, for one of the module's effects: MFX_NW words; rate: the DSP's, Hz */
void mfx_wire(int t, int on, const int16_t *v, uint32_t *w);

/* the lists the manual gives: BUS 3 / 4 (Bypass first), DIRECT FX, INPUT FX (Bypass first); MFX's own order is
 * DIRECT's.  n: how many */
const uint8_t *mfx_list_bus(int *n);
const uint8_t *mfx_list_direct(int *n);
const uint8_t *mfx_list_input(int *n);
#endif
