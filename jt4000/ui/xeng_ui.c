/*
 * Ported engines (eng/, struct xeng) on the DP-008EX: engine choice, their
 * menu pages, the panel, the audio callback and /JT4000/ENGINE.BIN.
 *
 * Panel, with a ported engine selected:
 *   jog          row (EDIT: value)       <<| |>>   value - / +
 *   F1 / F2      page - / +              F3        next preset     F4 / REC  EDIT
 *   PAN 1-8      the page's rows 1-8     fader 1 / 2  JT-4000 analog filter cutoff / resonance
 *   MASTER       output level            REC1-8    keys (SETTINGS key, scale, octave)
 *   STOP         all notes off, riff stop    ASSIGN  engine / preset menu   MENU  system
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "uikit.h"
#include "sys.h"
#include "kfile.h"
#include "ctl.h"
#include "dspfx.h"
#include "jt.h"
#include "jtrk.h"
#include "xeng.h"
#include "xeng_ui.h"
#include "xhost.h"

#define F_ENGINE "/JT4000/ENGINE.BIN"

/* the engines in the build (Makefile ENGINES: -DENG_<NAME>), each with its
 * code's load image for the SRAM0 overlay (tools/mkld.py); 0 = the JT engine */
extern char __load_start_oc_jt[], __load_stop_oc_jt[];
#ifdef ENG_TRANCE
extern char __load_start_oc_trance[], __load_stop_oc_trance[];
#endif
#ifdef ENG_ACID
extern char __load_start_oc_acid[], __load_stop_oc_acid[];
#endif
#ifdef ENG_ACID2
extern char __load_start_oc_acid2[], __load_stop_oc_acid2[];
#endif
#ifdef ENG_WAVETABLE
extern char __load_start_oc_wavetable[], __load_stop_oc_wavetable[];
#endif
#ifdef ENG_DRONE
extern char __load_start_oc_drone[], __load_stop_oc_drone[];
#endif
#ifdef ENG_SOUNDBOX
extern char __load_start_oc_soundbox[], __load_stop_oc_soundbox[];
#endif
#ifdef ENG_GATEHOUSE
extern char __load_start_oc_gatehouse[], __load_stop_oc_gatehouse[];
#endif
#ifdef ENG_CHOIR
extern char __load_start_oc_choir[], __load_stop_oc_choir[];
#endif
#ifdef ENG_SPEAK
extern char __load_start_oc_speak[], __load_stop_oc_speak[];
#endif
#ifdef ENG_GROOVE
extern char __load_start_oc_groove[], __load_stop_oc_groove[];
#endif
#ifdef ENG_STRUM
extern char __load_start_oc_strum[], __load_stop_oc_strum[];
#endif
#ifdef ENG_RUNGLER
extern char __load_start_oc_rungler[], __load_stop_oc_rungler[];
#endif
#ifdef ENG_SPORE
extern char __load_start_oc_spore[], __load_stop_oc_spore[];
#endif
#ifdef ENG_ZAPBOX
extern char __load_start_oc_zapbox[], __load_stop_oc_zapbox[];
#endif
#ifdef ENG_BIOSWARM
extern char __load_start_oc_bioswarm[], __load_stop_oc_bioswarm[];
#endif
#ifdef ENG_OVERRIDE
extern char __load_start_oc_override[], __load_stop_oc_override[];
#endif
static const struct { const char *name; const struct xeng *e; char *ls, *le; } ENG[] = {
    { "JT-4000", 0, __load_start_oc_jt, __load_stop_oc_jt },
#ifdef ENG_TRANCE
    { "TRANCE", &xeng_trance, __load_start_oc_trance, __load_stop_oc_trance },
#endif
#ifdef ENG_ACID
    { "ACID", &xeng_acid, __load_start_oc_acid, __load_stop_oc_acid },
#endif
#ifdef ENG_ACID2
    { "ACID2", &xeng_acid2, __load_start_oc_acid2, __load_stop_oc_acid2 },
#endif
#ifdef ENG_WAVETABLE
    { "WAVETABLE", &xeng_wavetable, __load_start_oc_wavetable, __load_stop_oc_wavetable },
#endif
#ifdef ENG_DRONE
    { "DRONE", &xeng_drone, __load_start_oc_drone, __load_stop_oc_drone },
#endif
#ifdef ENG_SOUNDBOX
    { "SOUNDBOX", &xeng_soundbox, __load_start_oc_soundbox, __load_stop_oc_soundbox },
#endif
#ifdef ENG_GATEHOUSE
    { "GATEHOUSE", &xeng_gatehouse, __load_start_oc_gatehouse, __load_stop_oc_gatehouse },
#endif
#ifdef ENG_CHOIR
    { "CHOIR", &xeng_choir, __load_start_oc_choir, __load_stop_oc_choir },
#endif
#ifdef ENG_SPEAK
    { "SPEAK", &xeng_speak, __load_start_oc_speak, __load_stop_oc_speak },
#endif
#ifdef ENG_GROOVE
    { "GROOVE", &xeng_groove, __load_start_oc_groove, __load_stop_oc_groove },
#endif
#ifdef ENG_STRUM
    { "STRUM", &xeng_strum, __load_start_oc_strum, __load_stop_oc_strum },
#endif
#ifdef ENG_RUNGLER
    { "RUNGLER", &xeng_rungler, __load_start_oc_rungler, __load_stop_oc_rungler },
#endif
#ifdef ENG_SPORE
    { "SPORE", &xeng_spore, __load_start_oc_spore, __load_stop_oc_spore },
#endif
#ifdef ENG_ZAPBOX
    { "ZAPBOX", &xeng_zapbox, __load_start_oc_zapbox, __load_stop_oc_zapbox },
#endif
#ifdef ENG_BIOSWARM
    { "BIOSWARM", &xeng_bioswarm, __load_start_oc_bioswarm, __load_stop_oc_bioswarm },
#endif
#ifdef ENG_OVERRIDE
    { "OVERRIDE", &xeng_override, __load_start_oc_override, __load_stop_oc_override },
#endif
};
#define NENG ((int)(sizeof ENG / sizeof ENG[0]))
static const char *ENG_NAMES[NENG];                       /* ENG[].name, for the menu (xui_sram_init) */
/* ENGINE.BIN of earlier builds ("XEN1", "XEN2") kept the index in this list */
static const char *const OLD_NAMES[] = { "JT-4000", "TRANCE", "ACID", "WAVETABLE", "DRONE", "SOUNDBOX", "GATEHOUSE", "CHOIR", "SPEAK", "GROOVE", "STRUM", "RUNGLER", "SPORE", "ZAPBOX", "BIOSWARM", "OVERRIDE" };

