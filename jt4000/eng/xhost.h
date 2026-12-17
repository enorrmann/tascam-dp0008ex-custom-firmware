/*
 * Runs an engine ported from the SDK examples as the JT-4000 runs it: 32 kHz,
 * mono, 64-sample blocks into an int16 buffer (the example's render(),
 * ported to fixed point with eng/xdsp), then the analog filter (the SDK simulator's stand-in,
 * set by xd_filter() = jt_filter() and by the faders; only in the engines whose cutoff it
 * is, the others are dry: KNOB_ASSIGN.md), resampled to the
 * DP-008EX's 44.1 kHz, master level, both channels.
 *
 * An engine fills a struct xsdk and builds its struct xeng from the xh_*
 * calls below, with an init of its own that calls xh_start (see eng/acid.c).
 */
#ifndef XHOST_H
#define XHOST_H

#include <stdint.h>
#include "xeng.h"
#include "xdsp.h"

struct xsdk {
    void (*reset)(void);                   /* power-on state (the example's static initialisers) */
    void (*preset)(int n);                 /* vals = preset n, then what apply does */
    void (*apply)(void);                   /* after vals changed (UI task) */
    void (*key)(int note, int vel);        /* audio context; vel 0 = released */
    void (*stop)(void);                    /* audio context: everything quiet, sequencers stop */
    void (*render)(int16_t *out, int n);   /* audio context: the example's render, n = 64 */
    void (*control)(int c, int v);         /* audio context, optional: XC_* past XC_SENDMODE (XC_PAD: pad + 0x100 pressed) */
    int16_t *send_src;                     /* optional: what render leaves here (64, as out) goes to the sends
                                            * in place of the output (the synth without its drums), filtered as it */
    uint8_t keyed;                         /* its own DSP module takes xh_ctl on send B: 1 as it is, 2 a pulse
                                            * (back to 0 after each block sent) */
    uint8_t dry;                           /* 1: no analog filter, the render as it is (its own filters
                                            * only); the faders' XC_FILTER is ignored */
    int16_t *send_b;                       /* optional: what render leaves here (64, as out) goes to send B
                                            * as well, at its own level (in the samples), unfiltered; while
                                            * xh_send_b(1) (ACID: the hats into the delay) */
};

void xh_start(const struct xsdk *s);       /* from the engine's xeng init */
void xh_post(int cmd, int a, int b);
void xh_render(int32_t *lr, int32_t *send, uint32_t frames);
void xh_preset(int n);
void xh_apply(void);
/* the DSP effects' sends (an engine with an fx hook): reverb (send A) and
 * delay (send B) levels, Q15, of the output after the filter and master
 * (or of the engine's send_src, through the same filter, after master);
 * the layout as XC_SENDMODE says.  Off (the default): the sends are 0. */
void xh_send(int on, int rev_q15, int dly_q15);
void xh_send_b(int on);                    /* xsdk.send_b on / off */
/* the engine's own reverb / delay (the SDK's, send type) run on the DSP's
 * "revdly" (xeng fx(): its settings): how much of the output goes to each,
 * Q24 0..1, on top of the knobs' sends.  xh_int_fx = 1: the engines run
 * them themselves instead (the host tests, against the SDK). */
void xh_fx_send(int32_t rev_q24, int32_t dly_q24);
extern volatile uint8_t xh_int_fx;
/* 1 = the module loaded is the engine's own (xeng fx()): xh_fx_send's
 * levels go to it (else only the knobs' sends) and a keyed engine's send B
 * carries xh_ctl (the module's control word, 16-bit) instead of audio */
extern volatile uint8_t xh_own_fx;
/* the link's third send (kernel 1.58 FXH_MUX, a module of the engine's own that takes it): the output x this level
 * (Q24 0..1) into xh_auxp[] (the app's render callback points it at the kernel's audio_aux, 0 = none), frame by
 * frame across the render's calls */
void xh_fx_aux(int32_t q24);
extern int32_t *volatile xh_auxp;
extern volatile int16_t xh_ctl;
/* for the engines' fx(): an xd_reverb decay (Q24) as R.Size (0..100), a
 * time in 16 kHz samples (Q16) in ms, a gain (Q24) in % */
static inline int xh_rev_size(int32_t decay) { int s = (int)((decay - XF(0.2)) / (XF(0.75) / 100)); return s < 0 ? 0 : s > 100 ? 100 : s; }
static inline int xh_ms16(int32_t q16) { return (int)((q16 >> 16) / 16); }
static inline int xh_pct(int32_t q24) { int p = (int)(((q24 >> 8) * 100) >> 16); return p < 0 ? 0 : p > 100 ? 100 : p; }
/* faders 1 / 2 (XC_FILTER, 0..1000): an engine that drives the analog filter
 * itself sets xh_own_filter, and the faders only land here (the bits of
 * the ones moved since the engine started: 1 cutoff, 2 resonance) */
extern volatile uint8_t xh_own_filter;
int xh_fader(int *cut, int *res);

#endif
