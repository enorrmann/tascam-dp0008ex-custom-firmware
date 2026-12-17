/*
 * Engines other than the JT-4000's own, ported from the JT-4000 SDK
 * examples (engines/sdk/examples) to the DP-008EX: fixed point, no FPU,
 * no 64-bit arithmetic, hot loops in SRAM0, filters on the EMAC.
 *
 * Each engine keeps the SDK's menu (pages of items over an int16 value
 * array), so the generic screen in ui/app.c edits any of them.
 *
 * Threads: xeng_key / xeng_stop / xeng_filter post to a queue the render
 * drains (lock-free, one writer: the UI task); values (vals[]) are written
 * by the UI and read by the render, then apply() recomputes the engine's
 * derived parameters (as the SDK's apply(), which also runs outside the
 * audio interrupt).
 */
#ifndef XENG_H
#define XENG_H

#include <stdint.h>

struct xeng_fx;

struct xeng_item {
    const char *name;
    int16_t idx;                           /* into vals[]; -1 = the preset */
    int16_t min, max;
    const char *const *names;              /* value names, or 0 = number */
};

struct panel_event;

/* names of an action row: REC (on its page) adds one to the value, and
 * apply() acts when it sees it change; a knob does not touch it */
extern const char *const XENG_ACTION[1];
/* rows of the UI's own (REC on them): save / load the selected pattern
 * through the engine's line_save / line_load; their value is not used */
extern const char *const XENG_LSAVE[1], *const XENG_LLOAD[1];
struct xeng_page {
    const char *title;                     /* 0: no page on that key (F1..F4, METRO, EQ) */
    const struct xeng_item *items;
    int n;
    /* items 0: a screen of the engine's own (a step grid...): it draws rows
     * 1..6, gets the keys (and the pads, code K_REC1..8, value their note) first; returns 1
     * when it used one */
    void (*draw)(void);
    int (*event)(const struct panel_event *e);
};

#define XENG_NO_FILTER 0xff                /* filt_fader: the engine has no analog filter */

struct xeng {
    const char *name;
    const struct xeng_page *pages;
    int npages;
    const char *const *preset_names;
    int npresets;
    int16_t *vals;                         /* the values the menu edits (saved) */
    int nvals;
    void (*init)(uint32_t rate);
    void (*preset)(int n);                 /* vals = preset n, then apply */
    void (*apply)(void);                   /* after vals changed */
    void (*post)(int cmd, int a, int b);   /* XC_*: from the UI task */
    /* stereo frames, 24-bit range; send: the DSP effects bus (as the JT
     * engine's, XC_SENDMODE says its layout), 0 = none */
    void (*render)(int32_t *lr, int32_t *send, uint32_t frames);
    int  (*busy)(void);                    /* sequencer running (display) */
    /* the DSP effect settings the engine's values ask for (0 = none) */
    void (*fx)(struct xeng_fx *o);
    /* HOME screen, optional: one status line; a picture in y0..y1 (pixels,
     * the uikit's gfx_* calls) in place of the level meter */
    void (*status)(char *b, int n);
    void (*draw)(int y0, int y1);
    /* what the engine keeps besides vals (patterns...): saved with them */
    int  (*save)(uint8_t *b, int max);     /* bytes written */
    void (*load)(const uint8_t *b, int n);
    uint8_t pads;                          /* 1: the pads are the engine's 8 keys (XC_PAD), not notes */
    const struct xeng_item *rev;           /* the REVERB knobs 1..nrev, whatever the page (0 = none; name 0 = not that one) */
    uint8_t nrev;
    const struct xeng_item *fad;           /* faders 1..nfad, whatever the page (0 = none; name 0 = not that one) */
    uint8_t nfad;
    uint8_t filt_fader;                    /* the analog filter's cutoff fader (1..7, resonance the next); 0 = 1;
                                            * XENG_NO_FILTER: none (all eight faders are the engine's) */
    uint8_t bpm_v;                         /* the DSP delay's tempo: vals[bpm_v - 1]; 0 = none */
    /* optional, UI task: the selected pattern on its own (steps and sound),
     * for the menu's Save / Load pattern (files in /JT4000/<name>/) */
    int  (*line_save)(uint8_t *b, int max);   /* bytes written */
    int  (*line_load)(const uint8_t *b, int n);   /* 0 = not one of its files */
    int  (*pad_leds)(void);                /* optional: the pads' lights, bit n = pad n + 1 */
    /* optional: TRACK EDIT (the JT's tracker, ui/jtrk.c) plays the engine
     * while trk() says so (its play mode); trk_note / trk_tempo in the audio
     * context, between renders: a note on (vel 1..127) / off (vel 0), the
     * tracker's tempo while it plays (restart: its step 0 starts now) */
    int  (*trk)(void);
    void (*trk_note)(int note, int vel, int track, int chord);   /* vel 0: off; chord: starts with the
                                                                  * track's note before (TRANCE: one
                                                                  * paraphonic voice) */
    void (*trk_tempo)(int bpm, int restart);
};

