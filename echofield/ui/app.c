/* SPDX-License-Identifier: MIT
 * ECHOFIELD on the DP-008EX: the device application (screens, panel,
 * files).  The granular engine is core/ (the FM-1's, in fixed point); the
 * echo, the reverb and the shimmer are the DSP module dspfx/echofx.c.
 *
 * Panel (README.md):
 *   faders 1-8  POSITION TEXTURE SCATTER DRIFT EVOLVE HARMONY ATTACK RELEASE
 *   REV 1-8     REVERB ECHO CUTOFF RESO TAPE SHIMMER WIDTH PITCH
 *   PAN 1-8     the open page's rows      MASTER  output level
 *   HOME        preset screen: jog = preset, <<| |>> = mode; again = preset menu
 *   F1-F4       SOUND / GRAIN / COLOUR / KEYS     METRO  ORACLE
 *   TRACK EDIT  SAMPLE                            EQ     SPACE (the DSP's)
 *   pages: jog = value, <<| |>> = row (SAMPLE: jog on "sample" = the browser)
 *   REC1-8      the scale's degrees (ORACLE root / scale, KEYS octave)
 *   PLAY drone   STOP all off   REC record (SAMPLE "rec from": RESAMPLE, RESAMPLE
 *               with the input in the chain, or the input: the INPUT jacks or the
 *               built-in mics, A, B or A+B)   REPEAT FREEZE   UN/REDO undo
 *   SAMPLE      "in to fx": the input into the chain (over the drone, through
 *               the tape, the filter, the reverb and the echo)
 *   ASSIGN      tap: RANDOM (the page; HOME: all), held: RANDOM all,
 *               held + PAN k: lock row k
 *   REVERB      held + REC1-8: punch FREEZE REVERSE OCT+ OCT- STUTTER HUSH
 *               BLOOM SHIMMER, + <<| TAPESTOP, + |>> SWEEP, + REPEAT THROW;
 *               alone: SPACE
 * Files in /ECHOFLD: SESSION.BIN (what plays), PRESETS.BIN (16 user
 * presets), SAMPLES/ (WAV sources, the takes: RSnnn RESAMPLE, INnnn the
 * INPUT jacks, MCnnn the built-in mics).
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "audio.h"
#include "dspfx.h"
#include "kfile.h"
#include "ctl.h"
#include "mempool.h"
#include "ef.h"
#include "params.h"
#include "sounds.h"
#include "cpulog.h"

#define EF_VERSION "1.0"
const char app_name[] = "ECHOFIELD " EF_VERSION;

#define RATE      EF_SR
#define DIR       "/ECHOFLD"
#define F_SESSION DIR "/SESSION.BIN"
#define F_PRESETS DIR "/PRESETS.BIN"
#define D_SAMPLES DIR "/SAMPLES"
#define SAVE_MS   2000
#define DRAW_MS   40
#define LIVE_MS   100                    /* (k2.1) a value that moves by itself (load, grains): its screen rate */
#define BROWSE_MS 350                    /* jog on HOME: the preset loads when it rests */
#define NUSER     16
#define REC_SECS  30u
#define REC_RATE  22050u
#define SNAME     40                     /* a source: a factory name or a path */

/* ---------------------------------------------------------------- state */
typedef struct {
    char name[16];
    char sample[SNAME];
    int32_t p[P_COUNT];
} preset_t;

#define SESS_MAGIC 0x45465332u           /* "EFS2" */
static struct {
    uint32_t magic;
    preset_t cur;                        /* what plays */
    int16_t at;                          /* preset it came from: 0.. factory, 100.. user, -1 */
    int8_t octave;
    uint8_t max_grains;
    uint8_t locks[(P_COUNT + 7) / 8];
    uint8_t edited;
    uint8_t rec_src;                     /* REC records: REC_RESAMPLE, REC_RES_IN, REC_INPUT */
    uint8_t in_mode;                     /* the codec's input: IN_JACK_* / IN_MIC_* */
    uint8_t in_ch;                       /* its channels: EF_IN_A, B, AB */
    uint8_t in_fx;                       /* the input into the chain (ef_in_mix) */
    int8_t in_db;                        /* its level into the chain, dB (IN_DB_MIN .. IN_DB_MAX, IN_DB_OFF); an
                                          * older session without it: 0 */
    uint8_t in_dry;                      /* its dry: IN_DRY_OFF, else dB + IN_DRY_0DB (an older session: off) */
} S;
static preset_t user[NUSER];             /* name[0] = 0: empty */
static preset_t undo_p;
static int undo_ok;

enum { SCR_HOME, SCR_PAGE };
enum { PG_SOUND, PG_GRAIN, PG_COLOUR, PG_KEYS, PG_ORACLE, PG_SAMPLE, PG_SPACE, PG_COUNT };
/* pseudo rows of the pages */
enum { R_OCTAVE = 100, R_SAMPLE, R_LISTEN, R_GRAINS, R_RECSRC, R_INMODE, R_INCH, R_INFX, R_INLVL, R_INDRY };
static const char *const PG_NAME[PG_COUNT] = { "SOUND", "GRAIN", "COLOUR", "KEYS", "ORACLE", "SAMPLE", "SPACE" };
static const int16_t PG_ROWS[PG_COUNT][14] = {
    { P_POSITION, P_TEXTURE, P_SCATTER, P_DRIFT, P_MOTION, P_PITCH, P_HARMONY, P_LEVEL, -1 },
    { P_SIZE_MUL, P_DENS_MUL, P_SCAN, P_REVERSE, P_PITCH_RAND, P_SIZE_RAND, P_WINDOW, P_GRAIN_TONE, -1 },
    { P_FILTER_TYPE, P_CUTOFF, P_RESO, P_DRIVE, P_TAPE, P_TAPE_WOW, P_TAPE_FLUTTER, P_TAPE_AGE, P_TAPE_NOISE, P_TAPE_CRACKLE, -1 },
    { P_ATTACK, P_RELEASE, P_KEYMODE, P_VELO, R_OCTAVE, R_GRAINS, -1 },
    { P_OR_ON, P_OR_ROOT, P_OR_SCALE, P_OR_ACTIVITY, P_OR_AMBIG, P_OR_RANGE, P_OR_GLIDE, P_OR_DRONE, P_OR_HOLD, -1 },
    { R_SAMPLE, P_START, P_END, P_POSITION, P_SCAN, R_LISTEN, R_INMODE, R_INCH, R_INFX, R_INLVL, R_INDRY, R_RECSRC, -1 },
    { P_SPACE, P_REV_SIZE, P_REV_DAMP, P_SHIMMER, P_DLY_MIX, P_DLY_TIME, P_DLY_FB, P_DLY_PINGPONG, P_WIDTH, -1 },
};
static int pg_n[PG_COUNT];

static const int8_t FADER_P[8] = { P_POSITION, P_TEXTURE, P_SCATTER, P_DRIFT, P_MOTION, P_HARMONY, P_ATTACK, P_RELEASE };
static const int8_t REV_P[8] = { P_SPACE, P_DLY_MIX, P_CUTOFF, P_RESO, P_TAPE, P_SHIMMER, P_WIDTH, P_PITCH };
static const uint8_t PUNCH_PAD[8] = { PUNCH_FREEZE, PUNCH_REVERSE, PUNCH_OCT_UP, PUNCH_OCT_DOWN,
                                      PUNCH_STUTTER, PUNCH_HUSH, PUNCH_BLOOM, PUNCH_SHIMMER };

