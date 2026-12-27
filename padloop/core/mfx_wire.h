/* PADLOOP: the words between the effects' tables (mfx.c: the SP-404MKII's parameters) and what runs them (mfxcf.c,
 * the ColdFire).  The same words as the R24 version's, whose processor is a module on its DSP: mfx.c, the projects
 * and the motions are the same files in both.
 *
 * Five effects run: MFX_IN (the input's), MFX_B1..MFX_B4 (another application's build says how many: LOOPER, one a
 * track, -DMFX_INST=8). Each has MFX_NW words:
 *   0  algorithm (A_*) | variant << 8 | on << 16 | effect id << 24 (another id: the effect starts from rest)
 *   1  dry gain | wet gain << 16, Q12
 *   2..4  six int16 arguments, two a word (low half first); per algorithm: mfxcf.c
 * Times: > 0 ms (or mHz for a rate), < 0 ticks (96 a quarter note).
 */
#ifndef MFX_WIRE_H
#define MFX_WIRE_H

#ifndef MFX_INST
#define MFX_INST    5
#endif
enum { MFX_IN, MFX_B1, MFX_B2, MFX_B3, MFX_B4, MFX_NI = MFX_INST };
#define MFX_NW      5
/* (the routing and the side chain's levels go by the calls: engine.c fx_chain; mfxr_side) */
#define MFX_W_BEAT  (MFX_INST * MFX_NW)       /* the beat: 2^32 = 48 quarter notes */
#define MFX_W_FPT   (MFX_INST * MFX_NW + 1)   /* frames a tick (96 a quarter note), Q16 */
#define MFX_NP      (MFX_INST * MFX_NW + 2)

enum {
    A_NONE, A_FILT, A_RESO, A_DLY, A_ISO, A_LOOP, A_SCAT, A_DOWN, A_REV, A_SBF, A_TAPE, A_SUPER, A_SAT, A_VINYL,
    A_LOFI, A_CHO, A_PHA, A_SLICE, A_TREM, A_PS, A_RING, A_EQ, A_COMP, A_CLOUD, A_SPIN, A_VOICE, A_VOCO, A_N
};
#endif
