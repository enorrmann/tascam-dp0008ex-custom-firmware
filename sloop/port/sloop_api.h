/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: what the application (ui/app.c) sees of SLOOP's core (port/sloop.c, one unit).
 * Every call from the UI task except sl_render / sl_post (the audio task). */
#ifndef SLOOP_API_H
#define SLOOP_API_H
#include <stdint.h>

#ifndef SL_FS
#define SL_FS      22050u            /* the render rate (the kernel's half-rate mode) */
#endif
#define SL_NTRK    4                 /* tracks 1..3 synth parts, 4 the drums */
#define SL_DRUM    3
#define SL_NSTEP   64

/* ---- audio (the audio task) */
void sl_init(void);
/* dry at half level, sends L reverb R delay, aux (0 = none) the chorus send (the link's third, kernel 1.58) */
void sl_render(int32_t *lr, int32_t *send, int32_t *aux, uint32_t frames);
void sl_post(int32_t *lr, uint32_t frames);                    /* after the DSP's return: the master chain */
void sl_poll(void);                  /* main loop, each pass: FM6's patch loads (PTCH turned; a sound changed under a
                                      * sounding note: its new notes wait for this, eng_fm6.c fm6_poll) */
void sl_shed(uint32_t voices);       /* CPU guard: voices sounding at most (0 = no limit) */
/* (DP-008EX) the CPU guard by cycles (core/voice.c voice_cost_cap): the voices may take cycles a block of 32 frames
 * (0 = no limit), each at its engine's cost; a note that does not fit gives up a voice at its note-on */
void sl_vcap(uint32_t cycles);
uint32_t sl_vcost_now(void);         /* the voices sounding, at their engines' costs (cycles a block) */
uint32_t sl_vcost(int engine);       /* an engine's voice, cycles a block */
uint32_t sl_vcost_update(void);      /* the costs from the chip's profile since the last call; the engines' cycles */
/* the render's time per section (us since boot): sequencer, parts 1-3, drums, texture, buses (chorus, sends),
 * punch-in / dust / dj filter, output (master, limiter); the CPU log (ui/app.c) */
enum { SL_PR_EV, SL_PR_P1, SL_PR_P2, SL_PR_P3, SL_PR_DR, SL_PR_TX, SL_PR_BUS, SL_PR_PFX, SL_PR_OUT, SL_PR_N };
void sl_prof(uint32_t *us);          /* SL_PR_N values */
/* (DP-008EX) the engines' time (port/plat.h sl_ep): t[16] prof_t ticks (16 cycles) and n[16] voice-blocks by
 * engine, ph[SL_EP_N] PHYS's phases (ticks) and its modes' cache hits / misses; all since boot */
enum { SL_EP_BLK, SL_EP_RUN, SL_EP_OUT, SL_EP_HIT, SL_EP_MISS, SL_EP_N };
void sl_eprof(uint32_t *t, uint32_t *n, uint32_t *ph);
const char *sl_engine_name_i(int e);
uint16_t sl_pt(void);
int  sl_voices(int trk);             /* voices sounding (the drums: drum voices) */
void sl_master(int v127);            /* the MASTER fader: the output level (a square law, as the FM-1's knob) */

