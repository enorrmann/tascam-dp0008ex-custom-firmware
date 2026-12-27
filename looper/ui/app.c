/* SPDX-License-Identifier: MIT
 * LOOPER on the DP-008EX: the device application (screens, panel, songs).  The engine is core/, the card ui/disk.c,
 * the send effects the kernel's DSP modules.
 *
 * Panel (MANUAL.md):
 *   faders 1-8  level     PAN 1-8  pan (HOME) / the page's rows     REVERB 1-8  send to the DSP     MASTER
 *   REC         record enable, for one take: the selected track armed, or the next empty one; again: off; recording:
 *               ends the take.  Foot switch: the same, but armed and stopped it starts
 *   REC 1-8     selects.  Empty: with REC on it is the one to record (while one records: the next one); with it off,
 *               nothing records.  With a loop: mute.  The one recording: ends it on its bar
 *   REC + REC n that track, over its loop if it has one (it sounds until bar 1)
 *   ASSIGN +    UN/REDO: clear the track; <<| |>>: tempo by 0.1
 *   PLAY  STOP (while recording: ends the take on its bar; again: and stops there)
 *   UN/REDO     the selected track's take before, and back; while recording: the take dropped
 *   HOME        jog = bars to record, <<| |>> = tempo       F1 TAP   F2 CLICK   F3 BARS   F4 SONG
 *   TRACK EDIT  the SAMPLE page: the selected track's loop made from a WAV (F1) or its take: length, tempo, pitch, range,
 *               reversed (F3), gain; F4 makes it, in the background (ui/import.c).  Again: the kernel's sample editor (seditui.h)
 *               on it: the outline, the loop's start, end, bars, tempo, volume and seam, heard; AUTO finds them
 *   EQ          the INSERT page: the selected track's own effect (core/insfx.c), its values; F1 on / off, F4 FREEZE: the
 *               loop made with the effect in it, in the background, and the effect's CPU free
 *   TUNER  the VOICE TUNE page: the input's note, and the input put on the notes of a scale (core/tune.c)
 *   METRO, INPUT  their pages (jog = value, <<| |>> = row; INPUT again: the monitor's)   REVERB  the effect
 *   MENU        the system's
 * Files: /LOOPER/LOOPER.BIN (settings), /LOOPER/SONGnn (song.h). */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "audio.h"
#include "dspfx.h"
#include "fxui.h"
#include "kfile.h"
#include "ctl.h"
#include "mempool.h"
#include "lp.h"
#include "lpsec.h"
#include "song.h"
#include "disk.h"
#include "sample.h"
#include "tune.h"
#include "import.h"
#include "seditui.h"
#include "mfx.h"
#include "cpulog.h"
#include "app.h"

const char app_name[] = "LOOPER 1.0";

#define E       (&lp_e)
#define DIR     "/LOOPER"
#define F_SET   DIR "/LOOPER.BIN"
#define SAVE_MS 1500                      /* a change is saved when the hands rest */
#define DRAW_MS 20

/* ---------------------------------------------------------------- state */
#define SET_MAGIC 0x4C505231u             /* "LPR1" */
static struct {
    uint32_t magic;
    uint8_t song, click, click_lvl, countin;
    uint8_t src[2], fmt, gain[2], mon, mon_lvl, mon_send;   /* gain: dB */
    uint8_t thr;                          /* a take starts over it: 0 off, 1 .. THR_N: -60 .. -6 dB */
    uint8_t tune, tkey, tscale, tspeed, tamt, tref;   /* tspeed: TSPEED[]; tref: 430 + Hz */
} S;

enum { SCR_HOME, PG_METRO, PG_INPUT, PG_MON, PG_SAMPLE, PG_TUNE, PG_INS, PG_WAVE, SCREENS };
enum { R_TEMPO, R_LOOPS, R_BEATS, R_CLICK, R_CLVL, R_COUNTIN, R_BARS, R_SRCA, R_SRCB, R_FMT, R_GAINA, R_GAINB, R_THR, R_MON, R_MLVL, R_MSEND, R_SFIT, R_SBARS, R_SA, R_SB, R_SPITCH, R_SGAIN, R_TUNE, R_TKEY, R_TSCALE, R_TSPEED, R_TAMT, R_TREF, R_INS, R_IP1, R_IP6 = R_IP1 + 5, R_FRZ };
#define TSPEEDS 8
static const uint16_t TSPEED[TSPEEDS] = { 0, 10, 20, 40, 80, 150, 250, 400 };   /* ms */
static const char NOTE[12][3] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const uint8_t ROW0[SCREENS] = { 0, R_TEMPO, R_SRCA, R_MON, R_SFIT, R_TUNE, R_INS, 0 }, ROWN[SCREENS] = { 0, 7, 6, 3, 6, 6, 8, 0 };

static struct {
    uint8_t screen, sel, shift;           /* shift: ASSIGN held */
    uint8_t dead;                         /* the input's codec, as last seen (audio.h) */
    uint32_t coll;                        /* its collapses (audio.h) */
#ifdef LP_CPULOG
    uint32_t probe;                       /* the codec probe's rows logged (audio.h audio_probe_n) */
#endif
    uint8_t edited;                       /* the SAMPLE page: not made yet */
    uint8_t hush;                         /* 1 + the track the editor's preview sounds in the place of */
    uint8_t then, wave;                   /* 1 + the track whose import the editor follows; it is in: open it */
    uint8_t dirty, set_dirty, song_dirty, fx_wait;
    uint32_t changed, note_t, sig, ld_show, ld_t, storage_gen, peak_t;
    char note[TEXT_COLS + 1];
    struct ui_list list[SCREENS];
    uint8_t cut;                          /* E->ins_cut, as last seen */
    int8_t rec_seen, rec_auto;            /* rec_auto: the track REC chose at its last press, -1 none */
    int32_t pk[2];                        /* the input's meter, falling */
    uint32_t tap_t, tap_n, tap_d[4];
} U;
static struct ctl_state ctls;

static void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void notice(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(U.note, sizeof U.note, fmt, ap);
    va_end(ap);
    U.note_t = uptime_ms();
    U.dirty = 1;
    cpulog_event("%s", U.note);
}
static void song_changed(void) { U.song_dirty = 1; U.changed = uptime_ms(); U.dirty = 1; }
static void set_changed(void)  { U.set_dirty = 1; U.changed = uptime_ms(); U.dirty = 1; }

/* ---------------------------------------------------------------- the audio callbacks (PADLOOP's: timed by TIMER0) */
static volatile uint32_t ld_t LP_FAST, ld_frames LP_FAST, ld_tmax LP_FAST, ld_pct LP_FAST, ld_max LP_FAST, app_us_tot LP_FAST;
static volatile uint16_t ld_blk_t LP_FAST;

static LP_HOT int render_cb(int32_t *lr, int32_t *send, uint32_t frames, void *ctx)
{
    uint16_t t0 = prof_t();
    int snd;
    (void)ctx;
    snd = lp_render(lr, send, frames);
    ld_blk_t = (uint16_t)(prof_t() - t0);
    return snd;
}

static LP_HOT int post_cb(int32_t *lr, uint32_t *out, uint32_t frames, int sound, void *ctx)
{
    uint16_t t0 = prof_t();
    uint32_t t;
    (void)ctx;
    sound = lp_post(lr, out, frames, sound);
    t = (uint32_t)ld_blk_t + (uint16_t)(prof_t() - t0);
    ld_t += t;
    lp_busy(t * 165u >> 16);              /* (8.75 a us: a block's 2902 us are 64) */
    if (t > ld_tmax) ld_tmax = t;         /* (every call the same AUDIO_CHUNK frames) */
    if ((ld_frames += frames) >= LP_SR / 5u) {
        uint32_t us = ld_t * 4u / 35u;
        app_us_tot += us;
        ld_pct = us * 100u / (ld_frames * 10000u / (LP_SR / 100u));
        ld_max = ld_tmax * 4u / 35u * (LP_SR / 100u) / (AUDIO_CHUNK * 100u);
        ld_t = ld_frames = ld_tmax = 0;
    }
    return sound;
}

static LP_HOT void input_cb(const int32_t *lr, uint32_t frames, void *ctx)
{
    (void)ctx;
    lp_input(lr, frames, audio_queued());
}

/* ---------------------------------------------------------------- the engine's values */
static int32_t lvl_q15(int v) { return (int32_t)((uint32_t)v * (uint32_t)v * 32767u / (127u * 127u)); }
/* 0..24 dB, Q27 (lp_eng_t.in_gain) */
static const int32_t DB_Q27[25] = {
    134217728, 150594768, 168970108, 189587580, 212720763, 238676622, 267799575, 300476065, 337139690, 378276954,
    424433723, 476222470, 534330399, 599528569, 672682118, 754761750, 846856612, 950188747, 1066129310, 1196216760,
    1342177280, 1505947677, 1689701085, 1895875800, 2127207634 };
/* the threshold's steps, 3 dB: 16-bit levels */
enum { THR_N = 19 };
static const int16_t THR16[THR_N + 1] = { 0, 33, 46, 65, 92, 130, 184, 260, 367, 519, 733, 1036, 1463, 2067, 2920, 4125, 5827, 8231, 11627, 16423 };
static int thr_db(void) { return S.thr * 3 - 63; }
enum { IN_MODE_N = 5 };
static const int8_t IN_MODE[IN_MODE_N] = { AUDIO_IN_LINE_LOW, AUDIO_IN_LINE_MID, AUDIO_IN_LINE_HIGH, AUDIO_IN_MIC_LOW, AUDIO_IN_MIC_HIGH };
static const char *const IN_NAME[IN_MODE_N] = { "jack low", "jack mid", "jack high", "mic low", "mic high" };
static const char *const FMT_NAME[4] = { "stereo A|B", "mono A", "mono B", "mono A+B" };
static const char *const CLICK_NAME[3] = { "off", "rec", "on" };
static const char *const MON_NAME[3] = { "off", "auto", "on" };