static struct {
    int screen, page;
    struct ui_list list[PG_COUNT];
    int dirty;
    int sess_dirty;
    uint32_t changed;
    char note[TEXT_COLS + 1];
    uint32_t note_t;
    int browse;                          /* HOME: the preset the jog shows, -1 = none */
    uint32_t browse_t;
    uint8_t rev_held, rev_used, asg_held, asg_used;
    uint32_t asg_t;
    uint32_t punch;
    uint8_t pad_note[8];
    uint8_t pads;                        /* pads held (gate) */
    uint8_t latched;                     /* pads on (latch) */
    uint8_t master;
    uint32_t storage_gen;
    uint32_t seed;
    uint8_t in_on;                       /* the codec's input runs (input_update) */
    int32_t in_pk[2];                    /* its meter, L (A) and R (B), 16-bit, falling */
    uint32_t sig, ld_show, ld_mean, ld_t; /* (k2.1) live_sig() at the last redraw; the loads the screen shows, when taken */
} U;

static struct ctl_state ctl;
static ef_ctl_t *E;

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

static void changed(void)
{
    S.edited = 1;
    U.sess_dirty = 1;
    U.changed = uptime_ms();
    U.dirty = 1;
}

static int locked(int id) { return id < P_COUNT && (S.locks[id >> 3] >> (id & 7) & 1); }

/* ---------------------------------------------------------------- the engine's parameters */
static void push_all(void)
{
    int i;
    for (i = 0; i < P_COUNT; i++) E->p[i] = S.cur.p[i];
}

static void set_p(int id, int32_t v)
{
    v = pclamp(id, v);
    if (S.cur.p[id] == v) return;
    S.cur.p[id] = v;
    E->p[id] = v;
    changed();
}

static void show_p(int id)
{
    char v[16];
    pformat(id, S.cur.p[id], v, sizeof v);
    notice("%-10s %s%s", PI[id].label, v, locked(id) ? " L" : "");
}

/* ---------------------------------------------------------------- the source */
static ef_source_t src_slot[2];
static int src_cur = -1;                 /* slot the engine has, -1 = none */
static const int16_t *src_free;          /* the previous source's PCM, freed when the engine let it go */
static char src_name[SNAME];             /* what the engine has */

static void source_gc(void)
{
    if (src_free && ef_source_idle()) {
        pool_free((void *)src_free);
        src_free = 0;
    }
}

static void source_wait(void)
{
    uint32_t t = uptime_ms();
    while (src_free && uptime_ms() - t < 500) {
        source_gc();
        if (src_free) delay_ms(2);
    }
}

/* s: built in the pool (snd_*): the engine takes it, the old one is freed later */
static void source_set(const ef_source_t *s, const char *name)
{
    int k;
    source_wait();
    if (src_free) {                      /* the engine still has the one before: drop the new one */
        pool_free((void *)s->pcm);
        notice("busy: try again");
        return;
    }
    k = src_cur < 0 ? 0 : src_cur ^ 1;
    src_slot[k] = *s;
    if (src_cur >= 0) src_free = src_slot[src_cur].pcm;
    src_cur = k;
    ef_set_source(&src_slot[k]);
    snprintf(src_name, sizeof src_name, "%s", name);
    if (name != S.cur.sample) snprintf(S.cur.sample, sizeof S.cur.sample, "%s", name);
    changed();
}

static void load_progress(uint32_t done, uint32_t total) { ui_progress("Sample", "reading...", done, total); }

/* by name: a factory sound, else a WAV path; 0 = ok */
static int source_load(const char *name)
{
    ef_source_t s;
    int i;
    if (!name[0]) return -1;
    if (src_cur >= 0 && !strcmp(name, src_name)) return 0;
    source_wait();
    if ((i = snd_factory_find(name)) >= 0) {
        if (snd_factory(i, &s)) { notice("no memory"); return -1; }
    } else {
        const char *err;
        if (!sys_storage_ok()) return -1;
        err = snd_wav_load(name, &s, load_progress);
        U.dirty = 1;
        if (err) { notice("%.21s", err); return -1; }
    }
    source_set(&s, name);
    return 0;
}

static const char *source_short(void)
{
    const char *s = strrchr(src_name, '/');
    return s ? s + 1 : src_name[0] ? src_name : "(none)";
}

/* ---------------------------------------------------------------- presets */
#define NFAC (NFACTORY)
static int npresets(void) { return NFAC + NUSER; }

static int preset_valid(int i)
{
    return i >= 0 && (i < NFAC || (i - NFAC < NUSER && user[i - NFAC].name[0]));
}

static const char *preset_name(int i) { return i < NFAC ? FACTORY[i].name : user[i - NFAC].name; }

static void undo_mark(void)
{
    undo_p = S.cur;
    undo_ok = 1;
}

static uint32_t xr_seen, xr_count;        /* the kernel's underruns (frames) seen, the drop-outs (DMA blocks of 128) */

static void preset_load(int i)
{
    if (!preset_valid(i)) return;
    xr_count = 0;                         /* (the drop-outs counted per preset) */
    undo_mark();
    if (i < NFAC) {
        factory_values(i, S.cur.p, S.cur.p);
        snprintf(S.cur.name, sizeof S.cur.name, "%s", FACTORY[i].name);
        if (FACTORY[i].sample[0]) snprintf(S.cur.sample, sizeof S.cur.sample, "%s", FACTORY[i].sample);
    } else S.cur = user[i - NFAC];
    S.at = (int16_t)(i < NFAC ? i : 100 + i - NFAC);
    push_all();
    source_load(S.cur.sample);           /* a missing WAV: the one playing stays */
    S.edited = 0;
    U.sess_dirty = 1;
    U.changed = uptime_ms();
    U.dirty = 1;
}

static int at_index(void) { return S.at >= 100 ? NFAC + S.at - 100 : S.at; }

/* ---------------------------------------------------------------- files */
static void save_session(void)
{
    if (!sys_storage_ok()) return;
    kf_mkdirs(DIR);
    S.magic = SESS_MAGIC;
    if (!kf_write(F_SESSION, &S, sizeof S)) U.sess_dirty = 0;
}

static int save_presets(void)
{
    if (!sys_storage_ok()) return -1;
    kf_mkdirs(DIR);
    return kf_write(F_PRESETS, user, sizeof user);
}

static void load_files(void)
{
    static uint8_t b[sizeof S];
    int n;
    memset(user, 0, sizeof user);
    if (!sys_storage_ok()) return;
    if (kf_read(F_PRESETS, user, sizeof user) != (int)sizeof user) memset(user, 0, sizeof user);
    n = kf_read(F_SESSION, b, sizeof b);
    if (n >= (int)offsetof(__typeof__(S), in_db) && n <= (int)sizeof S && ((uint32_t *)(void *)b)[0] == SESS_MAGIC) {
        memcpy(&S, b, (size_t)n);         /* (one without the newest fields: those keep 0) */
        for (n = 0; n < P_COUNT; n++) S.cur.p[n] = pclamp(n, S.cur.p[n]);
        S.cur.name[sizeof S.cur.name - 1] = 0;
        S.cur.sample[sizeof S.cur.sample - 1] = 0;
    }
}

static void save_all(void)
{
    if (U.sess_dirty) save_session();
}

/* ---------------------------------------------------------------- the DSP effect */
extern const uint8_t efx_echofx[], efx_echofx_end[];
static int fx_mod = -1, fx_on;
static int16_t fx_sent[FXP_N];