static int eng_find(const char *name)
{
    int i;
    for (i = 0; i < NENG; i++) if (!strcmp(ENG[i].name, name)) return i;
    return -1;
}

static struct {
    int idx;                                   /* ENGINES[] */
    const struct xeng *volatile cur;           /* what the audio callback runs */
    int page, edit, dirty;
    uint32_t changed;
    int sel[8];                                /* cursor of each page */
    struct ui_list l;                          /* the open page (page -1 = HOME) */
    uint32_t splash;
    int16_t cut, res;                          /* analog filter, 0..1000 */
    int fx_bpm, fx_ok;                         /* revdly loaded and set */
    int ks[2];                                 /* REVERB knobs 1, 2 of an engine without its own: sends 0..127 */
    int voices;                                /* the Polyphony setting */
} X;

const struct xeng *xui_engine(void) { return X.cur; }
/* (k2.1, OPTIMIZATIONS.md §0) 1: the screen holds something that moves by itself (the name's splash, the engine's
 * status, picture, busy mark or own page): the app redraws it at its live rate; 0: only keys change it */
int xui_live(void)
{
    const struct xeng *e = X.cur;
    if (!e) return 0;
    if (uptime_ms() - X.splash < 1100) return 1;
    if (X.page < 0) return e->status || e->draw || e->busy;
    return !e->pages[X.page].items;
}
const char *xui_engine_name(void) { return ENG_NAMES[X.idx]; }

void xui_set_voices(int n)
{
    X.voices = n;
    if (X.cur) X.cur->post(XC_VOICES, n, 0);
}

/* the CPU guard (xeng.h) */
volatile uint8_t xeng_cap = XENG_MAXV, xeng_sounding;
volatile uint32_t xeng_overloads;
static uint32_t calm;
static void guarded(const struct xeng *x, int32_t *lr, int32_t *send, uint32_t frames)
{
    uint32_t t0 = cpu_us(), us, budget = frames * 1000000u / RATE_HZ;
    x->render(lr, send, frames);
    us = cpu_us() - t0;
    if (us * 100 > budget * 85) {
        xeng_overloads++;
        calm = 0;
        if (xeng_sounding > 1 && xeng_cap > 1) xeng_cap = (uint8_t)(xeng_sounding - 1);
    } else if (us * 100 < budget * 60 && xeng_cap < XENG_MAXV && ++calm > RATE_HZ / frames) {
        xeng_cap++;
        calm = 0;
    }
}

int xui_render(int32_t *lr, int32_t *send, uint32_t frames)
{
    guarded(X.cur, lr, send, frames);
    return 1;                                   /* (an engine of the SDK: it writes every block) */
}

/* the tracker into the engine (its tracker mode) */
static void xt_on(int m, int vel, int track, int chord) { const struct xeng *x = X.cur; if (x) x->trk_note(m, vel, track, chord); }
static void xt_off(int m) { const struct xeng *x = X.cur; if (x) x->trk_note(m, 0, 0, 0); }
static int xt_render(int32_t *lr, int32_t *send, uint32_t frames)
{
    const struct xeng *x = X.cur;
    if (!x) return 0;                           /* (k2.1) silence, nothing written */
    guarded(x, lr, send, frames);
    return 1;
}
static void xt_live(int m, int on) { const struct xeng *x = X.cur; if (x) x->post(on ? XC_KEY_ON : XC_KEY_OFF, m, on ? 100 : 0); }
static void xt_tempo(int bpm, int restart) { const struct xeng *x = X.cur; if (x && x->trk_tempo) x->trk_tempo(bpm, restart); }
static const struct jtrk_out XT = { xt_on, xt_off, xt_render, xt_live, xt_tempo, 64 };   /* 64: the engines' control blocks */

