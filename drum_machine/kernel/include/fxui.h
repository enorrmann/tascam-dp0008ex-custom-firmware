/*
 * Effects editor service (kernel/src/fxui.c): the screen that picks the DSP
 * effect (dspfx.h), its rate, return level and parameters, and a compact
 * binary snapshot of all of it for the application to save with its own
 * data.  Generic: any application on the kernel can open it.
 *
 * Screen keys: jog = row (edit off) / value (edit on), F2 - / F3 +,
 * <<| |>> big steps while editing, REC or F4 = edit on / off,
 * HOME / MENU / REVERB / TRACK EDIT = leave (the key is returned).
 */
#ifndef FXUI_H
#define FXUI_H

#include <stdint.h>
#include "kernel.h"

/* idle: called while the screen waits (faders, autosave...), may be 0;
 * pass: events the screen does not use (REC1-8, PLAY, STOP...), may be 0.
 * Returns the key that closed the screen. */
int  fxui_screen(void (*idle)(void), void (*pass)(const struct panel_event *e));
/* one line "name value" of the loaded module's parameter id */
void fxui_value(int id, char *buf, int n);
/* snapshot: effect, rate, return, every module's values; bytes written
 * (0 = DSP down or buf too small) */
#define FXUI_SNAP_MAX 1200
int  fxui_save(uint8_t *buf, int max);
/* back from a snapshot (unknown modules are skipped); 0 = applied */
int  fxui_load(const uint8_t *buf, int n);

#endif