static void gains(int t)
{
    lp_t[t].mute = song.t[t].mute || U.hush == t + 1;
    lp_gains(t, ctl_value(CTL_FADER(t)), song.t[t].pan, ctl_value(CTL_REV(t)));
}
static void values(void)
{
    E->click = S.click;
    E->click_g = lvl_q15(S.click_lvl);
    E->countin = S.countin;
    E->fmt = S.fmt;
    E->in_gain[0] = DB_Q27[S.gain[0]];
    E->in_gain[1] = DB_Q27[S.gain[1]];
    E->monitor = S.mon;
    E->mon_g = lvl_q15(S.mon_lvl) << 16;
    E->mon_send = lvl_q15(S.mon_send) << 16;
    E->rec_bars = song.rec_bars;
    E->thr = THR16[S.thr];
    {
        tn_par_t p = { S.tkey, S.tscale, TSPEED[S.tspeed], S.tamt, (uint16_t)(4300 + 10 * S.tref) };
        tn_set(&p);
    }
}
static void source(void)
{
    if (audio_input_source(IN_MODE[S.src[0]], IN_MODE[S.src[1]])) notice("input: codec error");
}
#ifdef AUDIO_SPY
/* (log builds, 2026-12-25) the power-on's set-up of the input a part at a time, the input and its recorder running: 300 ms
 * as the stock left it, then the mic switches, 0x57, 0x5A, the gain of A, of B, 300 ms after each.  /SNDnn.WAV and the
 * log's times say after which of them the input went, if it does (1.8 s more of start) */
static void source_steps(void)
{
    static const uint8_t P[5] = { AUDIO_IN_SW, AUDIO_IN_57, AUDIO_IN_5A, AUDIO_IN_GA, AUDIO_IN_GB };
    int i, k;
    for (i = -1; i < 5; i++) {
        if (i >= 0 && audio_input_source_part(IN_MODE[S.src[0]], IN_MODE[S.src[1]], P[i])) notice("input: codec error");
        cpulog_event("input step %d at %u ms", i + 1, (unsigned)uptime_ms());
        for (k = 0; k < 15; k++) {
            spy_poll();
            delay_ms(20);
        }
    }
}
#endif

/* ---------------------------------------------------------------- the loops' other versions */
/* What each loop should be playing: its take, or the take made for this tempo (its fit) and / or with its insert in it
 * (FREEZE).  When something of that changes the loops go on with what they have (another tempo: as a tape; not frozen: the
 * insert runs); once it has been still for a while, what is missing is made in the background (ui/import.c), the loops that
 * sound first, and they take their places when all of those are there: one alone at its own pitch would be out of tune with
 * the others. */
static struct { uint8_t on, fail; uint32_t t; uint16_t old[LP_TR]; } V;   /* fail: a bit a track; old: a file to be removed when nobody plays it */
#define VER_MS 300
static void ver_kick(void) { V.on = 1; V.fail = 0; V.t = uptime_ms(); }
/* the file track t should play (its id for the engine), 0: it has to be made: len, sfx */
static uint32_t want(int t, uint32_t *len, uint16_t *sfx)
{
    const take_t *k = &song.t[t].cur;
    *sfx = song.t[t].ins.frz ? ins_key(&song.t[t].ins) : 0;
    *len = k->fit != FIT_REPITCH || *sfx ? k->bars * lp_bar_frames(song.bpm10, song.beats) : k->len;   /* (an insert: over what is heard) */
    if (!*sfx && *len == k->len && (k->fit == FIT_REPITCH || k->rate == LP_SR)) return k->id;
    return k->sid && k->slen == *len && k->sfx == *sfx ? k->sid | (*sfx ? LP_WET : 0) : 0;
}
static void load(int t)                   /* what there is of it, now */
{
    const take_t *k = &song.t[t].cur;
    uint32_t len, id;
    uint16_t fx;
    if (!k->id) { lp_cmd(OP_CLEAR, t); return; }
    id = want(t, &len, &fx);
    lp_load(t, id ? id : k->id, id ? len : k->len, k->bars);
    ver_kick();
}
static void versions(void)
{
    int i, m, pass, now, waits = 0, mk = -1, sw = -1, wt;
    uint32_t len, l2, id;
    uint16_t fx, f2;
    for (i = 0; i < LP_TR; i++) {         /* (the one it replaced) */
        if (!V.old[i] || lp_swapping() || (lp_t[i].p->id & 0xffffu) == V.old[i]) continue;
        disk_trash(i, V.old[i]);
        V.old[i] = 0;
    }
    if (!V.on) return;
    if ((now = imp_ver_at(&l2, &f2, 0))) {   /* what it is making: still wanted? */
        if (!song.t[now - 1].cur.id || want(now - 1, &len, &fx) || len != l2 || fx != f2) imp_ver_stop();
    }
    if (uptime_ms() - V.t < VER_MS || lp_swapping()) return;
    for (pass = 0; pass < 2; pass++) {    /* the ones that sound; the muted ones */
        for (i = 0; i < LP_TR; i++) {
            m = song.t[i].mute;
            if (m != pass || !song.t[i].cur.id) continue;
            if (lp_t[i].tk != TK_NONE || lp_t[i].st != LP_LOOP || E->rec == i) { waits |= lp_t[i].st != LP_EMPTY; continue; }
            id = want(i, &len, &fx);
            if (!id) { if (!(V.fail >> i & 1u) && mk < 0) mk = i; }
            else if (lp_t[i].p->id != id && sw < 0) sw = i;
        }
        if (mk >= 0 || sw >= 0) break;
    }
    if (mk >= 0) {
        ins_t n = song.t[mk].ins;
        wt = imp_busy(0, 0) || now;
        want(mk, &len, &fx);
        if (!wt && song.t[mk].cur.sid && V.old[mk]) return;   /* (two of its files on their way out: one at a time) */
        if (!wt) imp_ver(mk, &song.t[mk].cur, len, fx ? &n : 0);
    } else if (sw >= 0) {
        const take_t *k = &song.t[sw].cur;
        id = want(sw, &len, &fx);
        lp_swap(sw, id, len, k->bars);
    } else if (!waits) V.on = 0;
}
static void ins_apply(int t) { const ins_t *n = &song.t[t].ins; lp_insert(t, n->type, n->on, n->v); }
static void ins_changed(int t)
{
    ins_apply(t);
    ver_kick();
    song_changed();
}
/* The inserts' memory (delay lines, reverbs): asked for by the engine, given here from the pool, INS_MEM in all, and taken back
 * a while after nobody needs it; with none left the insert plays dry */
#define INS_MEM (1024u * 1024u)
static void ins_mem(void)
{
    static void *mem[LP_TR];
    static uint32_t idle_t[LP_TR], told[LP_TR];
    uint32_t now = uptime_ms(), all = 0, b;
    int t;
    for (t = 0; t < LP_TR; t++) all += lp_ins_have(t);
    for (t = 0; t < LP_TR; t++) {
        uint32_t need = lp_ins_need(t), have = lp_ins_have(t);
        if (need) idle_t[t] = now;
        if (need <= have && (need || !have || now - idle_t[t] < 3000u)) { told[t] = 0; continue; }
        if (need > have && all - have + need > INS_MEM) {
            if (told[t] != need) notice("T%d insert: no memory", t + 1);
            told[t] = need;
            continue;
        }
        if (have) {
            lp_ins_mem(t, 0, 0);
            for (b = E->blocks; E->blocks - b < 2u && uptime_ms() - now < 50u;) delay_ms(3);   /* (the render out of it) */
            pool_free(mem[t]);
            mem[t] = 0;
            all -= have;
        }
        if (!need) continue;
        if ((mem[t] = pool_alloc(need))) { lp_ins_mem(t, mem[t], need); all += need; told[t] = 0; }
        else {
            if (told[t] != need) notice("T%d insert: no memory", t + 1);
            told[t] = need;
        }
    }
}

static int tempo(int bpm10, int beats)
{
    bpm10 = bpm10 < LP_BPM_MIN ? LP_BPM_MIN : bpm10 > LP_BPM_MAX ? LP_BPM_MAX : bpm10;
    beats = beats < 1 ? 1 : beats > LP_MAXBEATS ? LP_MAXBEATS : beats;
    if (bpm10 == song.bpm10 && beats == song.beats) return 0;
    if (lp_tempo((uint32_t)bpm10, (uint32_t)beats)) { notice(beats != song.beats ? "the loops hold beats" : "loops too long"); return -1; }
    song.bpm10 = (uint16_t)bpm10;
    song.beats = (uint8_t)beats;
    dspfx_set_bpm(bpm10 / 10);
    disk_kick();
    ver_kick();
    song_changed();
    return 0;
}