const struct jtrk_out *xui_trk_out(void)
{
    const struct xeng *x = X.cur;
    return x && x->trk && x->trk_note && x->trk() ? &XT : 0;
}

/* ---- the DSP effects: TRANCE's delay and reverb run there (module
 * "revdly", one send each), set from the engine's FX page ---- */
static int fx_mod(const char *name)
{
    int i;
    for (i = 0; i < dspfx_count(); i++)
        if (!strncmp(dspfx_info(i)->name, name, 12)) return i;
    return -1;
}

static int force;                          /* fx_par: send even if unchanged (after a load) */

static void fx_par(int mod, const char *name, int v)
{
    const struct fx_module *m = dspfx_info(mod);
    uint32_t i;
    for (i = 0; m && i < m->nparams; i++)
        if (!strncmp(m->p[i].name, name, 8)) {
            if (force || dspfx_get(mod, (int)i) != v) dspfx_preset(mod, (int)i, v);
            return;
        }
}

/* the engines' own modules (dspfx/, ui/jfx_blobs.S), after the kernel's */
extern const uint8_t jfx_gatevrb[], jfx_gatevrb_end[], jfx_spiral[], jfx_spiral_end[], jfx_sbgrains[], jfx_sbgrains_end[];
static void fx_register(void)
{
    static int done;
    if (done) return;
    done = 1;
    dspfx_add(jfx_gatevrb, jfx_gatevrb_end);
    dspfx_add(jfx_spiral, jfx_spiral_end);
    dspfx_add(jfx_sbgrains, jfx_sbgrains_end);
}

/* the engine's module: its own (fx() names it) or "revdly"; -1 = none */
static int fx_own(struct xeng_fx *f)
{
    if (!X.cur || !X.cur->fx) return -1;
    X.cur->fx(f);
    return fx_mod(f->mod ? f->mod : "revdly");
}

/* the engine's values into its module; load: and loaded, at the engine's
 * start (afterwards the FX page may load any other: the engine's effect
 * is then off, the knobs' sends go to that one) */
static void fx_sync(int load)
{
    struct xeng_fx f = { 0 };
    int m = fx_own(&f), i;
    if (m < 0) return;
    if (load && !dspfx.up) { X.fx_ok = 0; return; }        /* not yet: xui_poll_save retries */
    if (load && dspfx.cur != m) {
        gfx_clear();
        ui_title(X.cur->name);
        gfx_printf(0, 3, " loading effects...");
        lcd_flush();
        dspfx_load(m);
        if (dspfx.ret < 100) dspfx_return(127);
        force = 1;
    }
    if (load) X.fx_ok = 1;
    if (f.mod && !f.rd) {
        for (i = 0; i < f.np && i < 8; i++) fx_par(m, f.p[i].name, f.p[i].v);
        force = 0;
        X.fx_bpm = f.bpm;
        xui_fx_changed();
        return;
    }
    fx_par(m, "Route", f.serial);
    fx_par(m, "R.Type", 1);                        /* hall */
    fx_par(m, "R.Size", f.rev_size);
    fx_par(m, "R.Damp", f.rev_damp);
    fx_par(m, "R.Level", 127);
    fx_par(m, "D.Type", 2);                        /* mono, as the SDK's */
    fx_par(m, "D.Sync", f.dly_sync);
    if (!f.dly_sync && f.dly_ms > 0) fx_par(m, "D.Time", f.dly_ms);
    fx_par(m, "D.Fback", f.dly_fb);
    fx_par(m, "D.Damp", f.dly_damp ? f.dly_damp : 30);
    fx_par(m, "D.Wow", 0);
    fx_par(m, "D.Level", 127);
    for (i = 0; i < f.np && i < 8; i++) fx_par(m, f.p[i].name, f.p[i].v);   /* (rd: the module's own, after revdly's) */
    force = 0;
    X.fx_bpm = f.bpm;
    dspfx_set_bpm(f.bpm);
    xui_fx_changed();
}

void xui_fx_changed(void)
{
    struct xeng_fx f = { 0 };
    int m = fx_own(&f);
    xh_own_fx = m >= 0 && dspfx.cur == m;
    if (X.cur) X.cur->post(XC_SENDMODE, dspfx_send_mode(), 0);
}

int xui_pad_leds(void) { return X.cur && X.cur->pad_leds ? X.cur->pad_leds() : -1; }

int xui_bpm(void) { return !X.cur ? 0 : X.cur->fx && X.fx_bpm ? X.fx_bpm : X.cur->bpm_v ? X.cur->vals[X.cur->bpm_v - 1] : 0; }

static void mark(void) { X.dirty = 1; X.changed = uptime_ms(); fx_sync(0); }

/* ---- files: ENGINE.BIN = "XEN3" + index + the engine's name; each engine's own
 * values and patterns in /JT4000/ENG/<name>.BIN = "XEV1", count, values,
 * then what its save() gives.  (Earlier builds: "XEN1" + TRANCE's values.) */
#define F_ENGDIR "/JT4000/ENG"
#define FBUF 8192
static uint8_t fbuf[FBUF];