static void fx_poll(void)
{
    const ef_meter_t *m = ef_meter();
    int k;
    if (fx_mod < 0) return;
    if (!fx_on) {
        if (!dspfx.up) return;
        for (k = 0; k < FXP_N; k++) dspfx_preset(fx_mod, k, m->fx[k]);
        dspfx_load(fx_mod);
        dspfx_rate(2);
        dspfx_return(127);
        memcpy(fx_sent, m->fx, sizeof fx_sent);
        fx_on = 1;
        return;
    }
    if (dspfx.cur != fx_mod) {           /* another module (the system's FX page): back to ours */
        dspfx_load(fx_mod);
        dspfx_rate(2);
        dspfx_return(127);
    }
    for (k = 0; k < FXP_N; k++)
        if (m->fx[k] != fx_sent[k]) {
            fx_sent[k] = m->fx[k];
            dspfx_preset(fx_mod, k, fx_sent[k]);
        }
}

/* ---------------------------------------------------------------- audio */
/* the engine's load (render + post) as % of the block's time: the mean
 * over 200 ms and the worst block in it (a block over ~90 % drops out:
 * the interrupts and the kernel's half-band take the rest) */
static uint32_t ld_us, ld_frames, ld_blk_us, ld_maxw;
static volatile uint32_t ld_pct, ld_max, ld_windows;
static volatile uint32_t app_us_tot;     /* render + post, running total (the CPU log) */

static int render_cb(int32_t *lr, int32_t *send, uint32_t frames, void *ctx)
{
    uint32_t t0 = cpu_us();
    (void)ctx;
    ef_render(lr, fx_on ? send : 0, frames);
    if (send && !fx_on) memset(send, 0, frames * 8);
    ld_blk_us = cpu_us() - t0;
    return 1;
}

static volatile int32_t out_gain = 32768;
static int post_cb(int32_t *lr, uint32_t *out, uint32_t frames, int sound, void *ctx)
{
    (void)out;                            /* (k2.2: the kernel packs lr) */
    uint32_t t0 = cpu_us(), us, pct;      /* counted with the render: the guard sees the whole engine */
    (void)ctx;
    if (!sound) memset(lr, 0, frames * 8u);   /* (the render always sounds: never here) */
    ef_post(lr, frames, out_gain);
    us = ld_blk_us + (cpu_us() - t0);
    ld_us += us;
    app_us_tot += us;
    pct = us * (RATE / 100u) / (frames * 100u);   /* us / (frames / RATE s) x 100 */
    if (pct > ld_maxw) ld_maxw = pct;
    if ((ld_frames += frames) >= RATE / 5) {
        ld_pct = ld_us * 100u / (ld_frames * 10000u / (RATE / 100));
        ld_max = ld_maxw;
        ld_us = ld_frames = ld_maxw = 0;
        ld_windows++;
    }
    return 1;
}

static void master_set(int v)
{
    U.master = (uint8_t)v;
    out_gain = (int32_t)((uint32_t)v * (uint32_t)v * 32768u / (127u * 127u));   /* a square law */
}

/* the CPU guard, every 200 ms window (the render and ef_post): on the
 * worst block, not the mean (the drop-outs are single blocks).  A grain
 * off over 90 % worst or 75 % mean, 2 over 100 % or after a drop-out;
 * back one by one under 75 % worst and 60 % mean.  The drop-outs counted
 * for the screen. */
static void cpu_guard(void)
{
    static uint32_t seen;
    uint32_t w = ld_windows, mx, mean, und = audio_underruns, k, x = 0;
    if (w == seen) return;
    seen = w;
    mx = ld_max;
    mean = ld_pct;
    if (und != xr_seen) {
        x = (und - xr_seen + 127u) / 128u;
        xr_seen = und;
        xr_count += x;
    }
    k = mx > 100 || x ? 2u : mx > 90 || mean > 75 ? 1u : 0u;
    while (k-- && E->shed + 4u < E->max_grains) E->shed++;
    if (mx < 75 && mean < 60 && E->shed) E->shed--;
}

/* ---------------------------------------------------------------- notes */
static int pad_note(int k)
{
    int sc = S.cur.p[P_OR_SCALE] >> 16, root = S.cur.p[P_OR_ROOT] >> 16, n;
    if (sc < 0 || sc > 11) sc = 0;
    n = SCALE_DEG[sc][0];
    if (n < 1) n = 1;
    return root + S.octave * 12 + SCALE_DEG[sc][1 + k % n] + 12 * (k / n);
}

static void notes_push(int new_note)
{
    uint8_t on = S.cur.p[P_KEYMODE] >> 16 == KEYMODE_LATCH ? U.latched : U.pads;
    int k, n = 0;
    for (k = 0; k < 8 && n < (int)EF_MAX_NOTES; k++)
        if (on >> k & 1) {
            E->note[n] = (int8_t)U.pad_note[k];
            E->vel[n] = 100;
            n++;
        }
    E->nnotes = (uint8_t)n;
    if (new_note) E->note_seq++;
}

static void notes_off(void)
{
    U.pads = U.latched = 0;
    E->nnotes = 0;
}

static void pad_event(const struct panel_event *e)
{
    int k = e->code - K_REC1;
    if (k < 0 || k > 7) return;
    if (U.rev_held) {                    /* REVERB held: the punch effects */
        if (e->type == EV_PRESS) { U.punch |= 1u << PUNCH_PAD[k]; U.rev_used = 1; }
        else if (e->type == EV_RELEASE) U.punch &= ~(1u << PUNCH_PAD[k]);
        E->punch = U.punch;
        U.dirty = 1;
        return;
    }
    if (U.punch & (1u << PUNCH_PAD[k]) && e->type == EV_RELEASE) {   /* REVERB let go first */
        U.punch &= ~(1u << PUNCH_PAD[k]);
        E->punch = U.punch;
        return;
    }
    if (e->type == EV_PRESS) {
        U.pad_note[k] = (uint8_t)pad_note(k);
        U.pads |= 1u << k;
        U.latched ^= 1u << k;
        notes_push(S.cur.p[P_KEYMODE] >> 16 != KEYMODE_LATCH || (U.latched >> k & 1));
    } else if (e->type == EV_RELEASE) {
        U.pads &= ~(1u << k);
        notes_push(0);
    }
    U.dirty = 1;
}

/* ---------------------------------------------------------------- RESAMPLE, the input */
/* the codec's input: one of the stock INPUT SETTING modes (the jacks: after their LINE / MIC switch and knob, the
 * codec's gain low / mid / hi; or the built-in mics), both channels in the same; then A, B or (A + B) / 2 (S.in_ch) */