/* ---------------------------------------------------------------- the pages' rows */
#define ED (&edits[U.sel])
static uint32_t ed_rate(void) { return ED->rate ? ED->rate : LP_SR; }
static int32_t to_ms(int32_t f)
{
    uint32_t r = ed_rate(), fr = (uint32_t)(f < 0 ? -f : f), m = fr / r * 1000u + fr % r * 1000u / r;
    return f < 0 ? -(int32_t)m : (int32_t)m;
}
static uint32_t to_fr(uint32_t ms) { uint32_t r = ed_rate(); return ms / 1000u * r + ms % 1000u * r / 1000u; }
static int recording(void);
static int fits_all(void)                 /* how the loops follow the tempo: 0 repitch, 1 stretch, 2 not all the same */
{
    int i, r = -1, f;
    for (i = 0; i < LP_TR; i++) {
        if (!song.t[i].cur.id) continue;
        f = song.t[i].cur.fit;
        if (r >= 0 && r != f) return 2;
        r = f;
    }
    return r < 0 ? 0 : r > 1 ? 2 : r;
}
#define INS (&song.t[U.sel].ins)
static int row_get(int id)
{
    if (id >= R_IP1 && id <= R_IP6) return INS->v[id - R_IP1];
    switch (id) {
    case R_LOOPS:   return fits_all();
    case R_INS:     return INS->type;
    case R_FRZ:     return INS->frz;
    case R_TEMPO:   return song.bpm10;
    case R_BEATS:   return song.beats;
    case R_CLICK:   return S.click;
    case R_CLVL:    return S.click_lvl;
    case R_COUNTIN: return S.countin;
    case R_BARS:    return bars_step(song.rec_bars);
    case R_SRCA: case R_SRCB: return S.src[id - R_SRCA];
    case R_FMT:     return S.fmt;
    case R_GAINA: case R_GAINB: return S.gain[id - R_GAINA];
    case R_THR:     return S.thr;
    case R_MON:     return S.mon;
    case R_MLVL:    return S.mon_lvl;
    case R_MSEND:   return S.mon_send;
    case R_SFIT:    return ED->fit;
    case R_SBARS:   return bars_step(ED->bars) - 1;
    case R_SA:      return to_ms(ED->a);
    case R_SB:      return to_ms(ED->b);
    case R_SPITCH:  return ED->pitch;
    case R_SGAIN:   return ED->gain == SM_AUTO ? 25 : ED->gain;
    case R_TUNE:    return S.tune;
    case R_TKEY:    return S.tkey;
    case R_TSCALE:  return S.tscale;
    case R_TSPEED:  return S.tspeed;
    case R_TAMT:    return S.tamt;
    default:        return S.tref;
    }
}
static int ins_end(int id, int top)
{
    int a, b;
    mfx_range(INS->type, id - R_IP1, INS->v, &a, &b);
    return top ? b : a;
}
static int row_min(int id)
{
    if (id >= R_IP1 && id <= R_IP6) return ins_end(id, 0);
    switch (id) {
    case R_TEMPO:   return LP_BPM_MIN;
    case R_BEATS:   return 1;
    case R_SB:      return row_get(R_SA) + 2;
    case R_SPITCH: case R_SGAIN: return -12;
    default:        return 0;
    }
}
static const int16_t ROW_MAX_[] = { LP_BPM_MAX, 1, LP_MAXBEATS, 2, 127, 2, LP_RECSTEPS, IN_MODE_N - 1, IN_MODE_N - 1, 3, 24, 24, THR_N, 2, 127, 127, FIT_SONG, LP_RECSTEPS - 1, 0, 0, 12, 25, 1, 11, TN_SCALES - 1, TSPEEDS - 1, 100, 20, MFX_N - 1, 0, 0, 0, 0, 0, 0, 1 };
static int row_max(int id) { return id >= R_IP1 && id <= R_IP6 ? ins_end(id, 1) : id == R_SA ? row_get(R_SB) - 2 : id == R_SB ? to_ms((int32_t)ED->frames) : ROW_MAX_[id]; }

static void row_text(int id, char *b, int n)
{
    static const char *const NAME[] = { "tempo", "loops", "beats", "click", "level", "count-in", "rec bars", "input A", "input B",
                                        "record", "gain A", "gain B", "rec above", "monitor", "level", "to effect", "fit", "bars", "start", "end", "pitch", "gain", "correct", "key", "scale", "speed", "amount", "A is", "effect", "", "", "", "", "", "", "freeze" };
    static const char *const SCALES[TN_SCALES] = { "chromatic", "major", "minor", "harm. minor", "pentatonic", "minor penta", "blues" };
    static const char *const FIT[] = { "repitch", "stretch", "cut", "song tempo" };
    char v[14];
    int x = row_get(id);
    if (id >= R_IP1 && id <= R_IP6) {
        if (id - R_IP1 >= mfx_np(INS->type)) { *b = 0; return; }
        mfx_pval(INS->type, id - R_IP1, INS->v, v, sizeof v);
        snprintf(b, (size_t)n, "%-10.10s%11.11s", mfx_pname(INS->type, id - R_IP1), v);
        return;
    }
    switch (id) {
    case R_LOOPS:   snprintf(v, sizeof v, "%s", x > 1 ? "mixed" : FIT[x]); break;
    case R_INS:     snprintf(v, sizeof v, "%s", x ? mfx_name(x) : "none"); break;
    case R_FRZ:     snprintf(v, sizeof v, "%s", x ? "ON" : "off"); break;
    case R_TEMPO:   snprintf(v, sizeof v, "%d.%d", x / 10, x % 10); break;
    case R_CLICK:   snprintf(v, sizeof v, "%s", CLICK_NAME[x]); break;
    case R_BARS:    if (x) snprintf(v, sizeof v, "%d", 1 << (x - 1)); else snprintf(v, sizeof v, "free"); break;
    case R_SRCA: case R_SRCB: snprintf(v, sizeof v, "%s", IN_NAME[x]); break;
    case R_FMT:     snprintf(v, sizeof v, "%s", FMT_NAME[x]); break;
    case R_GAINA: case R_GAINB: snprintf(v, sizeof v, "+%d dB", x); break;
    case R_THR:     if (x) snprintf(v, sizeof v, "%d dB", thr_db()); else snprintf(v, sizeof v, "off"); break;
    case R_MON:     snprintf(v, sizeof v, "%s", MON_NAME[x]); break;
    case R_SFIT:    snprintf(v, sizeof v, "%s", FIT[x]); break;
    case R_SBARS:   snprintf(v, sizeof v, "%d", 1 << x); break;
    case R_SA: case R_SB: snprintf(v, sizeof v, "%s%d.%03d s", x < 0 ? "-" : "", (x < 0 ? -x : x) / 1000, (x < 0 ? -x : x) % 1000); break;
    case R_SPITCH:  snprintf(v, sizeof v, "%+d", x); break;
    case R_SGAIN:   if (x == 25) snprintf(v, sizeof v, "auto"); else snprintf(v, sizeof v, "%+d dB", x); break;
    case R_TUNE:    snprintf(v, sizeof v, "%s", x ? "ON" : "off"); break;
    case R_TKEY:    snprintf(v, sizeof v, "%s", NOTE[x]); break;
    case R_TSCALE:  snprintf(v, sizeof v, "%s", SCALES[x]); break;
    case R_TSPEED:  if (x) snprintf(v, sizeof v, "%u ms", TSPEED[x]); else snprintf(v, sizeof v, "at once"); break;
    case R_TAMT:    snprintf(v, sizeof v, "%d%%", x); break;
    case R_TREF:    snprintf(v, sizeof v, "%d Hz", 430 + x); break;
    default:        snprintf(v, sizeof v, "%d", x); break;
    }
    if (id == R_INS) snprintf(b, (size_t)n, "%-8s%13s", NAME[id], v);
    else snprintf(b, (size_t)n, "%-10s%11s", NAME[id], v);
}

static void row_set(int id, int x)
{
    if (x > row_max(id)) x = row_max(id);
    if (x < row_min(id)) x = row_min(id);
    if (x == row_get(id)) return;
    if (id >= R_INS) {
        ins_t *n = INS;
        int i;
        if (id == R_INS) {
            n->type = (uint8_t)x;
            for (i = 0; i < MFX_NPAR; i++) n->v[i] = (int16_t)mfx_def(x, i);
            mfx_check(x, n->v);
            n->on = x != 0;
        } else if (id == R_FRZ) n->frz = (uint8_t)x;
        else if (id - R_IP1 >= mfx_np(n->type)) return;
        else mfx_pset(n->type, id - R_IP1, n->v, x);
        ins_changed(U.sel);
        return;
    }
    if (id == R_LOOPS) {
        int i;
        for (i = 0; i < LP_TR; i++) {
            song.t[i].cur.fit = (uint8_t)x;
            if (edits[i].from == FROM_TAKE) edits[i].fit = (uint8_t)x;
        }
        ver_kick();
        song_changed();
        return;
    }
    if (id == R_SFIT && x != FIT_SONG && song.t[U.sel].cur.id && !imp_busy(0, 0)) {   /* the loop there is: it follows the tempo so from now on */
        song.t[U.sel].cur.fit = (uint8_t)x;
        ver_kick();
        song_changed();
        if (ED->from == FROM_TAKE) { ED->fit = (uint8_t)x; return; }
    }
    if (id >= R_SFIT && id <= R_SGAIN) {
        if (!ED->from || imp_busy(0, 0)) return;
        U.edited = 1;
        U.dirty = 1;
    }
    switch (id) {
    case R_SFIT:    ED->fit = (uint8_t)x; return;
    case R_SBARS:   ED->bars = (uint16_t)(1u << x); return;
    case R_SA:      ED->a = (int32_t)to_fr((uint32_t)x); ED->exact = 0; return;
    case R_SB:      ED->b = (int32_t)(x >= row_max(id) ? ED->frames : to_fr((uint32_t)x)); return;
    case R_SPITCH:  ED->pitch = (int8_t)x; return;
    case R_SGAIN:   ED->gain = (int8_t)(x == 25 ? SM_AUTO : x); return;
    case R_TEMPO:   tempo(x, song.beats); return;
    case R_BEATS:   tempo(song.bpm10, x); return;
    case R_BARS:
        song.rec_bars = x ? (uint16_t)(1u << (x - 1)) : 0;
        E->rec_bars = song.rec_bars;
        disk_kick();                      /* (an armed track's file for them) */
        song_changed();
        return;
    case R_CLICK:   S.click = (uint8_t)x; break;
    case R_CLVL:    S.click_lvl = (uint8_t)x; break;
    case R_COUNTIN: S.countin = (uint8_t)x; break;
    case R_SRCA: case R_SRCB: S.src[id - R_SRCA] = (uint8_t)x; source(); break;
    case R_FMT:     S.fmt = (uint8_t)x; break;
    case R_GAINA: case R_GAINB: S.gain[id - R_GAINA] = (uint8_t)x; break;
    case R_THR:     S.thr = (uint8_t)x; break;
    case R_MON:     S.mon = (uint8_t)x; break;
    case R_MLVL:    S.mon_lvl = (uint8_t)x; break;
    case R_MSEND:   S.mon_send = (uint8_t)x; break;
    case R_TUNE:
        S.tune = (uint8_t)x;
        notice(recording() ? "after this take" : x ? "VOICE TUNE on" : "VOICE TUNE off");
        break;
    case R_TKEY:    S.tkey = (uint8_t)x; break;
    case R_TSCALE:  S.tscale = (uint8_t)x; break;
    case R_TSPEED:  S.tspeed = (uint8_t)x; break;
    case R_TAMT:    S.tamt = (uint8_t)x; break;
    case R_TREF:    S.tref = (uint8_t)x; break;
    }
    values();
    set_changed();
}
static void row_say(int id) { char b[TEXT_COLS + 1]; row_text(id, b, sizeof b); notice("%s", b); }

