/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the device application (screens, panel, files).  SLOOP's core (the FM-1 groovebox: three
 * synth parts and a drum track, its sequencer, recorder, punch-in effects and arranger) is port/sloop.c, rendered at
 * 22.05 kHz (the kernel's half-rate mode); its delay and reverb are the DSP module dspfx/sloopfx.c.
 *
 * Panel (README.md; jt4000/INTERFACE_GUIDELINES.md where it applies):
 *   F1-F4        select track 1, 2, 3, DRUMS (the pads play it, the pages edit it)
 *   faders 1-4   levels of tracks 1, 2, 3 and the drums    faders 5-8  ATTACK DECAY SUSTAIN RELEASE (selected track)
 *   REV 1-8      rev send, dly send, cutoff, resonance, env amt, lfo rate, lfo amt, glide (selected track)
 *   PAN 1-8      the rows 1-8 of the open page (the sound / engine rows: the jog only)    MASTER  output level
 *   pages        HOME sound   PHANTOM env/lfo   TUNER scale/voice   RECMODE arp   EQ (or REVERB tapped) mix/space/fx
 *                METRO tempo/master   INPUT texture   TRACK EDIT steps   I/O song (sections, project files)
 *                a page key again: its next page.  Jog = the value of the row, <<| |>> = the row
 *   REC1-8       pads: notes C4..C5 (the scale's white keys); drums: sounds 1-8 / 9-16 (<<| |>> on HOME)
 *   PLAY play / stop   STOP stop (stopped: all notes off)   REC record (stopped: armed, the first note starts it;
 *                held 1.5 s: the track's pattern cleared)
 *   REPEAT held  note repeat (the pads roll)      UN/REDO tapped: undo / redo; held + pads: erase those notes
 *   REVERB held  pads = punch-in effects (<<| |>>: 4 banks of 8)     ASSIGN held + REC1-4: mute tracks 1-4
 * Files in /SLOOP: SAMPLES.BIN (the sample sets: out/sdroot), SESSION.BIN (what plays, the sections, the song),
 * PROJ01.SLP .. PROJ16.SLP (saved projects).
 * Nothing on the screen moves by itself (no playhead, no meters): a redraw costs audio CPU.
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "sloop_api.h"
/* (port/plat.h SL_PT: the engines' time, sl_ep) the profiling clock, 16 core cycles a tick */
uint16_t sl_pt(void) { return prof_t(); }
#include "uikit.h"
#include "sys.h"
#include "audio.h"
#include "dspfx.h"
#include "kfile.h"
#include "ctl.h"
#include "mempool.h"
#include "sloop_api.h"
#include "cpulog.h"

#define SL_VERSION "0.1"
const char app_name[] = "SLOOP " SL_VERSION;

#define DIR       "/SLOOP"
#define F_SAMPLES DIR "/SAMPLES.BIN"
#define F_SESSION DIR "/SESSION.BIN"
#define SAVE_MS   3000
#define DRAW_MS   60                     /* at most ~16 redraws a second (each ~5 ms: the CPU log) */
#define LIVE_MS   500                    /* (k2.1) a value that moves by itself (the load, the record state): its rate */
#define NPROJ     16

#define P(x)  (SL_P_##x)
#define G(x)  (SL_GLOBAL | SL_G_##x)
enum { R_SOUND = 0x400, R_ENGINE, R_OCT, R_KIT, R_BANK, R_NONE = -1 };

/* ---------------------------------------------------------------- pages */
enum { PG_SOUND, PG_ENV, PG_LFO, PG_LFO2, PG_SCALE, PG_VOICE, PG_ARP, PG_MIX, PG_SPACE, PG_FX, PG_SLICER,
       PG_TEMPO, PG_MASTER, PG_TEXTURE, PG_STEPS, PG_SONG, PG_COUNT };
typedef struct {
    const char *name;
    uint8_t synth;                       /* 1: synth tracks only */
    int16_t pre[3];                      /* jog-only rows (sound, engine, octave) */
    int16_t knob[8];                     /* PAN 1-8 */
} page_t;
static const page_t PG[PG_COUNT] = {
    [PG_SOUND] = {"SOUND", 0, {R_SOUND, R_ENGINE, R_OCT}, {P(E0), P(E1), P(E2), P(E3), P(E4), P(E5), P(E6), P(E7)}},
    [PG_ENV] = {"ENV", 1, {R_NONE, R_NONE, R_NONE}, {P(ATK), P(DEC), P(SUS), P(REL), P(ED_FLT), P(ED_PIT), P(ED_SHP), P(ESYNC)}},
    [PG_LFO] = {"LFO", 1, {R_NONE, R_NONE, R_NONE}, {P(LRATE), P(LWAVE), P(LPHASE), P(LFADE), P(LD_PIT), P(LD_FLT), P(LD_SHP), P(LD_AMP)}},
    [PG_LFO2] = {"LFO 2", 1, {R_NONE, R_NONE, R_NONE}, {P(LSYNC), P(LTRIG), P(LPOL), R_NONE, R_NONE, R_NONE, R_NONE, R_NONE}},
    [PG_SCALE] = {"SCALE", 1, {R_OCT, R_NONE, R_NONE}, {P(ROOT), P(SCALE), P(QUANT), P(CHORD), P(TRANS), P(STRUM), P(VLEAD), R_NONE}},
    [PG_VOICE] = {"VOICE", 1, {R_NONE, R_NONE, R_NONE}, {P(VOICE), P(GLIDE), P(GLMODE), P(PRIO), P(ALLOC), P(DETUNE), P(FTYPE), R_NONE}},
    [PG_ARP] = {"ARP", 1, {R_NONE, R_NONE, R_NONE}, {P(AMODE), P(ARATE), P(AOCT), P(AGATE), P(ASWING), P(APROB), P(AHOLD), P(AORDER)}},
    [PG_MIX] = {"MIX", 0, {R_NONE, R_NONE, R_NONE}, {P(REV), P(DLY), P(CHOR), P(LEVEL), P(PAN), P(TFLT), P(DIST), G(FILT)}},
    [PG_SPACE] = {"SPACE", 0, {R_NONE, R_NONE, R_NONE}, {G(DTIME), G(DFDBK), G(DCOLOR), G(DMIX), G(RSIZE), G(RDAMP), G(CRATE), G(CDEPTH)}},
    [PG_FX] = {"FX", 0, {R_NONE, R_NONE, R_NONE}, {P(DIST), P(ITYPE), P(IA), P(IB), P(IC), P(IMIX), R_NONE, R_NONE}},
    [PG_SLICER] = {"SLICER", 0, {R_NONE, R_NONE, R_NONE}, {P(SLCR), P(SLPAT), P(SLRATE), P(SLDEPTH), R_NONE, R_NONE, R_NONE, R_NONE}},
    [PG_TEMPO] = {"TEMPO", 0, {R_NONE, R_NONE, R_NONE}, {G(BPM), G(SWING), G(CLOCK), G(TUNE), P(SLEN), P(SDIV), P(SSWING), P(SGATE)}},
    [PG_MASTER] = {"MASTER", 0, {R_NONE, R_NONE, R_NONE}, {G(DUST), G(DUCK), G(FILT), G(ROLL), G(DRLVL), G(DRREV), G(DRDLY), R_NONE}},
    [PG_TEXTURE] = {"TEXTURE", 0, {R_NONE, R_NONE, R_NONE}, {G(TXSRC), G(TXLVL), G(TXTONE), G(TXMOVE), G(TXRATE), G(TXWHEN), G(TXDUCK), R_NONE}},
    [PG_STEPS] = {"STEPS", 0, {R_NONE, R_NONE, R_NONE}, {P(SLEN), P(SDIV), P(SSWING), P(SGATE), R_NONE, R_NONE, R_NONE, R_NONE}},
    [PG_SONG] = {"SONG", 0, {R_NONE, R_NONE, R_NONE}, {R_NONE, R_NONE, R_NONE, R_NONE, R_NONE, R_NONE, R_NONE, R_NONE}},
};
/* the drum track's SOUND and MIX pages (its kit; its level and sends are globals) */
static const page_t PG_DSOUND = {"SOUND", 0, {R_KIT, R_BANK, R_NONE},
                                 {G(DRLVL), G(DRREV), G(DRDLY), P(TFLT), P(DIST), P(PAN), P(CHOR), P(SLCR)}};
static const page_t PG_DMIX = {"MIX", 0, {R_NONE, R_NONE, R_NONE},
                               {G(DRREV), G(DRDLY), P(CHOR), G(DRLVL), P(PAN), P(TFLT), P(DIST), G(FILT)}};
/* the page keys: each a group, again = its next page */
static const struct { uint8_t key, n, pg[4]; } GROUP[] = {
    {K_HOME, 1, {PG_SOUND}},
    {K_PHANTOM, 3, {PG_ENV, PG_LFO, PG_LFO2}},
    {K_TUNER, 2, {PG_SCALE, PG_VOICE}},
    {K_RECMODE, 1, {PG_ARP}},
    {K_EQ, 4, {PG_MIX, PG_SPACE, PG_FX, PG_SLICER}},
    {K_METRO, 2, {PG_TEMPO, PG_MASTER}},
    {K_INPUT, 1, {PG_TEXTURE}},
    {K_TRACK_EDIT, 1, {PG_STEPS}},
    {K_IO, 1, {PG_SONG}},
};
#define NGROUP (int)(sizeof GROUP / sizeof GROUP[0])

/* the names the guidelines fix (jt4000/INTERFACE_GUIDELINES.md 4), else SLOOP's label in lower case */
static const struct { int16_t id; const char *name; } LABEL[] = {
    {P(REV), "rev send"}, {P(DLY), "dly send"}, {P(CHOR), "cho send"}, {G(DRREV), "rev send"}, {G(DRDLY), "dly send"},
    {G(DRLVL), "drum level"}, {P(LEVEL), "level"}, {P(TFLT), "filter"}, {G(FILT), "dj filter"}, {G(BPM), "tempo"},
    {G(SWING), "swing"}, {G(CLOCK), "click"}, {P(PAN), "pan"}, {P(GLIDE), "glide"}, {P(ATK), "attack"},
    {P(DEC), "decay"}, {P(SUS), "sustain"}, {P(REL), "release"}, {P(ED_FLT), "env amt"}, {P(LRATE), "lfo rate"},
    {P(LD_FLT), "lfo amt"},
};

/* ---------------------------------------------------------------- state */
static struct {
    int page, group;
    int row;                             /* the cursor: pre rows, then the knob rows */
    int top;
    int dirty;
    char note[TEXT_COLS + 1];
    uint32_t note_t;
    uint8_t pad_key[8];                  /* the key each pad pressed (0xFF: up) */
    uint8_t pads;
    uint8_t dbank;                       /* the drum pads: sounds 1-8 (0) / 9-16 (1) */
    uint8_t fxbank;                      /* the punch-in pads: bank 0..3 */
    uint8_t rev_held, rev_used, asg_held, undo_held, undo_used, rec_held, rep_held;
    uint32_t undo_t, rec_t;
    uint32_t storage_gen;
    int cursor;                          /* STEPS: the step */
    uint8_t entry_on;                    /* STEPS: pads held into the cursor step */
    int sec;                             /* SONG: the section the rows act on */
    uint32_t hash, hash_t;
    int smp_ok;
    uint8_t master;
    uint32_t sig;                                    /* (k2.1) live_sig() at the last redraw */
} U;
static struct ctl_state ctl;

/* ---------------------------------------------------------------- notices */
static void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void notice(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(U.note, sizeof U.note, fmt, ap);
    va_end(ap);
    U.note_t = uptime_ms();
    U.dirty = 1;
}

/* ---------------------------------------------------------------- rows */
static int drums(void) { return sl_sel() == SL_DRUM; }
static const page_t *page(void)
{
    if (drums() && U.page == PG_SOUND) return &PG_DSOUND;
    if (drums() && U.page == PG_MIX) return &PG_DMIX;
    return &PG[U.page];
}
static int npre(const page_t *p) { int n = 0; while (n < 3 && p->pre[n] != R_NONE) n++; return n; }
static int nrows(const page_t *p) { return npre(p) + 8; }
static int row_id(const page_t *p, int r) { int n = npre(p); return r < n ? p->pre[r] : p->knob[r - n]; }
static int page_blocked(void) { return page()->synth && drums(); }

/* REV 3 / 4: the engine's cutoff and resonance, by name (SLOOP's engines name them so); else the track filter */
static int eng_find(const char *const *names)
{
    sl_pinfo_t pi;
    int k, i;
    for (k = 0; k < 8; k++)
        if (sl_pinfo(sl_sel(), P(E0) + k, &pi))
            for (i = 0; names[i]; i++)
                if (!strcmp(pi.label, names[i])) return P(E0) + k;
    return R_NONE;
}
static int cutoff_id(void)
{
    static const char *const N[] = {"CUT", "TONE", "FREQ", "BRIT", "DCW", "IDX", "COLR", 0};
    int id = drums() ? R_NONE : eng_find(N);
    return id != R_NONE ? id : P(TFLT);
}
static int reso_id(void)
{
    static const char *const N[] = {"RES", "Q", 0};
    return drums() ? R_NONE : eng_find(N);
}
static int rev_id(int k)
{
    switch (k) {
    case 0: return drums() ? G(DRREV) : P(REV);
    case 1: return drums() ? G(DRDLY) : P(DLY);
    case 2: return cutoff_id();
    case 3: return reso_id();
    case 4: return drums() ? R_NONE : P(ED_FLT);
    case 5: return drums() ? R_NONE : P(LRATE);
    case 6: return drums() ? R_NONE : P(LD_FLT);
    default: return drums() ? R_NONE : P(GLIDE);
    }
}

static void label_of(int id, char *b, int n)
{
    sl_pinfo_t pi;
    int i;
    for (i = 0; i < (int)(sizeof LABEL / sizeof LABEL[0]); i++)
        if (LABEL[i].id == id) { snprintf(b, (size_t)n, "%s", LABEL[i].name); return; }
    if (!sl_pinfo(sl_sel(), id, &pi)) { snprintf(b, (size_t)n, "-"); return; }
    for (i = 0; pi.label[i] && i < n - 1; i++)
        b[i] = (char)(pi.label[i] >= 'A' && pi.label[i] <= 'Z' ? pi.label[i] + 32 : pi.label[i]);
    b[i] = 0;
}

static void value_of(int id, char *b, int n)
{
    int t = sl_sel(), k;
    switch (id) {
    case R_SOUND:
        k = sl_sound_pos(t);
        if (k < 0) snprintf(b, (size_t)n, "(edited)");
        else snprintf(b, (size_t)n, "%s", sl_sound_name(k));
        return;
    case R_ENGINE: snprintf(b, (size_t)n, "%s", sl_engine_name(t)); return;
    case R_OCT: snprintf(b, (size_t)n, "%+d", sl_octave_get()); return;
    case R_KIT: snprintf(b, (size_t)n, "%s", sl_kit_name(sl_get(t, P(E0)))); return;
    case R_BANK: snprintf(b, (size_t)n, "%s", U.dbank ? "9-16" : "1-8"); return;
    }
    sl_fmt(t, id, b, n);
}

static void row_text(int id, int knob, char *b, int n)
{
    char l[12], v[12];
    static const char *const PRE[] = {"sound", "engine", "octave", "kit", "pads"};
    sl_pinfo_t pi;
    if (id == R_NONE) { snprintf(b, (size_t)n, " "); return; }
    if (id >= R_SOUND) snprintf(l, sizeof l, "%s", PRE[id - R_SOUND]);
    else label_of(id, l, sizeof l);
    if (id < R_SOUND && !sl_pinfo(sl_sel(), id, &pi)) { snprintf(b, (size_t)n, "%c %-10.10s%9s", knob ? '0' + knob : ' ', l, "-"); return; }
    value_of(id, v, sizeof v);
    snprintf(b, (size_t)n, "%c %-10.10s%9.9s", knob ? '0' + knob : '\x10', l, v);
}

/* ---------------------------------------------------------------- the DSP effect */
extern const uint8_t efx_sloopfx[], efx_sloopfx_end[];
static int fx_mod = -1, fx_on;
static int16_t fx_sent[SL_FXP_N];

static void fx_poll(void)
{
    int16_t v[SL_FXP_N];
    int k;
    if (fx_mod < 0 || !dspfx.up) return;
    sl_fx_params(v, dspfx.lat > 0 ? dspfx.lat / 2 : 0);
    if (!fx_on) {
        for (k = 0; k < SL_FXP_N; k++) dspfx_preset(fx_mod, k, v[k]);
        dspfx_load(fx_mod);
        dspfx_rate(2);
        dspfx_return(127);
        memcpy(fx_sent, v, sizeof fx_sent);
        fx_on = 1;
        return;
    }
    if (dspfx.cur != fx_mod) {           /* another module (the system's FX page): back to ours */
        dspfx_load(fx_mod);
        dspfx_rate(2);
        dspfx_return(127);
    }
    for (k = 0; k < SL_FXP_N; k++)
        if (v[k] != fx_sent[k]) {
            fx_sent[k] = v[k];
            dspfx_preset(fx_mod, k, v[k]);
        }
}

/* ---------------------------------------------------------------- audio */
/* the engine's load (render + post) in 0.1 % of a block's time (32 frames, 1.45 ms): the mean over 200 ms and the
 * worst block in it (PORTING.md rule 8: a dropout is late blocks, the mean hides them) */
static uint32_t ld_us, ld_frames, ld_blk_us, ld_maxw;
static volatile uint32_t ld_pm, ld_max, ld_windows, app_us;   /* app_us: render + post, us since boot (the CPU log) */

static int render_cb(int32_t *lr, int32_t *send, uint32_t frames, void *ctx)
{
    static int32_t nosend[2 * 128];
    uint32_t t0 = cpu_us();
    (void)ctx;
    if (!send || !fx_on) {               /* (no DSP yet: the sends rendered and dropped) */
        uint32_t done = 0;
        while (done < frames) {
            uint32_t n = frames - done > 128u ? 128u : frames - done;
            sl_render(lr + 2u * done, nosend, 0, n);
            done += n;
        }
        if (send) memset(send, 0, frames * 8u);
    } else
        sl_render(lr, send, frames <= AUDIO_AUX_N ? audio_aux : 0, frames);   /* (32 at half rate) */
    ld_blk_us = cpu_us() - t0;
    return 1;
}

static int post_cb(int32_t *lr, uint32_t *out, uint32_t frames, int sound, void *ctx)
{
    (void)out;                            /* (k2.2: the kernel packs lr) */
    uint32_t t0 = cpu_us(), us, pm;      /* counted with the render: the guard sees the whole engine */
    (void)ctx;
    if (!sound) memset(lr, 0, frames * 8u);   /* (the render always sounds: never here) */
    sl_post(lr, frames);
    us = ld_blk_us + (cpu_us() - t0);
    ld_us += us;
    app_us += us;
    pm = frames ? us * (SL_FS / 100u) / (frames * 10u) : 0;    /* us / (frames / FS s) in 0.1 % */
    if (pm > ld_maxw) ld_maxw = pm;
    if ((ld_frames += frames) >= SL_FS / 5u) {
        ld_pm = ld_us * (SL_FS / 100u) / (ld_frames * 10u);
        ld_max = ld_maxw;
        ld_us = ld_frames = ld_maxw = 0;
        ld_windows++;
    }
    return 1;
}

/* the CPU guard, every 200 ms window, by cycles (core/voice.c voice_cost_cap: a note that does not fit gives up
 * a voice at its note-on, before the block runs late). The voices may take what the rest leaves of a block's
 * time: 85 % of the block less the rest's mean (render + post less the engines, measured: sl_vcost_update) less
 * the window's spread (worst block - mean: the note-ons, the drums, the sequencer's steps). The kernel's
 * half-band and the interrupts take ~10 % more. Down at once, up by a quarter a window; a dropout cuts it by a
 * quarter more. Each engine's voice at its measured cost (sl_vcost_update) */
#define BLK_CYC ((uint32_t)(140000000ull * 32u / SL_FS))   /* a block of 32 frames: 203 174 cycles */
static uint32_t guard_cap, guard_worst;
static void cpu_guard(void)
{
    static uint32_t seen, xr_seen, t_last;
    uint32_t w = ld_windows, und = audio_underruns, now = uptime_ms(), el, eng, mean, worst, base, spread, want;
    if (w == seen) return;
    seen = w;
    el = now - t_last;
    t_last = now;
    eng = sl_vcost_update();
    if (!el || el > 1000u) return;                     /* (the first window, or the UI was held up: next one) */
    mean = ld_pm;
    worst = ld_max;
    if (worst > guard_worst) guard_worst = worst;
    eng = (uint32_t)((uint64_t)eng * 1000u / ((uint64_t)el * 140000u));   /* the engines, 0.1 % of the time */
    base = mean > eng ? mean - eng : 0;
    spread = worst > mean ? worst - mean : 0;
    if (spread > 250u) spread = 250u;
    want = 850u > base + spread ? 850u - base - spread : 0;
    if (want < 120u) want = 120u;                      /* (at least a light voice or two; one always sounds) */
    want = want * (BLK_CYC / 1000u);
    {                                                  /* GRAIN's load, the last resort: one GRAIN voice is never given
                                                        * up, so when the worst block still runs over (or dropped out)
                                                        * its grains thin out; back up slowly once there is room */
        uint32_t gc = sl_grain_cap_get(), gm = sl_grain_cap_max();
        if (und != xr_seen || worst > 900u)
            gc -= gc / 4u;
        else if (worst < 750u && gc < gm)
            gc += (gm - gc) / 8u + 1u;
        sl_grain_cap(gc);
    }
    if (und != xr_seen) {                              /* a dropout: below what played */
        uint32_t v = sl_vcost_now();
        xr_seen = und;
        if (v && v < want) want = v;
        want -= want / 4u;
    }
    guard_cap = !guard_cap || want < guard_cap ? want : guard_cap + (want - guard_cap) / 4u;
    sl_vcap(guard_cap);
}

/* ---------------------------------------------------------------- files */
#define SESS_MAGIC 0x534C5331u           /* "SLS1" */
typedef struct {
    uint32_t magic, psize, asize, master;
} sess_hdr_t;
static uint8_t *sess_buf;
static uint32_t sess_len;

static uint32_t sess_size(void) { return sizeof(sess_hdr_t) + 5u * sl_project_size() + sl_arr_size(); }

static void sess_fill(uint8_t *b)
{
    sess_hdr_t h = {SESS_MAGIC, sl_project_size(), sl_arr_size(), 0};
    uint32_t ps = sl_project_size(), i;
    memcpy(b, &h, sizeof h);
    b += sizeof h;
    sl_project_get(b);
    b += ps;
    for (i = 0; i < 4; i++, b += ps) memcpy(b, sl_section((int)i), ps);
    memcpy(b, sl_arr_data(), sl_arr_size());
}

static int sess_take(const uint8_t *b, uint32_t n)
{
    sess_hdr_t h;
    uint32_t ps = sl_project_size(), i;
    if (n < sizeof h) return -1;
    memcpy(&h, b, sizeof h);
    if (h.magic != SESS_MAGIC || h.psize != ps || h.asize != sl_arr_size() || n != sess_size()) return -1;
    b += sizeof h;
    for (i = 0; i < 4; i++) memcpy(sl_section((int)i), b + ps * (1u + i), ps);
    memcpy(sl_arr_data(), b + 5u * ps, sl_arr_size());
    sl_arr_fix();
    return sl_project_put(b, ps);
}

static int sess_write(const char *path)
{
    if (!sys_storage_ok() || !sess_buf) return -1;
    kf_mkdirs(DIR);
    sess_fill(sess_buf);
    return kf_write(path, sess_buf, sess_len);
}

static int sess_read(const char *path)
{
    int n;
    if (!sys_storage_ok() || !sess_buf) return -1;
    n = kf_read(path, sess_buf, sess_len);
    if (n != (int)sess_len) return -1;
    return sess_take(sess_buf, (uint32_t)n);
}

static void autosave(void)
{
    uint32_t h;
    static uint32_t last;
    if (uptime_ms() - last < 1000) return;
    last = uptime_ms();
    h = sl_hash();
    if (sl_sections_dirty()) h ^= 0x9E3779B9u ^ last;
    if (h != U.hash) { U.hash = h; U.hash_t = last; return; }
    if (U.hash_t && last - U.hash_t > SAVE_MS) {
        U.hash_t = 0;
        sess_write(F_SESSION);
    }
}

static void samples_load(void)
{
    uint32_t n = sl_samples_len();
    uint8_t *b = pool_alloc(n + 16u);
    int r;
    if (!b) { notice("samples: no memory"); return; }
    memset(b, 0, n + 16u);
    sl_samples_set(b);                   /* (silence until read) */
    if (!sys_storage_ok()) { notice("no card: no samples"); return; }
    ui_progress("SLOOP", "samples...", 0, 1);
    r = kf_read(F_SAMPLES, b, n);
    if (r != (int)n) { memset(b, 0, n); notice("no " F_SAMPLES); return; }
    U.smp_ok = 1;
    {                                    /* GRAIN's samples, decoded once (eng_grain.c smp_pcm: no decoding in the audio) */
        void *pcm = pool_alloc(sl_pcm_len());
        if (!pcm) { notice("grain: no memory"); return; }
        ui_progress("SLOOP", "grain...", 0, 1);
        sl_pcm_build(pcm);
    }
}

static void proj_path(char *b, int n, int k) { snprintf(b, (size_t)n, DIR "/PROJ%02d.SLP", k + 1); }

static void proj_save_menu(void)
{
    static char names[NPROJ][16];
    static const char *items[NPROJ];
    char p[32];
    int k;
    for (k = 0; k < NPROJ; k++) {
        proj_path(p, sizeof p, k);
        snprintf(names[k], sizeof names[k], "PROJ%02d %s", k + 1, kf_exists(p) == 1 ? "*" : "");
        items[k] = names[k];
    }
    k = ui_menu("Save project", items, NPROJ, 0);
    U.dirty = 1;
    if (k < 0) return;
    proj_path(p, sizeof p, k);
    if (kf_exists(p) == 1 && !ui_confirm("Save", "Replace", names[k])) return;
    notice(sess_write(p) ? "not written" : "saved PROJ%02d", k + 1);
}

static void proj_load_menu(void)
{
    static char names[NPROJ][16];
    static const char *items[NPROJ];
    int idx[NPROJ], n = 0, k;
    char p[32];
    for (k = 0; k < NPROJ; k++) {
        proj_path(p, sizeof p, k);
        if (kf_exists(p) != 1) continue;
        snprintf(names[n], sizeof names[n], "PROJ%02d", k + 1);
        items[n] = names[n];
        idx[n++] = k;
    }
    U.dirty = 1;
    if (!n) { notice("no projects saved"); return; }
    k = ui_menu("Load project", items, n, 0);
    if (k < 0) return;
    proj_path(p, sizeof p, idx[k]);
    notice(sess_read(p) ? "not a project" : "loaded PROJ%02d", idx[k] + 1);
}

/* ---------------------------------------------------------------- pads */
static int pad_key(int k)
{
    static const uint8_t BLACK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
    if (U.rev_held) {                    /* the punch-in effects: whites 1-8, 9-16, blacks 1-8, 9-11 */
        int i = U.fxbank * 8 + k;
        if (i < 16) return sl_key_of_white(i);
        i -= 16;
        return i < 11 ? BLACK[i] : -1;
    }
    if (drums()) return sl_key_of_white(U.dbank * 8 + k);
    return sl_key_of_white(4 + k);       /* C4 .. C5 */
}

static void steps_pad(int k, int down);

static void pad_event(const struct panel_event *e)
{
    int k = e->code - K_REC1, key;
    if (k < 0 || k > 7 || e->type == EV_REPEAT) return;
    if (U.asg_held && e->type == EV_PRESS) {         /* ASSIGN held: mute tracks 1-4 */
        if (k < 4) { sl_mute(k); notice("track %d %s", k + 1, sl_muted(k) ? "muted" : "on"); }
        return;
    }
    if (U.page == PG_STEPS && !U.rev_held && !U.rep_held && !U.undo_held) { steps_pad(k, e->type == EV_PRESS); return; }
    if (e->type == EV_PRESS) {
        if ((key = pad_key(k)) < 0) return;
        if (U.rev_held) {
            const char *nm = sl_punch_name(key);
            U.rev_used = 1;
            if (nm) notice("FX %s", nm);
        }
        if (U.undo_held) U.undo_used = 1;
        U.pad_key[k] = (uint8_t)key;
        U.pads |= (uint8_t)(1u << k);
        sl_key(key, 1);
    } else if (e->type == EV_RELEASE) {
        if (U.pad_key[k] != 0xFF) sl_key(U.pad_key[k], 0);
        U.pad_key[k] = 0xFF;
        U.pads &= (uint8_t)~(1u << k);
    }
}

static void pads_up(void)
{
    int k;
    for (k = 0; k < 8; k++)
        if (U.pad_key[k] != 0xFF) { sl_key(U.pad_key[k], 0); U.pad_key[k] = 0xFF; }
    U.pads = 0;
}

/* ---------------------------------------------------------------- STEPS */
static int steps_len(void) { int n = sl_slen(sl_sel()); return n < 1 ? 1 : n > SL_NSTEP ? SL_NSTEP : n; }

static void steps_pad(int k, int down)
{
    int t = sl_sel(), key;
    if (drums()) {
        if (down) sl_dstep_toggle(U.cursor, U.dbank * 8 + k);
        U.dirty = 1;
        return;
    }
    if (down) {
        key = sl_key_of_white(4 + k);
        U.pad_key[k] = (uint8_t)key;
        U.pads |= (uint8_t)(1u << k);
        if (!sl_rec_state()) sl_key(key, 1);         /* (heard; not recorded: nothing records) */
        if (!U.entry_on) sl_step_clear(t, U.cursor);   /* a new entry: the step anew */
        U.entry_on = 1;
        U.dirty = 1;
        return;
    }
    if (U.pad_key[k] == 0xFF) return;
    sl_key(U.pad_key[k], 0);
    U.pad_key[k] = 0xFF;
    U.pads &= (uint8_t)~(1u << k);
    if (!U.pads && U.entry_on) {                     /* every pad up: the next step */
        U.entry_on = 0;
        U.cursor = (U.cursor + 1) % steps_len();
    }
    U.dirty = 1;
}

/* the note the pad's key plays is what the sequencer took (kb_map): read it back after the press */
static void steps_poll(void)
{
    static uint8_t seen;
    if (U.page != PG_STEPS || drums() || !U.entry_on) { seen = 0; return; }
    if (U.pads & ~seen) {
        int n = sl_last_note(sl_sel());
        sl_step_add(sl_sel(), U.cursor, n);
        U.dirty = 1;
    }
    seen = U.pads;
}

static const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

static void steps_draw_drums(void)
{
    int len = steps_len(), bar = U.cursor / 16, l, s;
    uint32_t m;
    for (l = 0; l < 8; l++) {
        int lane = U.dbank * 8 + l, y = 8 + l * 6;
        char nm[4];
        snprintf(nm, sizeof nm, "%.3s", sl_lane_name(lane));
        gfx_text(0, y - 1, nm);
        (void)y;
    }
    for (s = 0; s < 16; s++) {
        int st = bar * 16 + s, x = 20 + s * 6;
        if (st >= len) break;
        m = sl_dstep(st);
        for (l = 0; l < 8; l++) {
            int y = 9 + l * 6;
            if ((m >> (U.dbank * 8 + l)) & 1u) gfx_fill(x, y, 5, 4, 1);
            else gfx_pixel(x + 2, y + 2, 1);
        }
        if ((s & 3) == 0) gfx_pixel(x, 56 - 1, 1);
    }
    gfx_invert(20 + (U.cursor % 16) * 6 - 1, 8, 7, 48);
}

static void steps_draw_synth(void)
{
    int len = steps_len(), bar = U.cursor / 16, r, c, i, n;
    uint8_t nt[4];
    char b[8];
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            int st = bar * 16 + r * 4 + c;
            if (st >= len) { gfx_printf(1 + c * 5, 1 + r, "    "); continue; }
            n = sl_step_notes(sl_sel(), st, nt);
            if (n < 0) snprintf(b, sizeof b, "==");
            else if (!n) snprintf(b, sizeof b, "--");
            else snprintf(b, sizeof b, "%s%d%s", NOTE_NAME[nt[0] % 12], nt[0] / 12 - 1, n > 1 ? "+" : "");
            gfx_printf(1 + c * 5, 1 + r, "%-4.4s", b);
            if (st == U.cursor) gfx_invert((1 + c * 5) * 6 - 2, (1 + r) * 8, 5 * 6 - 2, 8);
        }
    }
    n = sl_step_notes(sl_sel(), U.cursor, nt);
    {
        char t[TEXT_COLS + 1];
        int o = snprintf(t, sizeof t, "step %02d:", U.cursor + 1);
        if (n < 0) snprintf(t + o, sizeof t - (size_t)o, " tie");
        else if (!n) snprintf(t + o, sizeof t - (size_t)o, " rest");
        else for (i = 0; i < n && o < (int)sizeof t - 5; i++)
            o += snprintf(t + o, sizeof t - (size_t)o, " %s%d", NOTE_NAME[nt[i] % 12], nt[i] / 12 - 1);
        gfx_printf(0, 5, "%.21s", t);
    }
}

static void steps_event(const struct panel_event *e)
{
    int len = steps_len();
    if (e->type == EV_JOG && e->value) {
        U.cursor = ((U.cursor + e->value) % len + len) % len;
        U.entry_on = 0;
        return;
    }
    if (ui_pressed_rep(e, K_REW)) { U.cursor = (U.cursor + len - 16 % len) % len; U.entry_on = 0; }
    else if (ui_pressed_rep(e, K_FFWD)) { U.cursor = (U.cursor + 16) % len; U.entry_on = 0; }
}

/* ---------------------------------------------------------------- SONG */
enum { S_SEC, S_LOAD, S_STORE, S_CLEAR, S_MODE, S_LOOP, S_LEN, S_SAVE, S_OPEN, S_NEW, S_ENTRY };
static int song_rows(void) { return S_ENTRY + 2 * sl_arr_n(); }

static void song_text(int r, char *b, int n)
{
    static const char SEC[] = "ABCD";
    switch (r) {
    case S_SEC: snprintf(b, (size_t)n, "\x10 %-10s%9c", "section", SEC[U.sec & 3]); return;
    case S_LOAD: snprintf(b, (size_t)n, "  > load %c%s", SEC[U.sec & 3], sl_section_ok(U.sec) ? "" : " (empty)"); return;
    case S_STORE: snprintf(b, (size_t)n, "  > store into %c", SEC[U.sec & 3]); return;
    case S_CLEAR: snprintf(b, (size_t)n, "  > clear %c", SEC[U.sec & 3]); return;
    case S_MODE: snprintf(b, (size_t)n, "\x10 %-10s%9s", "play", sl_song_on() ? "song" : "loop"); return;
    case S_LOOP: snprintf(b, (size_t)n, "\x10 %-10s%9s", "song loop", sl_arr_loop() ? "on" : "off"); return;
    case S_LEN: snprintf(b, (size_t)n, "\x10 %-10s%9d", "song steps", sl_arr_n()); return;
    case S_SAVE: snprintf(b, (size_t)n, "  > save project"); return;
    case S_OPEN: snprintf(b, (size_t)n, "  > load project"); return;
    case S_NEW: snprintf(b, (size_t)n, "  > new project"); return;
    }
    r -= S_ENTRY;
    if (r & 1) snprintf(b, (size_t)n, "\x10   %-8s%9d", "bars", sl_arr_bars(r / 2));
    else {
        char l[12];
        snprintf(l, sizeof l, "song %d", r / 2 + 1);
        snprintf(b, (size_t)n, "\x10 %-10s%9c", l, SEC[sl_arr_scene(r / 2) & 3]);
    }
}

static void song_jog(int r, int d)
{
    switch (r) {
    case S_SEC: U.sec = (U.sec + d + 4) & 3; return;
    case S_MODE: sl_song(d > 0); if (d > 0 && !sl_song_on()) notice("store sections first"); return;
    case S_LOOP: sl_arr_set_loop(d > 0); return;
    case S_LEN: sl_arr_set_n(sl_arr_n() + d); return;
    }
    if (r >= S_ENTRY) {
        int i = (r - S_ENTRY) / 2;
        if ((r - S_ENTRY) & 1) sl_arr_edit(i, sl_arr_scene(i), sl_arr_bars(i) + d);
        else sl_arr_edit(i, (sl_arr_scene(i) + d + 4) & 3, sl_arr_bars(i));
    }
}

static void song_action(int r)
{
    static const char SEC[] = "ABCD";
    switch (r) {
    case S_LOAD:
        if (sl_playing()) { notice("stop first"); return; }
        notice(sl_section_load(U.sec) ? "loaded %c" : "%c is empty", SEC[U.sec & 3]);
        return;
    case S_STORE:
        if (sl_section_ok(U.sec) && !ui_confirm("Store", "Replace section", (const char[]){SEC[U.sec & 3], 0})) return;
        sl_section_store(U.sec);
        notice("stored into %c", SEC[U.sec & 3]);
        return;
    case S_CLEAR:
        if (!sl_section_ok(U.sec) || !ui_confirm("Clear", "Section", (const char[]){SEC[U.sec & 3], 0})) return;
        sl_section_clear(U.sec);
        notice("cleared %c", SEC[U.sec & 3]);
        return;
    case S_SAVE: proj_save_menu(); return;
    case S_OPEN: proj_load_menu(); return;
    case S_NEW:
        if (!ui_confirm("New project", "Loop cleared,", "sections kept")) return;
        sl_new_project();
        notice("new project");
        return;
    }
}

/* ---------------------------------------------------------------- drawing */
static void title(void)
{
    static uint32_t seen, when;
    static const char *const TRK[4] = {"T1", "T2", "T3", "DR"};
    char b[TEXT_COLS + 1], snd[12];
    unsigned l = (unsigned)((ld_max + 5u) / 10u);   /* the worst block of the last 200 ms, % */
    uint32_t bad = audio_overloads + audio_underruns;
    int t = sl_sel(), k;
    if (bad != seen) { seen = bad; when = uptime_ms(); }
    if (t == SL_DRUM) snprintf(snd, sizeof snd, "%s", sl_kit_name(sl_get(t, P(E0))));
    else if ((k = sl_sound_pos(t)) >= 0) snprintf(snd, sizeof snd, "%s", sl_sound_name(k));
    else snprintf(snd, sizeof snd, "%s", sl_engine_name(t));
    snprintf(b, sizeof b, "%s %-6.6s %-7.7s%3u%c", TRK[t & 3], page()->name, snd, l > 999 ? 999 : l,
             when && uptime_ms() - when < 2000 ? '!' : '%');
    ui_title(b);
}

static void status_line(void)
{
    static const char *const RS[] = {"", "ARMED", "REC", "FREE TAKE", "COUNT"};
    char b[TEXT_COLS + 1];
    int r = sl_rec_state(), s = sl_live_section();
    snprintf(b, sizeof b, "%-4s %-9s %s%c %s", sl_playing() ? "PLAY" : "stop", RS[r],
             sl_song_on() ? "song " : "", s >= 0 ? "ABCD"[s] : ' ', U.rev_held ? "FX" : U.rep_held ? "ROLL" : U.undo_held ? "ERASE" : "");
    gfx_printf(0, 6, "%.21s", b);
}

static void softkeys(void)
{
    static const char *const N[4] = {"T1", "T2", "T3", "DRUM"};
    static const char *const S[4] = {"[T1]", "[T2]", "[T3]", "[DR]"};
    int t = sl_sel();
    gfx_softkeys(t == 0 ? S[0] : N[0], t == 1 ? S[1] : N[1], t == 2 ? S[2] : N[2], t == 3 ? S[3] : N[3]);
}

static void fx_bank_draw(void)
{
    int k;
    gfx_printf(0, 1, "PUNCH-IN FX  bank %d/4", U.fxbank + 1);
    for (k = 0; k < 8; k++) {
        int key = pad_key(k);
        const char *nm = key >= 0 ? sl_punch_name(key) : 0;
        gfx_printf((k & 1) * 11, 2 + k / 2, "%d %-8.8s", k + 1, nm ? nm : "-");
    }
}

static void list_draw(void)
{
    const page_t *p = page();
    int n = U.page == PG_SONG ? song_rows() : nrows(p), r, pre = npre(p);
    char b[TEXT_COLS + 2];
    if (U.row >= n) U.row = n - 1;
    if (U.row < 0) U.row = 0;
    if (U.row < U.top) U.top = U.row;
    if (U.row >= U.top + 5) U.top = U.row - 4;
    for (r = 0; r < 5 && U.top + r < n; r++) {
        int i = U.top + r;
        if (U.page == PG_SONG) song_text(i, b, sizeof b);
        else row_text(row_id(p, i), i >= pre ? i - pre + 1 : 0, b, sizeof b);
        gfx_printf(0, 1 + r, "%-21.21s", b);
        if (i == U.row) gfx_line_inv(1 + r);
    }
}

/* (k2.1, OPTIMIZATIONS.md §0) what the screen shows that moves with no key: the loop draws again only when this
 * changed (it redrew every 500 ms with nothing changed).  The load as the title shows it, the drop-out mark (2 s),
 * the transport; keys, knobs and notices set U.dirty. */
#define SIG(v) (h = (h ^ (uint32_t)(v)) * 0x01000193u)
static uint32_t live_sig(void)
{
    static uint32_t seen, when;
    uint32_t h = 0x811c9dc5u, bad = audio_overloads + audio_underruns, l = (ld_max + 5u) / 10u;
    if (bad != seen) { seen = bad; when = uptime_ms(); }
    SIG(l > 999 ? 999 : l); SIG(when && uptime_ms() - when < 2000);
    SIG(sl_playing()); SIG(sl_rec_state()); SIG(sl_song_on()); SIG(sl_live_section()); SIG(sl_sel());
    return h;
}
#undef SIG

static void redraw(void)
{
    gfx_clear();
    title();
    if (U.rev_held) fx_bank_draw();
    else if (page_blocked()) gfx_printf(0, 2, " (not on the drums)");
    else if (U.page == PG_STEPS) { if (drums()) steps_draw_drums(); else steps_draw_synth(); }
    else list_draw();
    if (!(U.page == PG_STEPS && drums() && !U.rev_held)) {
        if (U.note[0]) { gfx_fill(0, 48, LCD_W, 8, 0); gfx_printf(0, 6, "%.21s", U.note); gfx_line_inv(6); }
        else status_line();
    }
    softkeys();
    lcd_flush();
}

/* ---------------------------------------------------------------- editing */
static void show(int id)
{
    char l[12], v[12];
    if (id == R_NONE) return;
    label_of(id, l, sizeof l);
    value_of(id, v, sizeof v);
    notice("%-10.10s %s", l, v);
}

static void row_jog(int id, int d)
{
    int t = sl_sel();
    sl_pinfo_t pi;
    switch (id) {
    case R_SOUND: {
        int n = sl_sound_n(), k = sl_sound_pos(t);
        k = k < 0 ? (d > 0 ? 0 : n - 1) : ((k + d) % n + n) % n;
        sl_sound_load(t, k);
        notice("%s %s", sl_sound_kind(k), sl_sound_name(k));
        return;
    }
    case R_ENGINE: sl_engine_step(t, d); notice("engine %s", sl_engine_name(t)); return;
    case R_OCT: sl_octave(d > 0 ? 1 : -1); return;
    case R_KIT: {
        int n = sl_kit_n(), k = ((sl_get(t, P(E0)) + d) % n + n) % n;
        sl_set(t, P(E0), k);
        notice("kit %s", sl_kit_name(k));
        return;
    }
    case R_BANK: U.dbank ^= 1; return;
    }
    if (!sl_pinfo(t, id, &pi)) return;
    {
        int range = pi.max - pi.min, step = d;
        if (!pi.list && range > 200) step *= (d > 1 || d < -1) ? 4 : 1;
        sl_set(t, id, sl_get(t, id) + step);
    }
    show(id);
}

static void page_event(const struct panel_event *e)
{
    const page_t *p = page();
    int n = U.page == PG_SONG ? song_rows() : nrows(p);
    if (U.page == PG_STEPS) { steps_event(e); return; }
    if (e->type == EV_JOG && e->value) {
        if (U.page == PG_SONG) song_jog(U.row, e->value);
        else if (!page_blocked()) row_jog(row_id(p, U.row), e->value);
        return;
    }
    if (ui_pressed_rep(e, K_REW)) U.row = U.row > 0 ? U.row - 1 : 0;
    else if (ui_pressed_rep(e, K_FFWD)) U.row = U.row < n - 1 ? U.row + 1 : n - 1;
}

static void open_group(int g)
{
    int i;
    if (U.group == g) {                  /* again: the next page of the group */
        for (i = 0; i < GROUP[g].n && GROUP[g].pg[i] != U.page; i++) ;
        U.page = GROUP[g].pg[(i + 1) % GROUP[g].n];
    } else U.page = GROUP[g].pg[0];
    U.group = g;
    U.row = 0;
    U.top = 0;
    U.entry_on = 0;
    if (U.page == PG_SOUND || U.page == PG_SONG) U.row = 0;
    else U.row = npre(page());
}

/* ---------------------------------------------------------------- controls */
static void controls_poll(void)
{
    uint32_t m = ctl_poll(&ctl);
    int i, t = sl_sel();
    if (!m) return;
    for (i = 0; i < CTL_N; i++) {
        int id = R_NONE, v;
        if (!(m & (1u << i))) continue;
        v = ctl_value(i);
        if (i == CTL_MASTER) {
            U.master = (uint8_t)v;
            sl_master(v);
            notice("master %d", v);
            continue;
        }
        if (i < 4) {                                   /* faders 1-4: the track levels */
            char b[12];
            cpulog_ctl(i, v, -1);
            if (i == SL_DRUM) { sl_set127(0, G(DRLVL), v); sl_fmt(0, G(DRLVL), b, sizeof b); notice("drums level %s", b); }
            else { sl_set127(i, P(LEVEL), v); sl_fmt(i, P(LEVEL), b, sizeof b); notice("T%d level %s", i + 1, b); }
            continue;
        } else if (i < 8) {                            /* faders 5-8: the selected track's ADSR */
            static const int16_t ADSR[4] = {P(ATK), P(DEC), P(SUS), P(REL)};
            if (drums()) continue;
            id = ADSR[i - 4];
        } else if (i < 16) {                           /* PAN: the rows of the page (never the sound rows) */
            if (page_blocked() || U.rev_held || U.page == PG_SONG) continue;
            id = page()->knob[i - 8];
            if (id != R_NONE) U.row = npre(page()) + (i - 8);
        } else id = rev_id(i - 16);                    /* REV */
        if (id == R_NONE) continue;
        cpulog_ctl(i, v, id);
        sl_set127(t, id, v);
        show(id);
    }
}

static void leds(void)
{
    static uint32_t last;
    int i;
    if (uptime_ms() - last < 30) return;
    last = uptime_ms();
    for (i = 0; i < 8; i++) {
        int mode = LED_OFF;
        if (U.rev_held) mode = (U.pads >> i & 1) ? LED_ON : LED_BLINK;
        else if (U.asg_held) mode = i < 4 ? (sl_muted(i) ? LED_BLINK : LED_ON) : LED_OFF;
        else if (U.page == PG_STEPS && drums()) mode = (sl_dstep(U.cursor) >> (U.dbank * 8 + i) & 1u) ? LED_ON : LED_OFF;
        else mode = (U.pads >> i & 1) ? LED_ON : LED_OFF;
        led_set(LED_REC1 + i, mode);
    }
    {
        int r = sl_rec_state();
        led_set(LED_RECKEY, r == 2 ? LED_ON : r == 1 ? LED_BLINK : r >= 3 ? LED_FAST : LED_OFF);
    }
    led_set(LED_ASSIGN, U.asg_held ? LED_ON : LED_OFF);
    led_set(LED_UNREDO, U.undo_held ? LED_ON : LED_OFF);
}

/* ---------------------------------------------------------------- keys */
static int held_key(const struct panel_event *e)
{
    if (e->type == EV_JOG) return 0;
    switch (e->code) {
    case K_REVERB:
        if (e->type == EV_PRESS) { U.rev_held = 1; U.rev_used = 0; pads_up(); sl_layer(SL_L_FX, 1); }
        else if (e->type == EV_RELEASE) {
            U.rev_held = 0;
            pads_up();
            sl_layer(SL_L_FX, 0);
            if (!U.rev_used) {           /* tapped: the MIX page */
                int g;
                for (g = 0; g < NGROUP; g++) if (GROUP[g].key == K_EQ) break;
                if (U.group != g) open_group(g);
            }
        }
        return 1;
    case K_REPEAT:
        if (U.page == PG_STEPS) {        /* STEPS: a rest at the cursor, the next step */
            if (e->type == EV_PRESS && !drums()) {
                sl_step_clear(sl_sel(), U.cursor);
                U.cursor = (U.cursor + 1) % steps_len();
            }
            return 1;
        }
        if (e->type == EV_PRESS) { U.rep_held = 1; sl_layer(SL_L_ROLL, 1); }
        else if (e->type == EV_RELEASE) { U.rep_held = 0; sl_layer(SL_L_ROLL, 0); }
        return 1;
    case K_UNREDO:
        if (e->type == EV_PRESS) { U.undo_held = 1; U.undo_used = 0; U.undo_t = uptime_ms(); pads_up(); sl_layer(SL_L_ERASE, 1); }
        else if (e->type == EV_RELEASE) {
            U.undo_held = 0;
            pads_up();
            sl_layer(SL_L_ERASE, 0);
            if (!U.undo_used && uptime_ms() - U.undo_t < 800) notice(sl_undo() ? "undo / redo" : "nothing to undo");
        }
        return 1;
    case K_ASSIGN:
        if (e->type == EV_PRESS) U.asg_held = 1;
        else if (e->type == EV_RELEASE) U.asg_held = 0;
        return 1;
    case K_REC:
        if (U.page == PG_SONG) {         /* SONG: REC runs the row's action */
            if (e->type == EV_PRESS) song_action(U.row);
            return 1;
        }
        if (e->type == EV_PRESS) {
            sl_layer(SL_L_REC, 1);
            U.rec_held = 1;
            U.rec_t = uptime_ms();
            sl_rec();
        } else if (e->type == EV_RELEASE) {
            sl_layer(SL_L_REC, 0);
            U.rec_held = 0;
        }
        return 1;
    case K_PLAY:
        if (e->type == EV_PRESS) { sl_layer(SL_L_PLAY, 1); sl_play(); }
        else if (e->type == EV_RELEASE) sl_layer(SL_L_PLAY, 0);
        return 1;
    }
    return 0;
}

static int common_event(const struct panel_event *e)
{
    int g;
    if (e->type != EV_JOG && e->code >= K_REC1 && e->code <= K_REC8) { pad_event(e); return 1; }
    if (held_key(e)) return 1;
    if (U.rev_held && e->type != EV_JOG && (e->code == K_REW || e->code == K_FFWD)) {
        if (e->type == EV_PRESS) {
            U.fxbank = (uint8_t)((U.fxbank + (e->code == K_FFWD ? 1 : 3)) & 3);
            U.rev_used = 1;
        }
        return 1;
    }
    if (U.page == PG_SOUND && e->type != EV_JOG && (e->code == K_REW || e->code == K_FFWD) && U.row < npre(page())) {
        /* HOME, on the sound rows: <<| |>> = octave (drums: the pad bank) */
        if (e->type == EV_PRESS) {
            if (drums()) { U.dbank ^= 1; notice("pads: sounds %s", U.dbank ? "9-16" : "1-8"); }
            else { sl_octave(e->code == K_FFWD ? 1 : -1); notice("octave %+d", sl_octave_get()); }
        }
        return 1;
    }
    if (e->type != EV_PRESS) return 0;
    switch (e->code) {
    case K_F1: case K_F2: case K_F3: case K_F4:
        pads_up();
        sl_select(e->code - K_F1);
        U.entry_on = 0;
        if (U.page == PG_SOUND) U.row = 0;
        return 1;
    case K_STOP:
        sl_stop();
        return 1;
    case K_MENU:
        pads_up();
        sess_write(F_SESSION);
        cpulog_flush();
        sys_menu();
        return 1;
    }
    for (g = 0; g < NGROUP; g++)
        if (GROUP[g].key == e->code) { open_group(g); return 1; }
    return 0;
}

static void holds_poll(void)
{
    if (U.rec_held && uptime_ms() - U.rec_t > 1500) {   /* REC held: the track's pattern cleared */
        U.rec_held = 0;
        sl_rec();                                      /* (the press is undone) */
        sl_clear(sl_sel());
        notice("track %d cleared (UN/REDO)", sl_sel() + 1);
    }
}

static void msgs_poll(void)
{
    uint32_t m = sl_msg();
    if (m & SL_M_REC) notice("recording");
    if (m & SL_M_TAKE) {
        int b = sl_take_bars();
        if (b == 0xFF) notice("take dropped");
        else if (b) notice("loop: %d bars", b);
    }
    if (m & SL_M_RELOAD) U.dirty = 1;
}

/* ---------------------------------------------------------------- system */
static void storage_back(void)
{
    audio_start(SL_FS, render_cb, 0);
    if (!sys_storage_ok()) return;
    if (!U.smp_ok) samples_load();
    sess_write(F_SESSION);
}

static void power_off(void) { sess_write(F_SESSION); cpulog_flush(); }

static void voices_label(char *b, int n) { snprintf(b, (size_t)n, "Samples: %s", U.smp_ok ? "loaded" : "missing"); }
static void voices_pick(void)
{
    if (!U.smp_ok) { samples_load(); U.dirty = 1; }
}

void app_main(void)
{
    struct panel_event e;
    uint32_t last = 0;
    memset(U.pad_key, 0xFF, sizeof U.pad_key);
    U.group = 0;
    U.page = PG_SOUND;
    sl_init();
    sess_len = sess_size();
    sess_buf = pool_alloc(sess_len + 16u);
    samples_load();
    if (sess_read(F_SESSION)) notice("SLOOP " SL_VERSION);
    fx_mod = dspfx_add(efx_sloopfx, efx_sloopfx_end);
    ctl_sync(&ctl);
    sl_master(ctl_value(CTL_MASTER));
    audio_post(post_cb, 0);
    cpulog_init();
    audio_start(SL_FS, render_cb, 0);
    sys_set_pad_handler(pad_event);
    sys_set_shutdown_hook(power_off);
    sys_add_app_item(voices_label, voices_pick);
    U.storage_gen = sys_storage_gen();
    U.hash = sl_hash();
    U.dirty = 1;
    for (;;) {
        if (sys_storage_gen() != U.storage_gen) {    /* USB mode came and went */
            U.storage_gen = sys_storage_gen();
            storage_back();
            U.dirty = 1;
        }
        if (uptime_ms() - last >= DRAW_MS) {   /* (k2.1) only what changed: a key, or live_sig() at most every LIVE_MS */
            uint32_t g = live_sig();
            if (U.dirty || (g != U.sig && uptime_ms() - last >= LIVE_MS)) {
                uint32_t t0 = cpu_us();
                redraw();
                cpulog_ui(cpu_us() - t0);
                U.sig = g;
                U.dirty = 0;
                last = uptime_ms();
            }
        }
        controls_poll();
        sl_poll();                                   /* FM6: PTCH turned, or a sound changed under a note -> its patch */
        leds();
        fx_poll();
        cpu_guard();
        holds_poll();
        msgs_poll();
        steps_poll();
        autosave();
        cpulog_guard(guard_worst / 10u, guard_cap);
        guard_worst = 0;
        cpulog_poll(app_us, page()->name);
        if (U.note[0] && uptime_ms() - U.note_t > 1500) { U.note[0] = 0; U.dirty = 1; }
        if (!sys_get_event(&e, U.dirty ? 5 : 20)) continue;
        /* a pad plays a note: the screen changes only on the STEPS page or with a notice (notice sets dirty); the
         * rest of the time a pad does not cost a redraw (~5 ms of the UI each, the CPU log) */
        if (e.type == EV_JOG || e.code < K_REC1 || e.code > K_REC8 || U.page == PG_STEPS)
            U.dirty = 1;
        if (common_event(&e)) continue;
        page_event(&e);
    }
}
