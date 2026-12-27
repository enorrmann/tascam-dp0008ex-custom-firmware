/* PADLOOP: what app.c lends to the UI's other files (smpedit.c): notices, the pads' questions, the pad selected.
 * All of it is the UI task's. */
#ifndef APPI_H
#define APPI_H

#include "app.h"
#include "kernel.h"
#include "spkeys.h"

#define RATE PL_SR
void elog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* a line of the CPU log (LOG=1) */
void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void changed(void);                       /* the session is to be saved */
sess_t *app_sess(void);
pl_pad_t *P(void);                        /* the pad selected */
void pad_label(char *b, int n, int pad);
void secs3(char *b, int n, uint32_t frames);
int  bank_protected(int pad);
int  pad_ok_to_fill(int pad, const char *what);   /* empty, or the user agreed */
int  ask_pad(const char *what, const char *l2);   /* "Press Pad": the pad, -1 none */
void bank_step(int d);
void file_to_pad(int pad, const char *file, const char *what, const char *name);
int  new_file(char *name, int n, char *path, int pn);
void write_progress(uint32_t d, uint32_t t);
/* a screen of its own takes the pads: they neither play nor select, app_pads_hit says which one was pressed */
void app_pads(int take);
int  app_pads_hit(void);                  /* 0..PL_PADS-1, -1 none */
const char *app_note(void);               /* the notice on now, "" none */

/* smpedit.c */
uint32_t zero_snap(const pl_smp_t *s, uint32_t p, int dir);   /* the zero crossing nearest p (dir: past it, that way) */
void wave_view(const pl_smp_t *s, uint32_t a, uint32_t len, uint8_t out[128]);   /* the outline of [a, a + len) */
void zoom_window(const pl_smp_t *s, uint32_t at, int zoom, uint32_t *a, uint32_t *len);   /* 1 / 2^zoom around at */
int  num_entry(const char *what, uint32_t *v, uint32_t max);   /* a position by its digits: 1 = taken */
void marker_screen(void);                 /* SHIFT + START/END */
void merge_screen(void);                  /* SHIFT + RESAMPLE */
void smpedit_restore(void);               /* the pad a preview borrowed, as it was (the shutdown hook) */
extern uint8_t edit_snap;                 /* SNAP to Zero-Cross */

/* more of app.c, for ptn.c */
int  app_get(struct panel_event *e, uint32_t ms);     /* sys_get_event for a screen of its own: a pad goes to the app's
                                           * pad handler (app_pads_hit then says which) and returns 0 */
int  app_event(struct panel_event *e, uint32_t ms);   /* app_get, the app's background work done first */
void app_chain_end(void);                 /* a chain ended: a RESAMPLE of it too */
int  app_proj(void);                      /* the project open */
int  app_tempo(void);                     /* x 10 */
void app_tempo_step(int d);               /* 1 BPM a step (SHIFT: 0.1) */
const char *app_scale_name(void);
void app_scale_next(void);
int  app_in_scale(int note);              /* note (0 = the root) is in CHROMATIC's scale */
void app_pat_snapshot(int pat);           /* its undo */
void app_quiet(void);                     /* everything that sounds off, effects and input too; waits for it */
void app_offline(int on);                 /* 1: the audio callbacks give silence, pl_render is the caller's */
void app_restore(void);                   /* the settings app_quiet took down */

/* a value screen; a list of "name: value" rows whose number may change with a pick */
void value_screen(const char *what, int (*get)(void), void (*set)(int), int mn, int mx, int bank,
                  void (*show)(int v, char *b, int n));
void list_rows(const char *t, int (*rows)(void), void (*label)(int, char *, int), void (*pick)(int));
void app_motion_note(int b);              /* BUS 1 / 2's (b 0, 1) effect changed: recorded, with EFX MOTION REC on */
uint8_t *app_mfx_top(void);               /* SESSION.BIN's MFX TOP */
void app_sys_changed(void);
void app_dsp_page(void);

/* efx.c: the effects.  i: MFX_IN, MFX_B1 .. B4; k: the value 0..2 CTRL 1-3, 3..5 the sub-parameters */
void efx_init(void);
void efx_defaults(void);
void efx_check(void);
void efx_save(int now);                   /* FAVORITE.BIN, when it changed */
int  efx_type(int i);
int  efx_on(int i);
void efx_get(int i, int t, int16_t *v);
void efx_push(int i);
void efx_push_all(void);
void efx_bypass(int how);
int  efx_val(int i, int k);
void efx_put(int i, int k, int x);
void efx_jog(int i, int k, int d);
void efx_range(int i, int k, int *mn, int *mx);
void efx_text(int i, int k, char *b, int n);
int  efx_pos(int i, int k);
void efx_knob(int i, int k, int v);
void efx_take(int i);
void efx_swap(void);
void efx_save_main(void);
void efx_b34_off(void);
void efx_input_screen(void);
void efx_setting(void);

void efx_set_type(int i, int t);          /* INPUT's, BUS 3's, BUS 4's effect */
void efx_b34(int on);

/* proj names (app.c: NAMES.BIN) */
const char *proj_name(int n);

/* ptn.c */
int  multipad_export(void);
void trrec_screen(void);                  /* TR-REC on S.pat */
void quantize_screen(void);
void range_del_screen(void);
void ptn_copy_screen(void);
void chain_screen(int c);
void chain_play(int c);
void chain_poll(void);
void chain_stop(void);
int  chain_playing(void);                 /* the chain that plays, -1 */

#endif