static void eng_path(char *p, int n, int idx) { snprintf(p, (size_t)n, "%s/%s.BIN", F_ENGDIR, ENG_NAMES[idx]); }

static void save_engine(void)
{
    const struct xeng *e = ENG[X.idx].e;
    char path[48];
    int n, len;
    if (!e) return;
    n = e->nvals > 512 ? 512 : e->nvals;
    memcpy(fbuf, "XEV1", 4);
    fbuf[4] = (uint8_t)(n >> 8);
    fbuf[5] = (uint8_t)n;
    memcpy(fbuf + 6, e->vals, 2 * (size_t)n);
    len = 6 + 2 * n;
    if (e->save) len += e->save(fbuf + len, FBUF - len);
    eng_path(path, sizeof path, X.idx);
    kf_mkdirs(F_ENGDIR);
    kf_write(path, fbuf, (uint32_t)len);
}

void xui_save(void)
{
    uint8_t b[24];
    int n;
    if (!X.dirty || !sys_storage_ok()) return;
    memset(b, 0, sizeof b);
    memcpy(b, "XEN3", 4);                                   /* + the index (unused), the name */
    b[4] = (uint8_t)X.idx;
    n = snprintf((char *)b + 5, sizeof b - 5, "%s", ENG[X.idx].name);
    kf_mkdirs("/JT4000");
    if (!kf_write(F_ENGINE, b, (uint32_t)(5 + n + 1))) X.dirty = 0;
    save_engine();
}

void xui_poll_save(void)
{
    if (X.cur && X.cur->fx && !X.fx_ok && dspfx.up) fx_sync(1);
    if (X.dirty && uptime_ms() - X.changed > 2000) xui_save();
}

/* the engine's file into it (after its init): 1 = values set */
static int load_engine(const struct xeng *e, int idx)
{
    char path[48];
    int n, cnt, pg, i;
    if (!sys_storage_ok()) return 0;
    eng_path(path, sizeof path, idx);
    n = kf_read(path, fbuf, FBUF);
    if (n < 6 || memcmp(fbuf, "XEV1", 4)) return 0;
    cnt = fbuf[4] << 8 | fbuf[5];
    if (cnt < 2 || cnt > e->nvals || n < 6 + 2 * cnt) return 0;
    if (cnt < e->nvals) {                                  /* saved before values were added (at the end,
                                                            * before the preset number): those from its preset */
        int16_t pre;
        memcpy(&pre, fbuf + 6 + 2 * (cnt - 1), 2);
        if (pre < 0 || pre >= e->npresets) pre = 0;
        if (e->preset) e->preset(pre);
        memcpy(e->vals, fbuf + 6, 2 * (size_t)(cnt - 1));
        e->vals[e->nvals - 1] = pre;
    } else memcpy(e->vals, fbuf + 6, 2 * (size_t)cnt);
    for (pg = 0; pg < e->npages; pg++)                     /* within the menu's ranges */
        for (i = 0; i < e->pages[pg].n; i++) {
            const struct xeng_item *it = &e->pages[pg].items[i];
            if (e->vals[it->idx] < it->min) e->vals[it->idx] = it->min;
            if (e->vals[it->idx] > it->max) e->vals[it->idx] = it->max;
        }
    if (e->vals[e->nvals - 1] < 0 || e->vals[e->nvals - 1] >= e->npresets) e->vals[e->nvals - 1] = 0;   /* the preset: HOME's jog only */
    if (e->load && n > 6 + 2 * cnt) e->load(fbuf + 6 + 2 * cnt, n - 6 - 2 * cnt);
    return 1;
}

/* the engines' variables share one SRAM1 area (tools/mkld.py): the one
 * starting finds it cleared, as at power on.  Nothing renders it now: X.cur
 * is 0 and the audio task runs above this one. */
extern char _ovl_start[], _ovl_end[], _xsram_start[], _xsram_end[];
static void xui_sram_clear(void) { memset(_ovl_start, 0, (size_t)(_ovl_end - _ovl_start)); }

/* the engine's code (and SRAM0 data) into SRAM0 (tools/mkld.py): while it
 * is copied nothing of the one before runs (X.cur 0, the JT engine held by
 * xui_jt_ready) */
extern char _ovlc_start[];
static volatile int ovl_cur = -1;
int xui_jt_ready(void) { return ovl_cur == 0; }
static void ovl_load(int idx)
{
    if (idx == ovl_cur) return;
    ovl_cur = -1;
    __asm__ volatile("" ::: "memory");
    memcpy(_ovlc_start, ENG[idx].ls, (size_t)(ENG[idx].le - ENG[idx].ls));
    __asm__ volatile("" ::: "memory");
    ovl_cur = idx;
}

void xui_sram_init(void)
{
    int i;
    for (i = 0; i < NENG; i++) ENG_NAMES[i] = ENG[i].name;
    memset(_xsram_start, 0, (size_t)(_xsram_end - _xsram_start));
    xui_sram_clear();
    ovl_load(0);                                            /* the JT engine, as at power on */
    fx_register();
}