/* ---- parameters. Track parameters: SL_P_* ids (core.h P_*), globals SL_G_* (core.h G_*) */
enum {
    SL_P_LEVEL, SL_P_ATK, SL_P_DEC, SL_P_SUS, SL_P_REL, SL_P_ED_FLT, SL_P_ED_PIT, SL_P_ED_SHP, SL_P_ED_FX,
    SL_P_LRATE, SL_P_LWAVE, SL_P_LPHASE, SL_P_LFADE, SL_P_LD_PIT, SL_P_LD_FLT, SL_P_LD_SHP, SL_P_LD_AMP,
    SL_P_AMODE, SL_P_ARATE, SL_P_AOCT, SL_P_AGATE, SL_P_ASWING, SL_P_APROB, SL_P_AHOLD, SL_P_AORDER,
    SL_P_ROOT, SL_P_SCALE, SL_P_QUANT, SL_P_TRANS, SL_P_SLEN, SL_P_SDIV, SL_P_SSWING, SL_P_SGATE,
    SL_P_DIST, SL_P_CHOR, SL_P_DLY, SL_P_REV, SL_P_VOICE, SL_P_GLIDE, SL_P_PAN, SL_P_MUTE,
    SL_P_GLMODE, SL_P_PRIO, SL_P_ALLOC, SL_P_DETUNE, SL_P_SLCR, SL_P_SLPAT, SL_P_SLRATE, SL_P_SLDEPTH,
    SL_P_CHORD, SL_P_TFLT, SL_P_STRUM, SL_P_VLEAD, SL_P_ITYPE, SL_P_IA, SL_P_IB, SL_P_IC, SL_P_IMIX,
    SL_P_FTYPE, SL_P_ESYNC, SL_P_LSYNC, SL_P_LTRIG, SL_P_LPOL,
    SL_P_E0, SL_P_E1, SL_P_E2, SL_P_E3, SL_P_E4, SL_P_E5, SL_P_E6, SL_P_E7,
    SL_P_COUNT
};
enum {
    SL_G_BPM, SL_G_SWING, SL_G_CLOCK, SL_G_TUNE, SL_G_DTIME, SL_G_DFDBK, SL_G_DCOLOR, SL_G_DMIX,
    SL_G_RSIZE, SL_G_RDAMP, SL_G_CRATE, SL_G_CDEPTH, SL_G_MIDI, SL_G_SYNC, SL_G_ROUTE, SL_G_INFO,
    SL_G_SLOT, SL_G_NAME, SL_G_LOAD, SL_G_SAVE, SL_G_ENGSEL, SL_G_ENGGO, SL_G_CLRSEQ, SL_G_INITSND,
    SL_G_DRCH, SL_G_DRLVL, SL_G_DRREV, SL_G_DUST, SL_G_DUCK, SL_G_FILT, SL_G_ROLL, SL_G_NEWPRJ, SL_G_DRDLY,
    SL_G_CH1, SL_G_CH2, SL_G_CH3, SL_G_CHOTH, SL_G_TXSRC, SL_G_TXLVL, SL_G_TXTONE, SL_G_TXMOVE,
    SL_G_TXRATE, SL_G_TXWHEN, SL_G_TXDUCK,
};
#define SL_GLOBAL 0x100              /* id | SL_GLOBAL: a global parameter */
typedef struct {
    const char *label;
    int16_t min, max;
    uint8_t list;                    /* a list of names (a detent a name) */
} sl_pinfo_t;
int  sl_pinfo(int trk, int id, sl_pinfo_t *i);           /* 0 = none here (e.g. a synth page on the drums) */
int  sl_get(int trk, int id);
void sl_set(int trk, int id, int v);                     /* clamped */
void sl_set127(int trk, int id, int v127);               /* a knob 0..127 over the range */
void sl_fmt(int trk, int id, char *val, int n);          /* "120BPM", "SAW", "-12" (<= 9 chars) */

/* ---- tracks, sounds */
int  sl_sel(void);
void sl_select(int trk);
const char *sl_engine_name(int trk);
int  sl_sound_n(void);                                    /* the factory sound list (by kind) */
const char *sl_sound_name(int i);
const char *sl_sound_kind(int i);
int  sl_sound_pos(int trk);                               /* -1: none of the list */
void sl_sound_load(int trk, int i);
int  sl_kit_n(void);                                      /* the drum kits */
const char *sl_kit_name(int i);
void sl_engine_step(int trk, int d);                      /* the next / previous engine (its first preset) */
void sl_sound_init(int trk);

/* ---- playing: keys k 0..26 = F3..G5 (SLOOP's keys); layers held */
void sl_key(int k, int down);
int  sl_key_of_white(int w);          /* the white key w (0 = F3); drums: lane w */
enum { SL_L_REC, SL_L_PLAY, SL_L_FX, SL_L_ERASE, SL_L_ROLL };
void sl_layer(int l, int down);
void sl_octave(int d);                /* 0: back to 0 */
int  sl_octave_get(void);
const char *sl_punch_name(int k);     /* the punch-in effect of key k, 0 = none */
int  sl_punch_on(void);               /* the punch-in playing, -1 none */