enum { IN_JACK_LOW, IN_JACK_MID, IN_JACK_HIGH, IN_MIC_LOW, IN_MIC_HIGH, IN_MODE_N };
static const char *const IN_MODE_NAME[IN_MODE_N] = { "jack low", "jack mid", "jack hi", "mic low", "mic high" };
/* the input's level into the chain (in level): dB -> Q26, 1 dB steps of 10^(1/20) */
#define IN_DB_MIN (-24)
#define IN_DB_MAX 30
#define IN_DB_OFF (IN_DB_MIN - 1)         /* below the lowest: none into the chain (its dry alone) */
static int32_t db_q26(int db)
{
    uint32_t g = EF_IN_UNITY, k = (uint32_t)(db < 0 ? -db : db), m = db < 0 ? 58409u : 73533u;   /* Q16 */
    while (k--)
        g = (g >> 16) * m + (((g & 0xffffu) * m) >> 16);
    return (int32_t)g;
}
static int32_t in_gain(int db) { return db == IN_DB_OFF ? 0 : db_q26(db); }
/* its dry (in dry): off, -30 .. +30 dB, stored + IN_DRY_0DB */
#define IN_DRY_OFF 0
#define IN_DRY_0DB 31
#define IN_DRY_MAX (IN_DRY_0DB + 30)
static int32_t in_dry_gain(int v) { return v == IN_DRY_OFF ? 0 : db_q26(v - IN_DRY_0DB); }
static const int8_t IN_MODE[IN_MODE_N] = { AUDIO_IN_LINE_LOW, AUDIO_IN_LINE_MID, AUDIO_IN_LINE_HIGH,
                                           AUDIO_IN_MIC_LOW, AUDIO_IN_MIC_HIGH };
static const char *const IN_CH_NAME[EF_IN_AB + 1] = { "-", "A", "B", "A+B" };
/* what REC records: the output (RESAMPLE), the output with the input in the chain while the take runs (as "in to
 * fx" on), or the input itself */
enum { REC_RESAMPLE, REC_RES_IN, REC_INPUT, REC_SRC_N };
static const char *const REC_NAME[REC_SRC_N] = { "resample", "resamp+in", "input" };
static int16_t *rec_buf;
static uint32_t rec_cap;
static uint8_t rec_from;                 /* the take's source (S.rec_src when it started) */

static void input_cb(const int32_t *lr, uint32_t n, void *ctx)
{
    (void)ctx;
    ef_rec_input(lr, n);
}

static void input_set(void)              /* the mic switch and the gain, as soon as the row changes (they settle) */
{
    if (audio_input_source(IN_MODE[S.in_mode], IN_MODE[S.in_mode]))
        notice("input: codec error");
}

/* the input runs while a take uses it, while it goes into the chain ("in to fx"), while REC is set to
 * "resamp+in" (the chain keeps its lag, silent: the take starts with it at once), and on SAMPLE (the meter, to
 * set the gain knobs).  Then the chain's part (ef_in_mix), after the input starts, before it stops. */
static void input_update(void)
{
    int take = rec_buf ? rec_from : -1;
    int heard = S.in_fx || take == REC_RES_IN;
    int ring = heard || S.rec_src == REC_RES_IN;
    int want = take == REC_INPUT || ring || (U.screen == SCR_PAGE && U.page == PG_SAMPLE);
    if (!want) ef_in_mix(EF_IN_OFF, 0);
    if (want != U.in_on) {
        U.in_on = (uint8_t)want;
        U.in_pk[0] = U.in_pk[1] = 0;
        if (want) audio_input_start(input_cb, 0);
        else audio_input_stop();
    }
    if (want) ef_in_mix(ring ? S.in_ch : EF_IN_OFF, heard);
}

/* a take from the input: up to -1 dBFS (+24 dB at most) */
static void rec_normalize(int16_t *x, uint32_t n)
{
    uint32_t i, pk = 1, g;
    for (i = 0; i < n; i++) {
        uint32_t a = (uint32_t)(x[i] < 0 ? -x[i] : x[i]);
        if (a > pk) pk = a;
    }
    g = (29204u << 12) / pk;             /* Q12 */
    if (g > 16u << 12) g = 16u << 12;
    if (g <= 4096u + 205u) return;       /* under +0.4 dB: as it is */
    for (i = 0; i < n; i++)
        x[i] = (int16_t)(((int32_t)x[i] * (int32_t)g) >> 12);
}

static void rec_stop(void)
{
    ef_source_t s;
    char path[48];
    uint32_t n = ef_rec_stop(), i;
    const char *what = rec_from == REC_INPUT ? "REC" : "RESAMPLE";
    if (!rec_buf) return;
    if (n < 2048) {
        pool_free(rec_buf);
        rec_buf = 0;
        input_update();
        notice("%s: too short", what);
        return;
    }
    if (rec_from == REC_INPUT) rec_normalize(rec_buf, n);
    memset(rec_buf + n, 0, 256 * 2);
    s.pcm = rec_buf;
    s.frames = n;
    s.rate = REC_RATE;
    rec_buf = 0;
    input_update();                      /* (the input stops, unless SAMPLE shows its meter) */
    path[0] = 0;
    if (sys_storage_ok()) {
        kf_mkdirs(D_SAMPLES);
        for (i = 1; i < 1000; i++) {
            snprintf(path, sizeof path, D_SAMPLES "/%s%03u.WAV", rec_from == REC_RESAMPLE ? "RS" : rec_from == REC_RES_IN ? "RI"
                     : S.in_mode >= IN_MIC_LOW ? "MC" : "IN", (unsigned)i);
            if (!kf_exists(path)) break;
        }
        ui_progress(what, "writing...", 0, 1);
        if (snd_wav_save(path, s.pcm, n, REC_RATE)) path[0] = 0;
        U.dirty = 1;
    }
    source_set(&s, path[0] ? path : what);
    notice("%s %us", path[0] ? path + sizeof D_SAMPLES : "not saved", (unsigned)(n / REC_RATE));
}

static void rec_toggle(void)
{
    if (ef_rec_on() || rec_buf) { rec_stop(); return; }
    rec_cap = REC_SECS * REC_RATE;
    while (rec_cap > REC_RATE * 4u && !(rec_buf = pool_alloc((rec_cap + 256u) * 2u))) rec_cap -= REC_RATE * 4u;
    if (!rec_buf) { notice("REC: no memory"); return; }
    rec_from = S.rec_src;
    ef_rec_start(rec_buf, rec_cap, rec_from == REC_INPUT ? S.in_ch : 0);
    input_update();
    if (rec_from == REC_RESAMPLE) notice("REC resample: REC stops");
    else notice("REC %s %s: REC stops", rec_from == REC_RES_IN ? "res+in" : "input", IN_CH_NAME[S.in_ch]);
}

/* a peak on the meter's 48 dB: log2 in Q14 from 2^7 to 2^15, 6 dB a step of 1/8 */
static uint32_t meter_db(int32_t p)
{
    int32_t n = 14;
    uint32_t v;
    while (n > 0 && p < (1 << n)) n--;
    v = p > 0 ? (uint32_t)(n << 14) + (((uint32_t)p << (14 - n)) & 0x3fffu) : 0;   /* ~log2(p), Q14 */
    return v > 7u << 14 ? v - (7u << 14) : 0;
}

/* row 6: the input's level, on SAMPLE and while a take from the input runs, L (A) and R (B) side by side, each its
 * own gain knob; the peak falling by 1/8 a redraw; the channel's letter turns to "!" when it reaches the ADC's top */
static int input_meter(void)
{
    int32_t p[2];
    int k;
    if (!U.in_on || !((U.screen == SCR_PAGE && U.page == PG_SAMPLE) || (rec_buf && rec_from == REC_INPUT))) return 0;
    ef_rec_peak(&p[0], &p[1]);
    gfx_fill(0, 48, LCD_W, 8, 0);
    for (k = 0; k < 2; k++) {
        U.in_pk[k] = p[k] > U.in_pk[k] ? p[k] : U.in_pk[k] - (U.in_pk[k] >> 3);
        gfx_text(65 * k, 48, U.in_pk[k] >= 32000 ? "!" : k ? "R" : "L");
        ui_bar(65 * k + 7, 49, 56, 6, meter_db(U.in_pk[k]), 8u << 14);
    }
    return 1;
}