/* ---------------------------------------------------------------- settings, songs */
static void settings_load(void)
{
    static uint8_t b[sizeof S];
    uint32_t m = 0;
    int n = sys_storage_ok() ? kf_read(F_SET, b, sizeof b) : 0, i;
    memset(&S, 0, sizeof S);
    S.song = 1, S.click = CLICK_ON, S.click_lvl = 80, S.countin = 1;
    S.src[0] = S.src[1] = 1;
    S.mon = MON_AUTO, S.mon_lvl = 127;
    S.tspeed = 2, S.tamt = 100, S.tref = 10;
    if (n >= 4) memcpy(&m, b, 4);
    if (m == SET_MAGIC && n >= 16 && n <= (int)sizeof S) memcpy(&S, b, (size_t)n);
    S.magic = SET_MAGIC;
    if (S.song < 1 || S.song > NSONG) S.song = 1;
    if (S.click > CLICK_ON) S.click = CLICK_ON;
    if (S.countin > 2) S.countin = 1;
    if (S.thr > THR_N) S.thr = 0;
    S.fmt &= 3;
    if (S.tune > 1) S.tune = 0;
    if (S.tkey > 11) S.tkey = 0;
    if (S.tscale >= TN_SCALES) S.tscale = 0;
    if (S.tspeed >= TSPEEDS) S.tspeed = 2;
    if (S.tamt > 100) S.tamt = 100;
    if (S.tref > 20) S.tref = 10;
    if (S.mon > MON_ON) S.mon = MON_AUTO;
    for (i = 0; i < 2; i++) {
        if (S.src[i] >= IN_MODE_N) S.src[i] = 1;
        if (S.gain[i] > 24) S.gain[i] = 0;
    }
    S.click_lvl &= 127, S.mon_lvl &= 127, S.mon_send &= 127;
}
static void settings_save(void)
{
    U.set_dirty = 0;
    if (!sys_storage_ok()) return;
    kf_mkdirs(DIR);
    kf_write(F_SET, &S, sizeof S);
}
static void save_now(void)                /* everything on the card before what comes next */
{
    if (U.set_dirty) settings_save();
    if (U.song_dirty) { U.song_dirty = 0; disk_save(); }
    disk_flush();
}

static int recording(void) { return lp_e.rec >= 0; }

static void quiet(void)                   /* no transport, no loops */
{
    uint32_t t0 = uptime_ms();
    int i;
    imp_cancel();
    lp_cmd(OP_DISARM, 0);
    lp_cmd(OP_STOP, 0);
    save_now();
    memset(edits, 0, sizeof edits);
    memset(&V, 0, sizeof V);
    for (i = 0; i < LP_TR; i++) lp_cmd(OP_CLEAR, i);
    while ((lp_e.run || !lp_empty()) && uptime_ms() - t0 < 3000u) delay_ms(3);
}
static void song_apply(void)
{
    int i;
    lp_tempo(song.bpm10, song.beats);
    dspfx_set_bpm(song.bpm10 / 10);
    values();
    for (i = 0; i < LP_TR; i++) {
        gains(i);
        ins_apply(i);
        if (song.t[i].cur.id) load(i);
    }
    U.fx_wait = 1;                        /* (the DSP may still be starting) */
    U.song_dirty = 0;
    U.dirty = 1;
}
static void song_open(int n)
{
    int r;
    quiet();
    r = disk_open(n);
    if (r < 0) { notice("no card"); return; }
    S.song = (uint8_t)n;
    set_changed();
    song_apply();
    notice(r ? "SONG %02d: new" : "SONG %02d", n);
}

static void song_menu(void)
{
    static const char *const ITEMS[] = { "Open", "New song", "Delete a song", "Defrag takes" };
    static char dirs[NSONG][8], text[NSONG][16];
    static const char *names[NSONG];
    static uint8_t no[NSONG];
    int i, k, n, m = 0, sel = 0;
    if (recording()) { notice("recording: STOP first"); return; }
    if (!sys_storage_ok()) { notice("no card"); return; }
    k = ui_menu("Song", ITEMS, 4, 0);
    U.dirty = 1;
    if (k < 0) return;
    if (k == 3) {
        n = imp_defrag();
        if (n <= 0) notice(n ? "one at a time" : "all in one piece");
        else notice("%d takes in pieces", n);
        return;
    }
    n = kf_list(DIR, 0, dirs[0], NSONG, sizeof dirs[0]);
    for (i = 0; i < n; i++) {
        int x = 0;
        if (strncmp(dirs[i], "SONG", 4) || dirs[i][4] < '0' || dirs[i][4] > '9' || dirs[i][5] < '0' || dirs[i][5] > '9' || dirs[i][6]) continue;
        x = (dirs[i][4] - '0') * 10 + dirs[i][5] - '0';
        if (!x || (k == 2 && x == song_no)) continue;
        if (x == song_no) sel = m;
        no[m] = (uint8_t)x;
        snprintf(text[m], sizeof text[m], "SONG %02d%s", x, x == song_no ? "  (open)" : "");
        names[m] = text[m];
        m++;
    }
    if (k == 1) {                         /* the first number with no folder */
        for (n = 1; n <= NSONG; n++) {
            for (i = 0; i < m && no[i] != n; i++) ;
            if (i == m) break;
        }
        if (n > NSONG) { notice("99 songs: delete one"); return; }
        song_open(n);
        return;
    }
    if (!m) { notice("no other song"); return; }
    i = ui_menu(k ? "Delete" : "Open", names, m, sel);
    U.dirty = 1;
    if (i < 0) return;
    if (!k) { if (no[i] != song_no) song_open(no[i]); return; }
    if (!ui_confirm("Delete", text[i], "and its takes?")) return;
    notice(disk_delete(no[i]) ? "not all deleted" : "deleted");
}

/* ---------------------------------------------------------------- the tracks */
static void imports(void);
static void arm(int t)
{
    if (!sys_storage_ok()) { notice("no card"); return; }
    lp_cmd(OP_ARM, t);
    U.sel = (uint8_t)t;
    U.dirty = 1;
}
/* the key itself, not its events: a release a menu took would leave the tracks being recorded over */
#define REC_BIT 10                         /* row x 4 + column in the kernel's keymap (panel.c) */
static int rec_held(void) { return (int)(panel_keys_down() >> REC_BIT & 1u); }