/* ---- transport, recording, mutes, undo */
void sl_play(void);                   /* play / stop */
void sl_stop(void);                   /* stop; stopped: every note off */
void sl_rec(void);                    /* playing: record now; stopped: armed (the first note starts it) */
int  sl_playing(void);
int  sl_rec_state(void);              /* 0 off, 1 armed, 2 recording, 3 free take, 4 count-in */
uint32_t sl_pos(int trk);             /* the step playing (bar.step: step index) */
void sl_mute(int trk);                /* toggles */
int  sl_muted(int trk);
int  sl_undo(void);                   /* undo / redo the last pattern change: 1 done */
void sl_clear(int trk);               /* the pattern empty */
int  sl_sounding(int trk);            /* voices sounding */
uint32_t sl_msg(void);                /* events since the last call (SL_M_*) */
enum { SL_M_REC = 1, SL_M_TAKE = 2, SL_M_RELOAD = 4 };
int  sl_take_bars(void);              /* the free take just closed: its bars (0xFF dropped) */

/* ---- steps (the STEP page) */
int  sl_slen(int trk);
uint32_t sl_dstep(int s);             /* drum step s: bit per lane */
void sl_dstep_toggle(int s, int lane);
int  sl_step_notes(int trk, int s, uint8_t *notes);   /* synth step s: its notes (<= 4), 0 empty */
void sl_step_clear(int trk, int s);
void sl_step_add(int trk, int s, int note);
int  sl_last_note(int trk);           /* the last note played on trk (for the step entry) */
const char *sl_lane_name(int lane);

/* ---- the project, the sections (the card: ui/app.c) */
uint32_t sl_project_size(void);
void sl_project_get(void *buf);       /* what plays now */
int  sl_project_put(const void *buf, uint32_t n);    /* 0 = taken */
void *sl_section(int s);              /* sections A..D, sl_project_size() bytes each */
int  sl_section_ok(int s);
void sl_section_store(int s);
int  sl_section_load(int s);
void sl_section_clear(int s);
int  sl_live_section(void);
uint32_t sl_sections_dirty(void);     /* bit per section, cleared by the call */
void sl_new_project(void);
int  sl_song_on(void);                /* the arranger plays the sections */
void sl_song(int on);
uint32_t sl_hash(void);               /* changes when the project does (autosave) */
int  sl_arr_n(void);                  /* the song: its entries (a section, bars), played in order */
void sl_arr_set_n(int n);
int  sl_arr_scene(int i);
int  sl_arr_bars(int i);
void sl_arr_edit(int i, int scene, int bars);
int  sl_arr_loop(void);
void sl_arr_set_loop(int on);
int  sl_arr_at(int *bar);             /* the entry playing, -1 none */
uint32_t sl_arr_size(void);
void *sl_arr_data(void);
void sl_arr_fix(void);                /* after a read: a bad song back to its defaults */

/* ---- the DSP's parameters (dspfx/sloopfx.c P_*), lat: the send / return latency in render frames */
#define SL_FXP_N 10
void sl_fx_params(int16_t *v, int32_t lat);

/* ---- samples (/SLOOP/SAMPLES.BIN, loaded by the UI) */
uint32_t sl_samples_len(void);
void sl_samples_set(const uint8_t *data);
/* (DP-008EX) GRAIN's decoded samples: after the samples are read, sl_pcm_len() bytes (16-aligned, SDRAM) to
 * sl_pcm_build, which decodes every built-in zone into it (~0.3 s). Until then GRAIN starts no grain */
uint32_t sl_pcm_len(void);
void sl_pcm_build(void *buf);
/* (DP-008EX) GRAIN's load cap, Q16 source samples an output sample (the CPU guard); sl_grain_cap_max() the most */
void sl_grain_cap(uint32_t q16);
uint32_t sl_grain_cap_get(void);
uint32_t sl_grain_cap_max(void);
#endif