/* ---------------------------------------------------------------- RANDOM */
static void do_random(int all)
{
    uint8_t only[(P_COUNT + 7) / 8];
    int i;
    undo_mark();
    memset(only, 0, sizeof only);
    if (!all && U.screen == SCR_PAGE)
        for (i = 0; i < pg_n[U.page]; i++) {
            int id = PG_ROWS[U.page][i];
            if (id < P_COUNT) only[id >> 3] |= (uint8_t)(1u << (id & 7));
        }
    randomize(S.cur.p, (!all && U.screen == SCR_PAGE) ? only : 0, S.locks, &U.seed);
    if (all || U.screen != SCR_PAGE) random_name(S.cur.name, sizeof S.cur.name, &U.seed);
    push_all();
    changed();
    notice("RANDOM %s", all || U.screen != SCR_PAGE ? "all" : PG_NAME[U.page]);
}

/* ---------------------------------------------------------------- drawing */
/* double-size text: drawn into the last page, then scaled into page, page + 1 */
static void big_text(int x, int page, const char *s)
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

static void status_line(char *t, int n)
{
    snprintf(t, (size_t)n, "%s%s%s%s%s", E->play ? "PLAY " : "", S.in_fx ? "IN " : "", E->freeze ? "FRZ " : "",
             ef_rec_on() ? "REC " : "", U.punch ? "PUNCH" : "");
}

static void title(const char *what)
{
    char t[TEXT_COLS + 1];
    snprintf(t, sizeof t, "%-7.7s %-8.8s%s%3u%%", what, S.cur.name, S.edited ? "*" : " ", (unsigned)U.ld_show);   /* the worst block */
    ui_title(t);
}

static void home_draw(void)
{
    const ef_meter_t *m = ef_meter();
    char t[TEXT_COLS + 1];
    int i = U.browse >= 0 ? U.browse : -1;
    title("ECHOFLD");
    if (i >= 0) {
        gfx_printf(0, 1, "%s%02d", i < NFAC ? "F" : "U", (i < NFAC ? i : i - NFAC) + 1);
        big_text(4, 2, preset_name(i));
    } else {
        if (S.at >= 0) gfx_printf(0, 1, "%s%02d%s", S.at < 100 ? "F" : "U", (S.at < 100 ? S.at : S.at - 100) + 1, S.edited ? " edited" : "");
        big_text(4, 2, S.cur.name);
    }
    gfx_printf(0, 4, "%-6s %.14s", MODE_NAME[S.cur.p[P_MODE] >> 16], source_short());
    status_line(t, sizeof t);
    gfx_printf(0, 5, "%-8.8s g%2u%c a%2u x%-2u", t, m->grains, E->shed ? '!' : ' ', (unsigned)U.ld_mean,
               (unsigned)(xr_count > 99 ? 99 : xr_count));   /* a: the mean load, x: the drop-outs since the preset */
    if (U.note[0]) { gfx_printf(0, 6, "%.21s", U.note); gfx_line_inv(6); }
    else if (input_meter()) {}
    else if (S.cur.p[P_OR_ON] >> 16) gfx_printf(0, 6, "oracle %-3s %.10s", m->oracle_note >= 0 ? NOTE_NAME[m->oracle_note % 12] : "-", m->oracle_name);
    else gfx_printf(0, 6, "%.21s", MODE_BLURB[S.cur.p[P_MODE] >> 16]);
    gfx_softkeys("SOUND", "GRAIN", "COLOUR", "KEYS");
}

static void row_text(int id, char *b, int n)
{
    char v[16];
    switch (id) {
    case R_OCTAVE: snprintf(b, (size_t)n, " %-10s %+d", "octave", S.octave); return;
    case R_GRAINS: snprintf(b, (size_t)n, " %-10s %u", "grains max", E->max_grains); return;
    case R_SAMPLE: snprintf(b, (size_t)n, " sample %.13s", source_short()); return;
    case R_LISTEN: snprintf(b, (size_t)n, " %-10s %s", "listen", ef_listening() ? "ON" : "off"); return;
    case R_RECSRC: snprintf(b, (size_t)n, " %-10s %s", "rec from", REC_NAME[S.rec_src]); return;
    case R_INMODE: snprintf(b, (size_t)n, " %-10s %s", "input", IN_MODE_NAME[S.in_mode]); return;
    case R_INCH: snprintf(b, (size_t)n, " %-10s %s", "channels", IN_CH_NAME[S.in_ch]); return;
    case R_INFX: snprintf(b, (size_t)n, " %-10s %s", "in to fx", S.in_fx ? "ON" : "off"); return;
    case R_INLVL:
        if (S.in_db == IN_DB_OFF) snprintf(b, (size_t)n, " %-10s off", "in level");
        else snprintf(b, (size_t)n, " %-10s %+d dB", "in level", S.in_db);
        return;
    case R_INDRY:
        if (S.in_dry == IN_DRY_OFF) snprintf(b, (size_t)n, " %-10s off", "in dry");
        else snprintf(b, (size_t)n, " %-10s %+d dB", "in dry", S.in_dry - IN_DRY_0DB);
        return;
    }
    pformat(id, S.cur.p[id], v, sizeof v);
    snprintf(b, (size_t)n, "%c%-10s %s", locked(id) ? '*' : ' ', PI[id].label, v);
}

static void page_item(int i, char *b, void *ctx)
{
    (void)ctx;
    row_text(PG_ROWS[U.page][i], b, TEXT_COLS + 1);
}

static void page_draw(void)
{
    title(PG_NAME[U.page]);
    ui_list_draw(&U.list[U.page], 1, page_item, 0);
    if (U.note[0]) {
        gfx_fill(0, 48, LCD_W, 8, 0);
        gfx_printf(0, 6, "%.21s", U.note);
        gfx_line_inv(6);
    } else
        input_meter();
    gfx_softkeys(U.page == PG_SOUND ? "[SND]" : "SOUND", U.page == PG_GRAIN ? "[GRN]" : "GRAIN",
                 U.page == PG_COLOUR ? "[COL]" : "COLOUR", U.page == PG_KEYS ? "[KEY]" : "KEYS");
}

/* (k2.1, OPTIMIZATIONS.md §0) what the open screen shows that moves with no key: the loop draws again only when
 * this changed (it redrew every 100 ms with nothing changed).  The loads as shown (taken twice a second); keys,
 * knobs and notices set U.dirty. */
#define SIG(v) (h = (h ^ (uint32_t)(v)) * 0x01000193u)
static uint32_t live_sig(void)
{
    uint32_t h = 0x811c9dc5u;
    const ef_meter_t *m = ef_meter();
    if (uptime_ms() - U.ld_t >= 500) {
        U.ld_t = uptime_ms();
        U.ld_show = ld_max;
        U.ld_mean = ld_pct > 99 ? 99 : ld_pct;
    }
    SIG(U.ld_show); SIG(S.edited); SIG(S.at);
    if (U.in_on && ((U.screen == SCR_PAGE && U.page == PG_SAMPLE) || (rec_buf && rec_from == REC_INPUT)))
        SIG(uptime_ms() / LIVE_MS);       /* the input's meter on the screen: live */
    if (U.screen == SCR_PAGE) {
        SIG(ef_listening()); SIG(E->max_grains);
        return h;
    }
    SIG(m->grains); SIG(E->shed); SIG(U.ld_mean); SIG(xr_count);
    SIG(E->play); SIG(E->freeze); SIG(ef_rec_on()); SIG(U.punch); SIG(S.in_fx);
    SIG(m->oracle_note); SIG(m->oracle_name[0]); SIG(m->oracle_name[1]); SIG(m->oracle_name[2]);
    return h;
}
#undef SIG