static void track_key(int t)
{
    U.sel = (uint8_t)t;
    U.dirty = 1;
    if (rec_held()) {                     /* REC + REC n: this one, not the one REC chose */
        if (E->rec == t) return;
        if (U.rec_auto >= 0 && E->rec == U.rec_auto) lp_cmd(OP_ABORT, 0);   /* (a bar 1 came in between) */
        U.rec_auto = -1;
        arm(t);
        return;
    }
    if (U.screen == PG_SAMPLE) { edit_of(t); U.edited = 0; return; }   /* (there it only selects) */
    if (U.screen == PG_INS) return;
    if (E->rec == t) { lp_cmd(OP_FINISH, 0); return; }
    if (E->armed == t) { lp_cmd(OP_DISARM, 0); return; }
    if (lp_t[t].st == LP_EMPTY) {
        if (E->armed >= 0 || recording()) arm(t);   /* (REC is on) */
        else notice("T%d empty: press REC", t + 1);
        return;
    }
    song.t[t].mute ^= 1;
    gains(t);
    song_changed();
}
static void rec_key(int foot)
{
    int i;
    cpulog_event("REC key%s: run%d rec%d armed%d in %d,%d", foot ? " (foot)" : "", E->run, E->rec + 1, E->armed + 1, (int)E->in_pk[0], (int)E->in_pk[1]);
    U.rec_auto = -1;
    if (recording()) { lp_cmd(OP_FINISH, 0); return; }
    if (E->armed >= 0) { lp_cmd(foot && !E->run ? OP_PLAY : OP_DISARM, 0); return; }
    for (i = 0; i < LP_TR && lp_t[(U.sel + i) % LP_TR].st != LP_EMPTY; i++) ;
    if (i < LP_TR) arm(U.rec_auto = (int8_t)((U.sel + i) % LP_TR));
    else notice("8 loops: REC + track");
}
static void undo(void)
{
    strk_t *s = &song.t[U.sel];
    take_t k;
    if (recording()) { lp_cmd(OP_ABORT, 0); return; }
    if (lp_t[U.sel].tk != TK_NONE) { notice("T%d: being saved", U.sel + 1); return; }
    if (!s->prev.id && !s->cur.id) { notice("T%d: no takes", U.sel + 1); return; }
    if (s->prev.id && s->prev.beats != song.beats) { notice("T%d: other beats", U.sel + 1); return; }
    k = s->cur;
    s->cur = s->prev;
    s->prev = k;
    load(U.sel);
    song_changed();
    notice(s->cur.id ? "T%d: the other take" : "T%d: empty", U.sel + 1);
}
static void clear(void)                   /* UN/REDO brings it back */
{
    strk_t *s = &song.t[U.sel];
    if (recording() && E->rec == U.sel) { lp_cmd(OP_ABORT, 0); return; }
    if (lp_t[U.sel].tk != TK_NONE) { notice("T%d: being saved", U.sel + 1); return; }
    if (!s->cur.id) return;
    disk_trash(U.sel, s->prev.id);
    disk_trash(U.sel, s->prev.sid);
    s->prev = s->cur;
    memset(&s->cur, 0, sizeof s->cur);
    load(U.sel);
    song_changed();
    notice("T%d: cleared", U.sel + 1);
}

/* what the engine and the disk task have to say */
static void events(void)
{
    int r = E->rec, a, i;
    if (r != U.rec_seen) {
        U.rec_seen = (int8_t)r;
        if (r >= 0) {                     /* (a muted loop's track: the new one sounds) */
            song.t[r].mute = 0;
            gains(r);
            U.sel = (uint8_t)r;
        }
    }
    if ((a = E->aborted)) {
        E->aborted = 0;
        notice(E->err == LPE_SLOW ? "T%d: card too slow" : "T%d: take dropped", a);
        E->err = LPE_NONE;
        if (song.t[a - 1].cur.id) load(a - 1);   /* the loop it was to replace */
    }
    if ((i = disk_error())) notice(i == DE_FULL ? "card full" : "take NOT saved");
    E->tune_rq = S.tune ? TN_CORRECT : U.screen == PG_TUNE ? TN_LISTEN : TN_OFF;
    if ((i = disk_new_take())) notice("T%d: %d bars", i, song.t[i - 1].cur.bars), ver_kick();
    imports();
    versions();
    ins_mem();
    if (E->ins_cut != U.cut) {
        if (E->ins_cut & ~U.cut) {
            for (i = 0; !((E->ins_cut & ~U.cut) >> i & 1); i++) ;
            notice("T%d: CPU full, FREEZE", i + 1);
        }
        U.cut = E->ins_cut;
        U.dirty = 1;
    }
}

/* ---------------------------------------------------------------- drawing */
/* a 16-bit level in dB under full scale, 1 dB */
static int pk_db(int32_t v)
{
    static const uint8_t F[8] = { 0, 1, 2, 3, 4, 4, 5, 5 };
    int n = 0;
    if (v < 1) return -96;
    while (v >> (n + 1)) n++;
    return (n - 15) * 6 + F[(n >= 3 ? v >> (n - 3) : v << (3 - n)) & 7];
}
static int db_px(int db) { return db < -60 ? 0 : (60 + db) * 50 / 60; }   /* of the meter's 50 */
static void meter(void)                   /* the pair, row 7: 60 dB; the threshold a mark across it, the letter dark over it */
{
    static const char C[2][3] = { "A", "B" };
    int i;
    for (i = 0; i < 2; i++) {
        int x = i * 64;
        gfx_text(x, 56, C[i]);
        ui_bar(x + 8, 57, 50, 6, U.pk[i] >= 32000 ? 50 : db_px(pk_db(U.pk[i])), 50);
        if (!S.thr) continue;
        gfx_invert(x + 8 + db_px(thr_db()), 56, 2, 8);
        if (U.pk[i] >= THR16[S.thr]) gfx_invert(x, 56, 6, 8);
    }
}
static void row_item(int i, char *b, void *ctx);
static void tune_draw(void)               /* the note heard; row 7: a needle, 50 cents a side */
{
    char t[TEXT_COLS + 1];
    tn_view_t v;
    int n, c, x;
    tn_view(&v);
    n = (v.cents + 50) / 100;
    c = v.cents - n * 100;
    if (!v.voiced || n < 12) snprintf(t, sizeof t, "VOICE TUNE%s", S.tune ? "      ON" : "");
    else if (S.tune) snprintf(t, sizeof t, "TUNE %s%d %+d > %s%d", NOTE[n % 12], n / 12 - 1, c, NOTE[v.note % 12], v.note / 12 - 1);
    else snprintf(t, sizeof t, "TUNE %s%d %+d", NOTE[n % 12], n / 12 - 1, c);
    ui_title(t);
    ui_list_draw(&U.list[PG_TUNE], 1, row_item, 0);
    gfx_fill(4, 60, 121, 1, 1);
    for (x = 0; x <= 10; x++) gfx_fill(4 + 12 * x, x == 5 ? 56 : 58, 1, x == 5 ? 8 : 5, 1);
    if (v.voiced && n >= 12) gfx_fill(64 + c * 60 / 50 - 2, 56, 5, 8, 1);
}
static void sample_draw(void)
{
    char t[TEXT_COLS + 1];
    int k, pct;
    if (imp_busy(&k, &pct)) {
        if (k < 0) snprintf(t, sizeof t, "DEFRAG %d%%", pct);
        else snprintf(t, sizeof t, "T%d MAKING... %d%%", k + 1, pct);
    } else {
        char n[20];
        snprintf(n, sizeof n, "T%d %s%s", U.sel + 1, ED->from ? ED->name : "SAMPLE", U.edited ? " *" : "");
        snprintf(t, sizeof t, "%-18s%s", n, ED->from ? "1/2" : "");
    }
    ui_title(t);
    if (ED->from) ui_list_draw(&U.list[PG_SAMPLE], 1, row_item, 0);
    else gfx_printf(0, 3, imp_busy(&k, 0) && k == U.sel ? "a WAV coming in" : "no loop: F1 a WAV");
    gfx_softkeys("WAV", "RESET", ED->rev ? "REV" : "FWD", U.edited ? "MAKE" : "");
}
static void ins_draw(void)
{
    char t[TEXT_COLS + 1];
    int pct = 0, wet = lp_t[U.sel].p->wet, b = 1 << U.sel;
    if (imp_ver_at(0, 0, &pct) == U.sel + 1) snprintf(t, sizeof t, "T%d %s %d%%", U.sel + 1, INS->frz ? "FREEZING" : "STRETCHING", pct);
    else snprintf(t, sizeof t, "T%d INSERT %s", U.sel + 1, wet ? "frozen" : E->ins_cut & b ? "CPU FULL" : !INS->type ? "" : INS->on ? "on" : "off");
    ui_title(t);
    ui_list_draw(&U.list[PG_INS], 1, row_item, 0);
    gfx_softkeys(INS->on ? "OFF" : "ON", "<FX", "FX>", INS->frz ? "UNFRZ" : "FRZ");
}
static void row_item(int i, char *b, void *ctx) { row_text(ROW0[U.screen] + i, b, TEXT_COLS + 1); (void)ctx; }
static void page_draw(void)
{
    char t[TEXT_COLS + 1];
    if (U.screen == PG_SAMPLE) { sample_draw(); return; }
    if (U.screen == PG_TUNE) { tune_draw(); return; }
    if (U.screen == PG_INS) { ins_draw(); return; }
    if (U.screen == PG_INPUT) snprintf(t, sizeof t, "INPUT 1/2  A%3d B%3d", pk_db(U.pk[0]), pk_db(U.pk[1]));
    else snprintf(t, sizeof t, U.screen == PG_METRO ? "METRONOME" : "MONITOR 2/2");
    ui_title(t);
    ui_list_draw(&U.list[U.screen], 1, row_item, 0);
}

static void softkeys(void)
{
    char b[8];
    if (song.rec_bars) snprintf(b, sizeof b, song.rec_bars < 100 ? "%dBAR" : "%dB", song.rec_bars);
    else snprintf(b, sizeof b, "FREE");
    gfx_softkeys("TAP", S.click == CLICK_ON ? "CLICK" : S.click == CLICK_REC ? "C.REC" : "C.OFF", b, "SONG");
}

/* the beats across the screen: the one that sounds filled, the bar's first taller */
static void beats_draw(const lp_view_t *v)
{
    int n = song.beats, i, w = LCD_W / n;
    for (i = 0; i < n; i++) {
        int x = i * w, y = i ? 15 : 9, h = 31 - y, on = v->run && (int)v->beat == i;
        char c[2] = { (char)('1' + i), 0 };
        if (on) gfx_fill(x, y, w - 2, h, 1);
        else gfx_rect(x, y, w - 2, h);
        gfx_text(x + (w - 2 - FONT_W) / 2 + 1, y + (h - 7) / 2, c);
        if (on) {                         /* (the text drew its cell clear: the number dark on the filled box) */
            gfx_fill(x + (w - 2 - FONT_W) / 2 + 1, y + (h - 7) / 2, FONT_W, FONT_H, 0);
            gfx_text(x + (w - 2 - FONT_W) / 2 + 1, y + (h - 7) / 2, c);
            gfx_invert(x + (w - 2 - FONT_W) / 2 + 1, y + (h - 7) / 2, FONT_W, FONT_H);
        }
    }
}

