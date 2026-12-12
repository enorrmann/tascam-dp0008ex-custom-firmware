/*
 * What the ported SDK engines share: the page macros, common value names,
 * and XUI (the panel's code is built only for the device, not for benches).
 */
#ifndef XPORT_H
#define XPORT_H

#include "xhost.h"

#if defined(__mcoldfire__) && !defined(XBENCH)
#define XUI 1
#else
#define XUI 0
#endif

#define XPAGE(t, it) { t, it, (int)(sizeof it / sizeof it[0]), 0, 0 }
#define XNPAGES(p) ((int)(sizeof p / sizeof p[0]))

extern const char *const X_ONOFF[2];        /* off, on */
extern const char *const X_PLAY[2];         /* stop, play */
extern const char *const X_NUM[32];         /* "1".."32" */

/* 0..100 -> Q24 0..1 */
static inline int32_t xpct(int v) { return v >= -127 && v <= 127 ? (v * X1 + (v < 0 ? -50 : 50)) / 100 : v * (X1 / 100); }

/* the engine's picture helpers (device only) */
#if XUI
void xp_wave(int x0, int y0, int w, int h, const int32_t *v, int n);   /* -1..1 (Q24) as a line */
void xp_bar(int x, int y, int w, int h, int32_t v);                    /* 0..1 (Q24) */
#endif

#endif