static void redraw(void)
{
    gfx_clear();
    if (U.screen == SCR_PAGE) page_draw();
    else home_draw();
    lcd_flush();
}

/* ---------------------------------------------------------------- the sample browser */
static void copy_progress(uint32_t done, uint32_t total) { ui_progress("Sample", "copying...", done, total); }

/* where src goes in SAMPLES: its name (up to 22 characters, the session
 * keeps SNAME), or name_2.. when another file has it.  1 = copy it there,
 * 0 = that file is src already (same name and size), -1 = no name */
static int sample_dest(const char *src, uint32_t size, char *dst)
{
    const char *b = strrchr(src, '/'), *x;
    char base[SNAME];
    uint32_t sz;
    int k, nb;
    b = b ? b + 1 : src;
    x = strrchr(b, '.');
    nb = x ? (int)(x - b) : (int)strlen(b);
    if (nb > 18) nb = 18;
    snprintf(base, sizeof base, "%.*s", nb, b);
    for (k = 1; k < 100; k++) {
        if (k == 1) snprintf(dst, SNAME, D_SAMPLES "/%s.WAV", base);
        else snprintf(dst, SNAME, D_SAMPLES "/%.15s_%d.WAV", base, k);
        if (!snd_stat(dst, &sz, 0, 0)) return 1;
        if (sz == size) return 0;
    }
    return -1;
}

static int in_samples(const char *path, const char *d)
{
    const char *a = D_SAMPLES;
    if (!d || (size_t)(d - path) != sizeof D_SAMPLES - 1) return 0;
    for (; *a; a++, path++)
        if ((*a | 32) != (*path | 32)) return 0;
    return 1;
}

/* a WAV from anywhere on the card: it plays from SAMPLES, copied there
 * first if it is not in it (same name and size there: that one) */
static void sample_import(const char *src)
{
    char dst[SNAME], sfn[16];
    const char *d = strrchr(src, '/');
    uint32_t size = 0;
    ef_source_t s;
    const char *err;
    int copy;
    if (snd_stat(src, &size, sfn, sizeof sfn) != 1) { notice("can't open"); return; }
    if (in_samples(src, d)) {
        if (strlen(src) < SNAME) snprintf(dst, sizeof dst, "%s", src);   /* in SAMPLES already */
        else snprintf(dst, sizeof dst, D_SAMPLES "/%s", sfn);
        source_load(dst);
        return;
    }
    kf_mkdirs(D_SAMPLES);
    copy = sample_dest(src, size, dst);
    if (copy < 0) { notice("SAMPLES: name taken"); return; }
    if (!copy) { source_load(dst); return; }
    source_wait();
    err = snd_wav_load(src, &s, load_progress);
    U.dirty = 1;
    if (err) { notice("%.21s", err); return; }
    if (snd_copy(src, dst, copy_progress)) {
        source_set(&s, strlen(src) < SNAME ? src : sfn);
        notice("not copied to SAMPLES");
        return;
    }
    source_set(&s, dst);
    notice("copied %.13s", dst + sizeof D_SAMPLES);
}

static void sample_browse(void)
{
    static char path[256];
    int fac = -1, r;
    if (!sys_storage_ok()) {             /* no card: the factory sounds */
        static const char *items[64];
        int i, n = 0, sel = 0;
        for (i = 0; i < NFSOUND && n < 64; i++) {
            items[n++] = FSOUND[i].name;
            if (!strcmp(FSOUND[i].name, src_name)) sel = i;
        }
        i = ui_menu("Sample", items, n, sel);
        U.dirty = 1;
        if (i >= 0) source_load(FSOUND[i].name);
        return;
    }
    kf_mkdirs(D_SAMPLES);
    r = browse_pick("Sample", D_SAMPLES, src_name, path, sizeof path, &fac);
    U.dirty = 1;
    if (r == 2) source_load(FSOUND[fac].name);
    else if (r == 1) sample_import(path);
}

/* ---------------------------------------------------------------- pages */
static void open_page(int pg)
{
    U.screen = SCR_PAGE;
    U.page = pg;
    U.dirty = 1;
}

static void row_change(int id, int d)
{
    switch (id) {
    case R_OCTAVE:
        S.octave = (int8_t)(S.octave + d < -3 ? -3 : S.octave + d > 3 ? 3 : S.octave + d);
        changed();
        return;
    case R_GRAINS: {
        int g = E->max_grains + d;
        E->max_grains = (uint8_t)(g < 4 ? 4 : g > (int)EF_MAX_GRAINS ? (int)EF_MAX_GRAINS : g);
        S.max_grains = E->max_grains;
        changed();
        return;
    }
    case R_SAMPLE: sample_browse(); return;
    case R_LISTEN: ef_listen(!ef_listening(), 0); return;
    case R_RECSRC: {
        int v = S.rec_src + (d > 0 ? 1 : -1);
        if (rec_buf) { notice("REC runs: REC stops it"); return; }
        if (v < 0 || v >= REC_SRC_N) return;
        S.rec_src = (uint8_t)v;
        changed();
        return;
    }
    case R_INMODE: {
        int v = S.in_mode + (d > 0 ? 1 : -1);
        if (v < 0 || v >= IN_MODE_N) return;
        S.in_mode = (uint8_t)v;
        input_set();
        changed();
        return;
    }
    case R_INCH: {
        int v = S.in_ch + (d > 0 ? 1 : -1);
        if (rec_buf && rec_from == REC_INPUT) { notice("REC runs: REC stops it"); return; }
        if (v < EF_IN_A || v > EF_IN_AB) return;
        S.in_ch = (uint8_t)v;
        changed();
        return;
    }
    case R_INFX:
        if ((d > 0) == (S.in_fx != 0)) return;   /* jog up: on, down: off */
        S.in_fx = (uint8_t)(d > 0);
        changed();
        notice(S.in_fx ? "in to fx ON: %s" : "in to fx off%s", S.in_fx ? IN_CH_NAME[S.in_ch] : "");
        return;
    case R_INLVL: {
        int v = S.in_db + d;
        v = v < IN_DB_OFF ? IN_DB_OFF : v > IN_DB_MAX ? IN_DB_MAX : v;
        if (v == S.in_db) return;
        S.in_db = (int8_t)v;
        ef_in_gain(in_gain(v));
        changed();
        return;
    }
    case R_INDRY: {
        int v = S.in_dry + d;
        v = v < IN_DRY_OFF ? IN_DRY_OFF : v > IN_DRY_MAX ? IN_DRY_MAX : v;
        if (v == S.in_dry) return;
        S.in_dry = (uint8_t)v;
        ef_in_dry(in_dry_gain(v));
        changed();
        return;
    }
    }
    set_p(id, pstep(id, S.cur.p[id], d));
    if (id == P_KEYMODE) notes_off();
}

static void page_event(const struct panel_event *e)
{
    struct ui_list *l = &U.list[U.page];
    int id = PG_ROWS[U.page][l->sel];
    if (e->type == EV_JOG && e->value) {
        if (id == R_LISTEN && (e->value > 0) == (ef_listening() != 0)) return;   /* jog up: on, down: off */
        row_change(id, e->value);
        return;
    }
    if (ui_pressed_rep(e, K_REW)) ui_list_move(l, -1);
    else if (ui_pressed_rep(e, K_FFWD)) ui_list_move(l, 1);
}