static void engine_start(int idx, const int16_t *vals, int nvals)
{
    const struct xeng *e = ENG[idx].e;
    X.cur = 0;                                 /* nothing of the engine before runs from here */
    ovl_load(idx);                             /* the JT engine plays (once loaded) if it is the one */
    X.idx = idx;
    X.page = -1;
    X.edit = 0;
    if (!e) return;
    xui_sram_clear();
    xeng_cap = XENG_MAXV;
    xeng_sounding = 0;
    e->init(RATE_HZ);
    if (vals && nvals == e->nvals) {               /* "XEN1": TRANCE's values */
        memcpy(e->vals, vals, 2 * (size_t)nvals);
        e->apply();
    } else if (load_engine(e, idx)) e->apply();
    e->post(XC_MASTER, ctl_value(CTL_MASTER), 0);
    X.cut = 1000;                                  /* analog filter open (as the JT at power on): */
    X.res = 0;                                     /* faders 1 / 2 take over once moved */
    e->post(XC_FILTER, X.cut, X.res);
    e->post(XC_SENDMODE, dspfx_send_mode(), 0);    /* the sends' layout for the module loaded now */
    if (X.voices) e->post(XC_VOICES, X.voices, 0);
    memset(X.sel, 0, sizeof X.sel);
    X.ks[0] = X.ks[1] = 0;                         /* the knobs' sends: off until moved */
    X.splash = uptime_ms();
    X.cur = e;
    fx_sync(1);
}

void xui_load(void)
{
    static uint8_t b[8 + 2 * 64];
    int n, i;
    if (!sys_storage_ok()) return;
    n = kf_read(F_ENGINE, b, sizeof b);
    if (n < 6) return;
    if (!memcmp(b, "XEN3", 4)) {                            /* by name: the build's list may change */
        b[n < (int)sizeof b ? n : (int)sizeof b - 1] = 0;
        i = eng_find((const char *)b + 5);
        if (i > 0) engine_start(i, 0, 0);
        return;
    }
    if (b[4] >= sizeof OLD_NAMES / sizeof OLD_NAMES[0] || (i = eng_find(OLD_NAMES[b[4]])) <= 0) return;   /* not in this build */
    if (!memcmp(b, "XEN2", 4)) engine_start(i, 0, 0);
    else if (!memcmp(b, "XEN1", 4) && n >= 8 + 2 * b[5]) engine_start(i, (const int16_t *)(b + 8), b[5]);
}

/* the engine menu (also the SET row "Engine"): 1 = the engine changed */
int xui_select(void)
{
    int i = ui_menu("Engine", ENG_NAMES, NENG, X.idx);
    if (i < 0 || i == X.idx) return 0;
    if (X.dirty && sys_storage_ok()) save_engine();      /* the one left keeps its settings */
    jt_post(JC_ALL_OFF, 0);
    if (X.cur) X.cur->post(XC_STOP, 0, 0);
    engine_start(i, 0, 0);
    if (X.cur) jt_post(JC_ALL_OFF, 0);
    mark();
    return 1;
}

/* ---- values ---- */
static const struct xeng_item *item(int i) { return &X.cur->pages[X.page].items[i]; }

static void set_val(const struct xeng_item *it, int v)
{
    const struct xeng *e = X.cur;
    if (v < it->min) v = it->min;
    if (v > it->max) v = it->max;
    if (e->vals[it->idx] == v) return;
    if (it->idx == e->nvals - 1 && e->preset) {      /* the last value is the preset number */
        e->preset(v);
    } else {
        e->vals[it->idx] = (int16_t)v;
        e->apply();
    }
    mark();
}

static void fmt_val(const struct xeng_item *it, char *b, int n)
{
    int v = X.cur->vals[it->idx];
    if (it->names == XENG_ACTION || it->names == XENG_LSAVE || it->names == XENG_LLOAD) snprintf(b, n, "%s", it->names[0]);
    else if (it->names) snprintf(b, n, "%s", it->names[v - it->min]);
    else snprintf(b, n, "%d", v);
}

/* The JT-4000's own look: HOME (preset name big, state, the pages
 * on F1..F4) and the parameter pages as OSC / LFO / VCF / VCA: a list of
 * "name  value", the page's key again or REC = edit, jog = row or value. */
static void big(int x, int page, const char *s)        /* double size, as app.c's */
{
    uint8_t src[LCD_W];
    int c, w;
    gfx_fill(0, 56, LCD_W, 8, 0);
    w = gfx_text(0, 56, s);
    memcpy(src, lcd_fb[7], sizeof src);
    gfx_fill(0, 56, LCD_W, 8, 0);
    for (c = 0; c < w && x + 2 * c + 1 < LCD_W; c++) {
        uint16_t d = 0;
        int k;
        for (k = 0; k < 8; k++)
            if (src[c] & (1 << k)) d |= 3u << (2 * k);
        lcd_fb[page][x + 2 * c] = lcd_fb[page][x + 2 * c + 1] = (uint8_t)d;
        lcd_fb[page + 1][x + 2 * c] = lcd_fb[page + 1][x + 2 * c + 1] = (uint8_t)(d >> 8);
    }
}

int xui_editing(void) { return X.cur && X.edit && X.page >= 0; }

