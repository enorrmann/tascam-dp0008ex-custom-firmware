/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the engine's sample rate, and the per-sample
 * coefficients that follow from it, for C (engine.c, fxk.h) and the
 * assembly (fx_cf.S, fx_emac.S: plain numbers, no suffixes).
 *
 * 22 050 Hz since 2026-12-12: the kernel's half rate (audio_start(22050):
 * the output goes back up to 44.1 kHz through a half-band FIR, flat to
 * 8.6 kHz, -1.4 dB at 10 kHz), half the per-sample work.  Every time and
 * frequency of the engine is written from EF_SR_HZ, so 44 100 still
 * builds (the FM-1's own rate: compare with it there).
 */
#ifndef EFRATE_H
#define EFRATE_H

#ifndef EF_SR_HZ                          /* (-DEF_SR_HZ=44100: the PC build at the FM-1's rate) */
#define EF_SR_HZ 22050
#endif

#if EF_SR_HZ == 22050
#define FXK_DC_IN    374                  /* input DC blocker, 20 Hz: 2 pi 20 / sr, Q16 */
#define FXK_DC_OUT   93                   /* output DC, 5 Hz, Q16 */
#define FXK_HISS_A   16712                /* the hiss's one-pole, 2.5 kHz (0.3 at 44.1: 1 - 0.7^2), Q15 */
#define FXK_AGC_SH   5                    /* the automatic gain's steps: 1 / 32 a sample */
#define FXK_LIM_X4   1                    /* the limiter's release, 20 / 65536 a sample (x 4 of x 5) */
#elif EF_SR_HZ == 44100
#define FXK_DC_IN    187
#define FXK_DC_OUT   47
#define FXK_HISS_A   9830
#define FXK_AGC_SH   6
#define FXK_LIM_X4   0                    /* 10 / 65536 (x 2 of x 5) */
#else
#error "EF_SR_HZ: 22050 or 44100"
#endif
#define FXK_LIM_REL  (FXK_LIM_X4 ? 20 : 10)

#endif