/* what is being made, when nothing else is said there */
static void making(void)
{
    uint16_t fx;
    int pct, t = imp_ver_at(0, &fx, &pct);
    if (t) gfx_printf(11, 4, "%s%d %3d%%", fx ? "FRZ" : "STR", t, pct);
}
static void line_draw(const lp_view_t *v)
{
    if (U.note[0]) { gfx_printf(0, 4, "%.21s", U.note); gfx_line_inv(4); return; }
    if (!v->run) {
        if (v->wait) gfx_printf(0, 4, "T%d WAITS FOR SIGNAL", v->armed + 1);
        else if (v->armed >= 0) gfx_printf(0, 4, "T%d ARMED: PLAY", v->armed + 1);
        else gfx_printf(0, 4, "STOP"), making();
        return;
    }
    if (v->countin) { gfx_printf(0, 4, "COUNT-IN %d", v->countin); if (v->armed >= 0) gfx_printf(15, 4, "REC T%d", v->armed + 1); return; }
    if (v->wait) { gfx_printf(0, 4, "T%d WAITS FOR SIGNAL", v->armed + 1); return; }
    if (v->rec >= 0) {
        if (v->rec_bars) gfx_printf(0, 4, v->rec_bars < 100 ? "BAR %d/%u" : "%d/%u", (int)v->bar + 1, (unsigned)v->rec_bars);
        else gfx_printf(0, 4, "BAR %d", (int)v->bar + 1);
        gfx_printf(10, 4, "%s T%d%s", v->stop_after ? "END+STOP" : v->closing ? "ENDING" : "REC", v->rec + 1,
                   v->armed >= 0 && !v->closing ? " +" : "");
        return;
    }
    if (v->cyc_bars) gfx_printf(0, 4, v->cyc_bars < 100 || v->armed < 0 ? "BAR %d/%u" : "%d/%u", (int)v->bar + 1, (unsigned)v->cyc_bars);
    else gfx_printf(0, 4, "BAR %d", (int)v->bar + 1);
    if (v->armed >= 0) gfx_printf(10, 4, "REC T%d IN %u", v->armed + 1, (unsigned)v->to_start);
    else making();
}

static void tracks_draw(const lp_view_t *v)
{
    int i;
    for (i = 0; i < LP_TR; i++) {
        const lp_trk_t *t = &lp_t[i];
        int x = i * 16, st = t->st;
        char c = v->rec == i ? 'R' : v->armed == i ? 'A' : st == LP_EMPTY ? ' ' : st == LP_LOAD ? '.' : song.t[i].mute ? 'M' :
                 t->p->bar != E->bar_fr ? '~' : '>', b[3];   /* ~: off its pitch, as a tape */
        b[0] = (char)('1' + i), b[1] = c, b[2] = 0;
        gfx_text(x + 1, 40, b);
        if (v->rec == i || v->armed == i) gfx_invert(x, 40, 15, 8);
        if (v->rec == i) snprintf(b, sizeof b, "%2d", (int)(v->bar + 1) % 100);
        else if (st == LP_LOOP) {         /* (two places: 128 = 1c, 1024 = 1k) */
            unsigned n = t->p->bars, u = n < 100u ? 1u : n < 1000u ? 100u : 1000u;
            if (n / u > 9u && u > 1u) snprintf(b, sizeof b, "++");
            else snprintf(b, sizeof b, u > 1u ? "%u%c" : "%2u", n / u, u == 100u ? 'c' : 'k');
        }
        else snprintf(b, sizeof b, "%s", st == LP_LOAD ? ".." : "--");
        gfx_text(x + 2, 48, b);
        if (v->run && st == LP_LOOP) gfx_invert(x, 48, (int)v->prog[i] > 15 ? 15 : (int)v->prog[i], 7);
        if (U.sel == i) gfx_hline(x, 47, 15);
    }
}

static void redraw(void)
{
    lp_view_t v;
    gfx_clear();
    if (U.screen != SCR_HOME) {
        page_draw();
        if (U.note[0]) { gfx_printf(0, 7, "%.21s", U.note); gfx_line_inv(7); }
        else if (U.screen == PG_INPUT || U.screen == PG_MON) meter();
        else if (U.screen == PG_METRO) softkeys();
        lcd_flush();
        return;
    }
    lp_view(&v);
    {
        char t[TEXT_COLS + 1];
        snprintf(t, sizeof t, "S%02d %3d.%d %d/4 %c%s%4u%%", song_no, song.bpm10 / 10, song.bpm10 % 10, song.beats,
                 v.rec >= 0 ? 'R' : v.run ? '>' : ' ', S.tune ? "tu" : "", (unsigned)U.ld_show);
        ui_title(t);
    }
    beats_draw(&v);
    line_draw(&v);
    tracks_draw(&v);
    softkeys();
    lcd_flush();
}

/* what the open screen shows that moves with no key (OPTIMIZATIONS.md 0): drawn again only when it changed */
static uint32_t live_sig(void)
{
    uint32_t h = UI_SIG0;
    int i;
    if (uptime_ms() - U.ld_t >= 500) {
        U.ld_t = uptime_ms();
        U.ld_show = ld_max;
    }
    if (U.screen == PG_TUNE) {
        tn_view_t v;
        tn_view(&v);
        return ui_sig(ui_sig(h, (uint32_t)v.voiced), v.voiced ? (uint32_t)v.cents : 0);
    }
    if (U.screen == PG_SAMPLE) {
        int p = -1;
        h = ui_sig(h, (uint32_t)imp_busy(0, &p));
        return ui_sig(h, (uint32_t)p);
    }
    if (U.screen == PG_INS) {
        int p = -1;
        h = ui_sig(h, (uint32_t)imp_ver_at(0, 0, &p));
        return ui_sig(ui_sig(h, (uint32_t)p), (uint32_t)(lp_t[U.sel].p->wet | E->ins_cut << 1));
    }
    if (U.screen >= PG_INPUT) {
        if (uptime_ms() - U.peak_t >= 60) {
            U.peak_t = uptime_ms();
            for (i = 0; i < 2; i++) {
                int32_t p = E->mt_pk[i];
                E->mt_pk[i] = 0;
                U.pk[i] = p > U.pk[i] - U.pk[i] / 6 ? p : U.pk[i] - U.pk[i] / 6 - 1;
                if (U.pk[i] < 0) U.pk[i] = 0;
            }
        }
        return ui_sig(ui_sig(h, (uint32_t)U.pk[0]), (uint32_t)U.pk[1]);
    }
    if (U.screen == SCR_HOME) {
        lp_view_t v;
        lp_view(&v);
        v.in_beat = 0;                    /* (not on the screen) */
        h = ui_sig_mem(h, &v, sizeof v);
        h = ui_sig(h, U.ld_show);
        for (i = 0; i < LP_TR; i++) h = ui_sig(h, (uint32_t)lp_t[i].st << 16 | lp_t[i].p->bars | (uint32_t)(lp_t[i].p->bar != E->bar_fr) << 24);
        i = -1;
        h = ui_sig(h, (uint32_t)imp_ver_at(0, 0, &i));
        h = ui_sig(h, (uint32_t)i);
    }
    return h;
}

/* ---------------------------------------------------------------- the panel */
static void controls_poll(void)
{
    uint32_t m = ctl_poll(&ctls);
    int i;
    if (!m) return;
    for (i = 0; i < CTL_N; i++) {
        int v, t = i & 7;
        if (!(m & (1u << i))) continue;
        v = ctl_value(i);
        if (i == CTL_MASTER) E->master = lvl_q15(v);
        else if (i < 8 || i >= 16) gains(t);
        else if (U.screen == SCR_HOME) {
            int p = v > 61 && v < 67 ? 64 : v;   /* (the centre) */
            if (p == song.t[t].pan) continue;
            song.t[t].pan = (uint8_t)p;
            gains(t);
            song_changed();
            if (p == 64) notice("T%d pan centre", t + 1);
            else notice("T%d pan %c%d", t + 1, p < 64 ? 'L' : 'R', p < 64 ? 64 - p : p - 64);
        } else if (t < ROWN[U.screen]) {
            int id = ROW0[U.screen] + t;
            ui_list_set(&U.list[U.screen], t);
            if (id == R_TEMPO) row_set(id, 600 + v * 10);
            else row_set(id, row_min(id) + (v == 127 ? row_max(id) - row_min(id) : v * (row_max(id) - row_min(id) + 1) / 128));
            U.dirty = 1;
        }
    }
}

static void leds(void)
{
    static uint32_t last;
    int i, a = E->armed, r = E->rec;
    const strk_t *s = &song.t[U.sel];
    if (uptime_ms() - last < 30) return;
    last = uptime_ms();
    for (i = 0; i < LP_TR; i++)
        led_set(LED_REC1 + i, r == i && !E->wait ? LED_FAST : r == i || a == i ? LED_BLINK : lp_t[i].st == LP_LOOP && !song.t[i].mute ? LED_ON : LED_OFF);
    led_set(LED_RECKEY, r >= 0 && !E->wait ? LED_ON : r >= 0 || a >= 0 ? LED_BLINK : LED_OFF);
    led_set(LED_UNREDO, r >= 0 || s->cur.id || s->prev.id ? LED_ON : LED_OFF);
    led_set(LED_ASSIGN, U.shift ? LED_ON : LED_OFF);
    led_set(LED_INPUT, U.screen == PG_INPUT || U.screen == PG_MON ? LED_ON : LED_OFF);
}