/* ---------------------------------------------------------------- HOME */
static void preset_menu(void)
{
    static const char *const items[] = { "Store", "Rename", "Delete", "Init", "Random name", "Random patch", "Factory reset" };
    static char names[NUSER][24];
    static const char *slots[NUSER];
    int k, i = ui_menu("Preset", items, 7, 0);
    U.dirty = 1;
    switch (i) {
    case 0:
        for (k = 0; k < NUSER; k++) {
            snprintf(names[k], sizeof names[k], "U%02d %s", k + 1, user[k].name[0] ? user[k].name : "(empty)");
            slots[k] = names[k];
        }
        k = ui_menu("Store to", slots, NUSER, S.at >= 100 ? S.at - 100 : 0);
        if (k < 0) return;
        if (user[k].name[0] && !ui_confirm("Store", "Replace", user[k].name)) return;
        user[k] = S.cur;
        if (!save_presets()) {
            S.at = (int16_t)(100 + k);
            S.edited = 0;
            changed();
            S.edited = 0;
            notice("stored U%02d", k + 1);
        } else notice("not written");
        return;
    case 1:
        if (ui_text_input("Name", S.cur.name, sizeof S.cur.name)) changed();
        return;
    case 2:
        if (S.at < 100 || !user[S.at - 100].name[0]) { ui_message("Delete", "Only user presets", ""); return; }
        if (!ui_confirm("Delete", user[S.at - 100].name, "")) return;
        memset(&user[S.at - 100], 0, sizeof user[0]);
        save_presets();
        S.at = -1;
        changed();
        return;
    case 3:
        preset_load(NFAC - 1);           /* INIT: keeps the sample */
        return;
    case 4:
        random_name(S.cur.name, sizeof S.cur.name, &U.seed);
        changed();
        return;
    case 5:                              /* RANDOM everything (the locks kept), as ASSIGN held */
        do_random(1);
        return;
    case 6:                              /* the user presets erased, F01 as it comes; the samples stay */
        if (!ui_confirm("Factory reset", "Erase the 16 user", "presets and locks?")) return;
        memset(user, 0, sizeof user);
        k = save_presets();
        memset(S.locks, 0, sizeof S.locks);
        S.octave = 0;
        notes_off();
        preset_load(0);
        undo_ok = 0;
        notice(k ? "reset, not written" : "factory reset");
        return;
    }
}

static void home_event(const struct panel_event *e)
{
    if (e->type == EV_JOG && e->value) {
        int i = U.browse >= 0 ? U.browse : at_index() >= 0 ? at_index() : 0, k, n = npresets();
        for (k = 0; k < n; k++) {        /* the next valid one */
            i = (i + (e->value > 0 ? 1 : -1) + n) % n;
            if (preset_valid(i)) break;
        }
        U.browse = i;
        U.browse_t = uptime_ms();
        return;
    }
    if (ui_pressed_rep(e, K_REW)) set_p(P_MODE, S.cur.p[P_MODE] - ONE16);
    else if (ui_pressed_rep(e, K_FFWD)) set_p(P_MODE, S.cur.p[P_MODE] + ONE16);
}

/* ---------------------------------------------------------------- controls */
static void controls_poll(void)
{
    uint32_t m = ctl_poll(&ctl);
    int i;
    if (!m) return;
    for (i = 0; i < CTL_N; i++) {
        int id = -1, v;
        if (!(m & (1u << i))) continue;
        v = ctl_value(i);
        if (i == CTL_MASTER) { master_set(v); notice("master %d", v); continue; }
        if (i < 8) id = FADER_P[i];
        else if (i < 16) {
            int r = i - 8;
            if (U.screen != SCR_PAGE || r >= pg_n[U.page]) continue;
            id = PG_ROWS[U.page][r];
            if (U.asg_held) {            /* ASSIGN held: lock the row */
                U.asg_used = 1;
                if (id < P_COUNT) {
                    S.locks[id >> 3] ^= (uint8_t)(1u << (id & 7));
                    changed();
                    notice("%s %s", PI[id].label, locked(id) ? "locked" : "unlocked");
                }
                continue;
            }
            if (id >= P_COUNT) continue;
            if (PI[id].kind != PK_CONT) {
                int32_t nv = pfrom127(id, v);   /* switches / lists follow the knob's position */
                set_p(id, nv);
                show_p(id);
                continue;
            }
        } else id = REV_P[i - 16];
        if (id == P_MODE) continue;      /* (presets and modes stay on the jog) */
        set_p(id, pfrom127(id, v));
        show_p(id);
    }
}

static void leds(void)
{
    static uint32_t last;
    int i, latch = S.cur.p[P_KEYMODE] >> 16 == KEYMODE_LATCH;
    if (uptime_ms() - last < 30) return;
    last = uptime_ms();
    for (i = 0; i < 8; i++) {
        int on = U.rev_held ? (U.punch >> PUNCH_PAD[i] & 1) : ((latch ? U.latched : U.pads) >> i & 1);
        led_set(LED_REC1 + i, on ? LED_ON : U.rev_held ? LED_BLINK : LED_OFF);
    }
    led_set(LED_RECKEY, ef_rec_on() ? LED_BLINK : LED_OFF);
    led_set(LED_UNREDO, undo_ok ? LED_ON : LED_OFF);
    led_set(LED_ASSIGN, U.asg_held ? LED_ON : LED_OFF);
}

/* the CPU log (LOG=1 builds): what plays when it changes, a line a second */
static void log_poll(void)
{
    struct cpulog_app a;
    const ef_meter_t *m = ef_meter();
    char c[200];
    snprintf(c, sizeof c, "preset %s%s sample %s mode %d play %d freeze %d rec from %s in %d %s %s to fx %d lvl %d dry %d fx %s d%d",
             S.cur.name, S.edited ? "*" : "", S.cur.sample, (int)(S.cur.p[P_MODE] >> 16), E->play, E->freeze,
             REC_NAME[S.rec_src], U.in_on, IN_MODE_NAME[S.in_mode], IN_CH_NAME[S.in_ch], S.in_fx, S.in_db,
             S.in_dry ? S.in_dry - IN_DRY_0DB : -99, fx_on ? "on" : "off",
             dspfx.div);
    cpulog_context(c);
    a.app_us = app_us_tot;
    a.ld_mean = ld_pct;
    a.ld_worst = ld_max;
    a.grains = m->grains;
    a.max_grains = E->max_grains;
    a.shed = E->shed;
    a.in_on = U.in_on;
    ef_in_stats(&a.inx);
    memcpy(a.fxp, m->fx, sizeof a.fxp);
    cpulog_poll(&a);
}

static void idle(void)
{
    log_poll();
    controls_poll();
    leds();
    fx_poll();
    source_gc();
    cpu_guard();
    if (rec_buf && !ef_rec_on() && ef_rec_frames()) rec_stop();   /* full */
    input_update();
    if (U.browse >= 0 && uptime_ms() - U.browse_t > BROWSE_MS) {
        int i = U.browse;
        U.browse = -1;
        preset_load(i);
    }
    if (U.sess_dirty && uptime_ms() - U.changed > SAVE_MS) save_session();
    if (U.note[0] && uptime_ms() - U.note_t > 1500) {
        U.note[0] = 0;
        U.dirty = 1;
    }
}