static const char *pre_name(void)
{
    const struct xeng *e = X.cur;
    int pre = e->vals[e->nvals - 1];
    return pre >= 0 && pre < e->npresets ? e->preset_names[pre] : "";
}

static void softkeys(void)
{
    const struct xeng *e = X.cur;
    char k[4][7];
    int i;
    for (i = 0; i < 4; i++) {
        if (i < e->npages && e->pages[i].title) snprintf(k[i], sizeof k[i], "%s%.5s", i == X.page ? "*" : "", e->pages[i].title);
        else k[i][0] = 0;
    }
    gfx_softkeys(k[0], k[1], k[2], k[3]);
}

static void row(int i, char *b, void *ctx)
{
    const struct xeng_item *it = &X.cur->pages[X.page].items[i];
    char v[16];
    (void)ctx;
    fmt_val(it, v, sizeof v);
    snprintf(b, TEXT_COLS + 1, "%-11s%10.10s", it->name, v);
}

/* the title, its last four columns the render's load (every screen):
 * "!" for "%" while the audio fell behind or ran dry in the last 2 s */
static void title(const char *t)
{
    static uint32_t seen, when;
    char b[TEXT_COLS + 1];
    unsigned l = (unsigned)app_load_pct();
    uint32_t bad = audio_overloads + audio_underruns;
    if (bad != seen) { seen = bad; when = uptime_ms(); }
    snprintf(b, sizeof b, "%-17.17s%3u%c", t, l > 999 ? 999 : l, when && uptime_ms() - when < 2000 ? '!' : '%');
    ui_title(b);
}

static void home_draw(const char *note)
{
    const struct xeng *e = X.cur;
    char t[TEXT_COLS + 1];
    int i;
    snprintf(t, sizeof t, "%-9.9s P%02d%s", e->name, e->vals[e->nvals - 1] + 1, e->busy && e->busy() ? " >" : "");
    title(t);
    big(4, 2, pre_name());
    if (e->status) { e->status(t, sizeof t); gfx_printf(0, 1, "%.21s", t); }
    if (e->draw) e->draw(32, 47);                          /* rows 4..5: the engine's picture */
    else if (e->filt_fader != XENG_NO_FILTER) gfx_printf(0, 5, "Cut %3d%% Res %3d%%", X.cut / 10, X.res / 10);
    if (note && note[0]) gfx_printf(0, 6, "%.21s", note);
    else {
        t[0] = 0;
        for (i = 4; i < e->npages && i < 6; i++) {         /* the pages past F4: METRO, EQ */
            int n = (int)strlen(t);
            if (!e->pages[i].title) continue;
            snprintf(t + n, sizeof t - (size_t)n, "%s%s:%.6s", n ? " " : "", i == 4 ? "MT" : "EQ", e->pages[i].title);
        }
        gfx_printf(0, 6, "%.21s", t);
    }
    softkeys();
}

static void page_draw(const char *note)
{
    const struct xeng *e = X.cur;
    const struct xeng_page *p = &e->pages[X.page];
    char t[TEXT_COLS + 1];
    snprintf(t, sizeof t, "%-6.6s P%02d %-6.6s", p->title, e->vals[e->nvals - 1] + 1, pre_name());
    title(t);
    if (!p->items) {                                       /* the engine's own screen */
        if (p->draw) p->draw();
        softkeys();
        return;
    }
    X.l.n = p->n;
    ui_list_draw(&X.l, 1, row, 0);
    if (note && note[0]) gfx_printf(0, 6, "%.21s", note);
    softkeys();
    if (X.edit) gfx_invert(122, 0, 6, 8);
}

void xui_draw(const char *note)
{
    const struct xeng *e = X.cur;
    if (uptime_ms() - X.splash < 1000) {                   /* the engine's name, as it starts */
        int n = (int)strlen(e->name);
        big((LCD_W - n * 2 * FONT_W) / 2, 3, e->name);
        gfx_fill(0, 16, LCD_W, 1, 1);
        gfx_fill(0, 47, LCD_W, 1, 1);
        return;
    }
    if (X.page < 0) home_draw(note);
    else page_draw(note);
}

static void page_open(int pg)
{
    const struct xeng *e = X.cur;
    if (pg >= e->npages || !e->pages[pg].title) return;    /* none on that key */
    if (pg == X.page) { X.edit = !X.edit; return; }          /* its key again: edit on / off */
    X.page = pg;
    X.edit = 0;
    ui_list_init(&X.l, e->pages[pg].n, 6);
    ui_list_set(&X.l, X.sel[pg]);
}

static void preset_step(int d)
{
    const struct xeng *x = X.cur;
    int n = x->vals[x->nvals - 1] + d;
    if (!x->preset || n < 0 || n >= x->npresets) return;
    x->preset(n);
    mark();
}

static void line_save_menu(void);
static void line_load_menu(void);