static void log_poll(void)
{
#ifdef LP_CPULOG
    char c[260];
    int i, n;
    n = snprintf(c, sizeof c, "song %d %d.%d %d/4 bars %d click %d cin %d thr %d in %d,%d fmt %d g%d,%d mon %d fx %s d%d ret%d trk", song_no,
                 song.bpm10 / 10, song.bpm10 % 10, song.beats, song.rec_bars, S.click, S.countin, S.thr ? thr_db() : 0, S.src[0], S.src[1], S.fmt,
                 S.gain[0], S.gain[1], S.mon, dspfx.cur >= 0 ? dspfx_info(dspfx.cur)->name : "-", dspfx.div, dspfx.ret);
    for (i = 0; i < LP_TR && n < (int)sizeof c - 6; i++)
        n += snprintf(c + n, sizeof c - (size_t)n, " %c%d", lp_t[i].st == LP_LOOP ? song.t[i].mute ? 'm' : 'L' : lp_t[i].st == LP_REC ? 'R' : lp_t[i].st == LP_LOAD ? 'l' : '-',
                      lp_t[i].p->bars);
    {                                     /* (the inserts on, frozen in the files that play, cut; loops off their pitch; swaps) */
        unsigned on = 0, wet = 0, off = 0;
        for (i = 0; i < LP_TR; i++) {
            on |= (unsigned)(song.t[i].ins.on != 0) << i, wet |= (unsigned)lp_t[i].p->wet << i;
            off |= (unsigned)(lp_t[i].st == LP_LOOP && lp_t[i].p->bar != E->bar_fr) << i;
        }
        snprintf(c + n, sizeof c - (size_t)n, " ins%02x run%02x wet%02x cut%02x rep%02x sw%u", on, E->ins_run, wet, E->ins_cut, off, (unsigned)E->swaps);
    }
    cpulog_context(c);
    cpulog_poll(app_us_tot, ld_pct, ld_max);
#endif
}

static void idle(void)
{
    events();
    controls_poll();
    leds();
    log_poll();
    spy_poll();
    if (audio_input_dead != U.dead || audio_codec_collapses != U.coll) {   /* (the kernel takes it down and up again) */
        U.dead = audio_input_dead;
        U.coll = audio_codec_collapses;
        cpulog_event("input codec: %u, collapses %u, set %u times", U.dead, (unsigned)U.coll, (unsigned)audio_codec_sets);
        if (U.dead == 3) notice("input dead: power off");
    }
#ifdef LP_CPULOG
    while (U.probe != audio_probe_n) {    /* the codec asked what is wrong, a row a step (audio.h) */
        const uint16_t *q = audio_probe_row[U.probe % AUDIO_PROBE_ROWS];
        cpulog_event("codec probe why%u step%u: pk %u,%u avg %u.%u,%u.%u", q[0], q[1], q[2], q[3], q[4] / 10u, q[4] % 10u,
                     q[5] / 10u, q[5] % 10u);
        U.probe++;
    }
#endif
    if (U.fx_wait && dspfx.up) {
        U.fx_wait = 0;
        if (song.fxn) fxui_load(song.fx, song.fxn);
        else dspfx_rate(1);
        dspfx_set_bpm(song.bpm10 / 10);
    }
    E->fx_insert = dspfx_send_mode() == 4;
    if ((U.song_dirty || U.set_dirty) && uptime_ms() - U.changed > SAVE_MS) {
        if (U.song_dirty) { U.song_dirty = 0; disk_save(); }
        if (U.set_dirty) settings_save();
    }
    if (U.note[0] && uptime_ms() - U.note_t > 1500) {
        U.note[0] = 0;
        U.dirty = 1;
    }
}

static void tap(void)
{
    uint32_t t = uptime_ms(), d = t - U.tap_t, s = 0, i, n;
    if (!U.tap_t || d > 2000u) U.tap_n = 0;
    else if (d > 150u) U.tap_d[U.tap_n++ & 3u] = d;
    U.tap_t = t;
    if (!U.tap_n) { notice("tap..."); return; }
    n = U.tap_n < 4u ? U.tap_n : 4u;
    for (i = 0; i < n; i++) s += U.tap_d[i];
    if (!tempo((int)((600000u * n + s / 2u) / s), song.beats)) notice("tempo %d.%d", song.bpm10 / 10, song.bpm10 % 10);
}

static int busy_track(void)
{
    if (!sys_storage_ok()) { notice("no card"); return 1; }
    if (imp_busy(0, 0)) { notice("one at a time"); return 1; }
    if (E->rec == U.sel || lp_t[U.sel].tk != TK_NONE) { notice("T%d: recording", U.sel + 1); return 1; }
    return 0;
}
/* the take as it is in other bars: only its speed, the engine's.  0: not only that */
static int other_bars(void)
{
    take_t *k = &song.t[U.sel].cur;
    uint32_t sid = k->sid;
    if (ED->fit != FIT_REPITCH || ED->from != FROM_TAKE || ED->id != k->id || ED->a || ED->b != (int32_t)ED->frames || ED->rev || ED->gain ||
        !take_ok(k->len, ED->bars, k->beats)) return 0;
    k->bars = ED->bars;
    k->fit = FIT_REPITCH;
    k->sid = k->sfx = 0, k->slen = 0;
    load(U.sel);
    delay_ms(12);                         /* (its other version may still be being read) */
    disk_trash(U.sel, sid);
    song_changed();
    notice("T%d: %u bars", U.sel + 1, (unsigned)k->bars);
    return 1;
}
static void sample_make(void)
{
    uint32_t bpm = 0;
    if (!ED->from || busy_track()) return;
    if (other_bars()) { U.edited = 0; return; }
    if (ED->fit == FIT_SONG) {
        bpm = imp_song_bpm(U.sel);
        if (bpm < LP_BPM_MIN || bpm > LP_BPM_MAX) { notice("%u BPM: other bars", (unsigned)(bpm / 10u)); return; }
    }
    if (!imp_render(U.sel, bpm)) U.edited = 0;
}
static void sample_key(int k)
{
    static char path[320];
    switch (k) {
    case K_F1:
        if (busy_track()) return;
        if (!(k = browse_pick(path, sizeof path))) return;
        if (busy_track()) return;
        imp_file(U.sel, path);
        U.then = k == 2 ? (uint8_t)(U.sel + 1) : 0;
        U.edited = 0;
        return;
    case K_F2: if (ED->from && !imp_busy(0, 0)) edit_defaults(U.sel), U.edited = 1; return;
    case K_F3: if (ED->from && !imp_busy(0, 0)) ED->rev ^= 1, U.edited = 1; return;
    case K_F4: if (U.edited) sample_make(); return;
    }
}
static void imports(void)                 /* what the background task made, into its track */
{
    imp_done_t d;
    take_t old;
    int id;
    if (!imp_done(&d)) return;
    U.dirty = 1;
    if (d.err) {
        if (d.how == AD_VER) V.fail |= (uint8_t)(1u << d.t);
        else U.then = 0;
        notice("%s", d.err);
        return;
    }
    if (d.bpm10) tempo((int)d.bpm10, song.beats);   /* the song takes its tempo, the other loops follow */
    id = disk_adopt(d.t, d.how, &d.k, &old);
    if (id < 0) {
        if (d.how == AD_VER) V.fail |= (uint8_t)(1u << d.t);
        notice("take NOT saved");
        return;
    }
    if (d.how == AD_VER) {                /* versions() puts it in its place, and then the one before it goes */
        if (V.old[d.t]) disk_trash(d.t, V.old[d.t]);
        V.old[d.t] = old.sid;
        return;
    }
    if (d.how == AD_SAME) {               /* the same loop: it goes on, from the new file */
        if (edits[d.t].made == old.id) edits[d.t].made = (uint16_t)id;
        if (edits[d.t].id == old.id) edits[d.t].id = (uint16_t)id;
        notice("T%d: in one piece", d.t + 1);
    } else {
        if (d.e) edits[d.t] = *d.e;
        if (d.e && d.e->from == FROM_TAKE) edits[d.t].id = (uint16_t)id, edits[d.t].made = 0;   /* (an import: what it is made from is the take) */
        else edits[d.t].made = (uint16_t)id;
        song.t[d.t].mute = 0;
        gains(d.t);
        load(d.t);
        notice("T%d: %u bars", d.t + 1, (unsigned)d.k.bars);
        if (d.e && U.then == d.t + 1) U.wave = U.screen == PG_SAMPLE && U.sel == d.t, U.then = 0;
    }
    delay_ms(12);                         /* (the old file is still being read) */
    disk_trash(d.t, old.id);
    disk_trash(d.t, old.sid);
    song_changed();
}

static void fx_key(const struct panel_event *e);
static void system_menu(void)
{
    if (recording()) { notice("recording: STOP first"); return; }
    imp_cancel();                         /* (what it was making) */
    lp_cmd(OP_DISARM, 0);
    lp_cmd(OP_STOP, 0);
    save_now();
    disk_hold(1);                         /* (USB mode takes the card away) */
    sys_menu();
    disk_hold(0);
    ctl_sync(&ctls);
}
static void fx_screen(void)
{
    int k = fxui_screen(idle, fx_key);
    song.fxn = (uint16_t)fxui_save(song.fx, SONG_FX);
    song_changed();
    if (k == K_MENU) system_menu();
    U.screen = SCR_HOME;
}