/* for the DSP "revdly" module (reverb + delay, two sends) */
struct xeng_fx {
    int bpm;                               /* delay sync tempo */
    int serial;                            /* 1 = the delay feeds the reverb */
    int rev_size, rev_damp;                /* 0..100 */
    int dly_sync;                          /* FX_SYNC_LIST index (1/16 = 10 ...); 0: dly_ms */
    int dly_fb;                            /* 0..100 % */
    int dly_ms, dly_damp;                  /* the time when not synced; damping % (0: the module's) */
    /* an engine whose effect is not a reverb / delay: its own DSP module
     * (dspfx/, by name) and the values for it, by parameter name */
    const char *mod;
    int rd;                                /* 1: mod takes revdly's parameters too (set from the fields above), then p[] */
    int np;
    struct { const char *name; int v; } p[8];
};

enum { XC_KEY_ON, XC_KEY_OFF, XC_STOP, XC_FILTER, XC_MASTER, XC_SENDMODE, XC_PLAY, XC_PAD, XC_KSEND,
       XC_VOICES };   /* XC_PLAY: start / stop; XC_VOICES: a = the Polyphony setting, 1..16 (engines with a voice pool) */

/* XC_SENDMODE: a = 1 send A (reverb) on both channels, 2 send B (delay),
 * 3 L = send A, R = send B, 4 insert (all into the effect, dry muted).
 * XC_FILTER: a = cutoff, b = resonance, 0..1000 each (the JT-4000's analog
 * filter, after the engine: a 4-pole ladder stands in for it).
 * XC_MASTER: a = 0..127.
 * XC_KSEND: a = reverb send, b = delay send, 0..127 (REVERB knobs 1, 2 of
 * an engine without knobs of its own there): to whatever module is loaded,
 * on top of the engine's own effect. */

/* the CPU guard (ui/xeng_ui.c, as the JT engine's): a render over 85 % of
 * its block's time drops the polyphony to one below what sounds; ~1 s under
 * 60 % it goes back up one.  An engine with a voice pool tells how many
 * voices sound (xeng_sounding, each block) and keeps no more than xeng_cap
 * sounding: the oldest past it fades out fast. */
#define XENG_MAXV 16
extern volatile uint8_t xeng_cap, xeng_sounding;
extern volatile uint32_t xeng_overloads;

extern const struct xeng xeng_trance;
extern const struct xeng xeng_acid;
extern const struct xeng xeng_acid2;
extern const struct xeng xeng_wavetable;
extern const struct xeng xeng_drone;
extern const struct xeng xeng_soundbox;
extern const struct xeng xeng_gatehouse;
extern const struct xeng xeng_choir;
extern const struct xeng xeng_speak;
extern const struct xeng xeng_groove;
extern const struct xeng xeng_strum;
extern const struct xeng xeng_rungler;
extern const struct xeng xeng_spore;
extern const struct xeng xeng_zapbox;
extern const struct xeng xeng_bioswarm;
extern const struct xeng xeng_override;

#endif