void xui_event(const struct panel_event *e)
{
    const struct xeng *x = X.cur;
    if (ui_pressed(e, K_F1)) { page_open(0); return; }
    if (ui_pressed(e, K_F2)) { page_open(1); return; }
    if (ui_pressed(e, K_F3)) { page_open(2); return; }
    if (ui_pressed(e, K_F4)) { page_open(3); return; }
    if (ui_pressed(e, K_METRO)) { page_open(4); return; }
    if (ui_pressed(e, K_EQ)) { page_open(5); return; }
    if (ui_pressed(e, K_HOME)) { X.page = -1; X.edit = 0; return; }
    if (X.page >= 0 && !x->pages[X.page].items) {          /* the engine's own screen first */
        if (x->pages[X.page].event && x->pages[X.page].event(e)) { mark(); return; }
    }
    if (e->type == EV_PRESS && e->code == K_STOP) { x->post(XC_STOP, 0, 0); return; }
    if (e->type == EV_PRESS && e->code == K_PLAY) { x->post(XC_PLAY, 0, 0); return; }
    if (X.page >= 0 && !x->pages[X.page].items) return;
    if (X.page < 0) {                                          /* HOME: jog = preset */
        if (e->type == EV_JOG && e->value) preset_step(e->value);
        if (ui_pressed_rep(e, K_REW)) preset_step(-1);
        if (ui_pressed_rep(e, K_FFWD)) preset_step(1);
        return;
    }
    {
        const struct xeng_item *it = item(X.l.sel);
        if (ui_pressed_rep(e, K_REW)) { set_val(it, x->vals[it->idx] - 1); return; }
        if (ui_pressed_rep(e, K_FFWD)) { set_val(it, x->vals[it->idx] + 1); return; }
        if (it->names == XENG_LSAVE || it->names == XENG_LLOAD) {             /* save / load the pattern */
            if (e->type == EV_PRESS && e->code == K_REC && x->line_save) {
                if (it->names == XENG_LSAVE) line_save_menu();
                else line_load_menu();
                return;
            }
            if (e->type == EV_JOG && e->value) { ui_list_move(&X.l, e->value); X.sel[X.page] = X.l.sel; }
            return;
        }
        if (e->type == EV_PRESS && e->code == K_REC && it->names == XENG_ACTION) {   /* an action: once a press */
            x->vals[it->idx] = (int16_t)(x->vals[it->idx] >= 32767 ? 1 : x->vals[it->idx] + 1);
            x->apply();
            mark();
            return;
        }
        if (it->names == XENG_ACTION) { if (e->type == EV_JOG && e->value) { ui_list_move(&X.l, e->value); X.sel[X.page] = X.l.sel; } return; }
        if (e->type == EV_PRESS && e->code == K_REC) { X.edit = !X.edit; return; }
        if (e->type == EV_JOG && e->value) {
            if (X.edit) set_val(it, x->vals[it->idx] + e->value);
            else { ui_list_move(&X.l, e->value); X.sel[X.page] = X.l.sel; }
        }
    }
}

void xui_key(int pad, int note, int on)
{
    const struct xeng *x = X.cur;
    if (X.page >= 0 && !x->pages[X.page].items && x->pages[X.page].event) {   /* its own screen: pads to it */
        struct panel_event ev;
        memset(&ev, 0, sizeof ev);
        ev.type = on ? EV_PRESS : EV_RELEASE;
        ev.code = (uint8_t)(K_REC1 + pad);
        ev.value = (int16_t)note;                          /* the note the pad plays */
        if (x->pages[X.page].event(&ev)) { mark(); return; }
    }
    if (x->pads) x->post(XC_PAD, pad, on);
    else x->post(on ? XC_KEY_ON : XC_KEY_OFF, note, on ? 100 : 0);
}