/* ---------------------------------------------------------------- keys */
static void all_off(void)
{
    E->play = 0;
    notes_off();
    U.punch = 0;
    E->punch = 0;
    ef_listen(0, 0);
    notice("all off");
}

static int common_event(const struct panel_event *e)
{
    if (e->type != EV_JOG && e->code >= K_REC1 && e->code <= K_REC8) { pad_event(e); return 1; }
    if (e->type != EV_JOG && e->code == K_REVERB) {
        if (e->type == EV_PRESS) { U.rev_held = 1; U.rev_used = 0; }
        else if (e->type == EV_RELEASE) {
            U.rev_held = 0;
            U.punch &= (1u << PUNCH_FREEZE | 1u << PUNCH_REVERSE | 1u << PUNCH_OCT_UP | 1u << PUNCH_OCT_DOWN |
                        1u << PUNCH_STUTTER | 1u << PUNCH_HUSH | 1u << PUNCH_BLOOM | 1u << PUNCH_SHIMMER);
            E->punch = U.punch;
            if (!U.rev_used) open_page(PG_SPACE);
        }
        U.dirty = 1;
        return 1;
    }
    if (U.rev_held && (e->code == K_REW || e->code == K_FFWD || e->code == K_REPEAT) && e->type != EV_JOG) {
        uint32_t b = 1u << (e->code == K_REW ? PUNCH_TAPESTOP : e->code == K_FFWD ? PUNCH_SWEEP : PUNCH_THROW);
        if (e->type == EV_PRESS) { U.punch |= b; U.rev_used = 1; }
        else if (e->type == EV_RELEASE) U.punch &= ~b;
        E->punch = U.punch;
        return 1;
    }
    if (e->type != EV_JOG && e->code == K_ASSIGN) {
        if (e->type == EV_PRESS) { U.asg_held = 1; U.asg_used = 0; U.asg_t = uptime_ms(); }
        else if (e->type == EV_RELEASE) {
            U.asg_held = 0;
            if (!U.asg_used) do_random(uptime_ms() - U.asg_t > 600 || U.screen == SCR_HOME);
        }
        return 1;
    }
    if (e->type != EV_PRESS) return 0;
    switch (e->code) {
    case K_HOME:
        if (U.screen == SCR_HOME) preset_menu();
        U.screen = SCR_HOME;
        return 1;
    case K_F1: case K_F2: case K_F3: case K_F4: open_page(e->code - K_F1); return 1;
    case K_METRO:      open_page(PG_ORACLE); return 1;
    case K_TRACK_EDIT: open_page(PG_SAMPLE); return 1;
    case K_EQ:         open_page(PG_SPACE); return 1;
    case K_PLAY:
        E->play = !E->play;
        notice("drone %s", E->play ? "ON" : "off");
        return 1;
    case K_STOP:   all_off(); return 1;
    case K_REC:    rec_toggle(); return 1;
    case K_REPEAT:
        E->freeze = !E->freeze;
        notice("FREEZE %s", E->freeze ? "ON" : "off");
        return 1;
    case K_UNREDO:
        if (undo_ok) {
            preset_t t = S.cur;
            S.cur = undo_p;
            undo_p = t;
            push_all();
            source_load(S.cur.sample);
            changed();
            notice("undo");
        }
        return 1;
    case K_MENU:
        save_all();
        sys_menu();
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- system */
static void storage_back(void)
{
    audio_start(RATE, render_cb, 0);
    if (!sys_storage_ok()) return;
    save_all();
    save_presets();
}

static void power_off(void)
{
    audio_input_stop();
    if (ef_rec_on()) ef_rec_stop();
    save_session();
    cpulog_flush();
}

static void grains_label(char *b, int n) { snprintf(b, (size_t)n, "Grains max: %u", E->max_grains); }
static void grains_pick(void)
{
    static const char *const opt[] = { "8", "12", "16", "20", "24" };
    int i = ui_menu("Grains max (CPU)", opt, 5, (E->max_grains - 8) / 4);
    if (i < 0) return;
    E->max_grains = (uint8_t)(8 + 4 * i);
    S.max_grains = E->max_grains;
    changed();
}

void app_main(void)
{
    struct panel_event e;
    uint32_t last = 0;
    int i;
    E = ef_ctl();
    for (i = 0; i < PG_COUNT; i++) {
        for (pg_n[i] = 0; PG_ROWS[i][pg_n[i]] >= 0; pg_n[i]++)
            ;
        ui_list_init(&U.list[i], pg_n[i], 5);
    }
    U.browse = -1;
    U.seed = uptime_ms() * 2654435761u + 1u;
    memset(&S, 0, sizeof S);
    S.at = 0;
    S.max_grains = 16;
    factory_values(0, 0, S.cur.p);
    snprintf(S.cur.name, sizeof S.cur.name, "%s", FACTORY[0].name);
    snprintf(S.cur.sample, sizeof S.cur.sample, "%s", FACTORY[0].sample);
    load_files();
    ef_init();
    ef_emac_check();                     /* CHECK=1 builds: the EMAC loops on this chip (no fallback: a fault stops) */
    E->max_grains = S.max_grains >= 4 && S.max_grains <= EF_MAX_GRAINS ? S.max_grains : 16;
    if (S.rec_src >= REC_SRC_N) S.rec_src = REC_RESAMPLE;
    if (S.in_mode >= IN_MODE_N) S.in_mode = IN_JACK_LOW;
    if (S.in_ch < EF_IN_A || S.in_ch > EF_IN_AB) S.in_ch = EF_IN_AB;
    S.in_fx = S.in_fx != 0;
    if (S.in_db < IN_DB_OFF || S.in_db > IN_DB_MAX) S.in_db = 0;
    if (S.in_dry > IN_DRY_MAX) S.in_dry = IN_DRY_OFF;
    ef_in_gain(in_gain(S.in_db));
    ef_in_dry(in_dry_gain(S.in_dry));
    input_set();
    push_all();
    if (source_load(S.cur.sample)) source_load(FACTORY[0].sample);
    U.sess_dirty = 0;
    fx_mod = dspfx_add(efx_echofx, efx_echofx_end);
    ctl_sync(&ctl);
    master_set(ctl_value(CTL_MASTER));
    audio_post(post_cb, 0);
    cpulog_init();
    audio_start(RATE, render_cb, 0);
    sys_set_pad_handler(pad_event);
    sys_set_shutdown_hook(power_off);
    sys_add_app_item(grains_label, grains_pick);
    U.storage_gen = sys_storage_gen();
    U.dirty = 1;
    for (;;) {
        if (sys_storage_gen() != U.storage_gen) {        /* USB mode came and went */
            U.storage_gen = sys_storage_gen();
            storage_back();
            U.dirty = 1;
        }
        if (uptime_ms() - last >= DRAW_MS) {   /* (k2.1) only what changed: a key, or live_sig() at most every LIVE_MS */
            uint32_t g = live_sig();
            if (U.dirty || (g != U.sig && uptime_ms() - last >= LIVE_MS)) {
                redraw();
                U.sig = g;
                U.dirty = 0;
                last = uptime_ms();
            }
        }
        idle();
        if (!sys_get_event(&e, U.dirty ? 5 : 20))
            continue;
        U.dirty = 1;
        if (common_event(&e)) continue;
        if (U.screen == SCR_PAGE) page_event(&e);
        else home_event(&e);
    }
}
