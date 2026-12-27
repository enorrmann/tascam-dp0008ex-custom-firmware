/* Ported engines on the DP-008EX (xeng_ui.c) */
#ifndef XENG_UI_H
#define XENG_UI_H
#include <stdint.h>
#include "xeng.h"

#define RATE_HZ 44100

struct panel_event;

const struct xeng *xui_engine(void);       /* the ported engine playing, 0 = the JT-4000 engine */
int  xui_live(void);                        /* (k2.1) its screen moves by itself: redraw it at the live rate */
const char *xui_engine_name(void);
void xui_sram_init(void);                   /* clears the engines' SRAM1 areas: first thing at start */
int xui_jt_ready(void);                     /* the JT engine's code is in SRAM0 (else: silence) */
uint32_t app_load_pct(void);                /* app.c: the render's load, % (0.2 s) */
void xui_load(void);                        /* ENGINE.BIN: starts the engine saved there */
void xui_save(void);
void xui_poll_save(void);
int  xui_select(void);                      /* engine menu; 1 = changed */
int xui_render(int32_t *lr, int32_t *send, uint32_t frames);   /* (k2.1) 1: the SDK's engines write every block */
void xui_set_voices(int n);                 /* the Polyphony setting (1..16): to the engine now and at each start */
struct jtrk_out;
const struct jtrk_out *xui_trk_out(void);  /* the engine in its tracker mode (TRACK EDIT plays it), else 0 */
void xui_draw(const char *note);
int  xui_editing(void);                     /* REC LED */
void xui_fx_changed(void);                  /* the DSP module changed (FX screen): send layout */
int  xui_bpm(void);
int  xui_pad_leds(void);                    /* the engine's pad lights, -1 = none (the pads held) */                         /* tempo for the DSP delay, 0 = the JT's */
void xui_event(const struct panel_event *e);
void xui_key(int pad, int note, int on);
const char *xui_controls(uint32_t changed_mask);
void xui_menu(void);
#endif