/* panel controls: returns the text for the notice line, or 0 */
const char *xui_controls(uint32_t m)
{
    static char t[24];
    const struct xeng *x = X.cur;
    const struct xeng_page *p = &x->pages[X.page < 0 ? 0 : X.page];   /* HOME: the first page's */
    const char *r = 0;
    int nf = x->filt_fader == XENG_NO_FILTER;              /* no analog filter: no faders for it */
    int i, ff = x->filt_fader && !nf ? x->filt_fader - 1 : 0;   /* the filter's faders: ff, ff + 1 */
    if (m & (1u << CTL_MASTER)) x->post(XC_MASTER, ctl_value(CTL_MASTER), 0);
    if (!nf && (m & ((1u << CTL_FADER(ff)) | (1u << CTL_FADER(ff + 1))))) {   /* only the fader that moved */
        if (m & (1u << CTL_FADER(ff))) X.cut = (int16_t)(ctl_value(CTL_FADER(ff)) * 1000 / 127);
        if (m & (1u << CTL_FADER(ff + 1))) X.res = (int16_t)(ctl_value(CTL_FADER(ff + 1)) * 1000 / 127);
        x->post(XC_FILTER, X.cut, X.res);
        snprintf(t, sizeof t, "Cutoff %d%% Reso %d%%", X.cut / 10, X.res / 10);
        r = t;
    }
    for (i = 0; i < 8 && i < x->nfad; i++) {                /* the other faders: the engine's fixed ones */
        const struct xeng_item *it = &x->fad[i];
        char v[16];
        if (!it->name || (!nf && (i == ff || i == ff + 1)) || !(m & (1u << CTL_FADER(i)))) continue;
        set_val(it, it->min + (ctl_value(CTL_FADER(i)) * (it->max - it->min) + 63) / 127);
        fmt_val(it, v, sizeof v);
        snprintf(t, sizeof t, "%-10s %s", it->name, v);
        r = t;
    }
    if (!x->nrev && (m & ((1u << CTL_REV(0)) | (1u << CTL_REV(1))))) {   /* none of its own: 1, 2 = the sends */
        if (m & (1u << CTL_REV(0))) X.ks[0] = ctl_value(CTL_REV(0));
        if (m & (1u << CTL_REV(1))) X.ks[1] = ctl_value(CTL_REV(1));
        x->post(XC_KSEND, X.ks[0], X.ks[1]);
        snprintf(t, sizeof t, "%s send %d%%", (m & (1u << CTL_REV(0))) ? "rev" : "dly",
                 X.ks[(m & (1u << CTL_REV(0))) ? 0 : 1] * 100 / 127);
        r = t;
    }
    for (i = 0; i < 8 && i < x->nrev; i++) {                /* REVERB knobs: the engine's fixed ones */
        const struct xeng_item *it = &x->rev[i];
        char v[16];
        if (!it->name || !(m & (1u << CTL_REV(i)))) continue;
        set_val(it, it->min + (ctl_value(CTL_REV(i)) * (it->max - it->min) + 63) / 127);
        fmt_val(it, v, sizeof v);
        snprintf(t, sizeof t, "%-10s %s", it->name, v);
        r = t;
    }
    for (i = 0; i < 8 && i < p->n; i++) {
        const struct xeng_item *it = &p->items[i];
        char v[16];
        if (!(m & (1u << CTL_PAN(i)))) continue;
        if (it->idx == x->nvals - 1 || it->names == XENG_ACTION || it->names == XENG_LSAVE || it->names == XENG_LLOAD) continue;   /* the preset (jog only), actions (REC) */
        set_val(it, it->min + (ctl_value(CTL_PAN(i)) * (it->max - it->min) + 63) / 127);
        fmt_val(it, v, sizeof v);
        snprintf(t, sizeof t, "%-10s %s", it->name, v);
        r = t;
    }
    return r;
}

/* ---- an engine's patterns on their own: /JT4000/<engine>/<name>.PAT ---- */
#define LINES 64
#define LNAME 24

static void line_dir(char *p, int n) { snprintf(p, (size_t)n, "/JT4000/%s", X.cur->name); }

static void line_save_menu(void)
{
    const struct xeng *x = X.cur;
    char dir[32], name[LNAME], path[64];
    int n, i;
    if (!sys_storage_ok()) { ui_message("Error", "no SD card", 0); return; }
    line_dir(dir, sizeof dir);
    for (i = 1; i < 1000; i++) {                               /* the first free "LINE n" */
        snprintf(name, sizeof name, "LINE %d", i);
        snprintf(path, sizeof path, "%s/%s.PAT", dir, name);
        if (kf_exists(path) != 1) break;
    }
    if (!ui_text_input("Save pattern", name, sizeof name) || !name[0]) return;
    if (strchr(name, '/') || strchr(name, '\\') || strchr(name, ':')) { ui_message("Save pattern", "bad name", name); return; }
    snprintf(path, sizeof path, "%s/%s.PAT", dir, name);
    if (kf_exists(path) == 1 && !ui_confirm("Save pattern", "replace", name)) return;
    n = x->line_save(fbuf, FBUF);
    kf_mkdirs(dir);
    if (n <= 0 || kf_write(path, fbuf, (uint32_t)n)) ui_message("Error", "could not save", name);
    else ui_message("Saved", name, 0);
}

static void line_load_menu(void)
{
    const struct xeng *x = X.cur;
    static char names[LINES][LNAME];
    const char *items[LINES];
    char dir[32], path[64];
    int n, i;
    if (!sys_storage_ok()) { ui_message("Error", "no SD card", 0); return; }
    line_dir(dir, sizeof dir);
    kf_mkdirs(dir);
    n = kf_list(dir, ".PAT", names[0], LINES, LNAME);
    if (n <= 0) { ui_message("Load pattern", "no patterns in", dir); return; }
    for (i = 0; i < n; i++) {
        char *dot = strrchr(names[i], '.');
        if (dot) *dot = 0;
        items[i] = names[i];
    }
    i = ui_menu("Load pattern", items, n, 0);
    if (i < 0) return;
    snprintf(path, sizeof path, "%s/%s.PAT", dir, names[i]);
    n = kf_read(path, fbuf, FBUF);
    if (n <= 0 || !x->line_load(fbuf, n)) { ui_message("Error", "not a pattern", names[i]); return; }
    x->apply();
    mark();
}

void xui_menu(void)
{
    static const char *const it[] = { "Engine", "Preset", "Reset preset" };
    const struct xeng *x = X.cur;
    int i;
    switch (ui_menu(x->name, it, 3, 0)) {
    case 0: xui_select(); break;
    case 1:
        if (!x->preset) break;
        i = ui_menu("Preset", x->preset_names, x->npresets, x->vals[x->nvals - 1]);
        if (i >= 0) { x->preset(i); mark(); }
        break;
    case 2:
        if (x->preset) { x->preset(x->vals[x->nvals - 1]); mark(); }
        break;
    }
}