static int common_event(const struct panel_event *e)   /* the keys that work in every screen */
{
    if (e->type == EV_JOG) return 0;
    if (e->code == K_ASSIGN) {
        U.shift = e->type != EV_RELEASE;
        return 1;
    }
    if (e->type != EV_PRESS) return 0;
    if (e->code >= K_REC1 && e->code <= K_REC8) { track_key(e->code - K_REC1); return 1; }
    switch (e->code) {
    case K_PLAY:   lp_cmd(OP_PLAY, 0); return 1;
    case K_STOP:   lp_cmd(E->run ? OP_STOP : OP_DISARM, 0); return 1;
    case K_REC: case K_FOOT: rec_key(e->code == K_FOOT); return 1;
    case K_UNREDO: if (U.shift) clear(); else undo(); return 1;
    }
    return 0;
}
static void fx_key(const struct panel_event *e) { common_event(e); }

static void ins_key_(int k)
{
    ins_t *n = INS;
    switch (k) {
    case K_F1:
        if (!n->type) { notice("no effect: FX>"); return; }
        n->on ^= 1;
        ins_changed(U.sel);
        return;
    case K_F2: case K_F3: row_set(R_INS, (n->type + (k == K_F3 ? 1 : MFX_N - 1)) % MFX_N); return;
    case K_F4:
        if (!n->frz && !ins_key(n)) { notice("no effect to freeze"); return; }
        row_set(R_FRZ, !n->frz);
        return;
    }
}

/* the kernel's sample editor on what the selected track's loop is made from */
static int wave_idle(void) { idle(); return sys_storage_gen() != U.storage_gen; }
static void wave_key(const struct panel_event *e)
{
    if (e->code == K_ASSIGN || (e->code == K_STOP && e->type == EV_PRESS)) common_event(e);
}
static void wave_hush(int on)             /* the track itself is silent while its new loop is heard */
{
    int t = on ? U.sel : U.hush - 1;
    U.hush = on ? (uint8_t)(t + 1) : 0;
    if (t >= 0) gains(t);
}
static void wave_screen(void)
{
    int k, ch, t = U.sel;
    if (busy_track()) return;
    if (E->armed == t) { notice("T%d: armed", t + 1); return; }
    U.screen = PG_WAVE;
    k = wave_edit(t, &ch, wave_idle, wave_key, wave_hush);
    U.screen = k == K_HOME ? SCR_HOME : PG_SAMPLE;
    U.sel = (uint8_t)t;
    U.dirty = 1;
    if (ch) U.edited = 1;
    if (k == SEDIT_NOMEM) notice("no memory: inserts");
    else if (k == SEDIT_GONE && sys_storage_gen() == U.storage_gen) notice("card error");
    else if (k == K_MENU) system_menu();
    else if (k == K_F4) { if (U.edited) sample_make(); else notice("nothing changed"); }
}

static void event(const struct panel_event *e)
{
    int step = U.shift ? 1 : 10;
    if (common_event(e)) return;
    if (U.screen == PG_INS && e->type == EV_PRESS && e->code <= K_F4) { ins_key_(e->code); return; }
    if (U.screen == PG_SAMPLE && e->type == EV_PRESS && e->code <= K_F4) { sample_key(e->code); return; }
    if (e->type == EV_PRESS)
        switch (e->code) {
        case K_TUNER:  U.screen = U.screen == PG_TUNE ? SCR_HOME : PG_TUNE; return;
#ifdef LP_CPULOG
        case K_PHANTOM: audio_input_probe(); notice("codec probe: 3 s"); return;   /* (log builds: audio.h, the rows in CPU.LOG) */
#endif
        case K_TRACK_EDIT:
            if (U.screen == PG_SAMPLE && ED->from && !imp_busy(0, 0)) { wave_screen(); return; }
            U.screen = U.screen == PG_SAMPLE ? SCR_HOME : PG_SAMPLE;
            edit_of(U.sel);
            U.edited = 0;
            return;
        case K_EQ:     U.screen = U.screen == PG_INS ? SCR_HOME : PG_INS; return;
        case K_HOME:   U.screen = SCR_HOME; return;
        case K_METRO:  U.screen = U.screen == PG_METRO ? SCR_HOME : PG_METRO; return;
        case K_INPUT:  U.screen = U.screen == PG_INPUT ? PG_MON : U.screen == PG_MON ? SCR_HOME : PG_INPUT; return;
        case K_REVERB: fx_screen(); return;
        case K_MENU:   system_menu(); return;
        case K_F1:     tap(); return;
        case K_F2:     row_set(R_CLICK, (S.click + 1) % 3); row_say(R_CLICK); return;
        case K_F3:     row_set(R_BARS, (bars_step(song.rec_bars) + 1) % (LP_RECSTEPS + 1)); row_say(R_BARS); return;
        case K_F4:     song_menu(); return;
        }
    if (U.screen == SCR_HOME) {
        if (e->type == EV_JOG && e->value) { row_set(R_BARS, bars_step(song.rec_bars) + (e->value > 0 ? 1 : -1)); row_say(R_BARS); }
        else if (ui_pressed_rep(e, K_REW)) tempo(song.bpm10 - step, song.beats);
        else if (ui_pressed_rep(e, K_FFWD)) tempo(song.bpm10 + step, song.beats);
        return;
    }
    {
        struct ui_list *l = &U.list[U.screen];
        int id = ROW0[U.screen] + l->sel;
        if (e->type == EV_JOG && e->value) row_set(id, row_get(id) + e->value * (id == R_TEMPO || id == R_SA || id == R_SB ? step : 1));
        else if (ui_pressed_rep(e, K_REW)) ui_list_move(l, -1);
        else if (ui_pressed_rep(e, K_FFWD)) ui_list_move(l, 1);
    }
}

/* ---------------------------------------------------------------- system */
static void sound_on(void)
{
    audio_start(LP_SR, render_cb, 0);
    audio_input_start(input_cb, 0);       /* always: a take needs what came in just before its bar 1 */
}
static void storage_back(void)            /* the card came and went (USB mode): the PC may have changed it */
{
    int i;
    sound_on();
    for (i = 0; i < LP_TR; i++) lp_cmd(OP_CLEAR, i);
    memset(&V, 0, sizeof V);
    delay_ms(20);
    disk_forget();
    memset(edits, 0, sizeof edits);
    if (!sys_storage_ok()) { notice("no card"); return; }
    if (disk_open(song_no) >= 0) song_apply();
}
static void power_off(void)
{
    disk_hold(0);
    imp_cancel();
    if (recording()) lp_cmd(OP_ABORT, 0);
    lp_cmd(OP_STOP, 0);
    delay_ms(10);
    save_now();
    audio_input_stop();
    disk_hold(1);
    spy_stop();
    cpulog_flush();
}

/* the loops' blocks: all that is free, less a little for the files' maps, the inserts' memory and FREEZE's own.  The pool is two
 * pieces, below the kernel and above it: the first one whole, and what is over KEEP in the second */
#define KEEP (65536u + INS_MEM + 262144u + 4096u)
static void memory(void)
{
    int16_t *pre = pool_alloc(LP_PREBYTES + LP_GUARD), *mem, *more;
    uint32_t n = pool_largest(), b = n > 65536u ? (n - 64u - LP_GUARD) / LP_BBYTES : 0, k;
    mem = b ? pool_alloc(b * LP_BBYTES + LP_GUARD) : 0;
    if (!mem || !pre) panic("memory: %u KB", (unsigned)(n >> 10));
    lp_init(mem, b, pre);
    n = pool_free_bytes();
    k = pool_largest();
    n = n > KEEP ? n - KEEP : 0;
    if (n > k) n = k;
    if (n > 2u * LP_BBYTES && (more = pool_alloc(n - 64u))) {
        if (!lp_more_mem(more, n - 64u - LP_GUARD)) pool_free(more);
    }
    if (lp_e.mem_n < LP_MINMEM) panic("memory: %u blocks", (unsigned)lp_e.mem_n);
    klog("looper: %u blocks, %u KB free", (unsigned)lp_e.mem_n, (unsigned)(pool_free_bytes() >> 10));
}

void app_main(void)
{
    struct panel_event e;
    uint32_t last = 0;
    int i;
    for (i = 1; i < SCREENS; i++) ui_list_init(&U.list[i], ROWN[i], 6);
    U.rec_seen = -1;
    song_new(&song);
    memory();
#ifdef DM_BOOTCHECK
    boot_check();
    memset(lp_e.mem, 0, LP_MINMEM * LP_BBYTES);
#endif
    boot_prefetch();
    disk_start();
    imp_start();
    settings_load();
    ctl_sync(&ctls);
    E->master = lvl_q15(ctl_value(CTL_MASTER));
    audio_post(post_cb, 0);
    cpulog_init();
    spy_start();
#ifdef AUDIO_SPY
    sound_on();
    source_steps();
#else
    source();
    sound_on();
#endif
    song_no = S.song;
    if (sys_storage_ok()) {
        kf_mkdirs(DIR);
        disk_open(S.song);
    }
    song_apply();
    if (!sys_storage_ok()) notice("no card: no recording");
    sys_set_shutdown_hook(power_off);
    U.storage_gen = sys_storage_gen();
    U.dirty = 1;
    for (;;) {
        if (sys_storage_gen() != U.storage_gen) {
            U.storage_gen = sys_storage_gen();
            storage_back();
            U.dirty = 1;
        }
        if (uptime_ms() - last >= DRAW_MS) {
            uint32_t g = live_sig();
            if (U.dirty || g != U.sig) {
                U.dirty = 0;
                redraw();
                U.sig = g;
                last = uptime_ms();
            }
        }
        idle();
        if (U.wave) { U.wave = 0; wave_screen(); continue; }
        if (!sys_get_event(&e, U.dirty ? 5 : 15)) continue;
        U.dirty = 1;
        event(&e);
    }
}
