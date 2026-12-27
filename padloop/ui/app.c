/* PADLOOP on the DP-008EX: the application (screens, panel, files), after the SP-404MKII (SP404.md: its options one by
 * one; MANUAL.md: the user's guide).  The engine is core/ (pl.h).  The logic works on the SP's buttons (spkeys.h):
 * which key of this panel each one is stands in keymap_dp008.c only.
 *
 *   faders 1-8  the bank's pad levels        PAN 1-8  the bank's pans, on a page its rows 1-8
 *   REV 1-3 / 4-6  BUS 1 / BUS 2 CTRL 1-3    REV 7, 8  the DSP effect's send and return     MASTER  output
 *
 * One task: the keys, the pads, the faders and the screens (a pad's hit comes with the other events; the screens of
 * their own read them through app_get, which plays it).  Other files: smpedit.c (START/END's tools), ptn.c (TR-REC,
 * QUANTIZE, chains, BOUNCE), efx.c (the effects' values), proj.c (the project, the samples).
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "audio.h"
#include "kfile.h"
#include "ctl.h"
#include "mempool.h"
#include "dspfx.h"
#include "fxui.h"
#include "spkeys.h"
#include "pl.h"
#include "bpmdet.h"
#include "seq.h"
#include "smp.h"
#include "wav.h"
#include "sfile.h"
#include "disk.h"
#include "bgimp.h"
#include "app.h"
#include "appi.h"
#include "cpulog.h"
#include "plsec.h"

#define PL_VERSION "2.0"
const char app_name[] = "PADLOOP " PL_VERSION;

/* skip back and looper seconds: the same memory at both rates (44.1 kHz: half the seconds of 22.05), of a pool of
 * ~5.9 MB */
#define SB_MAX    (PL_SR_HZ == 22050 ? 25 : 12)
#define SB_DEF    (PL_SR_HZ == 22050 ? 10 : 5)     /* MARK Function SBS Def (25 on the SP) */
#define SBL_MIN   SB_DEF                  /* SBS Long: 40 on the SP; here a setting (an extra) */
#define SBL_DEF   SB_MAX
#define LP_MAX    (PL_SR_HZ == 22050 ? 16 : 8)
#define LP_DEF    (PL_SR_HZ == 22050 ? 8 : 4)
#define SAVE_MS   3000
#define HEAD_MS   250                     /* an edited region still this long: its head made again */
#define DRAW_MS   60
#define LIVE_MS   120                     /* a value that moves by itself (load, bar, voices): its screen rate */
#define WAVE_W    128
#define PV_BYTES  (1u << 20)              /* the browser's preview: the WAV's first 1 MB (~0.25 s of reading) */
#define VEL       127                     /* a pad's hit: these pads are switches (velocity: 16 VELOCITY, TR-REC) */

/* ---------------------------------------------------------------- state */
static sess_t S;
/* SESSION.BIN: this unit's, not a project's: the SP's SYSTEM and PAD SETTING values */
static struct {
    uint32_t magic;
    uint8_t proj;
    uint8_t rev_type;                     /* SYSTEM Reverse Type: PL_REV_404 / PL_REV_303 */
    uint8_t mark_fn;                      /* SYSTEM MARK Function: MK_* */
    uint8_t mark_sbs;                     /* the skip-back SHIFT + VALUE comes back to: MK_SBS / MK_SBS_LONG */
    uint8_t click;                        /* CLICK Click Level 1..5; METRO VOL 0..5 is the same */
    uint8_t metro;                        /* Metronome:REC, Metronome:PTN: PL_METRO_* bits */
    uint8_t cnt_rec, cnt_ptn;             /* Count-In:REC, Count-In:PTN: CI_* */
    uint8_t atl;                          /* SYSTEM Auto Trig Level 1..10 */
    uint8_t end_snap;                     /* END Snap (START/END in the sampling standby) */
    uint8_t sbl_secs;                     /* SBS Long's seconds */
    uint8_t ptn_sx;                       /* PTN Change Mode: 0 MKII, 1 SX */
    uint8_t mfx_top;                      /* MFX TOP: MFX's effect at the start */
    uint8_t edit_direct;                  /* Edit Knob Mode: 0 Catch, 1 Direct */
    uint8_t efx_knob;                     /* EFX Knob Mode: 0 Catch, 1 Direct, 2 Manual */
    uint8_t load_proj;                    /* Load Project: 0 Last, n + 1 project n */
    uint8_t bpm_auto, bpm_rng;            /* BPM Auto Dtct, BPM Detect Rng (BPM_LO, BPM_HI) */
    uint8_t popup;                        /* Pop-up Time: 0 Normal, 1 Short, 2 OFF */
    uint8_t bank_mute;                    /* Bank Mute */
    uint8_t ngate, out_sh;                /* GAIN: Noise Gate 0..4, LINE OUT 0..2 */
} sess_file;
static const uint8_t BPM_LO[4] = { 100, 80, 70, 50 }, BPM_HI[4] = { 199, 159, 139, 99 };
#define SYS_MIN ((int)sizeof sess_file)  /* (new fields go at the end: a shorter file keeps the defaults past its own) */
enum { CI_OFF, CI_1, CI_2, CI_WAIT };
#define SESS_MAGIC 0x504C5332u            /* "PLS2" ("PLS1", the versions 1.x: its project only) */
enum { MK_SBS, MK_LOOPER, MK_SBS_LONG };
/* the sampling's modes: standby (and the take) for REC, RESAMPLE; skip-back's waveform, its pad choice */
enum { ST_NONE, ST_REC, ST_RESAMPLE, ST_PTN, ST_SB_VIEW, ST_SB_PICK };   /* ST_PTN: a new pattern's, no take */
enum { MD_NONE, MD_VEL16 };               /* a pad mode over the sample mode (EXIT ends it) */

enum { SCR_HOME, SCR_PAGE };
/* the SP's screens as lists: PITCH/SPEED, ENVELOPE, START/END, the looper, PATTERN EDIT, RECORD SETTING (a
 * pattern's), the sampling's and the input's settings, the bus effect, the DSP effect */
enum { PG_PITCH, PG_ENV, PG_EDIT, PG_LOOPER, PG_PATTERN, PG_RECSET, PG_SAMPLE, PG_FX, PG_DSP, PG_STBY, PG_GROOVE, PG_COUNT };
static const char *const PG_NAME[PG_COUNT] = { "PITCH", "ENVELOP", "STR/END", "LOOPER", "PTN EDT", "REC SET", "INPUT",
                                               "FX", "DSP", "REC", "GROOVE" };

enum {
    R_VOL, R_PAN, R_PITCH, R_FINE, R_SPEED, R_SYNC, R_BPM, R_BUS, R_SCALE, R_ROOT, R_OCT,
    R_START, R_LOOPPT, R_END, R_ZOOM,
    R_GATE, R_LOOP, R_REV, R_ONESHOT, R_MGRP, R_ATT, R_HOLD, R_REL, R_FIXVEL,
    R_VINYL, R_VARI, R_HUM, R_GRATE, R_GROOVE,
    R_LPLEN, R_LPTRIG, R_LPSRC, R_LPBPM, R_LPBUS, R_LPREC, R_LPFB, R_LPMAX,
    R_PATSEL, R_TEMPO, R_BARS, R_TSIG, R_QZ, R_SHUF, R_METVOL, R_LSTART, R_PLEN, R_STR, R_RECMODE,
    R_RECCH, R_RECMAX, R_EXTBUS, R_EXTLVL, R_RECLEN, R_RTSIG, R_RECSRC, R_INPAN, R_INMODE,
    R_FXP1, R_FXP2, R_FXP3, R_SEND, R_RET, R_DFX, R_N
};
#define RF_JOG 1                          /* the dial only: a knob selects the row (a choice that jumps, or memory) */
#define RF_PAD 2                          /* the selected pad's */
static const struct { char name[11]; int16_t min, max; uint8_t f; } RD[R_N] = {
    [R_VOL] = { "VOLUME", 0, 127, RF_PAD },       [R_PAN] = { "PAN", PL_PAN_ML, PL_PAN_MR, RF_PAD },
    [R_PITCH] = { "PITCH", -12, 12, RF_PAD },     [R_FINE] = { "FINE", -100, 100, RF_PAD },
    [R_SPEED] = { "SPEED", 50, 150, RF_PAD },     [R_SYNC] = { "BPM SYNC", 0, 1, RF_PAD },
    [R_BPM] = { "BPM", 0, 20000, RF_PAD },         [R_BUS] = { "BUS", 0, 2, RF_PAD },
    [R_SCALE] = { "scale", 0, 6, 0 },             [R_ROOT] = { "root", 0, 11, 0 },
    [R_OCT] = { "octave", -2, 2, 0 },
    [R_START] = { "START", 0, 0, RF_PAD },        [R_LOOPPT] = { "LOOP", 0, 0, RF_PAD },
    [R_END] = { "END", 0, 0, RF_PAD },            [R_ZOOM] = { "ZOOM", 0, 10, RF_JOG },
    [R_GATE] = { "GATE", 0, 1, RF_PAD },          [R_LOOP] = { "LOOP", 0, 2, RF_PAD },
    [R_REV] = { "REVERSE", 0, 1, RF_PAD },        [R_ONESHOT] = { "one-shot", 0, 1, RF_PAD },
    [R_MGRP] = { "MUTE GRP", 0, PL_MGRP, RF_PAD }, [R_ATT] = { "ATTACK", 0, 127, RF_PAD },
    [R_HOLD] = { "HOLD", 1, 100, RF_PAD },        [R_REL] = { "RELEASE", 0, 127, RF_PAD },
    [R_FIXVEL] = { "FIXED VEL", 0, 1, RF_PAD },
    [R_VINYL] = { "VINYL MODE", 0, 1, RF_PAD },   [R_VARI] = { "VARI MODE", 0, 2, RF_PAD },
    [R_HUM] = { "Humanize", 0, 3, RF_PAD },       [R_GRATE] = { "Rate", 1, 15, RF_PAD },
    [R_GROOVE] = { "Groove", 0, 8, RF_PAD },
    [R_LPLEN] = { "MEAS", 0, 4, 0 },              [R_LPTRIG] = { "AUTO TRIG", 0, 1, 0 },
    [R_LPSRC] = { "ROUTING", 0, 1, 0 },           [R_LPBPM] = { "BPM", 400, 2000, 0 },
    [R_LPBUS] = { "BUS", 0, 3, 0 },               [R_LPREC] = { "Rec Level", 0, 127, 0 },
    [R_LPFB] = { "Feedback", 0, 100, 0 },         [R_LPMAX] = { "max time", 2, LP_MAX, RF_JOG },
    [R_PATSEL] = { "pattern", 0, PL_NPAT - 1, RF_JOG }, [R_TEMPO] = { "BPM", 400, 2000, 0 },
    [R_BARS] = { "LENGTH", 1, 64, 0 },            [R_TSIG] = { "TIME SIGN", 1, 7, 0 },
    [R_QZ] = { "QTZ", 0, QZ_N - 1, 0 },           [R_SHUF] = { "SHFL RATE", -50, 50, 0 },
    [R_METVOL] = { "METRO VOL", 0, 5, 0 },        [R_LSTART] = { "LOOP START", 1, 64, 0 },
    [R_PLEN] = { "LENGTH", 0, 6, 0 },             [R_STR] = { "STRENGTH", 0, 100, 0 },
    [R_RECMODE] = { "REC MODE", 0, 1, 0 },
    [R_RECLEN] = { "LENGTH", 1, REC_INF, 0 },     [R_RTSIG] = { "TIME SIGN", 1, 7, 0 },
    [R_RECSRC] = { "ROUTING", 0, 1, 0 },          [R_INPAN] = { "PAN", -50, 50, 0 },
    [R_RECCH] = { "channels", 0, 3, 0 },          [R_INMODE] = { "INPUT", 0, IN_MODE_N - 1, RF_JOG },
    [R_RECMAX] = { "rec max", 4, 240, RF_JOG },
    [R_EXTBUS] = { "ext bus", 0, 2, 0 },          [R_EXTLVL] = { "LEVEL", 0, 127, 0 },
    [R_FXP1] = { "", 0, 0, 0 },                   [R_FXP2] = { "", 0, 0, 0 },
    [R_FXP3] = { "", 0, 0, 0 },
    [R_SEND] = { "dsp send", 0, 127, 0 },         [R_RET] = { "dsp return", 0, 127, 0 },
    [R_DFX] = { "dsp effect", 0, 0, RF_JOG },
};
/* the PAN knobs take a page's first 8 rows */
#define PG_MAXROWS 10
static const int8_t PG_ROWS[PG_COUNT][PG_MAXROWS + 1] = {
    { R_SPEED, R_PITCH, R_FINE, R_VOL, R_PAN, R_BPM, R_VINYL, R_VARI, R_FIXVEL, R_BUS, -1 },   /* (BUS: an extra) */
    { R_ATT, R_HOLD, R_REL, -1 },
    { R_START, R_LOOPPT, R_END, R_ZOOM, -1 },
    { R_LPLEN, R_LPTRIG, R_LPBPM, R_LPBUS, R_LPSRC, R_LPREC, R_LPFB, R_METVOL, R_LPMAX, -1 },
    { R_PATSEL, R_TEMPO, R_LSTART, R_PLEN, -1 },
    { R_TEMPO, R_BARS, R_STR, R_SHUF, R_TSIG, R_METVOL, R_QZ, R_RECMODE, -1 },
    { R_TEMPO, R_RECSRC, R_INPAN, R_EXTLVL, R_INMODE, R_RECCH, R_EXTBUS, R_RECMAX, -1 },
    { R_FXP1, R_FXP2, R_FXP3, -1 },       /* (CTRL 1-3, or the sub-parameters: fx_sub) */
    { R_DFX, R_SEND, R_RET, -1 },         /* (VALUE pressed: the kernel's editor, fxui.h) */
    { R_RECLEN, R_RTSIG, R_TEMPO, R_EXTLVL, R_RECCH, -1 },   /* (the last: REC's only) */
    { R_HUM, R_GRATE, R_GROOVE, -1 },
};
static int pg_n[PG_COUNT];

static int pg_rows(int pg);
static int pg_high(int pg) { return pg == PG_EDIT ? 3 : pg == PG_STBY ? 4 : 5; }   /* a page's rows on the screen */
static int pg_row(int pg, int i) { return PG_ROWS[pg][i]; }

/* CHROMATIC's scales in the SP's order (VALUE press), then the chromatic one (an extra) */
static const char *const SCALE_NAME[7] = { "Major", "minor", "Dorian", "Phrygian", "maj penta", "min penta", "chromatic" };
static const uint8_t SCALE_LEN[7] = { 7, 7, 7, 7, 5, 5, 12 };
static const uint8_t SCALE[7][12] = {
    { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 }, { 0, 2, 3, 5, 7, 9, 10 }, { 0, 1, 3, 5, 7, 8, 10 },
    { 0, 2, 4, 7, 9 }, { 0, 3, 5, 7, 10 }, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 },
};
static const char *const NOTE_NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char *const BUS_NAME[3] = { "BUS 1", "BUS 2", "DRY" };
static const char *const LOOP_NAME[3] = { "OFF", "ON", "PING-PONG" };
static const char *const CHROM_NAME[3] = { "LEGATO", "MONO", "POLY" };
static const char *const CNTIN_NAME[4] = { "OFF", "1MEAS", "2MEAS", "WAIT" };
static const char *const MARK_NAME[3] = { "SBS Def", "Looper", "SBS Long" };
static const char *const LPBUS_NAME[4] = { "DRY", "BUS1", "BUS2", "LOOPER" };
static const char *const GROOVE_NAME[9] = { "Off", "8<", "8<<", "8>", "8>>", "16<", "16<<", "16>", "16>>" };
static const char *const CH_NAME[4] = { "STEREO", "A", "B", "MONO A+B" };   /* PL_IN_* */
static const char *const IN_MODE_NAME[IN_MODE_N] = { "line low", "line mid", "line high", "mic low", "mic high" };
static const int8_t IN_MODE[IN_MODE_N] = { AUDIO_IN_LINE_LOW, AUDIO_IN_LINE_MID, AUDIO_IN_LINE_HIGH, AUDIO_IN_MIC_LOW,
                                           AUDIO_IN_MIC_HIGH };
static const char *const LPLEN_NAME[5] = { "Free", "1", "2", "4", "8" };
static const char *const LP_ST[6] = { "off", "armed", "rec", "play", "dub", "stop" };
static const int16_t TRIG_LVL[11] = { 0, 150, 300, 600, 1000, 1600, 2500, 4000, 6000, 9000, 13000 };   /* -47 .. -8 dBFS */

/* ROLL's intervals (PL_ROLL_DIV's indices) from the longest to the shortest: ROLL + VALUE moves along it */
static const uint8_t ROLL_BY_LEN[PL_NROLL] = { 0, 1, 5, 2, 6, 3, 7, 4, 8 };   /* 96 48 32 24 16 12 8 6 4 ticks */

static struct {
    int screen, page;
    struct ui_list list[PG_COUNT];
    volatile int dirty;
    int sess_dirty;
    uint32_t changed;
    char note[TEXT_COLS + 1];
    uint32_t note_t;
    /* the SP's buttons held; _used: it took part in a combination, so its own action (at its release) is not done */
    volatile uint8_t shift, shift_used, roll_held, roll_used, val_held, val_used, remain_held, remain_used;
    volatile uint8_t hold_held, exit_held, exit_used, del_held, del_used, copy_held, copy_used, rev_down;
    uint8_t bus_held, bus_used, hi_held, hi_used;   /* BUS FX (+ pads 1-5: DIRECT FX), the soft keys' page key */
    int8_t fx_pad[PL_PADS];               /* the effect button (SP_FX1 ..) a held pad is, -1 none */
    volatile uint8_t mode;                /* MD_* */
    volatile uint8_t mute_latch;          /* SHIFT + REVERSE kept down (Pad MUTE): pads mute until EXIT */
    volatile int8_t sc_req;               /* SHIFT + pad n (0..15) for the UI task to do; -1 none */
    volatile int16_t bus_req;             /* REMAIN + pad: that pad + 1, its bus for the UI task to change */
    volatile uint8_t held;                /* pads held (this bank's bits; the pad handler's) */
    volatile uint8_t held_pad[8];         /* what each held pad started (pad, or 0xff: nothing to let go) */
    uint8_t ptn_erase, mute_er, purge;    /* a pattern recording: DEL erases (hits, mute motions); a last sweep */
    uint8_t mot_rec;                      /* EFX MOTION REC */
    volatile uint8_t er_pad[PL_PADS];     /* the pad a held one erases + 1 */
    volatile struct { uint8_t pad, on; uint16_t tick; } mq[16];   /* PAD MUTE MOTION: the pad handler's */
    volatile uint8_t mq_w, mq_r;
    uint32_t mute_keep[(PL_NPAD + 31) / 32];   /* the mutes before Pad MUTE was kept down */
    volatile uint8_t chain_req;           /* HOLD + pad: PATTERN CHAIN n */
    uint8_t own_leds;                     /* a screen of its own lights the pads */
    int8_t ask_proj;                      /* ask_pad: UP / DOWN pick a project (-1: no) */
    uint8_t fx_lock, fx_sub;              /* the effect's screen: kept (REMAIN + its button); its sub-parameters */
    uint8_t fx_scr, fx_pg;                /* ... the screen it came over */
    uint32_t fx_t;                        /* ... its last use: it goes 3 s after */
    uint8_t mfx_sel;                      /* MFX held: an effect was picked, it is on when MFX is let go */
    volatile uint8_t mfx_pg, mfx_req;     /* ... + DJFX LOOPER / ISOLATOR: #17.. / #33..; the pad's effect + 1 */
    uint32_t mark_t;                      /* SHIFT + MARK held since (3 s: SAVE EFX PARAMETER) */
    uint8_t zoom, zoom_row, edit_lock;    /* START/END: 1 / 2^zoom of the sample, around the point last moved; REMAIN */
    uint8_t mark_end;                     /* ... MARK while it plays: the next one is the end */
    uint8_t endpv;                        /* ... ROLL held: the seconds before the end play (the pad borrowed) */
    uint32_t endpv_a, endpv_l;
    volatile int8_t held_note[8];         /* CHROMATIC: the note it started */
    volatile uint8_t rolled;              /* bit k: held pad k rolls (ROLL held when it was hit) */
    volatile uint8_t recent[4];           /* the last pads hit, newest first (0xff none): ROLL alone rolls them */
    uint8_t roll_latch, roll_pads[PL_ROLLS], roll_cur;   /* ROLL on (alone); its pads; the interval now */
    uint8_t live, paused, ext_mom, grab, grab_type, grab_on, grab_b, from_bar;
    uint32_t remain_t, exit_t[4];
    volatile uint8_t stby;                /* ST_* */
    volatile int16_t stby_pad;            /* the pad picked to take the sample, -1 none yet */
    volatile int16_t stby_hit;            /* the pad handler: an empty pad pressed (+ 1) to be picked, for the UI */
    volatile uint8_t stby_stop;           /* ... the pad that records pressed: the take ends */
    uint32_t rearm_t;                     /* a waiting take's settings changed then: it is opened again */
    volatile uint8_t pitch_held;          /* the looper: PITCH/SPEED held, + a pad: the pad's tempo */
    volatile int16_t lp_hit;              /* ... that pad + 1, for the UI */
    uint16_t lp_bpm10;                    /* the tempo the loop was recorded at */
    volatile int16_t hit, hit_pat;        /* the pad handler's last selection (pad + 1, pattern + 1; 0 none): the UI
                                           * applies it (hits_apply), so a menu's pad stays the one it opened on */
    volatile uint8_t asking;              /* ask_pad waits: a hit answers (ask_hit), it neither plays nor selects */
    volatile int8_t ask_hit;
    uint8_t master;
    uint8_t proj;
    uint32_t storage_gen;
    uint8_t in_on;
    int32_t in_pk[2];                     /* the screen's input meters, A and B (held, falling) */
    uint8_t heads;                        /* a pad's region moved: its head (streamed) to make again */
    uint32_t sig, ld_show, ld_t;          /* live_sig() at the last redraw; the load the title shows, when taken */
    uint8_t fader[CTL_MASTER];            /* the faders' and knobs' positions last seen (ctl.h's numbers) */
    uint32_t caught;                      /* bit i: control i drives its target (it passed the value) */
} U = { .edit_lock = 1, .ask_proj = -1, .sc_req = -1, .stby_pad = -1, .recent = { 0xff, 0xff, 0xff, 0xff } };

static struct ctl_state ctls;
static pl_ctl_t *E;
#define CT_PAGE 0x0000ff00u               /* U.caught: the PAN knobs (pans, a page's rows), the REV ones (effects) */
#define CT_FX   0x003f0000u
/* the open slot's PROJECT.BIN was not read (another build's, a read error: proj_load -2 .. -4): never saved over by
 * itself, since a save cleans the folder of every S####.WAV no pad uses (proj.c clean), here all of that project's
 * samples.  "save as" another slot or "new project" (asked) leave it; loading it again reads it again */
static uint8_t proj_foreign;

/* the sequencer's memory: the pool */
void *seq_mem(uint32_t bytes) { return pool_alloc(bytes); }
void seq_mem_free(void *p) { pool_free(p); }

/* ---------------------------------------------------------------- the log (LOG=1), notices */
static void idle(void);
static void pad_event(const struct panel_event *e);
void elog(const char *fmt, ...)
{
#ifdef PL_CPULOG
    char b[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    cpulog_event(b);
#else
    (void)fmt;
#endif
}

void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void notice(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(U.note, sizeof U.note, fmt, ap);
    va_end(ap);
    if (sess_file.popup == 2) U.note[0] = 0;   /* Pop-up Time OFF */
    U.note_t = uptime_ms();
    U.dirty = 1;
}

static void note_expire(void)
{
    if (!U.note[0] || uptime_ms() - U.note_t <= (sess_file.popup ? 700u : 1500u)) return;
    U.note[0] = 0;
    U.dirty = 1;
}
void changed(void)
{
    U.sess_dirty = 1;
    U.changed = uptime_ms();
    U.dirty = 1;
}

pl_pad_t *P(void) { return pl_pad(S.sel); }
void pad_label(char *b, int n, int pad) { snprintf(b, (size_t)n, "%c%d", 'A' + pad / PL_PADS, pad % PL_PADS + 1); }

/* ---------------------------------------------------------------- the engine's settings */
static int32_t lvl_q15(int v) { return (int32_t)((uint32_t)v * (uint32_t)v * 32767u / (127u * 127u)); }   /* a square law */
static int32_t pct_q15(int v) { return v * 32767 / 100; }

/* the base tempo (patterns, BPM SYNC, the metronome, sampling): TEMPO SEL's, the project's or the bank's */
static int tempo_now(void) { return S.tempo_sel ? S.bank_bpm10[S.bank % PL_BANKS] : S.bpm10; }
static void tempo_put(int v)
{
    if (S.tempo_sel) S.bank_bpm10[S.bank % PL_BANKS] = (uint16_t)v;
    else S.bpm10 = (uint16_t)v;
}

static void pad_bpm(pl_pad_t *p, uint32_t bpm100)   /* its tempo x 100 (0: none) */
{
    p->bpm10 = (uint16_t)(bpm100 / 10u);
    p->bpm_c = (uint8_t)(bpm100 % 10u);
}

static void motion_push(void)             /* what of the motions plays */
{
    E->motion = (uint8_t)((S.mot_off ? 0 : PL_MOT_FX) | (U.mute_latch ? PL_MOT_MUTE : 0) | (E->motion & PL_MOT_FXERASE));
}

static void push_all(void)
{
    E->bpm10 = (uint16_t)tempo_now();
    E->roll_div = S.roll_div;
    efx_push_all();
    E->send = lvl_q15(S.send);
    E->fx_insert = dspfx_send_mode() == 4;
    E->ext_on = S.ext_on || U.stby == ST_REC;   /* (sampling: the input heard, whatever EXT SOURCE is) */
    E->in_pan = S.in_pan;
    E->lp_rate = S.lp_rate;
    E->ext_bus = S.ext_bus;
    E->ext_ch = S.rec_ch;                 /* (what is heard is what a take gets) */
    E->ext_gain = lvl_q15(S.ext_lvl);
    E->metro = sess_file.metro;
    E->metro_vol = sess_file.click;
    E->max_voices = S.max_voices;
    E->trig_lvl = TRIG_LVL[sess_file.atl <= 10 ? sess_file.atl : 3];
    E->sb_gate = 1;
    E->rev_type = sess_file.rev_type;
    E->ptn_sx = sess_file.ptn_sx;
    E->bank_mute = sess_file.bank_mute;
    E->ngate = sess_file.ngate;
    E->out_sh = sess_file.out_sh;
    motion_push();
    {
        int b;
        for (b = 0; b < PL_BANKS; b++) E->bank_vol[b] = S.bank_vol[b];
        pl_pad_changed();                 /* (the voices take the banks' volume again) */
    }
    dspfx_return(S.ret);
    pl_loop_param(32767, S.lp_rec * 32767 / 127, pct_q15(S.lp_fb), S.lp_src ? PL_SRC_INPUT : PL_SRC_MIX);
}

static void sess_defaults(void)
{
    int b;
    memset(&S, 0, sizeof S);
    S.rec_ch = PL_IN_STEREO;
    S.rec_secs = 30;
    S.lp_rec = 127;
    S.lp_fb = 100;
    S.lp_secs = LP_DEF;
    S.qz = QZ_16;
    efx_defaults();
    S.ret = 100;
    S.ext_bus = PL_DRY;
    S.ext_lvl = 100;
    S.max_voices = 16;
    S.roll_div = 2;
    S.bpm10 = 1200;
    for (b = 0; b < PL_BANKS; b++) S.bank_vol[b] = 127;
    S.chrom = PL_CH_POLY;
    S.rec_len = REC_INF;
    S.rec_tsig = 4;
    S.lp_rate = 1000;
    for (b = 0; b < PL_BANKS; b++) S.bank_bpm10[b] = 1200;
}

static void sys_defaults(void)            /* SESSION.BIN's */
{
    memset(&sess_file, 0, sizeof sess_file);
    sess_file.click = 3;
    sess_file.metro = PL_METRO_REC | PL_METRO_PTN;
    sess_file.cnt_ptn = CI_1;
    sess_file.atl = 3;
    sess_file.sbl_secs = SBL_DEF;
    sess_file.mfx_top = MFX_SCATTER;
    sess_file.bpm_rng = 1;
}

static void sys_check(void)
{
    if (sess_file.rev_type != PL_REV_303) sess_file.rev_type = PL_REV_404;
    if (sess_file.mark_fn > MK_SBS_LONG) sess_file.mark_fn = MK_SBS;
    if (sess_file.mark_sbs != MK_SBS_LONG) sess_file.mark_sbs = MK_SBS;
    if (sess_file.click > 5) sess_file.click = 3;
    sess_file.metro &= PL_METRO_REC | PL_METRO_PTN;
    if (sess_file.cnt_rec > CI_WAIT) sess_file.cnt_rec = CI_OFF;
    if (sess_file.cnt_ptn > CI_WAIT) sess_file.cnt_ptn = CI_1;
    if (sess_file.atl < 1 || sess_file.atl > 10) sess_file.atl = 3;
    sess_file.end_snap = sess_file.end_snap != 0;
    sess_file.ptn_sx = sess_file.ptn_sx != 0;
    sess_file.edit_direct &= 1;
    sess_file.bpm_auto &= 1;
    sess_file.bank_mute &= 1;
    sess_file.bpm_rng &= 3;
    if (sess_file.efx_knob > 2) sess_file.efx_knob = 0;
    if (sess_file.load_proj > NPROJ) sess_file.load_proj = 0;
    if (sess_file.popup > 2) sess_file.popup = 0;
    if (sess_file.ngate > 4) sess_file.ngate = 0;
    if (sess_file.out_sh > 2) sess_file.out_sh = 0;
    {
        const uint8_t *l;
        int n, i;
        l = mfx_list_direct(&n);
        for (i = 5; i < n && l[i] != sess_file.mfx_top; i++) ;
        if (i >= n) sess_file.mfx_top = MFX_SCATTER;
    }
    if (sess_file.sbl_secs < SBL_MIN || sess_file.sbl_secs > SB_MAX) sess_file.sbl_secs = SBL_DEF;
}

static void sess_check(void)              /* a loaded project's values inside their ranges */
{
    int r;
    if (S.bank >= PL_BANKS) S.bank = 0;
    if (S.sel >= PL_NPAD) S.sel = 0;
    if (S.pat >= PL_NPAT) S.pat = 0;
    if (S.padmode > PM_CHROM) S.padmode = PM_SAMPLE;
    if (S.bpm10 < 400 || S.bpm10 > 2000) S.bpm10 = 1200;
    efx_check();
    if (S.max_voices < 4 || S.max_voices > PL_VOICES) S.max_voices = 16;
    if (S.roll_div >= PL_NROLL) S.roll_div = 2;
    S.rec_ch &= 3;
    if (S.in_mode >= IN_MODE_N) S.in_mode = 0;
    if (S.rec_secs < 4 || S.rec_secs > 240) S.rec_secs = 30;
    if (S.lp_secs < 2 || S.lp_secs > LP_MAX) S.lp_secs = LP_DEF;
    if (S.ret > 127) S.ret = 100;
    S.fxbus &= 1;
    if (S.rec_len < 1 || S.rec_len > REC_INF) S.rec_len = REC_INF;
    if (S.rec_tsig < 1 || S.rec_tsig > 7) S.rec_tsig = 4;
    if (S.in_pan < -50 || S.in_pan > 50) S.in_pan = 0;
    if (S.lp_rec > 127) S.lp_rec = 127;
    if (S.lp_rate < 10 || S.lp_rate > 1990) S.lp_rate = 1000;
    S.rec_src = S.rec_src != 0;
    S.lp_bus = S.lp_bus != 0;
    S.tempo_sel = S.tempo_sel != 0;
    if (S.chrom > PL_CH_POLY) S.chrom = PL_CH_POLY;
    if (S.chrom_ofs < -24 || S.chrom_ofs > 24) S.chrom_ofs = 0;
    for (r = 0; r < PL_BANKS; r++) {
        int k;
        if (S.bank_vol[r] > 127) S.bank_vol[r] = 127;
        if (S.bank_bpm10[r] < 400 || S.bank_bpm10[r] > 2000) S.bank_bpm10[r] = 1200;
        for (k = 0; k < 4; k++) if (S.plink[r][k] > PL_NPAD) S.plink[r][k] = 0;
    }
    S.protect &= (1u << PL_BANKS) - 1u;
}

/* ---------------------------------------------------------------- the audio callbacks, the CPU guard */
/* the callbacks run every block: in SRAM, their figures too; timed by TIMER0 (prof_t: one bus read, 8.75 MHz, not
 * cpu_us's call into the SDRAM with the interrupts masked) */
static volatile uint32_t ld_t PL_FAST, ld_frames PL_FAST, ld_tmax PL_FAST, ld_fmax PL_FAST, ld_pct PL_FAST, ld_max PL_FAST;
static volatile uint32_t ld_windows PL_FAST, app_us_tot PL_FAST;
static volatile uint16_t ld_blk_t PL_FAST;
static volatile uint16_t offline PL_FAST;  /* BOUNCE: the UI task renders, the callbacks give silence */
static uint32_t xr_seen, xr_count;

static PL_HOT int render_cb(int32_t *lr, int32_t *send, uint32_t frames, void *ctx)
{
    uint16_t t0 = prof_t();
    int snd;
    (void)ctx;
    if (offline) return 0;
    snd = pl_render(lr, send, frames);    /* (k2.1) 0: silence, nothing written (audio.h) */
    ld_blk_t = (uint16_t)(prof_t() - t0);
    return snd;
}

static PL_HOT int post_cb(int32_t *lr, uint32_t *out, uint32_t frames, int sound, void *ctx)
{
    uint16_t t0 = prof_t();
    uint32_t t;
    (void)ctx;
    if (offline) return 0;
    sound = pl_post(lr, out, frames, sound);   /* (k2.2) AUDIO_PACKED: the converter's words written by its last loop */
    /* (k2.1) TIMER0 counts (8.75 MHz) summed, the worst call by counts / frames (no division): to us and % once a
     * window, not two divisions a call */
    t = (uint32_t)ld_blk_t + (uint16_t)(prof_t() - t0);
    ld_t += t;
    if (!ld_fmax || t * ld_fmax > ld_tmax * frames) {
        ld_tmax = t;
        ld_fmax = frames;
    }
    if ((ld_frames += frames) >= RATE / 5) {
        uint32_t us = ld_t * 4u / 35u;
        app_us_tot += us;
        ld_pct = us * 100u / (ld_frames * 10000u / (RATE / 100));
        ld_max = ld_tmax * 4u / 35u * (RATE / 100u) / (ld_fmax * 100u);
        ld_t = ld_frames = ld_tmax = ld_fmax = 0;
        ld_windows++;
    }
    return sound;
}

static void master_set(int v)
{
    U.master = (uint8_t)v;
    E->master = lvl_q15(v);
}

/* every 200 ms window, on the worst block (the drop-outs are single blocks): a voice less over 90 % worst or
 * 75 % mean, two over 100 % or after a drop-out; back one by one under 75 % worst and 60 % mean (PORTING.md) */
static void cpu_guard(void)
{
    static uint32_t seen;
    static uint8_t over;                  /* windows over 100 % with every voice it may take gone */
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
    if (k == 2 && E->shed + 4u >= E->max_voices) {   /* no voice left to take: it is the effects (two of the heavy ones) */
        if (over < 3 && ++over == 3) notice("CPU: EFX too heavy");
    } else if (k < 2) over = 0;
    while (k-- && E->shed + 4u < E->max_voices) E->shed++;
    if (mx < 75 && mean < 60 && E->shed) E->shed--;
}

/* ---------------------------------------------------------------- the effects' memory */
/* an effect with a delay line, a loop or a grain buffer asks for it (pl_fx_need, core/mfxcf.c): given here from the
 * pool, and taken back a while after it needs none; with no room it plays dry and the screen says so */
static void fxmem_poll(void)
{
    static void *mem[MFX_NI];
    static uint32_t t[MFX_NI], idle_t[MFX_NI], told[MFX_NI];
    uint32_t now = uptime_ms();
    int k;
    for (k = 0; k < MFX_NI; k++) {
        uint32_t need = pl_fx_need(k), have = pl_fx_have(k);
        if (need) idle_t[k] = now;
        if (need <= have && (need || !have || now - idle_t[k] < 5000u)) { told[k] = 0; continue; }
        if (need > have && told[k] == need && now - t[k] < 1000u) continue;   /* (no room: another try a second on) */
        t[k] = now;
        if (have) {
            pl_fx_mem(k, 0, 0);           /* (returns once the render is done with it) */
            pool_free(mem[k]);
            mem[k] = 0;
        }
        if (!need) continue;
        if ((mem[k] = pool_alloc(need))) { pl_fx_mem(k, mem[k], need); told[k] = 0; }
        else if (told[k] != need) {
            told[k] = need;
            elog("effect %d: no room for %u bytes (free %u)", k, (unsigned)need, (unsigned)pool_free_bytes());
            notice("%.10s: no memory", mfx_name(E->fx_type[k]));
        }
    }
}

/* ---------------------------------------------------------------- the input */
static PL_HOT void input_cb(const int32_t *lr, uint32_t n, void *ctx)
{
    (void)ctx;
    pl_input(lr, n);
}

static void input_set(void)               /* INPUT: line or the built-in mics, their gain */
{
    if (audio_input_source(IN_MODE[S.in_mode], IN_MODE[S.in_mode]))
        notice("input: codec error");
}

#define REC_RING (1u << 16)               /* a take's ring, frames: ~1.5 s ahead of the card (256 KB stereo) */
static int16_t *rec_buf;                  /* the ring while a take runs (the disk task writes it to its file) */
static int rec_from = -1;                 /* a take runs: RS_INPUT / RS_RESAMPLE; -1 none */
static uint8_t rec_pad, rec_src;          /* rec_src: PL_SRC_*, what it records */
static uint16_t rec_bpm10;                /* the tempo it is recorded at (the sample's) */
static char rec_file[16];

/* the input runs while a take uses it, while it is heard (EXT SOURCE), while the looper records it, and on the
 * SAMPLE page (its meter) */
static void input_update(void)
{
    int feed = S.ext_on || S.lp_src || U.stby == ST_REC;
    int want = (rec_from >= 0 && (rec_src == PL_SRC_INPUT || U.stby == ST_REC)) || feed ||
               pl_seq_recording() == 3 || (U.screen == SCR_PAGE && U.page == PG_SAMPLE);
    if (!want) pl_in_feed(0);
    if (want != U.in_on) {
        U.in_on = (uint8_t)want;
        U.in_pk[0] = U.in_pk[1] = 0;
        if (want) audio_input_start(input_cb, 0);
        else audio_input_stop();
    }
    if (want) pl_in_feed(feed);
}

/* ---------------------------------------------------------------- memory: skip-back, the looper */
static int16_t *sb_ring, *lp_buf, *lp_undo;
static void ctl_reset(void);
static void sess_save(void);

static uint32_t sb_frames;                /* the ring's */

static void skipback_alloc(void)          /* by MARK Function: SBS Def's, or SBS Long's.  With the looper it goes on as it
                                           * was; another size takes over what the last one held */
{
    int fn = sess_file.mark_fn == MK_LOOPER ? sess_file.mark_sbs : sess_file.mark_fn;
    uint32_t fr = (fn == MK_SBS_LONG ? sess_file.sbl_secs : SB_DEF) * (uint32_t)RATE / PL_BLK * PL_BLK, n = 0;
    int16_t *old = sb_ring, *nr;
    if (old && fr == sb_frames) return;   /* (as it is: what it holds stays) */
    nr = (int16_t *)pool_alloc(fr * 4u);
    if (nr && old) {
        uint32_t at, len, k;
        const int16_t *r = pl_sb_hold(fr, &at, &n, &len);
        if (r && n) {
            at = (at + n % PL_BLK) % len; /* (whole blocks: the oldest frames go) */
            n -= n % PL_BLK;
            k = n < len - at ? n : len - at;
            memcpy(nr, r + 2u * at, k * 4u);
            memcpy(nr + 2u * k, r, (n - k) * 4u);
        }
    }
    pl_sb_set(0, 0, 0);                   /* (the render is done with the old one) */
    pl_sb_release();
    if (old) pool_free(old);
    if (!nr) nr = (int16_t *)pool_alloc(fr * 4u);   /* (no room for both: empty) */
    sb_ring = nr;
    sb_frames = nr ? fr : 0;
    if (!nr) { notice("skip back: no memory"); return; }
    pl_sb_set(nr, fr, n);
}

static int looper_alloc(void)
{
    uint32_t fr = (uint32_t)S.lp_secs * RATE;
    pl_loop_info_t li;
    pl_loop_info(&li);
    if (lp_buf && li.len) return 0;
    pl_loop_set(0, 0, 0);
    if (lp_buf) pool_free(lp_buf);
    if (lp_undo) pool_free(lp_undo);
    lp_buf = lp_undo = 0;
    if (!(lp_buf = (int16_t *)pool_alloc(fr * 4u)) || !(lp_undo = (int16_t *)pool_alloc(fr * 4u))) {
        if (lp_buf) pool_free(lp_buf);
        lp_buf = 0;
        notice("looper: no memory");
        return -1;
    }
    pl_loop_set(lp_buf, lp_undo, fr);
    push_all();
    return 0;
}

static void looper_free(void)
{
    pl_loop_set(0, 0, 0);
    if (lp_buf) pool_free(lp_buf);
    if (lp_undo) pool_free(lp_undo);
    lp_buf = lp_undo = 0;
}

/* ---------------------------------------------------------------- sampling, RESAMPLE, SKIP BACK */
int pad_ok_to_fill(int pad, const char *what)
{
    char l[8], t[24];
    if (S.protect >> (pad / PL_PADS) & 1) { notice("BANK PROTECTED"); return 0; }
    if (!pl_pad(pad)->smp && !pad_lost(pad)) return 1;
    pad_label(l, sizeof l, pad);
    snprintf(t, sizeof t, "Replace pad %s?", l);
    return ui_confirm(what, t, pl_pad(pad)->smp ? pl_pad(pad)->name : pad_lost(pad));   /* (a file the load
                                          * could not take: the pad's still) */
}

/* a new file of the project's folder: its name (and the folder made); 0 ok */
int new_file(char *name, int n, char *path, int pn)
{
    proj_path(path, pn, U.proj, 0);
    if (kf_mkdirs(path) < 0 || smp_new_name(U.proj, name, n)) return -1;
    proj_path(path, pn, U.proj, name);
    return 0;
}

/* the file just written into the pad (its parameters to the defaults) */
void file_to_pad(int pad, const char *file, const char *what, const char *name)
{
    const char *err;
    pl_smp_t *s = smp_load(U.proj, file, &err);
    char l[8];
    pad_label(l, sizeof l, pad);
    if (!s) {
        notice("%s: %s", what, err);
        elog("%s pad %s %s: %s", what, l, file, err);
        return;
    }
    pad_set(pad, s);
    pad_defaults(pl_pad(pad));
    snprintf(pl_pad(pad)->name, sizeof pl_pad(pad)->name, "%s", name);
    pad_bpm(pl_pad(pad), smp_bpm_guess(s->frames) * 10u);
    changed();
    notice("%s %s %u.%us", what, l, (unsigned)(s->frames / RATE), (unsigned)(s->frames % RATE * 10u / RATE));
    elog("%s %s %s %u fr %s %s, heap %uK", what, l, file, (unsigned)s->frames, s->stereo ? "st" : "mo",
         smp_streamed(s) ? "strm" : "mem", (unsigned)(pool_free_bytes() >> 10));
}

/* END Snap: the sample's end at the last whole beat (at the tempo it was recorded at) */
static void end_snap(int pad)
{
    pl_smp_t *s = pl_pad(pad)->smp;
    uint32_t k, e;
    if (!s || !rec_bpm10) return;
    k = muldiv(s->frames + 1u, rec_bpm10, PER_MIN10);
    e = muldiv(k, PER_MIN10, rec_bpm10);
    if (k && e <= s->frames) pad_region(pad, 0, e, 0);
}

/* to_pad 0: the take dropped */
static void rec_stop_to(int to_pad)
{
    uint32_t n, lost;
    int e, keep, from = rec_from;
    char l[8], name[12];
    const char *what = from == RS_RESAMPLE ? "RESAMPLE" : "REC";
    take_stats_t ts;
    if (from < 0) return;
    rec_from = -1;
    n = pl_rec_stop();
    lost = pl_rec_lost();
    keep = to_pad && n >= RATE / 20u;
    e = take_close(n, keep);              /* (the rest of the ring to the file, its header, cut, renamed) */
    pool_free(rec_buf);
    rec_buf = 0;
    input_update();
    take_stats(&ts);
    elog("%s end frames %u lost %u: %d, writes %u max %u us", what, (unsigned)n, (unsigned)lost, e, (unsigned)ts.writes,
         (unsigned)ts.max_us);
    if (!to_pad) return;
    if (!keep) { notice("%s: too short", what); return; }
    if (e) { notice("%s: card error", what); return; }
    pad_label(l, sizeof l, rec_pad);
    snprintf(name, sizeof name, "%s%s", from == RS_RESAMPLE ? "RS" : "IN", l);
    file_to_pad(rec_pad, rec_file, what, name);
    if (pl_pad(rec_pad)->smp) {
        pad_bpm(pl_pad(rec_pad), rec_bpm10 * 10u);
        if (sess_file.end_snap) end_snap(rec_pad);
        pl_pad_changed();
    }
    if (lost) notice("lost %u ms (card)", (unsigned)(lost * 1000u / RATE));
}

static void rec_stop(void) { rec_stop_to(1); }

static uint32_t rec_max(void)             /* frames: LENGTH's measures at the tempo, or "rec max" */
{
    if (S.rec_len >= REC_INF) return (uint32_t)S.rec_secs * RATE;
    return muldiv((uint32_t)S.rec_len * S.rec_tsig, PER_MIN10, (uint32_t)tempo_now());
}

/* a take for U.stby_pad: its file open, then how it starts (PL_RS_*; bars of count-in).  0 ok */
static int take_begin(int how, int bars)
{
    char path[48];
    uint32_t max = rec_max();
    int stereo, from = U.stby == ST_RESAMPLE ? RS_RESAMPLE : RS_INPUT;
    const char *what = from == RS_RESAMPLE ? "RESAMPLE" : "REC";
    U.rearm_t = 0;
    if (!sys_storage_ok()) { notice("no card"); return -1; }
    rec_src = S.rec_src ? PL_SRC_INPUT : PL_SRC_MIX;
    stereo = from == RS_RESAMPLE || S.rec_ch == PL_IN_STEREO;
    if (new_file(rec_file, sizeof rec_file, path, sizeof path)) { notice("%s: card error", what); return -1; }
    if (!(rec_buf = (int16_t *)pool_alloc(REC_RING * (stereo ? 4u : 2u)))) { notice("%s: no memory", what); return -1; }
    if (take_open(path, rec_buf, REC_RING, max, stereo)) {   /* (the whole take's room on the card first) */
        pool_free(rec_buf);
        rec_buf = 0;
        notice("%s: no card space", what);
        return -1;
    }
    rec_pad = (uint8_t)U.stby_pad;
    rec_bpm10 = (uint16_t)tempo_now();
    pl_rec_start(rec_buf, REC_RING, max, rec_src, stereo, S.rec_ch, how, bars, S.rec_tsig);
    rec_from = from;
    input_update();
    elog("%s pad %u %s max %u fr, %s %s, how %d/%d", what, (unsigned)rec_pad, rec_file, (unsigned)max,
         rec_src == PL_SRC_INPUT ? "in" : "mix", CH_NAME[S.rec_ch & 3], how, bars);
    return 0;
}

/* RESAMPLE's take waits for a pad (Count-In:REC WAIT: or a sound) */
static void resample_arm(void)
{
    take_begin(sess_file.cnt_rec == CI_WAIT ? PL_RS_WAIT : PL_RS_PAD, 0);
}

static int pad_free(int pad) { return !pl_pad(pad)->smp && !pad_lost(pad) && !(S.protect >> (pad / PL_PADS) & 1); }

static void go_home(void);

/* the sampling standby, in and out */
static void stby_enter(int st)
{
    if (!sys_storage_ok()) { notice("no card"); return; }
    U.stby_pad = -1;
    U.stby_hit = 0;
    U.stby_stop = 0;
    U.stby = (uint8_t)st;
    elog("standby: %s", st == ST_REC ? "REC" : "RESAMPLE");
    U.mode = MD_NONE;
    U.screen = SCR_PAGE;
    U.page = PG_STBY;
    push_all();                           /* (REC: the input heard) */
    input_update();
    U.caught &= ~CT_PAGE;
    U.dirty = 1;
}

/* REC in PATTERN SELECT with none playing: a new pattern, in the empty pad picked (its RECORD SETTING then) */
int bank_protected(int pad);
static int ptn_free(int i) { return !pl_pat(i)->n && !bank_protected(i); }
static void ptn_enter(void)
{
    U.stby_pad = -1;
    U.stby_hit = 0;
    U.stby = ST_PTN;
    elog("standby: pattern");
    U.mode = MD_NONE;
    U.screen = SCR_HOME;
    U.page = PG_RECSET;
    U.dirty = 1;
}

static void stby_end(void)
{
    int st = U.stby;
    if (!st) return;
    U.stby = ST_NONE;
    U.stby_pad = -1;
    U.rearm_t = 0;
    if (st >= ST_SB_VIEW) pl_sb_release();
    go_home();
    push_all();
    input_update();
}

static void stby_cancel(void)             /* EXIT: the take dropped */
{
    if (rec_from >= 0) { rec_stop_to(0); notice("canceled"); }
    stby_end();
}

static void take_done(void)               /* the take into its pad, the standby over */
{
    int pad = rec_pad;
    rec_stop();
    S.sel = (uint8_t)pad;
    stby_end();
}

/* an empty pad pressed: it takes the sample */
static void stby_pick(int pad)
{
    if (U.stby == ST_PTN) {
        if (!ptn_free(pad)) return;
        U.stby_pad = (int16_t)pad;
        S.pat = (uint8_t)pad;
        U.from_bar = 0;
        U.screen = SCR_PAGE;
        U.page = PG_RECSET;
        ctl_reset();
        changed();
        U.dirty = 1;
        return;
    }
    if (!pad_free(pad) || (rec_from >= 0 && pl_rec_on() != 1)) return;
    U.stby_pad = (int16_t)pad;
    if (U.stby == ST_RESAMPLE) {
        if (rec_from >= 0) rec_pad = (uint8_t)pad;
        else resample_arm();
    }
    U.dirty = 1;
}

/* REC in the standby: starts the take (Count-In:REC), ends it */
static void stby_rec(void)
{
    int c = sess_file.cnt_rec, bars = c == CI_1 ? 1 : c == CI_2 ? 2 : 0;
    if (rec_from >= 0) {
        int on = pl_rec_on();
        if (on == 1 && U.stby == ST_RESAMPLE) pl_rec_go(bars, S.rec_tsig);
        else if (on == 1 || on == 3) {    /* (not begun: back to the standby) */
            rec_stop_to(0);
            if (U.stby == ST_RESAMPLE) resample_arm();
        } else take_done();
        return;
    }
    if (U.stby_pad < 0) { notice("press an empty pad"); return; }
    take_begin(c == CI_WAIT ? PL_RS_WAIT : bars ? PL_RS_COUNT : PL_RS_NOW, bars);
}

/* frames in memory (the skip-back ring held still, the loop) to a new file, then into the pad */
static void mem_to_pad(const char *what, const char *tag, const int16_t *a, uint32_t na, const int16_t *b, uint32_t nb)
{
    char name[16], path[48], l[8], nm[12];
    uint32_t t0 = uptime_ms();
    int r;
    if (new_file(name, sizeof name, path, sizeof path)) { notice("%s: card error", what); return; }
    ui_progress(what, "writing...", 0, 1);
    r = wav_write(path, a, na, b, nb, 1);
    elog("%s %s %u fr: %d, %u ms", what, name, (unsigned)(na + nb), r, (unsigned)(uptime_ms() - t0));
    U.dirty = 1;
    if (r) { notice("%s: card error", what); return; }
    pad_label(l, sizeof l, S.sel);
    snprintf(nm, sizeof nm, "%s%s", tag, l);
    file_to_pad(S.sel, name, what, nm);
}

/* SKIP-BACK: MARK shows what the ring holds (held still meanwhile), REC asks for the pad, a pad takes it; EXIT: it is
 * gone */
static struct { const int16_t *r; uint32_t a, n, len; uint8_t pk[WAVE_W]; } sbv;

static void sb_open(void)
{
    uint32_t c, i;
    elog("MARK: skip back holds %u ms", (unsigned)(pl_sb_avail() / (RATE / 1000u)));
    if (!sb_ring || pl_sb_avail() < RATE / 4u) { notice("No SKIP BACK Trigger"); return; }
    sbv.r = pl_sb_hold(pl_sb_avail(), &sbv.a, &sbv.n, &sbv.len);
    if (!sbv.r || !sbv.n) { pl_sb_release(); return; }
    for (c = 0; c < WAVE_W; c++) {        /* (its outline: 128 looks a column) */
        uint32_t w = sbv.n / WAVE_W, st = w / 128u ? w / 128u : 1u, k = 0;
        for (i = 0; i < w; i += st) {
            const int16_t *x = sbv.r + 2u * ((sbv.a + c * w + i) % sbv.len);
            uint32_t l = (uint32_t)(x[0] < 0 ? -x[0] : x[0]), r = (uint32_t)(x[1] < 0 ? -x[1] : x[1]);
            if (l > k) k = l;
            if (r > k) k = r;
        }
        sbv.pk[c] = (uint8_t)(k >> 7 > 255u ? 255u : k >> 7);
    }
    U.stby_pad = -1;
    U.stby_hit = 0;
    U.screen = SCR_HOME;
    U.stby = ST_SB_VIEW;
    notice("SKIP BACK...");
}

static void sb_save(int pad)
{
    uint32_t first = sbv.len - sbv.a < sbv.n ? sbv.len - sbv.a : sbv.n;
    if (!pad_free(pad)) return;
    if (!sys_storage_ok()) { notice("no card"); return; }
    S.sel = (uint8_t)pad;
    mem_to_pad("SKIP BACK", "SB", sbv.r + 2u * sbv.a, first, sbv.r, sbv.n - first);
    stby_end();
}

static void sb_drop(void)
{
    stby_end();
    pl_sb_set(sb_ring, sb_frames, 0);
    notice("SKIP BACK: discarded");
}

/* ---------------------------------------------------------------- the looper */
static uint32_t loop_frames(void)
{
    static const uint8_t BARS[5] = { 0, 1, 2, 4, 8 };
    uint32_t bars = BARS[S.lp_bars <= 4 ? S.lp_bars : 0];
    return bars ? muldiv(bars * 4u, PER_MIN10, (uint32_t)tempo_now()) : 0;
}

static int loop_has(void)                 /* a loop is there (PLAY-RATE, not BPM) */
{
    pl_loop_info_t li;
    pl_loop_info(&li);
    return li.len && li.st != LP_REC && li.st != LP_ARMED;
}

/* REC in the looper: starts the first pass, ends it (it plays, or overdubs with RESAMPLE lit); a loop: stop / play */
static void looper_rec_key(void)
{
    pl_loop_info_t li;
    pl_loop_info(&li);
    switch (li.st) {
    case LP_OFF:
        if (!lp_buf && looper_alloc()) return;
        if (loop_frames() > (uint32_t)S.lp_secs * RATE) { notice("loop over max time"); return; }
        S.lp_rate = 1000;
        U.lp_bpm10 = (uint16_t)tempo_now();
        push_all();
        ctl_reset();
        pl_loop_rec(loop_frames(), S.lp_dub, S.lp_gate);
        notice("LOOP rec%s", S.lp_gate ? ": waits" : "");
        break;
    case LP_ARMED: pl_loop_play(0); notice("canceled"); break;
    case LP_REC: pl_loop_next(); break;
    case LP_STOP:
        pl_loop_play(1);
        if (S.lp_dub) pl_loop_dub(1);
        break;
    default: pl_loop_play(0); break;
    }
    input_update();
}

/* RESAMPLE in the looper: overdubbing on / off (before the first pass ends: after it) */
static void looper_dub_key(void)
{
    pl_loop_info_t li;
    pl_loop_info(&li);
    S.lp_dub = li.st == LP_DUB ? 0 : li.st == LP_PLAY ? 1 : !S.lp_dub;
    pl_loop_dub(S.lp_dub);
    changed();
    notice("OVERDUB %s", S.lp_dub ? "ON" : "OFF");
}

/* PITCH/SPEED + pad in the looper: the pad's tempo is the looper's (a loop there: by its PLAY-RATE) */
static void looper_tempo(int pad)
{
    uint32_t b = pl_pad(pad)->bpm10, r;
    if (b < 400 || b > 2000) { notice("the pad has no BPM"); return; }
    if (loop_has() && U.lp_bpm10) {
        r = b * 1000u / U.lp_bpm10;
        S.lp_rate = (uint16_t)(r > 1990u ? 1990u : r);
        notice("PLAY-RATE %u.%u%%", S.lp_rate / 10u, S.lp_rate % 10u);
    } else {
        tempo_put((int)b);
        notice("BPM %u.%u", (unsigned)(b / 10), (unsigned)(b % 10));
    }
    push_all();
    changed();
}

/* MARK Function: the skip-back's memory and the looper take turns (a loop stays, stopped) */
static int32_t row_get(int id);
static void row_set(int id, int32_t v);
/* START/END's own keys: AUTO PUNCH = RESAMPLE (SNAP), MARK (the points at what sounds), ROLL (before the end) */
static void edit_snap_key(void)
{
    edit_snap ^= 1;
    if (edit_snap && P()->smp && !bank_protected(S.sel)) {
        const pl_smp_t *s = P()->smp;
        uint32_t a = zero_snap(s, P()->start, 0), l = zero_snap(s, P()->lpt, 0), b = zero_snap(s, P()->end, 0);
        if (a + 64u < b) { pad_region(S.sel, a, b, l < a || l + 2u >= b ? a : l); changed(); }
    }
    notice("SNAP Zero-Cross %s", edit_snap ? "ON" : "OFF");
}

static void edit_mark(void)
{
    int32_t at = pl_pad_pos(S.sel);
    pl_pad_t *p = P();
    if (!p->smp || at < 0) { notice("MARK: play the pad"); return; }
    if (bank_protected(S.sel)) { notice("BANK PROTECTED"); return; }
    if (edit_snap) at = (int32_t)zero_snap(p->smp, (uint32_t)at, 0);
    if (!U.mark_end) {                    /* the loop point with the start */
        if ((uint32_t)at + 64u > p->end) return;
        p->start = p->lpt = (uint32_t)at;
        U.zoom_row = R_START;
        notice("START set");
    } else {
        if ((uint32_t)at < p->start + 64u) return;
        p->end = (uint32_t)at;
        if (p->lpt + 2u >= p->end) p->lpt = p->start;
        U.zoom_row = R_END;
        notice("END set");
    }
    U.mark_end ^= 1;
    changed();
}

static void edit_num(void)
{
    static const char *const T[3] = { "START", "LOOP", "END" };
    int id = pg_row(PG_EDIT, U.list[PG_EDIT].sel);
    uint32_t v;
    if (!P()->smp || id > R_END) return;
    v = (uint32_t)row_get(id);
    if (num_entry(T[id - R_START], &v, P()->smp->frames)) { U.zoom_row = (uint8_t)id; row_set(id, (int32_t)v); }
    U.dirty = 1;
}

static void endpv_on(void)
{
    pl_pad_t *p = P();
    uint32_t a;
    if (U.endpv || !p->smp) return;
    U.endpv = (uint8_t)(S.sel + 1);
    U.endpv_a = p->start;
    U.endpv_l = p->lpt;
    a = p->end > 2u * RATE && p->end - 2u * RATE > p->start ? p->end - 2u * RATE : p->start;
    pad_region(S.sel, a, p->end, a);
    pl_pad_on(S.sel, 127, 0);
}

static void endpv_off(void)
{
    int i = U.endpv - 1;
    if (i < 0) return;
    U.endpv = 0;
    pl_pad_off(i);
    if (pl_pad(i)->smp) pad_region(i, U.endpv_a, pl_pad(i)->end, U.endpv_l);
}

static void mark_set(int fn)
{
    if (U.stby) { notice(T_EXIT " first"); return; }   /* (the ring is on the screen) */
    if (sess_file.mark_fn == MK_LOOPER && fn != MK_LOOPER) {
        pl_loop_play(0);
        if (U.screen == SCR_PAGE && U.page == PG_LOOPER) go_home();
    }
    sess_file.mark_fn = (uint8_t)fn;
    elog("MARK Function: %s", MARK_NAME[fn % 3]);
    if (fn != MK_LOOPER) sess_file.mark_sbs = (uint8_t)fn;
    skipback_alloc();
    if (sys_storage_ok()) sess_save();
}

static void loop_to_pad(void)
{
    pl_loop_info_t li;
    pl_loop_info(&li);
    if (!li.len || !lp_buf) { notice("the loop is empty"); return; }
    if (!sys_storage_ok()) { notice("no card"); return; }
    if (!pad_ok_to_fill(S.sel, "LOOP to pad")) return;
    mem_to_pad("LOOP", "LP", lp_buf, li.len, 0, 0);   /* (playing on: the file takes what is there now) */
    if (P()->smp && S.lp_bars && U.lp_bpm10) pad_bpm(P(), U.lp_bpm10 * 10u);
}

/* ---------------------------------------------------------------- patterns */
static pl_pat_t pat_undo;
static int pat_undo_for = -1, pat_undo_ok;

static void pat_snapshot(int i)
{
    pl_seq_lock();
    if (seq_copy(&pat_undo, pl_pat(i)) == 0) { pat_undo_for = i; pat_undo_ok = 1; }
    else pat_undo_ok = 0;
    pl_seq_unlock();
}

static void pat_undo_swap(void)
{
    pl_pat_t *p, t;
    if (!pat_undo_ok || pat_undo_for < 0) return;
    pl_seq_lock();
    p = pl_pat(pat_undo_for);
    t = *p;
    *p = pat_undo;
    pat_undo = t;
    pl_seq_unlock();
    notice("pattern: undo");
    changed();
}

/* the events the render heard while recording: into the pattern, quantized; a gate pad's release its length */
static void pat_drain(void)
{
    pl_rec_ev_t r;
    while (pl_rec_get(&r)) {
        pl_pat_t *p = pl_pat(r.pat);
        uint32_t len = PL_PAT_TICKS(p);
        pl_seq_lock();
        if (r.off) {
            int k = seq_find_open(p, r.pad, r.tick, r.pass);
            if (k >= 0) {
                uint32_t on = p->ev[k].tick, d = (r.tick + len - on) % len;
                p->ev[k].len = (uint16_t)(d ? (d > 0xffffu ? 0xffffu : d) : 1u);
            }
        } else {
            pl_ev_t e;
            memset(&e, 0, sizeof e);
            e.tick = seq_quantize(r.tick, S.qz, S.shuffle, S.qstr ? S.qstr - 1 : 100, len);
            if (p->ll) {                  /* (the loop's end is its start) */
                uint32_t bar = p->beats * PL_PPQN, a = p->ls * bar, l = p->ll * bar;
                if (e.tick >= a + l) e.tick -= l;
                else if (e.tick < a) e.tick = a;
            }
            e.pad = r.pad;
            e.vel = r.vel;
            e.note = r.note;
            e.pass = r.pass;
            if (seq_insert(p, &e) < 0) notice("pattern: no memory");
        }
        pl_seq_unlock();
        changed();
    }
}

static void rec_modes_off(void);
static void mute_latch_off(void);
/* ---- EFX MOTION, PAD MUTE MOTION: the effects' switches and knobs, the mutes, as events of the pattern ---- */
static struct { uint8_t type, on; int16_t p[3]; } mot_sh[2];   /* the effects as last written or played */
static void mot_put(int item, int vel, int rsv, int kind)   /* now; what the same knob left just before goes */
{
    static uint32_t last[64];
    pl_pat_t *p = pl_pat(S.pat);
    uint32_t t = pl_seq_tick(), t0 = kind == PL_EV_FX ? last[item & 63] : t;
    pl_ev_t e;
    int i;
    memset(&e, 0, sizeof e);
    e.tick = t;
    e.pad = (uint8_t)kind;
    e.note = (int8_t)item;
    e.vel = (uint8_t)vel;
    e.rsv = (uint16_t)rsv;
    e.pass = 0xff;
    pl_seq_lock();
    for (i = p->n - 1; i >= 0; i--)
        if (p->ev[i].pad == kind && p->ev[i].note == item &&
            (p->ev[i].tick == t || (t > t0 && t - t0 < PL_PPQN / 2u && p->ev[i].tick > t0 && p->ev[i].tick < t)))
            seq_remove(p, i);
    if (seq_insert(p, &e) < 0) notice("pattern: no memory");
    pl_seq_unlock();
    if (kind == PL_EV_FX) last[item & 63] = t;
    changed();
}

static void mot_take(int b)
{
    int k, i = MFX_B1 + b;
    mot_sh[b].type = E->fx_type[i];
    mot_sh[b].on = E->fx_on[i];
    for (k = 0; k < 3; k++) mot_sh[b].p[k] = E->fx_v[i][k];
}

void app_motion_note(int b)               /* (efx_push: the user changed bus b's effect); another effect: its CTRLs too */
{
    int k, i = MFX_B1 + b, rec = U.mot_rec && pl_seq_recording() == 1, t = mot_sh[b].type != E->fx_type[i];
    if (rec && (t || mot_sh[b].on != E->fx_on[i])) mot_put(b * 16, E->fx_on[i], E->fx_type[i], PL_EV_FX);
    for (k = 0; k < 3; k++)
        if (rec && (t || mot_sh[b].p[k] != E->fx_v[i][k])) {
            uint32_t x = (uint32_t)(E->fx_v[i][k] + 32768);
            mot_put(b * 16 + 1 + k, (int)(x & 127u), (int)(x >> 7), PL_EV_FX);
        }
    mot_take(b);
}

static void motion_poll(void)             /* the UI's loop */
{
    int b, k, pl = pl_seq_playing(), rec = pl_seq_recording();
    while (U.mq_r != U.mq_w) {            /* the mutes pressed while they are recorded */
        int i = U.mq_r & 15;
        pl_pat_t *p = pl_pat(S.pat);
        pl_ev_t e;
        memset(&e, 0, sizeof e);
        e.tick = U.mq[i].tick;
        e.pad = PL_EV_MUTE;
        e.note = (int8_t)U.mq[i].pad;
        e.vel = U.mq[i].on;
        e.pass = 0xff;
        U.mq_r++;
        pl_seq_lock();
        if (seq_insert(p, &e) < 0) notice("pattern: no memory");
        pl_seq_unlock();
        changed();
    }
    if (pl >= 0 && (E->motion & PL_MOT_FX))   /* what the motions did: the UI's values follow */
        for (b = 0; b < 2; b++) {
            int i = MFX_B1 + b, d = S.et[i] != E->fx_type[i] || S.eo[i] != E->fx_on[i];
            for (k = 0; k < 3 && !d; k++) d = efx_val(i, k) != E->fx_v[i][k];
            if (!d) continue;
            efx_take(i);
            mot_take(b);
            U.dirty = 1;
        }
    if ((U.ptn_erase || U.mute_er || U.mot_rec || (E->motion & PL_MOT_FXERASE)) && !rec) rec_modes_off();
    if (U.ptn_erase || U.mute_er || (E->motion & PL_MOT_FXERASE) || U.purge) {
        uint32_t n = 0;
        int q = pl >= 0 ? pl : S.pat;
        U.purge = 0;
        pl_seq_lock();
        n = seq_purge(pl_pat(q));
        pl_seq_unlock();
        if (n) changed();
    }
}

static void rec_modes_off(void)           /* a pattern recording ends: its modes too */
{
    int i;
    U.ptn_erase = U.mute_er = U.mot_rec = 0;
    U.purge = 1;
    for (i = 0; i < (PL_NPAD + 31) / 32; i++) E->erase[i] = E->mute_erase[i] = 0;
    E->motion &= (uint8_t)~PL_MOT_FXERASE;
    U.dirty = 1;
}

static void pat_rec_key(void)
{
    int on = pl_seq_recording(), pl = pl_seq_playing();
    if (on == 1) { pl_seq_rec(PL_REC_REHEARSE, 0); notice("rehearsal"); return; }   /* REC again: played, not recorded */
    if (on == 5) { pl_seq_rec(PL_REC_NOW, 0); notice("REC"); return; }
    if (on) { pl_seq_rec(PL_REC_OFF, 0); notice("pattern rec off"); return; }
    chain_stop();
    if (pl >= 0) S.pat = (uint8_t)pl;     /* (the one that plays, whatever is next) */
    else pl_seq_play_now(S.pat);
    elog("pattern rec %c%d%s", 'A' + S.pat / PL_PADS, S.pat % PL_PADS + 1, pl >= 0 ? " (playing)" : "");
    pat_snapshot(S.pat);
    pl_seq_rec(PL_REC_ON, pl >= 0 ? 0 : sess_file.cnt_ptn == CI_WAIT ? -1 : sess_file.cnt_ptn);
    if (pl >= 0) notice("Wait for REC");
    else notice("pattern rec%s", sess_file.cnt_ptn == CI_WAIT ? ": waits" : sess_file.cnt_ptn ? ": count in" : "");
}

static void pat_rec_end(void)
{
    pl_seq_rec(PL_REC_OFF, 0);
    rec_modes_off();
    elog("pattern rec off");
    notice("pattern rec off");
}

/* ---------------------------------------------------------------- pads */
#define NO_NOTE (-128)                    /* held_note: the pad started no CHROMATIC note */
static int chrom_note(int k)
{
    int sc = S.scale < 7 ? S.scale : 0, len = SCALE_LEN[sc], i = k + S.chrom_ofs, o;
    o = i >= 0 ? i / len : -((-i + len - 1) / len);
    i -= o * len;
    return S.root + 12 * (o + S.octave) + SCALE[sc][i];
}

int bank_protected(int pad) { return pad >= 0 && pad < PL_NPAD && (S.protect >> (pad / PL_PADS) & 1); }

/* Pad MUTE */
static int pad_muted(int pad) { return (int)(E->pad_mute[pad >> 5] >> (pad & 31) & 1u); }
static void mute_toggle(int pad)
{
    E->pad_mute[pad >> 5] ^= 1u << (pad & 31);
    U.dirty = 1;
}

static void recent_add(int pad)
{
    int i;
    if (U.recent[0] == pad) return;
    for (i = 3; i > 0; i--) U.recent[i] = U.recent[i - 1];
    U.recent[0] = (uint8_t)pad;
}

/* PAD LINK GROUPS: the other pads of the groups pad is in, on / off with it */
static void link_hit(int pad, int vel, int on)
{
    int g, k, j;
    for (g = 0; g < PL_BANKS; g++) {
        for (k = 0; k < 4 && S.plink[g][k] != pad + 1; k++)
            ;
        if (k == 4) continue;
        for (j = 0; j < 4; j++) {
            int o = S.plink[g][j] - 1;
            if (o < 0 || o == pad) continue;
            if (on) pl_pad_on(o, vel, 0);
            else pl_pad_off(o);
        }
    }
}

static void fx_button(int sp, int on);

/* a pad's key (REC1-8), pressed or let go, wherever the event was read (sys_get_event's loops, app_get, the kernel's
 * editor: fxui_screen's pass).  What a hit does at once starts here (the engine's commands); what may open a screen or
 * wait is left for the UI's loop (hits_apply, requests) */
static void pad_event(const struct panel_event *e)
{
    int k = sp_pad(e->code), pad, vel = VEL;
    if (e->type == EV_JOG || k < 0 || (e->type != EV_PRESS && e->type != EV_RELEASE)) return;
    pad = S.bank * PL_PADS + k;
    if (e->type == EV_PRESS) {
        U.held |= (uint8_t)(1u << k);
        U.held_pad[k] = 0xff;
        U.held_note[k] = NO_NOTE;
        U.rolled &= (uint8_t)~(1u << k);
        if (U.asking) { U.ask_hit = (int8_t)k; return; }   /* a screen's question (DEL, COPY, PAD LINK ...) */
        if (sp_down(SP_BUS_FX)) {         /* BUS FX held + pads 1-5: DIRECT FX 1-5 */
            U.bus_used = 1;
            if (k < 5) { U.fx_pad[k] = (int8_t)(SP_FX1 + k); fx_button(SP_FX1 + k, 1); }
            return;
        }
        if (sp_down(SP_MFX)) {            /* MFX held + pad: that effect */
            if (sp_down(SP_PADS_HI)) U.hi_used = 1;
            U.mfx_req = (uint8_t)(U.mfx_pg + k + (sp_down(SP_PADS_HI) ? 8 : 0) + 1);
            return;
        }
        if (U.shift) {                    /* SHIFT + REVERSE + pad: Pad MUTE; SHIFT + pad: a shortcut */
            U.shift_used = 1;
            if (U.rev_down) { if (S.padmode != PM_PATTERN) mute_toggle(pad); return; }
            if (sp_down(SP_PADS_HI)) U.hi_used = 1;
            U.sc_req = (int8_t)(k + (sp_down(SP_PADS_HI) ? 8 : 0));
            return;
        }
        if (U.pitch_held) { U.lp_hit = (int16_t)(pad + 1); return; }   /* (the looper) PITCH/SPEED + pad */
        if (U.hold_held && S.padmode == PM_PATTERN && !pl_seq_recording() &&
            (!U.stby || (U.stby == ST_RESAMPLE && U.stby_pad >= 0))) {   /* HOLD + pad: PATTERN CHAIN n */
            if (sp_down(SP_PADS_HI)) U.hi_used = 1;
            U.chain_req = (uint8_t)(k + 1 + (sp_down(SP_PADS_HI) ? 8 : 0));
            return;
        }
        if (U.stby == ST_SB_PICK) { U.stby_hit = (int16_t)(pad + 1); return; }
        if (U.stby == ST_PTN) { if (ptn_free(pad)) U.stby_hit = (int16_t)(pad + 1); return; }
        if (U.stby == ST_REC || U.stby == ST_RESAMPLE) {
            int on = rec_from >= 0 ? pl_rec_on() : 0, pat = S.padmode == PM_PATTERN;
            if (on >= 2 && pad == rec_pad && !(pat && pl_pat(pad)->n)) { U.stby_stop = 1; return; }   /* the take's */
            if (on < 2 && (!pat || U.stby_pad < 0)) {   /* an empty pad: it takes the sample */
                if (pad_free(pad)) { U.stby_hit = (int16_t)(pad + 1); return; }
                if (pat) return;
            }                             /* (else the pads play: the take hears them) */
        }
        if (U.mute_latch) {               /* (a pattern recorded: the mutes too, or erased while held) */
            int rec = pl_seq_recording() == 1;
            if (rec && U.mute_er) {
                U.er_pad[k] = (uint8_t)(pad + 1);
                E->mute_erase[pad >> 5] |= 1u << (pad & 31);
                return;
            }
            mute_toggle(pad);
            if (rec && (uint8_t)(U.mq_w - U.mq_r) < 16) {
                int i = U.mq_w & 15;
                U.mq[i].pad = (uint8_t)pad;
                U.mq[i].on = (uint8_t)pad_muted(pad);
                U.mq[i].tick = (uint16_t)pl_seq_tick();
                U.mq_w++;
            }
            return;
        }
        if (U.ptn_erase && pl_seq_recording()) {   /* DEL while recording: its hits go while it is held */
            U.er_pad[k] = (uint8_t)(pad + 1);
            E->erase[pad >> 5] |= 1u << (pad & 31);
            return;
        }
        if (U.val_held) {                 /* VALUE + pad: selected, silent */
            U.val_used = 1;
            if (S.padmode == PM_PATTERN && !pl_seq_recording()) U.hit_pat = (int16_t)(pad + 1);
            else U.hit = (int16_t)(pad + 1);
            return;
        }
        if (U.remain_held) { U.remain_used = 1; U.bus_req = (int16_t)(pad + 1); return; }   /* REMAIN + pad: its bus */
        if (U.exit_held) { U.exit_used = 1; pl_pad_stop(pad); return; }   /* EXIT + pad: it stops */
        if (S.padmode == PM_PATTERN && !pl_seq_recording()) {   /* (recording: the pads play) */
            U.hit_pat = (int16_t)(pad + 1);
            if (pl_seq_playing() == pad && pl_seq_queued() < 0) { pl_seq_stop(); return; }
            if (pl_seq_playing() >= 0) pl_seq_play(pad);   /* at the end of this one */
            else pl_seq_play_now(pad);
            return;
        }
        if (U.mode == MD_VEL16) {         /* 16 VELOCITY: the pad's place is the velocity (8 steps here) */
            U.held_pad[k] = S.sel;
            pl_pad_on(S.sel, (k + 1) * 127 / PL_PADS, 0);
            return;
        }
        if (S.padmode == PM_CHROM) {
            int n = chrom_note(k);
            U.held_pad[k] = S.sel;
            U.held_note[k] = (int8_t)n;
            pl_note_on(S.sel, vel, n, S.chrom);
            return;
        }
        U.held_pad[k] = (uint8_t)pad;
        U.hit = (int16_t)(pad + 1);
        recent_add(pad);
        if (U.roll_held || U.roll_latch) {   /* ROLL held + pad (or ROLL on): it rolls */
            U.roll_used = 1;
            if (U.roll_held) U.rolled |= (uint8_t)(1u << k);
            pl_roll(pad, 1);
            return;
        }
        if (U.hold_held && pl_pad(pad)->loop && !pl_pad(pad)->gate) pl_pad_retrig(pad, vel);   /* HOLD + a LOOP pad */
        else pl_pad_on(pad, vel, 0);
        if (U.hold_held && pl_pad(pad)->gate) pl_pad_hold(pad);   /* HOLD + a gate pad: it plays on */
        link_hit(pad, vel, 1);
    } else {
        int p = U.held_pad[k];
        U.held &= (uint8_t)~(1u << k);
        if (U.fx_pad[k] >= 0) { fx_button(U.fx_pad[k], 0); U.fx_pad[k] = -1; return; }
        if (U.er_pad[k]) {
            int q = U.er_pad[k] - 1;
            U.er_pad[k] = 0;
            E->erase[q >> 5] &= ~(1u << (q & 31));
            E->mute_erase[q >> 5] &= ~(1u << (q & 31));
        }
        if (p == 0xff) return;
        U.held_pad[k] = 0xff;
        if (U.held_note[k] != NO_NOTE) {  /* a CHROMATIC note */
            int j, n = U.held_note[k], other = -1;
            U.held_note[k] = NO_NOTE;
            if (S.chrom == PL_CH_LEGATO)  /* another key still down: back to it */
                for (j = 0; j < PL_PADS; j++)
                    if ((U.held >> j & 1) && U.held_pad[j] == p && U.held_note[j] != NO_NOTE) other = j;
            if (other >= 0) pl_note_on(p, 100, U.held_note[other], PL_CH_LEGATO);
            else pl_note_off(p, n);
            return;
        }
        if (U.rolled >> k & 1) { U.rolled &= (uint8_t)~(1u << k); pl_roll(p, 0); }
        pl_pad_off(p);
        link_hit(p, 0, 0);
    }
}

/* the pads' selection: the pad (a hit: no project write), the
 * pattern (PATTERN SELECT: saved) */
static void hits_apply(void)
{
    int h, hp;
    h = U.hit;
    hp = U.hit_pat;
    U.hit = U.hit_pat = 0;
    if (h && S.sel != h - 1) { S.sel = (uint8_t)(h - 1); U.dirty = 1; }
    if (hp) chain_stop();                 /* (a pattern picked by hand: the chain is over) */
    if (hp && S.pat != hp - 1) { S.pat = (uint8_t)(hp - 1); changed(); }
    else if (hp) U.dirty = 1;
}

/* effect button k (0..4: DIRECT FX 1-5, 5: MFX) on the bus BUS FX picked: its effect on, or off when it is on */
static int fx_of(int k, int b) { return k < 5 ? S.dfx5[k] : S.mfx2[b & 1]; }

/* the effect's screen: over the one open, for 3 s after its last use; with REMAIN (lock) until EXIT / REMAIN */
static void fx_open(int lock)
{
    if (U.stby) return;                   /* (the sampling's screen stays) */
    if (U.screen != SCR_PAGE || U.page != PG_FX) {
        U.fx_scr = (uint8_t)U.screen;
        U.fx_pg = (uint8_t)U.page;
        U.screen = SCR_PAGE;
        U.page = PG_FX;
        U.fx_lock = 0;
        U.caught &= ~CT_PAGE;
    }
    if (lock) { U.fx_lock = 1; U.fx_sub = 0; }
    U.fx_t = uptime_ms();
    U.dirty = 1;
}
static void fx_close(void)
{
    if (U.screen != SCR_PAGE || U.page != PG_FX) return;
    U.screen = U.fx_scr;
    U.page = U.fx_pg;
    U.fx_lock = U.fx_sub = 0;
    U.caught &= ~CT_PAGE;
    U.dirty = 1;
}
static void fx_set(int b, int type, int on)
{
    int i = MFX_B1 + b, o = MFX_B1 + !b, was = S.et[i];
    S.et[i] = (uint8_t)type;
    S.eo[i] = (uint8_t)(on != 0);
    efx_push(i);
    U.caught &= ~CT_FX;                   /* (the REV knobs: this effect's values) */
    if (sess_file.efx_knob == 2 && was != type) {   /* EFX Knob Mode Manual: where they are */
        int k;
        for (k = 0; k < 3; k++) efx_knob(i, k, U.fader[CTL_REV(3 * b + k)]);
    }
    changed();
    if (on && S.eo[o] && S.et[o] == type) notice("Same EFX on other BUS");
    else notice("BUS%d %s %s", b + 1, mfx_name(type), on ? "ON" : "OFF");
    if (on) fx_open(0);
}
static void fx_pick(int k)
{
    int b = S.fxbus & 1, t = fx_of(k, b);
    fx_set(b, t, !(S.et[MFX_B1 + b] == t && S.eo[MFX_B1 + b]));
}
/* MFX held: the bus's MFX; heard at once when it is on */
static void mfx_to(int at)
{
    int b = S.fxbus & 1, n, old = S.mfx2[b];
    const uint8_t *l = mfx_list_direct(&n);
    if (at < 0 || at >= n) return;
    U.mfx_sel = 1;
    S.mfx2[b] = l[at];
    if (S.eo[MFX_B1 + b] && S.et[MFX_B1 + b] == old) fx_set(b, l[at], 1);
    changed();
    notice("MFX #%d %s", at + 1, mfx_name(l[at]));
}
static int mfx_at(void)
{
    int n, i;
    const uint8_t *l = mfx_list_direct(&n);
    for (i = 0; i < n - 1 && l[i] != S.mfx2[S.fxbus & 1]; i++) ;
    return i;
}
static int fx_i(void) { return MFX_B1 + (S.fxbus & 1); }
/* the first of the three values the CTRLs move: VALUE held (or the kept screen turned over): the sub-parameters */
static int fx_base(int i) { return mfx_np(efx_type(i)) > 3 && (U.val_held || (U.fx_lock && U.fx_sub)) ? 3 : 0; }
static void fx_used(void) { U.fx_t = uptime_ms(); if (U.val_held) U.val_used = 1; }

/* ---------------------------------------------------------------- rows: values */
/* PATTERN EDIT's LENGTH: 1, 2, 4 .. 64 bars (what plays: ll, or all; other lengths: the next one down) */
static int plen_idx(const pl_pat_t *p)
{
    int l = p->ll ? p->ll : p->bars - p->ls, i = 0;
    while ((2 << i) <= l) i++;
    return i;
}

static int32_t row_get(int id)
{
    pl_pad_t *p = P();
    switch (id) {
    case R_VOL: return p->vol;
    case R_PAN: return p->pan;
    case R_PITCH: return p->pitch;
    case R_FINE: return p->fine;
    case R_SPEED: return p->speed;
    case R_SYNC: return p->sync;
    case R_BPM: return p->bpm10 * 10 + p->bpm_c;
    case R_BUS: return p->bus;
    case R_SCALE: return S.scale;
    case R_ROOT: return S.root;
    case R_OCT: return S.octave;
    case R_START: return (int32_t)p->start;
    case R_LOOPPT: return (int32_t)p->lpt;
    case R_END: return (int32_t)p->end;
    case R_ZOOM: return U.zoom;
    case R_VINYL: return p->vari == PL_VARI_VINYL;
    case R_VARI: return p->vari ? p->vari - PL_VARI_OFF : 0;
    case R_HUM: return p->hum;
    case R_GRATE: return p->grate ? p->grate : 8;
    case R_GROOVE: return p->groove;
    case R_GATE: return p->gate;
    case R_LOOP: return p->loop;
    case R_REV: return p->rev;
    case R_ONESHOT: return p->oneshot;
    case R_MGRP: return p->mgrp;
    case R_ATT: return p->att;
    case R_HOLD: return p->hold;
    case R_REL: return p->rel;
    case R_FIXVEL: return p->fixvel;
    case R_LPLEN: return S.lp_bars;
    case R_LPTRIG: return S.lp_gate;
    case R_LPSRC: return S.lp_src;
    case R_LPBPM: return loop_has() ? S.lp_rate : tempo_now();
    case R_LPBUS: return S.lp_bus && S.ext_bus == PL_DRY ? 3 : S.ext_bus == PL_DRY ? 0 : S.ext_bus == PL_BUS1 ? 1 : 2;
    case R_LPREC: return S.lp_rec;
    case R_LPFB: return S.lp_fb;
    case R_LPMAX: return S.lp_secs;
    case R_PATSEL: return S.pat;
    case R_TEMPO: return tempo_now();
    case R_BARS: return pl_pat(S.pat)->bars;
    case R_TSIG: return pl_pat(S.pat)->beats;
    case R_QZ: return S.qz;
    case R_SHUF: return S.shuffle;
    case R_LSTART: return pl_pat(S.pat)->ls + 1;
    case R_PLEN: return plen_idx(pl_pat(S.pat));
    case R_STR: return S.qstr ? S.qstr - 1 : 100;
    case R_RECMODE: return S.rec_tr;
    case R_METVOL: return sess_file.click;
    case R_RECLEN: return S.rec_len;
    case R_RTSIG: return S.rec_tsig;
    case R_RECSRC: return S.rec_src;
    case R_INPAN: return S.in_pan;
    case R_RECCH: return S.rec_ch;
    case R_INMODE: return S.in_mode;
    case R_RECMAX: return S.rec_secs;
    case R_EXTBUS: return S.ext_bus;
    case R_EXTLVL: return S.ext_lvl;
    case R_FXP1: case R_FXP2: case R_FXP3: return efx_val(fx_i(), fx_base(fx_i()) + id - R_FXP1);
    case R_SEND: return S.send;
    case R_RET: return S.ret;
    case R_DFX: return dspfx.cur;
    }
    return 0;
}

static int fx_lim(int id, int hi)
{
    int mn, mx;
    efx_range(fx_i(), fx_base(fx_i()) + id - R_FXP1, &mn, &mx);
    return hi ? mx : mn;
}
static int32_t row_min(int id)
{
    if (id >= R_FXP1 && id <= R_FXP3) return fx_lim(id, 0);
    if (id == R_FINE && !P()->vari) return -49;
    return id == R_LPBPM && loop_has() ? 10 : RD[id].min;
}

static int32_t row_max(int id)
{
    const pl_pad_t *p = P();
    if (id >= R_FXP1 && id <= R_FXP3) return fx_lim(id, 1);
    if (id == R_DFX) return dspfx_count() - 1;
    if (id == R_START || id == R_LOOPPT || id == R_END) return p->smp ? (int32_t)p->smp->frames : 0;
    if (id == R_LPBPM && loop_has()) return 1990;
    if (!p->vari && (id == R_FINE || id == R_PITCH)) return id == R_FINE ? 50 : 7;   /* (VINYL MODE Yes) */
    return RD[id].max;
}

/* the values SHIFT's group edits reach (manual p. 58: COPY held, the mute group's samples; REMAIN held, the bank's) */
static int group_row(int id)
{
    return id == R_SPEED || id == R_PITCH || id == R_VOL || id == R_PAN || id == R_BPM || id == R_SYNC ||
           id == R_GATE || id == R_LOOP || id == R_REV || id == R_ATT || id == R_HOLD || id == R_REL;
}

/* pad i's value v (inside the row's range); 0 = not taken: an empty pad (but its VOLUME, PAN), BPM SYNC with no BPM */
static int pad_row_set(int i, int id, int32_t v)
{
    pl_pad_t *p = pl_pad(i);
    if (!p->smp && id != R_VOL && id != R_PAN) return 0;
    if ((id == R_START || id == R_LOOPPT || id == R_END) && bank_protected(i)) return 0;   /* (PROTECT: no edit) */
    switch (id) {
    case R_VOL: p->vol = (uint8_t)v; break;
    case R_PAN: p->pan = (int8_t)v; break;
    case R_PITCH: p->pitch = (int8_t)v; break;
    case R_FINE: p->fine = (int8_t)v; break;
    case R_SPEED: p->speed = (uint8_t)v; break;
    case R_SYNC:
        if (v && p->bpm10 < 200) return 0;
        p->sync = (uint8_t)v;
        break;
    case R_BPM:                           /* x 100; MANU: by 0.1 */
        pad_bpm(p, v < 4000 ? 0u : (uint32_t)(p->bpm_fine ? v : v / 10 * 10));
        if (!p->bpm10) p->sync = 0;
        break;
    case R_BUS: p->bus = (uint8_t)v; break;
    case R_START:
        if (U.edit_lock) {                /* REMAIN on: neither the loop point nor the end is passed */
            uint32_t lim = p->end > 64u ? p->end - 64u : 0;
            if (p->loop && p->lpt > p->start && p->lpt < lim) lim = p->lpt;
            if ((uint32_t)v > lim) v = (int32_t)lim;
        } else if ((uint32_t)v + 64u > p->end) {   /* off: they go along */
            if ((uint32_t)v + 64u > p->smp->frames) v = p->smp->frames > 64u ? (int32_t)p->smp->frames - 64 : 0;
            p->end = (uint32_t)v + 64u < p->smp->frames ? (uint32_t)v + 64u : p->smp->frames;
        }
        p->start = (uint32_t)v;
        if (p->lpt < p->start) p->lpt = p->start;
        break;
    case R_LOOPPT:
        if ((uint32_t)v < p->start) v = (int32_t)p->start;
        if ((uint32_t)v + 2u >= p->end) v = (int32_t)p->end - 3;
        p->lpt = (uint32_t)v;
        break;
    case R_END:
        if ((uint32_t)v < p->start + 64u) v = (int32_t)(p->start + 64u);
        if ((uint32_t)v > p->smp->frames) v = (int32_t)p->smp->frames;
        p->end = (uint32_t)v;
        if (p->lpt + 2u >= p->end) p->lpt = p->start;
        break;
    case R_GATE: p->gate = (uint8_t)v; break;
    case R_LOOP: p->loop = (uint8_t)v; if (v) p->oneshot = 0; break;
    case R_REV:
        if (p->rev != (uint8_t)v) {       /* (sounding: it turns, Reverse Type) */
            p->rev = (uint8_t)v;
            pl_pad_reverse(i);
        }
        break;
    case R_ONESHOT: p->oneshot = (uint8_t)v; if (v) p->loop = 0; break;
    case R_MGRP: p->mgrp = (uint8_t)v; break;
    case R_ATT: p->att = (uint8_t)v; break;
    case R_HOLD: p->hold = (uint8_t)v; break;
    case R_REL: p->rel = (uint8_t)v; break;
    case R_FIXVEL: p->fixvel = (uint8_t)v; break;
    case R_VINYL:
        p->vari = v ? PL_VARI_VINYL : p->vari ? p->vari : PL_VARI_OFF;
        if (v) {                          /* (its ranges are narrower) */
            if (p->pitch > 7) p->pitch = 7;
            p->fine = p->fine > 50 ? 50 : p->fine < -49 ? -49 : p->fine;
        }
        break;
    case R_VARI: if (!p->vari) return 0; p->vari = (uint8_t)(PL_VARI_OFF + v); break;
    case R_HUM: p->hum = (uint8_t)v; break;
    case R_GRATE: p->grate = (uint8_t)v; break;
    case R_GROOVE: p->groove = (uint8_t)v; break;
    default: return 0;
    }
    return 1;
}

static void row_set(int id, int32_t v)
{
    int32_t mn, mx;
    if (id >= R_FXP1 && id <= R_FXP3) { fx_used(); efx_put(fx_i(), fx_base(fx_i()) + id - R_FXP1, (int)v); return; }
    mn = row_min(id);
    mx = row_max(id);
    U.heads = 1;
    if (v < mn) v = mn;
    if (v > mx) v = mx;
    if (RD[id].f & RF_PAD) {              /* the selected sample's; REMAIN / COPY held: its bank's, mute group's too */
        int q, n = 0, g = P()->mgrp, bank = S.sel / PL_PADS;
        if (!pad_row_set(S.sel, id, v)) {
            notice(!P()->smp ? "the pad is empty" : id == R_SYNC ? "set the BPM first" : bank_protected(S.sel) ?
                   "BANK PROTECTED" : "-");
            return;
        }
        if (group_row(id) && (U.remain_held || (U.copy_held && g))) {
            for (q = 0; q < PL_NPAD; q++)
                if (q != S.sel && (U.remain_held ? q / PL_PADS == bank : pl_pad(q)->mgrp == g))
                    n += pad_row_set(q, id, v);
            if (U.remain_held) U.remain_used = 1;
            else U.copy_used = 1;
            notice("%s: %d more", U.remain_held ? "BANK" : "MUTE GROUP", n);
        }
        pl_pad_changed();
        changed();
        return;
    }
    switch (id) {
    case R_SCALE: S.scale = (uint8_t)v; break;
    case R_ROOT: S.root = (uint8_t)v; break;
    case R_OCT: S.octave = (int8_t)v; break;
    case R_LPLEN: S.lp_bars = (uint8_t)v; break;
    case R_LPTRIG: S.lp_gate = (uint8_t)v; break;
    case R_LPSRC: S.lp_src = (uint8_t)v; break;
    case R_LPBPM: if (loop_has()) S.lp_rate = (uint16_t)v; else tempo_put(v); break;
    case R_LPBUS: S.lp_bus = v == 3; S.ext_bus = (uint8_t)(v == 1 ? PL_BUS1 : v == 2 ? PL_BUS2 : PL_DRY); break;
    case R_LPREC: S.lp_rec = (uint8_t)v; break;
    case R_LPFB: S.lp_fb = (uint8_t)v; break;
    case R_LPMAX: {
        pl_loop_info_t li;
        pl_loop_info(&li);
        if (li.len) { notice("clear the loop first"); return; }
        S.lp_secs = (uint8_t)v;
        if (lp_buf) looper_free();       /* (the next take allocates it) */
        break;
    }
    case R_PATSEL: S.pat = (uint8_t)v; U.from_bar = 0; break;
    case R_TEMPO:
        tempo_put(v);
        U.rearm_t = uptime_ms();
        break;
    case R_BARS: case R_TSIG: {
        pl_pat_t *p = pl_pat(S.pat);
        if (pl_seq_recording()) { notice("not while recording"); return; }
        if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
        if (id == R_BARS) { p->bars = (uint8_t)v; p->ls = p->ll = 0; }
        else p->beats = (uint8_t)v;
        U.from_bar = 0;
        break;
    }
    case R_LSTART: case R_PLEN: {
        pl_pat_t *p = pl_pat(S.pat);
        int ls = id == R_LSTART ? (int)v - 1 : p->ls, l = 1 << (id == R_PLEN ? (int)v : plen_idx(p));
        if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
        if (id == R_LSTART && ls >= p->bars) return;   /* (LENGTH makes it longer) */
        if (id == R_LSTART && ls + l > p->bars) return;
        if (ls + l > 64) return;
        if (ls + l > p->bars) p->bars = (uint8_t)(ls + l);
        p->ls = (uint8_t)ls;
        p->ll = (uint8_t)(!ls && l == p->bars ? 0 : l);
        U.from_bar = (uint8_t)ls;
        break;
    }
    case R_STR: S.qstr = (uint8_t)(v + 1); break;
    case R_RECMODE: S.rec_tr = (uint8_t)v; break;
    case R_QZ: S.qz = (uint8_t)v; break;
    case R_SHUF: S.shuffle = (uint8_t)v; break;
    case R_METVOL: sess_file.click = (uint8_t)v; break;   /* (saved with the project: sess_save) */
    case R_RECLEN: S.rec_len = (uint8_t)v; U.rearm_t = uptime_ms(); break;
    case R_RTSIG: S.rec_tsig = (uint8_t)v; U.rearm_t = uptime_ms(); break;
    case R_RECSRC:
        if (rec_from >= 0 && pl_rec_on() != 1) { notice("stop REC first"); return; }
        S.rec_src = (uint8_t)v;
        U.rearm_t = uptime_ms();
        break;
    case R_INPAN: S.in_pan = (int8_t)v; break;
    case R_RECCH:
        if (rec_from >= 0 && pl_rec_on() != 1) { notice("stop REC first"); return; }
        S.rec_ch = (uint8_t)v;
        U.rearm_t = uptime_ms();
        break;
    case R_INMODE: S.in_mode = (uint8_t)v; input_set(); break;
    case R_RECMAX: S.rec_secs = (uint8_t)v; U.rearm_t = uptime_ms(); break;
    case R_EXTBUS: S.ext_bus = (uint8_t)v; S.lp_bus = 0; break;
    case R_EXTLVL: S.ext_lvl = (uint8_t)v; break;
    case R_SEND: S.send = (uint8_t)v; break;
    case R_RET: S.ret = (uint8_t)v; break;
    case R_DFX: if (v != dspfx.cur) dspfx_load((int)v); break;
    }
    push_all();
    changed();
}

void secs3(char *b, int n, uint32_t frames)
{
    uint32_t ms = frames / RATE * 1000u + frames % RATE * 1000u / RATE;
    snprintf(b, (size_t)n, "%u.%03us", (unsigned)(ms / 1000), (unsigned)(ms % 1000));
}

static void row_value(int id, char *v, int n)
{
    int32_t x = row_get(id);
    switch (id) {
    case R_PAN: case R_INPAN:
        if (x == PL_PAN_ML || x == PL_PAN_MR) { snprintf(v, (size_t)n, "MONO(%c)", x < 0 ? 'L' : 'R'); return; }
        snprintf(v, (size_t)n, x ? "%c%d" : "C", x < 0 ? 'L' : 'R', (int)(x < 0 ? -x : x)); return;
    case R_PITCH: snprintf(v, (size_t)n, "%+d.00", (int)x); return;
    case R_OCT: snprintf(v, (size_t)n, "%+d", (int)x); return;
    case R_FINE: snprintf(v, (size_t)n, "%c%d.%02d", x < 0 ? '-' : '+', (int)(x < 0 ? -x : x) / 100, (int)(x < 0 ? -x : x) % 100); return;
    case R_FIXVEL: snprintf(v, (size_t)n, "%s", x ? "Fix" : "Vel"); return;
    case R_RECLEN: if (x >= REC_INF) snprintf(v, (size_t)n, "INF"); else snprintf(v, (size_t)n, "%d", (int)x); return;
    case R_LPBPM: snprintf(v, (size_t)n, "%d.%d%s", (int)x / 10, (int)x % 10, loop_has() ? " %" : ""); return;
    case R_LPBUS: snprintf(v, (size_t)n, "%s", LPBUS_NAME[x & 3]); return;
    case R_SPEED: case R_HOLD: case R_LPFB: snprintf(v, (size_t)n, "%d %%", (int)x); return;
    case R_SHUF: if (S.qz < QZ_S16) snprintf(v, (size_t)n, "-"); else snprintf(v, (size_t)n, "%+d", (int)x); return;
    case R_STR: if (S.qz >= QZ_S16) snprintf(v, (size_t)n, "-"); else snprintf(v, (size_t)n, "%d %%", (int)x); return;
    case R_PLEN: snprintf(v, (size_t)n, "%d of %d", 1 << x, pl_pat(S.pat)->bars); return;
    case R_RECMODE: snprintf(v, (size_t)n, "%s", x ? "TR-REC" : "Real-Time"); return;
    case R_BPM:
        if (x < 2000) snprintf(v, (size_t)n, "-");
        else if (P()->bpm_fine || x % 10) snprintf(v, (size_t)n, "%d.%02d", (int)x / 100, (int)x % 100);
        else snprintf(v, (size_t)n, "%d.%d", (int)x / 100, (int)x / 10 % 10);
        return;
    case R_TEMPO: snprintf(v, (size_t)n, "%d.%d", (int)x / 10, (int)x % 10); return;
    case R_BUS: case R_EXTBUS: snprintf(v, (size_t)n, "%s", BUS_NAME[x % 3]); return;
    case R_SCALE: snprintf(v, (size_t)n, "%s", SCALE_NAME[x % 7]); return;
    case R_ROOT: snprintf(v, (size_t)n, "%s", NOTE_NAME[x % 12]); return;
    case R_START: case R_LOOPPT: case R_END: secs3(v, n, (uint32_t)x); return;
    case R_VINYL: snprintf(v, (size_t)n, "%s", x ? "Yes" : "No"); return;
    case R_VARI: snprintf(v, (size_t)n, "%s", !P()->vari ? "-" : x == 2 ? "Ensemble" : x ? "Backing" : "Off"); return;
    case R_HUM: snprintf(v, (size_t)n, "%s", x == 3 ? "High" : x == 2 ? "Mid" : x ? "Low" : "Off"); return;
    case R_GROOVE: snprintf(v, (size_t)n, "%s", GROOVE_NAME[x % 9]); return;
    case R_ZOOM: snprintf(v, (size_t)n, "x%d%s%s", 1 << x, U.edit_lock ? "" : " push", edit_snap ? " snap" : ""); return;
    case R_LOOP: snprintf(v, (size_t)n, "%s", LOOP_NAME[x % 3]); return;
    case R_MGRP: if (x) snprintf(v, (size_t)n, "%c", 'A' + (int)x - 1); else snprintf(v, (size_t)n, "-"); return;
    case R_LPLEN: snprintf(v, (size_t)n, "%s", LPLEN_NAME[x % 5]); return;
    case R_LPSRC: case R_RECSRC: snprintf(v, (size_t)n, "%s", x ? "ExtIn" : "Mix"); return;
    case R_LPMAX: case R_RECMAX: snprintf(v, (size_t)n, "%d s", (int)x); return;
    case R_PATSEL: {
        const pl_pat_t *p = pl_pat((int)x);
        snprintf(v, (size_t)n, "%c%d %s", 'A' + (int)x / PL_PADS, (int)x % PL_PADS + 1, p->n ? "" : "empty");
        return;
    }
    case R_TSIG: case R_RTSIG: snprintf(v, (size_t)n, "%d/4", (int)x); return;
    case R_QZ: snprintf(v, (size_t)n, "%s", QZ_NAME[x % QZ_N]); return;
    case R_RECCH: snprintf(v, (size_t)n, "%s", CH_NAME[x & 3]); return;
    case R_INMODE: snprintf(v, (size_t)n, "%s", IN_MODE_NAME[x % IN_MODE_N]); return;
    case R_FXP1: case R_FXP2: case R_FXP3: efx_text(fx_i(), fx_base(fx_i()) + id - R_FXP1, v, n); return;
    case R_DFX: snprintf(v, (size_t)n, "%.9s", x >= 0 && dspfx_info((int)x) ? dspfx_info((int)x)->name : "off"); return;
    case R_SYNC: case R_GATE: case R_REV: case R_ONESHOT: case R_LPTRIG:
        snprintf(v, (size_t)n, "%s", x ? "ON" : "OFF");
        return;
    }
    snprintf(v, (size_t)n, "%d", (int)x);
}

static const char *row_name(int id)
{
    if (id >= R_FXP1 && id <= R_FXP3) return mfx_pname(efx_type(fx_i()), fx_base(fx_i()) + id - R_FXP1);
    if (id == R_LPBPM && loop_has()) return "PLAY-RATE";
    return RD[id].name;
}

/* VALUE: a step of the row (fine with SHIFT: the region by single frames, the tempo by 0.1) */
static void row_jog(int id, int d)
{
    int32_t step = 1, ad = d < 0 ? -d : d;
    if (U.shift) U.shift_used = 1;
    if (id == R_START || id == R_LOOPPT || id == R_END) {
        uint32_t fr = P()->smp ? P()->smp->frames >> U.zoom : 0;
        int32_t old = row_get(id), v;
        step = U.shift ? 1 : (int32_t)(fr / 1000u > 1u ? fr / 1000u : 1u);
        if (ad > 2) step *= 4;            /* fast turns: further */
        U.zoom_row = (uint8_t)id;
        v = old + d * step;
        if (edit_snap && P()->smp && v > 0 && v < (int32_t)P()->smp->frames)
            v = (int32_t)zero_snap(P()->smp, (uint32_t)v, d > 0 ? 1 : -1);
        row_set(id, v);
        return;
    } else if (id == R_TEMPO || id == R_LPBPM)
        step = U.shift ? 1 : 10;
    else if (id == R_BPM)                 /* x 100: MANU 1.0 / 0.1, MANU-F 0.1 / 0.01 */
        step = (U.shift ? 1 : 10) * (P()->bpm_fine ? 1 : 10);
    if (id == R_BPM && row_get(id) < 4000 && d > 0) { row_set(id, tempo_now() * 10); return; }
    if (id >= R_FXP1 && id <= R_FXP3) { fx_used(); efx_jog(fx_i(), fx_base(fx_i()) + id - R_FXP1, d); return; }
    row_set(id, row_get(id) + d * step);
}

/* PAN knob r on a page: the cursor to row r, the value over the row's range; a dial-only row is
 * only selected */
static void row_knob(int r, int v)
{
    struct ui_list *l = &U.list[U.page];
    int id = pg_row(U.page, r);
    int32_t mn = row_min(id), mx = row_max(id);
    if (l->sel != r) ui_list_move(l, r - l->sel);
    U.dirty = 1;
    if (RD[id].f & RF_JOG) { notice("%s: jog", row_name(id)); return; }
    row_set(id, mn + (int32_t)muldiv((uint32_t)v, (uint32_t)(mx - mn), 127u));
}

/* ---------------------------------------------------------------- drawing */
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
            if (src[c] & (1 << k)) d |= (uint16_t)(3u << (2 * k));
        lcd_fb[page][x + 2 * c] = lcd_fb[page][x + 2 * c + 1] = (uint8_t)d;
        lcd_fb[page + 1][x + 2 * c] = lcd_fb[page + 1][x + 2 * c + 1] = (uint8_t)(d >> 8);
    }
}

static void title(const char *what)
{
    char t[TEXT_COLS + 1];
    if (U.live)                           /* LIVE MODE: its mark where the load was */
        snprintf(t, sizeof t, "%-7.7s %c %3u.%u%s LIVE", what, 'A' + S.bank, (unsigned)(tempo_now() / 10),
                 (unsigned)(tempo_now() % 10), U.sess_dirty ? "*" : " ");
    else
        snprintf(t, sizeof t, "%-7.7s %c %3u.%u%s %3u%%", what, 'A' + S.bank, (unsigned)(tempo_now() / 10),
                 (unsigned)(tempo_now() % 10), U.sess_dirty ? "*" : " ", (unsigned)U.ld_show);
    ui_title(t);
}

/* the last row: the soft keys (F1-F4): BPM SYNC, GATE, LOOP, REVERSE of the selected sample, lit when on (the SP's
 * LEDs), or their other page */
static void sp_softkeys(void)
{
    const pl_pad_t *p = P();
    int i;
    gfx_fill(0, 56, LCD_W, 8, 0);
    for (i = 0; i < 4; i++) {
        const char *l = "";
        int x = i * 32, on = 0, w;
        switch (sp_soft(i)) {
        case SP_BPM_SYNC: l = "SYNC"; on = p->sync; break;
        case SP_GATE: l = p->oneshot ? "1SHOT" : "GATE"; on = p->gate || p->oneshot; break;
        case SP_LOOP: l = p->loop == PL_LOOP_PP ? "P-P" : "LOOP"; on = p->loop != PL_LOOP_OFF; break;
        case SP_REVERSE: l = "REV"; on = p->rev; break;
        case SP_PITCH: l = "PITCH"; on = U.screen == SCR_PAGE && U.page == PG_PITCH; break;
        case SP_START_END: l = "STEND"; on = U.screen == SCR_PAGE && U.page == PG_EDIT; break;
        case SP_COPY: l = "COPY"; break;
        case SP_DEL: l = "DEL"; on = U.ptn_erase || U.mute_er; break;
        }
        w = (int)strlen(l) * FONT_W;
        gfx_text(x + (31 - w) / 2 + 1, 56, l);
        if (on) gfx_invert(x, 56, 31, 8);
    }
}

/* REMAIN held: the selected sample's parameters */
static void remain_draw(void)
{
    const pl_pad_t *p = P();
    char l[8], d[12], v[16];
    pad_label(l, sizeof l, S.sel);
    title("REMAIN");
    if (!p->smp) { gfx_printf(0, 2, "%s (empty)", l); return; }
    secs3(d, sizeof d, p->end - p->start);
    gfx_printf(0, 1, "%-3s %-8.8s %s", l, p->name, p->smp->stereo ? "ST" : "MONO");
    gfx_printf(0, 2, "LEN %-9s BPM %u.%u", d, (unsigned)(p->bpm10 / 10), (unsigned)(p->bpm10 % 10));   /* (21 columns) */
    row_value(R_PAN, v, sizeof v);
    gfx_printf(0, 3, "VOL %-3u %s %s", (unsigned)p->vol, v, BUS_NAME[p->bus % 3]);
    {                                     /* the pitch with its fine, in hundredths of a semitone */
        int c = 100 * p->pitch + p->fine, a = c < 0 ? -c : c;
        gfx_printf(0, 4, "PITCH %c%d.%02d SPD %u%%", c < 0 ? '-' : '+', a / 100, a % 100, (unsigned)p->speed);
    }
    gfx_printf(0, 5, "MUTE GRP %c %s%s", p->mgrp ? 'A' + p->mgrp - 1 : '-', p->fixvel ? "FIX VEL" : "",
               pad_muted(S.sel) ? " MUTED" : "");
    {
        int loop;
        uint32_t left = pl_pad_left(S.sel, &loop);
        secs3(d, sizeof d, left);
        if (loop) gfx_printf(0, 6, "playing: LOOP");
        else if (left) gfx_printf(0, 6, "REMAIN %s", d);
    }
}

static uint32_t meter_db(int32_t p)
{
    int32_t n = 14;
    uint32_t v;
    while (n > 0 && p < (1 << n)) n--;
    v = p > 0 ? (uint32_t)(n << 14) + (((uint32_t)p << (14 - n)) & 0x3fffu) : 0;
    return v > 7u << 14 ? v - (7u << 14) : 0;
}

/* row 6: the input's two sides, A and B ("!": over the top) */
static int input_meter(void)
{
    int k;
    int32_t pk[2] = { 0, 0 };
    if (!U.in_on || !((U.screen == SCR_PAGE && U.page == PG_SAMPLE) || U.stby == ST_REC)) return 0;
    pl_in_peak(&pk[0], &pk[1]);
    gfx_fill(0, 48, LCD_W, 8, 0);
    for (k = 0; k < 2; k++) {
        int x = 64 * k, w;
        char d[2] = { (char)('A' + k), 0 };
        U.in_pk[k] = pk[k] > U.in_pk[k] ? pk[k] : U.in_pk[k] - ((U.in_pk[k] + 7) >> 3);
        if (U.in_pk[k] >= 32000) d[0] = '!';
        gfx_text(x, 48, d);
        w = (int)((meter_db(U.in_pk[k]) * 54u + (8u << 14) - 1u) / (8u << 14));
        gfx_fill(x + FONT_W + 1, 50, w > 54 ? 54 : w > 1 ? w : 1, 5, 1);
    }
    return 1;
}

static void note_line(void)
{
    gfx_fill(0, 48, LCD_W, 8, 0);
    gfx_printf(0, 6, "%.21s", U.note);
    gfx_line_inv(6);
}

static int oct12(int n) { return n >= 0 ? n / 12 : -((-n + 11) / 12); }   /* (floor) */

static int pg_rows(int pg)
{
    if (pg == PG_FX) {                    /* (the effect's: 1..3 on each side) */
        int i = fx_i(), n = mfx_np(efx_type(i)) - fx_base(i);
        return n < 1 ? 1 : n > 3 ? 3 : n;
    }
    return pg == PG_STBY && U.stby == ST_RESAMPLE ? pg_n[pg] - 1 : pg_n[pg];
}

static void home_draw(void)
{
    const pl_pad_t *p = P();
    char l[8], t[TEXT_COLS + 1], d[12];
    pl_loop_info_t li;
    int pat = pl_seq_playing();
    title(U.mode == MD_VEL16 ? "16 VEL" : S.padmode == PM_CHROM ? "CHROMA" : S.padmode == PM_PATTERN ? "PATTERN" :
          "SAMPLE");
    pad_label(l, sizeof l, S.sel);
    if (S.padmode == PM_PATTERN) {
        const pl_pat_t *q = pl_pat(S.pat);
        gfx_printf(0, 1, "Ptn:%c-%d Meas:%u %u/4 %s", 'A' + S.pat / PL_PADS, S.pat % PL_PADS + 1, (unsigned)q->bars,
                   (unsigned)q->beats, q->n ? "" : "empty");
        snprintf(t, sizeof t, "PTN %c%d", 'A' + S.pat / PL_PADS, S.pat % PL_PADS + 1);
        big_text(4, 2, t);
    } else {
        if (p->smp) {
            secs3(d, sizeof d, p->end - p->start);
            gfx_printf(0, 1, "%-3s %-8.8s%9s %s", l, p->name, d, p->smp->stereo ? "st" : "mo");
        } else if (pad_lost(S.sel))
            gfx_printf(0, 1, "%-3s %.9s unread", l, pad_lost(S.sel));
        else
            gfx_printf(0, 1, "%-3s (empty)", l);
        if (S.padmode == PM_CHROM)        /* the scale, its root, the keys the pads play (low .. high), the way */
            snprintf(t, sizeof t, "%s %s", NOTE_NAME[S.root % 12], SCALE_NAME[S.scale % 7]);
        else snprintf(t, sizeof t, "%.10s", p->smp ? p->name : "-");
        big_text(4, 2, t);
    }
    if (pat >= 0) {
        uint32_t tk = pl_seq_tick(), bt = (uint32_t)pl_pat(pat)->beats * PL_PPQN;
        gfx_printf(0, 4, "PTN %c%d BAR:%u.%u/%u%s%s", 'A' + pat / PL_PADS, pat % PL_PADS + 1,
                   (unsigned)(tk / (bt ? bt : 1) + 1), (unsigned)(tk % (bt ? bt : 1) / PL_PPQN + 1), (unsigned)pl_pat(pat)->bars,
                   pl_seq_recording() == 2 ? " CNT" : pl_seq_recording() == 3 || pl_seq_recording() == 4 ? " WAIT" : pl_seq_recording() == 5 ? " REH" :
                   U.ptn_erase || U.mute_er ? " DEL" : U.mot_rec ? " MOT" : pl_seq_recording() ? " REC" : "",
                   pl_seq_queued() >= 0 ? " >" : "");
    } else if (S.padmode == PM_CHROM) {   /* the keys the pads play (the sample as it is: C4), the way */
        int lo = chrom_note(0), hi = chrom_note(PL_PADS - 1);
        gfx_printf(0, 4, "%s%d-%s%d %s", NOTE_NAME[(lo % 12 + 12) % 12], 4 + oct12(lo), NOTE_NAME[(hi % 12 + 12) % 12],
                   4 + oct12(hi), CHROM_NAME[S.chrom % 3]);
    } else
        gfx_printf(0, 4, "PTN %c%d stop BAR:%u", 'A' + S.pat / PL_PADS, S.pat % PL_PADS + 1, (unsigned)U.from_bar + 1);
    pl_loop_info(&li);
    secs3(d, sizeof d, li.len);
    gfx_printf(0, 5, "%-3s %-5s %-7.7s v%-2d", sess_file.mark_fn == MK_LOOPER ? "LP" : pl_sb_avail() >= RATE / 4u ? "SB*" : "SB", LP_ST[li.st % 6],
               li.len ? d : "", pl_voices());
    if (U.note[0]) note_line();
    else if (U.stby == ST_PTN) gfx_printf(0, 6, "Press an empty pad");
    else if (input_meter()) {}
    else if (rec_from >= 0) gfx_printf(0, 6, "%s %s %u s", rec_from == RS_RESAMPLE ? "RESAMPLE" : "REC",
                                       pl_rec_on() == 1 ? "waits" : "", (unsigned)(pl_rec_frames() / RATE));
    else if (imp_busy()) {
        int ip = 0;
        uint32_t pct = 0;
        char il[8] = "";
        if (imp_running(&ip, &pct)) pad_label(il, sizeof il, ip);
        gfx_printf(0, 6, "IMPORT %s %u%%", il, (unsigned)pct);
    } else gfx_printf(0, 6, "%c1:%-6.6s%s%c2:%-6.6s%s", S.fxbus ? ' ' : '>', mfx_name(S.et[1]), S.eo[1] ? "*" : " ",
                    S.fxbus ? '>' : ' ', mfx_name(S.et[2]), S.eo[2] ? "*" : " ");
    sp_softkeys();
}

static void row_text(int id, char *b, int n)
{
    char v[16];
    row_value(id, v, sizeof v);
    snprintf(b, (size_t)n, "%c%-10.10s %s", RD[id].f & RF_JOG ? '.' : ' ', row_name(id), v);
}

static void page_item(int i, char *b, void *ctx)
{
    (void)ctx;
    row_text(pg_row(U.page, i), b, TEXT_COLS + 1);
}

/* START/END: the outline (rows 4-5) with the points, zoomed around the last one moved */
static void wave_draw(void)
{
    const pl_pad_t *p = P();
    uint8_t w[WAVE_W];
    uint32_t a, len;
    int c, k;
    int32_t pos;
    if (!p->smp) { gfx_printf(0, 4, "(empty pad)"); return; }
    zoom_window(p->smp, U.zoom_row == R_END ? p->end : U.zoom_row == R_LOOPPT ? p->lpt : p->start, U.zoom, &a, &len);
    wave_view(p->smp, a, len, w);
    for (c = 0; c < WAVE_W; c++) {
        int h = (w[c] * 8) >> 8;          /* 0..8 above and below the middle of 16 rows */
        if (h) gfx_vline(c, 40 - h, 2 * h);
        else gfx_pixel(c, 40, 1);
    }
#define WX(f) ((int)muldiv((f) - a, WAVE_W - 1, len ? len : 1u))
    {
        uint32_t m[3] = { p->start, p->lpt, p->end };
        for (k = 0; k < 3; k++) {
            if (m[k] < a || m[k] > a + len) continue;
            if (k == 1 && (!p->loop || p->lpt == p->start)) continue;
            gfx_invert(WX(m[k]), 31, 1, 18);
        }
    }
    if ((pos = pl_pad_pos(S.sel)) >= (int32_t)a && pos <= (int32_t)(a + len)) gfx_vline(WX((uint32_t)pos), 32, 16);
#undef WX
}

/* the sampling standby, row 5: what is next, or how far the take is */
static void stby_line(void)
{
    char l[8] = "";
    int on = rec_from >= 0 ? pl_rec_on() : 0;
    uint32_t fr = pl_rec_frames();
    if (U.stby_pad >= 0) pad_label(l, sizeof l, U.stby_pad);
    if (on == 3) gfx_printf(0, 5, "%s count-in", l);
    else if (on == 2) {
        uint32_t bt = muldiv(fr, rec_bpm10, PER_MIN10);   /* beats gone */
        gfx_printf(0, 5, "%s REC %u.%us %u.%u", l, (unsigned)(fr / RATE), (unsigned)(fr % RATE * 10u / RATE),
                   (unsigned)(bt / S.rec_tsig + 1u), (unsigned)(bt % S.rec_tsig + 1u));
    } else if (U.stby_pad < 0) gfx_printf(0, 5, "Press an empty pad");
    else if (on == 1) gfx_printf(0, 5, "%s Press Pad to START", l);
    else gfx_printf(0, 5, "%s  REC: start", l);
}

/* SKIP-BACK: the ring's outline */
static void sb_draw(void)
{
    char d[12];
    int c;
    title("SKIPBCK");
    secs3(d, sizeof d, sbv.n);
    gfx_printf(0, 1, "SKIP BACK  %s", d);
    for (c = 0; c < WAVE_W; c++) {
        int h = sbv.pk[c] * 14 >> 8;
        if (h) gfx_vline(c, 32 - h, 2 * h);
        else gfx_pixel(c, 32, 1);
    }
    if (U.note[0]) note_line();
    else gfx_printf(0, 6, U.stby == ST_SB_PICK ? "Select Pad To Save" : T_REC ":save " T_EXIT ":drop");
}

static void page_draw(void)
{
    struct ui_list *l = &U.list[U.page];
    if (l->n != pg_rows(U.page)) {        /* (an effect with other rows) */
        int sel = l->sel;
        ui_list_init(l, pg_rows(U.page), pg_high(U.page));
        ui_list_set(l, sel < l->n ? sel : 0);
    }
    if (U.page == PG_FX) title(S.fxbus & 1 ? "BUS 2" : "BUS 1");
    else title(U.page == PG_STBY && U.stby == ST_RESAMPLE ? "RESAMPL" : PG_NAME[U.page]);
    ui_list_draw(l, 1, page_item, 0);
    if (U.page == PG_FX) {
        int i = fx_i();
        gfx_printf(0, 4, "%s %s", mfx_name(efx_type(i)), efx_on(i) ? "ON" : "OFF");
        gfx_printf(0, 5, "%s%s", mfx_np(efx_type(i)) <= 3 ? "" : fx_base(i) ? "sub-parameters" : "CTRL 1-3 (" T_VALUE ":sub)",
                   U.fx_lock && mfx_np(efx_type(i)) <= 3 ? "kept (" T_EXIT ")" : "");
    }
    if (U.page == PG_EDIT) wave_draw();
    if (U.page == PG_STBY) stby_line();
    if (U.note[0]) note_line();
    else if (U.stby == ST_PTN && U.stby_pad >= 0)
        gfx_printf(0, 6, "PTN %c%d  REC: start", 'A' + U.stby_pad / PL_PADS, U.stby_pad % PL_PADS + 1);
    else if (U.page == PG_STBY && U.stby == ST_RESAMPLE)
        gfx_printf(0, 6, "END Snap %s", sess_file.end_snap ? "ON" : "OFF");
    else if (U.page == PG_LOOPER) {
        pl_loop_info_t li;
        char a[12], b[12];
        pl_loop_info(&li);
        secs3(a, sizeof a, li.pos);
        secs3(b, sizeof b, li.len);
        gfx_fill(0, 48, LCD_W, 8, 0);
        gfx_printf(0, 6, "%-5s%s/%s%s", LP_ST[li.st % 6], a, b, S.lp_dub ? " D" : li.can_undo ? " u" : "");
    } else if (U.page == PG_DSP) gfx_printf(0, 6, T_VALUE ": its parameters");
    else
        input_meter();
    sp_softkeys();
}

/* what the open screen shows that moves with no key: the loop draws again only when this changed.  Keys,
 * faders and notices set U.dirty */
#define SIG(v) (h = (h ^ (uint32_t)(v)) * 0x01000193u)
static uint32_t live_sig(void)
{
    uint32_t h = 0x811c9dc5u;
    const pl_pad_t *p = P();
    pl_loop_info_t li;
    int pat = pl_seq_playing();
    if (uptime_ms() - U.ld_t >= 500) {
        U.ld_t = uptime_ms();
        U.ld_show = ld_max > 999 ? 999 : ld_max;
    }
    SIG(U.ld_show); SIG(U.sess_dirty); SIG(S.bank); SIG(tempo_now()); SIG(U.stby); SIG(U.stby_pad); SIG(pl_sb_avail() >= RATE / 4u); SIG(S.sel); SIG(S.pat); SIG(S.padmode);
    SIG((uintptr_t)p->smp); SIG(p->start); SIG(p->end); SIG(p->lpt);   /* (an import fills the pad) */
    SIG(p->sync); SIG(p->gate); SIG(p->oneshot); SIG(p->loop); SIG(p->rev); SIG(p->fixvel);   /* (the soft keys) */
    SIG(U.mode); SIG(U.live); SIG(U.remain_held && !U.remain_used); SIG(sp_soft(0));
    if (U.remain_held && !U.remain_used && p->smp) SIG(pl_playing(S.sel / PL_PADS) >> (S.sel % PL_PADS) & 1 ? uptime_ms() / LIVE_MS : 0);
    SIG(E->pad_mute[0] ^ E->pad_mute[1] ^ E->pad_mute[2]);
    SIG(U.val_held);
    if (U.page == PG_DSP) SIG(dspfx.cur);
    if (U.in_on && ((U.screen == SCR_PAGE && U.page == PG_SAMPLE) || U.stby == ST_REC))
        SIG(uptime_ms() / LIVE_MS);       /* the input's meter on the screen: live */
    pl_loop_info(&li);
    if (U.screen == SCR_PAGE) {
        if (U.page == PG_EDIT) SIG(pl_pad_pos(S.sel) < 0 ? 0 : uptime_ms() / LIVE_MS + 1u);
        if (U.page == PG_LOOPER) { SIG(li.st); SIG(li.pos / (RATE / 8)); SIG(li.len); SIG(li.can_undo); SIG(S.lp_dub); }
        if (rec_from >= 0) { SIG(pl_rec_on()); SIG(pl_rec_frames() / (RATE / 10u)); }
        return h;
    }
    SIG(pat);
    if (pat >= 0) {
        uint32_t bt = (uint32_t)pl_pat(pat)->beats * PL_PPQN;
        SIG(pl_seq_tick() / PL_PPQN + (bt ? 0 : 1)); SIG(pl_seq_recording()); SIG(pl_seq_queued());
    }
    SIG(li.st); SIG(li.len); SIG(pl_voices()); SIG(xr_count);
    if (rec_from >= 0) { SIG(pl_rec_on()); SIG(pl_rec_frames() / RATE); }
    if (imp_busy()) {
        int ip = 0;
        uint32_t pct = 0;
        SIG(imp_running(&ip, &pct)); SIG(ip); SIG(pct);
    }
    return h;
}
#undef SIG

static void redraw(void)
{
    sp_context(U.screen == SCR_PAGE ? CTX_PAGE : CTX_TOP);
    gfx_clear();
    if (U.remain_held && !U.remain_used) remain_draw();   /* REMAIN held alone: the sample's parameters */
    else if (U.stby >= ST_SB_VIEW) sb_draw();
    else if (U.screen == SCR_PAGE) page_draw();
    else home_draw();
    lcd_flush();
}

/* ---------------------------------------------------------------- menus */
static void load_progress(uint32_t d, uint32_t t) { ui_progress("Load", "reading...", d, t); }
static void copy_progress(uint32_t d, uint32_t t) { ui_progress("Save as", "copying samples...", d, t); }
static void import_progress(uint32_t d, uint32_t t) { ui_progress("Import", "finishing...", d, t); }
void write_progress(uint32_t d, uint32_t t) { ui_progress("Write", "writing...", d, t); }
static void imports_poll(void);
/* the imports done and in their pads: before power off and project operations */
static void imports_finish(void) { imp_wait(import_progress); imports_poll(); }

static void sess_save(void)
{
    char path[64];
    sess_file.magic = SESS_MAGIC;
    sess_file.proj = U.proj;
    kf_mkdirs(app_dir());
    snprintf(path, sizeof path, "%s/SESSION.BIN", app_dir());
    kf_write(path, &sess_file, sizeof sess_file);
}

/* PROJECT.BIN (the samples are files already: written when they came in) */
static int project_save(void)
{
    int r;
    uint32_t t0 = uptime_ms();
    if (!sys_storage_ok()) { notice("no card"); return -1; }
    if (proj_foreign) {
        U.sess_dirty = 0;
        notice("P%02u kept: save as", (unsigned)U.proj);
        return -1;
    }
    r = proj_save(U.proj, &S);
    U.sess_dirty = 0;
    if (r) notice("save failed (%d)", r);
    elog("save P%02u: %d, %u ms", (unsigned)U.proj, r, (unsigned)(uptime_ms() - t0));
    sess_save();
    return r;
}

static void ctl_reset(void)               /* the controls' targets moved under them: each catches its value again */
{
    U.caught = 0;
}

static void project_load(int n)
{
    int r;
    uint32_t t0 = uptime_ms(), whole, st, rb;
    if (rec_from >= 0) rec_stop_to(pl_rec_on() == 1 || pl_rec_on() == 3 ? 0 : 1);
    stby_end();
    imports_finish();
    looper_free();
    sess_defaults();                      /* (an older file's session is shorter: the rest keeps these) */
    r = proj_load(n, &S, load_progress);
    U.proj = (uint8_t)n;
    /* not read (proj.h: -2 .. -4; the pads and the session still the last project's): the slot kept as it is on
     * the card, never saved over (a save would clean its samples) */
    proj_foreign = r == -2 || r == -3 || r == -4;
    if (r == 1 || r == -4) {              /* none (or another build's): the folder's A1.WAV .. as pads */
        int k;
        proj_clear();
        sess_defaults();
        k = proj_load_wavs(n, load_progress);
        if (r == -4) notice("P%02d other build: kept", n);
        else if (k) notice("P%02d: %d WAVs as pads", n, k);
        else notice("P%02d: new project", n);
    } else if (r == -2 || r == -3) {
        proj_clear();
        sess_defaults();
        notice("P%02d: unread %d: kept", n, r);
    } else if (r < 0) notice("P%02d: load error %d", n, r);
    else notice("P%02d loaded", n);
    sess_check();
    push_all();
    input_set();
    skipback_alloc();
    sess_save();
    ctl_reset();
    U.sess_dirty = 0;
    U.dirty = 1;
    whole = proj_mem(&st, &rb);
    elog("load P%02d: %d, %u ms, mem %u K, strm %u, rings %u K, heap %u K", n, r, (unsigned)(uptime_ms() - t0),
         (unsigned)(whole >> 10), (unsigned)st, (unsigned)(rb >> 10), (unsigned)(pool_free_bytes() >> 10));
}

const char *proj_name(int n);
static void name_put(int n, const char *s);
static int pick_project(const char *t)
{
    char (*items)[TEXT_COLS + 1] = pool_alloc(NPROJ * (TEXT_COLS + 1));   /* (2.6 KB only while it is open) */
    const char **ptr = pool_alloc(NPROJ * sizeof *ptr);
    int i;
    if (!items || !ptr) {
        if (items) pool_free(items);
        if (ptr) pool_free(ptr);
        notice("no memory");
        return -1;
    }
    for (i = 0; i < NPROJ; i++) {
        char path[48];
        proj_path(path, sizeof path, i, "PROJECT.BIN");
        snprintf(items[i], sizeof items[i], "P%02d %s%.15s", i, kf_exists(path) == 1 ? "*" : "", proj_name(i));
        ptr[i] = items[i];
    }
    i = ui_menu(t, ptr, NPROJ, U.proj);
    pool_free(items);
    pool_free(ptr);
    return i;
}

static void project_menu(void)
{
    static const char *const it[] = { "save project", "load project", "save as...", "new project", "memory" };
    int i = ui_menu("PROJECT", it, 5, 0), n, r;
    char a[22], b[22];
    uint32_t st, rb, whole;
    U.dirty = 1;
    switch (i) {
    case 0: if (!project_save()) notice("P%02d saved", U.proj); break;
    case 1:
        if ((n = pick_project("Load project")) < 0) break;
        if (rec_from >= 0) rec_stop();    /* (the take into its pad before the save: else only its file, cleaned) */
        imports_finish();                 /* (into their pads, saved with them) */
        if (U.sess_dirty && sys_storage_ok()) project_save();   /* (nothing is lost: this one first) */
        project_load(n);
        break;
    case 2:                               /* the samples copied, PROJECT.BIN there, then loaded from there */
        if ((n = pick_project("Save as")) < 0) break;
        if (n == U.proj) { project_save(); break; }
        if (!sys_storage_ok()) { notice("no card"); break; }
        {                                 /* (the slot is wiped first: a project there is asked, as "new project") */
            char path[48];
            proj_path(path, sizeof path, n, "PROJECT.BIN");
            if (kf_exists(path) == 1 && !ui_confirm("Save as", "that project's pads", "erased?")) break;
        }
        if (rec_from >= 0) rec_stop();
        imports_finish();                 /* (into their pads first: they go along) */
        proj_wipe(n);
        r = proj_copy_files(n, copy_progress);
        elog("save as P%02d: copy %d", n, r);
        if (r) { notice("save as: copy failed"); break; }
        name_put(n, proj_name(U.proj));
        U.proj = (uint8_t)n;
        proj_foreign = 0;                 /* (a slot of this build's now) */
        if (project_save()) break;
        project_load(n);
        notice("P%02d saved", n);
        break;
    case 3:                               /* in an empty slot (or one emptied) */
        if ((n = pick_project("New project in")) < 0) break;
        {
            char path[48];
            proj_path(path, sizeof path, n, "PROJECT.BIN");
            if (kf_exists(path) == 1 && !ui_confirm("New project", "that project's pads", "erased?")) break;
        }
        if (rec_from >= 0) rec_stop();    /* (into its pad, then saved with the project it was recorded in) */
        stby_end();
        imports_finish();
        if (U.sess_dirty && sys_storage_ok()) project_save();
        looper_free();
        proj_clear();
        if (sys_storage_ok()) proj_wipe(n);
        proj_foreign = 0;
        sess_defaults();
        U.proj = (uint8_t)n;
        name_put(n, "");
        push_all();
        input_set();
        skipback_alloc();
        ctl_reset();
        notice("new project (P%02d)", U.proj);
        changed();
        break;
    case 4:
        whole = proj_mem(&st, &rb);
        snprintf(a, sizeof a, "free %u KB", (unsigned)(pool_free_bytes() >> 10));
        snprintf(b, sizeof b, "mem %uK strm %u", (unsigned)(whole >> 10), (unsigned)st);
        ui_message("Memory", a, b);
        break;
    }
}

static void go_home(void);

/* the pad a pad hit names (DEL, COPY, EXCHANGE: "Press Pad"); -1 = none.  The hit comes through the pad handler
 * (asking: it neither plays nor selects); the bank buttons or VALUE move the bank, EXIT cancels */
int ask_pad(const char *what, const char *l2)
{
    struct panel_event e;
    int bank = S.bank, k, r = -1;
    U.ask_hit = -1;
    U.asking = 1;
    for (;;) {
        gfx_clear();
        ui_title(what);
        gfx_printf(0, 2, "Press Pad");
        if (l2) gfx_printf(0, 3, "%.21s", l2);
        gfx_printf(0, 4, "bank %c", 'A' + bank);
        if (U.ask_proj >= 0) gfx_printf(0, 5, "P%02d%s " T_ROWS, U.ask_proj, U.ask_proj == U.proj ? " " : "*");
        gfx_printf(0, 6, T_EXIT ": cancel");
        lcd_flush();
        if ((k = U.ask_hit) >= 0) { r = bank * PL_PADS + k; break; }
        if (!app_get(&e, 20)) continue;
        if (e.type == EV_JOG) { bank = (bank + PL_BANKS + (e.value > 0 ? 1 : -1)) % PL_BANKS; continue; }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_BANK_DN || k == SP_BANK_UP) bank = (bank + PL_BANKS + (k == SP_BANK_UP ? 1 : -1)) % PL_BANKS;
        else if (U.ask_proj >= 0 && (k == SP_UP || k == SP_DOWN))
            U.ask_proj = (int8_t)(k == SP_UP ? (U.ask_proj ? U.ask_proj - 1 : 0) : U.ask_proj < NPROJ - 1 ? U.ask_proj + 1 : NPROJ - 1);
        else if (k == SP_EXIT && e.type == EV_PRESS) break;
    }
    U.asking = 0;
    U.dirty = 1;
    return r;
}

/* a value screen (BANK VOLUME, the PAD SETTING values ...): VALUE turns it (apply: at once), EXIT / VALUE press
 * ends; bank: the bank buttons move S.bank and get() reads the new one's */
void value_screen(const char *what, int (*get)(void), void (*set)(int), int mn, int mx, int bank,
                         void (*show)(int v, char *b, int n))
{
    struct panel_event e;
    char t[TEXT_COLS + 1], v[16];
    for (;;) {
        int x = get(), k;
        gfx_clear();
        if (bank) snprintf(t, sizeof t, "%s %c", what, 'A' + S.bank);
        else snprintf(t, sizeof t, "%s", what);
        ui_title(t);
        if (show) show(x, v, sizeof v);
        else snprintf(v, sizeof v, "%d", x);
        big_text(4, 2, v);
        ui_bar(4, 44, 120, 6, (uint32_t)(x - mn), (uint32_t)(mx - mn));
        gfx_printf(0, 6, "jog  " T_EXIT ": end");
        lcd_flush();
        if (!app_get(&e, 50)) continue;
        if (e.type == EV_JOG) {
            x += e.value * (U.shift ? 1 : (mx - mn > 200 ? 10 : 1));
            set(x < mn ? mn : x > mx ? mx : x);
            continue;
        }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (bank && (k == SP_BANK_DN || k == SP_BANK_UP)) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (k == SP_EXIT || k == SP_VALUE) break;
    }
    U.dirty = 1;
}

static int bankvol_get(void) { return S.bank_vol[S.bank % PL_BANKS]; }
static void bankvol_set(int v)
{
    S.bank_vol[S.bank % PL_BANKS] = (uint8_t)v;
    push_all();
    changed();
}

/* PAD LINK GROUPS (SHIFT + pad 7) and MUTE GROUP (SHIFT + pad 8): VALUE picks the group A-J, pads add or take
 * samples (a link group 4 at most, a mute group 16); the bank buttons move the bank; EXIT ends */
static void group_screen(int link)
{
    struct panel_event e;
    int g = 0, k, i, n;
    char t[TEXT_COLS + 1];
    U.ask_hit = -1;
    U.asking = 1;
    for (;;) {
        gfx_clear();
        snprintf(t, sizeof t, "%s  %c", link ? "PAD LINK GROUPS" : "MUTE GROUP", 'A' + g);
        ui_title(t);
        for (i = n = 0; i < PL_NPAD; i++) {   /* the group's samples, as labels */
            int in = link ? 0 : pl_pad(i)->mgrp == g + 1;
            if (link)
                for (k = 0; k < 4; k++) in |= S.plink[g][k] == i + 1;
            if (!in) continue;
            if (n < 18) {
                char l[8];
                pad_label(l, sizeof l, i);
                gfx_printf((n % 6) * 3 + (n % 6) / 2, 1 + n / 6, "%s", l);
            }
            n++;
        }
        gfx_printf(0, 4, "%d of %d  bank %c", n, link ? 4 : 16, 'A' + S.bank);
        gfx_printf(0, 5, "pads: in / out");
        gfx_printf(0, 6, "jog: group  " T_EXIT);
        lcd_flush();
        if ((k = U.ask_hit) >= 0) {
            int pad = S.bank * PL_PADS + k;
            U.ask_hit = -1;
            if (link) {
                for (i = 0; i < 4 && S.plink[g][i] != pad + 1; i++)
                    ;
                if (i < 4) S.plink[g][i] = 0;
                else {
                    for (i = 0; i < 4 && S.plink[g][i]; i++)
                        ;
                    if (i < 4) S.plink[g][i] = (uint8_t)(pad + 1);
                    else notice("4 pads at most");
                }
            } else if (pl_pad(pad)->mgrp == g + 1) pl_pad(pad)->mgrp = 0;
            else if (n >= 16) notice("16 samples at most");
            else pl_pad(pad)->mgrp = (uint8_t)(g + 1);
            changed();
            continue;
        }
        if (!app_get(&e, 20)) continue;
        if (e.type == EV_JOG) { g = (g + PL_BANKS + (e.value > 0 ? 1 : -1)) % PL_BANKS; continue; }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (k == SP_EXIT && e.type == EV_PRESS) break;
    }
    U.asking = 0;
    U.dirty = 1;
}

/* TEMPO SEL / TAP TEMPO (SHIFT + pad 11): VALUE sets the project's tempo (SHIFT: by 0.1), pads tap it */
static void bpm_show(int v, char *b, int n) { snprintf(b, (size_t)n, "%d.%d", v / 10, v % 10); }
static void tempo_set(int v) { row_set(R_TEMPO, v); }
static void tempo_screen(void)
{
    struct panel_event e;
    uint32_t tap[5] = { 0 }, n = 0;
    char v[16], t[TEXT_COLS + 1];
    int k;
    U.ask_hit = -1;
    U.asking = 1;
    for (;;) {
        gfx_clear();
        if (S.tempo_sel) snprintf(t, sizeof t, "TEMPO SEL  BANK %c", 'A' + S.bank);
        else snprintf(t, sizeof t, "TEMPO SEL  PROJECT");
        ui_title(t);
        bpm_show(tempo_now(), v, sizeof v);
        big_text(4, 2, v);
        gfx_printf(0, 5, "pads: TAP TEMPO");
        gfx_printf(0, 6, T_ROWS " PRJ/BNK");
        lcd_flush();
        if ((k = U.ask_hit) >= 0) {       /* a tap: the mean of the last four intervals */
            uint32_t now = uptime_ms(), i;
            U.ask_hit = -1;
            if (n && now - tap[(n - 1) % 5] > 2000u) n = 0;   /* (a pause: a new count) */
            tap[n % 5] = now;
            n++;
            if (n >= 2) {
                uint32_t m = n < 5 ? n : 5, first = tap[(n - m) % 5], d = (now - first) / (m - 1);
                if (d) {
                    i = 600000u / d;
                    tempo_set((int)(i < 400 ? 400 : i > 2000 ? 2000 : i));
                }
            }
            continue;
        }
        if (U.shift && !sp_down(SP_SHIFT)) U.shift = 0;   /* (its release may come here) */
        if (!app_get(&e, 20)) continue;
        if (e.type == EV_JOG) {
            int x = tempo_now() + e.value * (U.shift ? 1 : 10);
            tempo_set(x < 400 ? 400 : x > 2000 ? 2000 : x);
            continue;
        }
        if (e.type != EV_PRESS) continue;
        k = sp_key(e.code);
        if (k == SP_UP || k == SP_DOWN) { S.tempo_sel = k == SP_DOWN; push_all(); changed(); }
        else if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (k == SP_SHIFT) U.shift = 1;
        else if (k == SP_EXIT || k == SP_VALUE) break;
    }
    U.asking = 0;
    U.dirty = 1;
}

/* the browser's preview (F3 / PLAY on a WAV), with the engine as it is: the WAV's start in memory at its own rate
 * (wav_preview: 1 MB of the file at most), played by the selected pad, its rate made up by the pad's pitch + fine
 * (wav_rate_cents).  The pad's own state is kept and put back when the preview stops (moving, STOP, leaving: before
 * the import goes on); a pattern that hits the pad meanwhile plays the preview */
static pl_pad_t pv_saved;
static pl_smp_t pv_smp;
static void *pv_mem;
static int pv_pad = -1, pv_cut;
static uint32_t pv_rate;
static char pv_path[256];

static void pad_put(int i, const pl_pad_t *src)   /* the whole pad, its sample last (none meanwhile: the render
                                          * starts no voice of it, its voices off: pl_kill) */
{
    pl_pad_t *p = pl_pad(i), t = *src;
    pl_smp_t *s = t.smp;
    p->smp = 0;
    pl_kill(i);
    t.smp = 0;
    *p = t;
    p->smp = s;
    pl_pad_changed();
}

static int pv_stop(void)
{
    if (pv_pad < 0) return 0;
    pad_put(pv_pad, &pv_saved);           /* (the preview's voices off before its frames go) */
    pool_free(pv_mem);
    pv_mem = 0;
    pv_pad = -1;
    pv_path[0] = 0;
    return 1;
}

/* the first read is in (wav_preview): the selected pad takes the preview and sounds while the rest is read */
static uint32_t pv_t0, pv_first_ms;
static void pv_ready(void *ctx)
{
    int32_t c = wav_rate_cents(pv_rate), semi = (c + 50 + 4800) / 100 - 48;   /* (rounded: fine -50..49 cents) */
    pl_pad_t t;
    (void)ctx;
    memset(&t, 0, sizeof t);
    pad_defaults(&t);
    t.bus = PL_DRY;
    t.pitch = (int8_t)(semi < -12 ? -12 : semi > 12 ? 12 : semi);
    t.fine = (int8_t)(c - 100 * t.pitch < -50 ? -50 : c - 100 * t.pitch > 50 ? 50 : c - 100 * t.pitch);
    t.end = pv_smp.frames;
    t.smp = &pv_smp;
    snprintf(t.name, sizeof t.name, "preview");
    pv_pad = S.sel;
    pv_saved = *pl_pad(pv_pad);
    pad_put(pv_pad, &t);
    pl_pad_on(pv_pad, 127, 0);
    pv_first_ms = uptime_ms() - pv_t0;
}

static int pv_play(const char *path, char *info, int n)
{
    uint32_t cs;
    const char *err;
    void *mem;
    if (pv_pad >= 0 && strcmp(pv_path, path)) pv_stop();
    if (pv_pad >= 0) pl_pad_on(pv_pad, 127, 0);   /* the same one again: from its start */
    else {
        pv_t0 = uptime_ms();
        err = wav_preview(path, PV_BYTES, &pv_smp, &pv_rate, &pv_cut, &mem, pv_ready, 0);
        if (err) {
            pv_stop();                    /* (none: it fails only before it sounds) */
            snprintf(info, (size_t)n, "%.21s", err);
            elog("preview: %s: %.40s", err, path);
            return 0;
        }
        pv_mem = mem;
        snprintf(pv_path, sizeof pv_path, "%s", path);
        elog("preview %u Hz %s %u fr%s: sounds at %u ms, read in %u ms", (unsigned)pv_rate,
             pv_smp.stereo ? "st" : "mo", (unsigned)pv_smp.frames, pv_cut ? " (start)" : "", (unsigned)pv_first_ms,
             (unsigned)(uptime_ms() - pv_t0));
    }
    cs = pv_smp.frames * 100u / pv_rate;
    snprintf(info, (size_t)n, "> %s %u.%02us  STOP", pv_cut ? "first" : "play", (unsigned)(cs / 100), (unsigned)(cs % 100));
    return 1;
}

/* the tempo of pad p's whole sample, from its attacks, LO..HI BPM: x 100, 0 none; -1 no memory */
static int32_t bpm_detect(const pl_pad_t *p, int lo, int hi)
{
    enum { CH = 4096 };
    const pl_smp_t *m = p->smp;
    uint32_t fr = m->frames, at, n = BPMDET_ENV(fr, RATE), k, b;
    uint16_t *env;
    int16_t *x = (int16_t *)pool_alloc(CH * 4u);
    struct bpmdet d;
    if (n > 120u * BPMDET_HZ) n = 120u * BPMDET_HZ;   /* (two minutes say it all) */
    env = (uint16_t *)pool_alloc(n * 2u);
    if (!x || !env) {
        if (x) pool_free(x);
        if (env) pool_free(env);
        return -1;
    }
    bpmdet_init(&d, RATE, env, n);
    for (at = 0; at < fr && d.n < n; at += k) {
        k = fr - at < CH ? fr - at : CH;
        if (!(at / CH % 32u)) ui_progress("BPM DETECT", "analyzing...", at, fr);
        if (wav_frames(m, at, k, x)) break;
        bpmdet_feed(&d, x, k, m->stereo);
    }
    b = bpmdet_run(&d, lo, hi);
    elog("bpm %d-%d: %u steps, %u", lo, hi, (unsigned)d.n, (unsigned)b);
    pool_free(x);
    pool_free(env);
    return (int32_t)b;
}

/* any WAVs of the card into new files of the project (16-bit at PL_SR, converted once: ui/wav.c, OPTIMIZATIONS.md 6: a
 * load is then a read), in the background (bgimp.c): the UI and the pads go on; a pad takes its when done (idle).
 * The pad first ("Press Pad"), then the file; several (ASSIGN + jog marks them): the pads after it, consecutive */
static void import_wav(void)
{
    static const br_preview_t pv = { pv_play, pv_stop };
    char path[256], name[16], dst[48], nm[24];
    const char *b, *d;
    int k, i, r, pad, done = 0;
    if (!sys_storage_ok()) { notice("no card"); return; }
    if (pl_seq_recording()) pl_seq_rec(0, 0);   /* (a preview's hit is no pattern note) */
    if ((pad = ask_pad("IMPORT SAMPLE", "to which it goes")) < 0) return;
    S.sel = (uint8_t)pad;
    if (pad / PL_PADS != S.bank) bank_step(pad / PL_PADS - S.bank);
    S.sel = (uint8_t)pad;
    /* (the manual's IMPORT folder first, when there is one; then the last one browsed) */
    r = browse_more(file_stat("/IMPORT", 0) == 2 ? "/IMPORT" : "/", path, sizeof path, &pv, PL_NPAD - pad);
    pv_stop();
    U.dirty = 1;
    if (!r) return;
    for (i = 0; i < r && pad + i < PL_NPAD; i++) {
        if (!browse_picked(i, path, sizeof path) || !pad_ok_to_fill(pad + i, "Import")) continue;
        if (strlen(path) >= sizeof ((imp_job_t *)0)->src) { notice("import: long path"); continue; }
        if (new_file(name, sizeof name, dst, sizeof dst)) { notice("import: card error"); return; }
        b = strrchr(path, '/');
        b = b ? b + 1 : path;
        d = strrchr(b, '.');
        for (k = 0; k < 23 && b + k < (d ? d : b + 64) && b[k]; k++) nm[k] = b[k];
        nm[k] = 0;
        while (imp_queue(path, U.proj, name, pad + i, nm)) {   /* (the queue full: one done first) */
            ui_progress("IMPORT", "Working...", (uint32_t)i, (uint32_t)r);
            delay_ms(20);
            imports_poll();
        }
        done++;
        pad_label(dst, sizeof dst, pad + i);
        elog("import -> %s pad %s queued: %.40s", name, dst, path);
    }
    if (done == 1) notice("import: converting");
    else if (done) notice("import %d: converting", done);
}

/* the imports done: into their pads */
static void imports_poll(void)
{
    imp_job_t j;
    while (imp_done(&j)) {
        char l[8];
        int32_t b;
        pad_label(l, sizeof l, j.pad);
        elog("import %s pad %s: %u Hz %u fr %s%s, %u ms: %s", j.file, l, (unsigned)j.res.rate, (unsigned)j.res.frames,
             j.res.stereo ? "st" : "mo", j.res.sinc ? " conv" : "", (unsigned)j.res.ms, j.err ? j.err : "ok");
        if (j.proj != U.proj) continue;   /* (another project's: its file is cleaned at that one's save) */
        if (j.err) { notice("%s: %s", l, j.err);   /* (the pad: the import's error) */ continue; }
        file_to_pad(j.pad, j.file, "import", j.label);
        if (sess_file.bpm_auto && pl_pad(j.pad)->smp &&   /* BPM Auto Dtct */
            (b = bpm_detect(pl_pad(j.pad), BPM_LO[sess_file.bpm_rng], BPM_HI[sess_file.bpm_rng])) > 0) {
            pad_bpm(pl_pad(j.pad), ((uint32_t)b + 5u) / 10u * 10u);
            pl_pad_changed();
            changed();
        }
    }
}

/* the pads for `what`, one or more, any bank: lit = taken, blinking = has a sample.  1: VALUE pressed, some taken */
static int pads_ask(const char *what, uint32_t *m)
{
    struct panel_event e;
    char t[TEXT_COLS + 1];
    int i, k, n, r = 0;
    memset(m, 0, (PL_NPAD + 31) / 32 * 4);
    app_pads(1);
    for (;;) {
        for (i = n = 0; i < PL_NPAD; i++) n += m[i >> 5] >> (i & 31) & 1;
        gfx_clear();
        snprintf(t, sizeof t, "%s  %c", what, 'A' + S.bank);
        ui_title(t);
        gfx_printf(0, 2, "Press Pad: in / out");
        gfx_printf(0, 3, "%d samples", n);
        gfx_printf(0, 6, T_VALUE ": OK  " T_EXIT);
        lcd_flush();
        for (i = 0; i < PL_PADS; i++) {
            int p = S.bank * PL_PADS + i;
            dev_pad_led(i, m[p >> 5] >> (p & 31) & 1 ? LED_ON : pl_pad(p)->smp ? LED_BLINK : LED_OFF);
        }
        if ((k = app_pads_hit()) >= 0) {
            int p = S.bank * PL_PADS + k;
            if (pl_pad(p)->smp) m[p >> 5] ^= 1u << (p & 31);
            continue;
        }
        if (!app_event(&e, 20)) continue;
        if (e.type == EV_JOG) { bank_step(e.value > 0 ? 1 : -1); continue; }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (e.type != EV_PRESS) continue;
        else if (k == SP_EXIT) break;
        else if (k == SP_VALUE && n) { r = 1; break; }
    }
    app_pads(0);
    return r;
}

static void export_wav(void)
{
    uint32_t m[(PL_NPAD + 31) / 32];
    char path[64], l[8];
    int i, k, n = 0;
    if (!sys_storage_ok()) { notice("no card"); return; }
    if (!pads_ask("EXPORT SAMPLE", m)) return;
    snprintf(path, sizeof path, "%s/EXPORT", app_dir());
    kf_mkdirs(path);
    for (i = 0; i < PL_NPAD; i++) {
        const pl_pad_t *p = pl_pad(i);
        if (!(m[i >> 5] >> (i & 31) & 1) || !p->smp) continue;
        pad_label(l, sizeof l, i);
        for (k = 1; k < 1000; k++) {
            snprintf(path, sizeof path, "%s/EXPORT/%s_%03d.WAV", app_dir(), l, k);
            if (!kf_exists(path)) break;
        }
        if (k == 1000 || wav_copy(p->smp, p->start, p->end, path, 4096u, write_progress)) { notice("%s: export failed", l); return; }
        n++;
    }
    notice("%d in EXPORT", n);
    U.dirty = 1;
}

/* RENAME: the project (32 characters: NAMES.BIN, the unit's), the selected sample (23) */
static struct { uint32_t magic; char n[NPROJ][33]; } names;
#define NAMES_MAGIC 0x314d414eu           /* "NAM1" */
static void names_load(void)
{
    char path[64];
    int i;
    snprintf(path, sizeof path, "%s/NAMES.BIN", app_dir());
    if (!sys_storage_ok() || kf_read(path, &names, sizeof names) != (int)sizeof names || names.magic != NAMES_MAGIC)
        memset(&names, 0, sizeof names);
    for (i = 0; i < NPROJ; i++) names.n[i][32] = 0;
}
static int names_save(void)
{
    char path[64];
    names.magic = NAMES_MAGIC;
    snprintf(path, sizeof path, "%s/NAMES.BIN", app_dir());
    return kf_write(path, &names, sizeof names) < 0;
}
static void name_put(int n, const char *s)
{
    char t[33];                           /* (s may be another project's) */
    snprintf(t, sizeof t, "%s", s);
    if (!strcmp(names.n[n], t)) return;
    memcpy(names.n[n], t, sizeof t);
    if (!sys_storage_ok() || names_save()) notice("name: card error");
}
const char *proj_name(int n) { return names.n[n]; }

static void rename_menu(void)
{
    static const char *const it[] = { "PROJECT", "NAME" };
    int i = ui_menu("RENAME", it, 2, 1);
    char t[33];
    U.dirty = 1;
    if (i == 0) {
        snprintf(t, sizeof t, "%s", names.n[U.proj]);
        if (ui_text_input("PROJECT", t, sizeof t)) name_put(U.proj, t);
    } else if (i == 1) {
        if (!P()->smp) { notice("the pad is empty"); return; }
        if (bank_protected(S.sel)) { notice("BANK PROTECTED"); return; }
        snprintf(t, sizeof t, "%s", P()->name);
        if (!ui_text_input("NAME", t, sizeof P()->name)) return;
        snprintf(P()->name, sizeof P()->name, "%.23s", t);
        changed();
    }
}

/* FACTORY RESET: SYSTEM DATA the unit's settings and the effects' (this project's, the FAVORITES'); ALL DATA the
 * projects too (their PROJECT.BIN and samples; EXPORT and what this application did not write stay) */
static void factory_menu(void)
{
    static const char *const it[] = { "ALL DATA", "SYSTEM DATA" };
    static const char *const F[3] = { "SESSION.BIN", "FAVORITE.BIN", "NAMES.BIN" };
    int i = ui_menu("FACTORY RESET", it, 2, 1), n;
    char path[48];
    U.dirty = 1;
    if (i < 0) return;
    if (!sys_storage_ok()) { notice("no card"); return; }
    if (!ui_confirm("FACTORY RESET", it[i], i ? "initialize?" : "all projects erased?")) return;
    if (!i && !ui_confirm("ALL DATA", "every project and", "sample erased. OK?")) return;
    if (pl_seq_playing() >= 0) pl_seq_stop();
    if (rec_from >= 0) rec_stop_to(0);
    stby_end();
    imports_finish();
    if (!i) {
        chain_stop();
        looper_free();
        proj_clear();
        for (n = 0; n < NPROJ; n++) {
            ui_progress("FACTORY RESET", "Working...", (uint32_t)n, NPROJ);
            proj_path(path, sizeof path, n, 0);
            if (kf_exists(path) == 2) proj_wipe(n);
        }
        memset(&names, 0, sizeof names);
        sess_defaults();
        proj_foreign = 0;
        U.proj = 0;
    }
    for (n = 0; n < (i ? 2 : 3); n++) {
        snprintf(path, sizeof path, "%s/%s", app_dir(), F[n]);
        if (kf_exists(path) == 1) kf_remove(path);
    }
    sys_defaults();
    efx_init();
    efx_defaults();
    sess_check();
    push_all();
    input_set();
    skipback_alloc();
    ctl_reset();
    sess_save();
    changed();
    elog("factory reset: %s", it[i]);
    ui_message("FACTORY RESET", "Please Power OFF", 0);
}

/* IMPORT/EXPORT (SHIFT + pad 14) */
static void impexp_menu(void)
{
    static const char *const it[] = { "IMPORT SAMPLE", "EXPORT SAMPLE", "MULTIPAD" };
    int i = ui_menu("IMPORT/EXPORT", it, 3, 0);
    U.dirty = 1;
    if (i == 0) import_wav();
    else if (i == 1) export_wav();
    else if (i == 2) multipad_export();
}

/* a new file of [a, b) of the pad's sample (times gain) */
static pl_smp_t *edit_file(const char *what, uint32_t a, uint32_t b, uint32_t gain)
{
    char name[16], path[48];
    const char *err;
    pl_smp_t *n;
    uint32_t t0 = uptime_ms();
    int r;
    if (!sys_storage_ok()) { notice("no card"); return 0; }
    if (new_file(name, sizeof name, path, sizeof path)) { notice("%s: card error", what); return 0; }
    r = gain ? wav_copy(P()->smp, a, b, path, gain, write_progress) :   /* (0: EMPHASIS) */
        wav_emphasis(P()->smp, a, b, path, write_progress);
    elog("%s %s -> %s %u fr gain %u: %d, %u ms", what, P()->smp->file, name, (unsigned)(b - a), (unsigned)gain, r,
         (unsigned)(uptime_ms() - t0));
    if (r) { notice("%s: card error", what); return 0; }
    if (!(n = smp_load(U.proj, name, &err))) { notice("%s: %s", what, err); return 0; }
    return n;
}

/* START/END's VALUE menu and SHIFT + START/END (the SP's process menu and CHOP, as far as phase 1 goes) */
static void edit_menu(void)
{
    static const char *const it[] = { "TRUNCATE", "NORMALIZE", "EMPHASIS", "CANCEL" };
    pl_pad_t *p = P();
    pl_smp_t *n;
    int i;
    if (!p->smp) { notice("the pad is empty"); return; }
    if (bank_protected(S.sel)) { notice("BANK PROTECTED"); return; }
    i = ui_menu("SAMPLE EDIT", it, 4, 0);
    U.dirty = 1;
    switch (i) {
    case 0: {                             /* the region as a file of its own; the parameters kept */
        uint32_t l = p->lpt > p->start ? p->lpt - p->start : 0, len = p->end - p->start;
        if (!(n = edit_file("truncate", p->start, p->end, 4096u))) break;
        pad_set(S.sel, n);                /* (the region: the whole new file) */
        pad_region(S.sel, 0, len < n->frames ? len : n->frames, l);
        notice("truncated");
        changed();
        break;
    }
    case 1: {                             /* a new file: every pad that plays this sample hears it */
        uint32_t pk = wav_peak(p->smp, 0, p->smp->frames, write_progress), g;
        g = (31651u << 12) / (pk ? pk : 1u);   /* -0.3 dBFS, Q12; +36 dB at most */
        if (g > 64u << 12) g = 64u << 12;
        if (g <= 4096u) { notice("already at the top"); break; }
        if (!(n = edit_file("normalize", 0, p->smp->frames, g))) break;
        pads_replace(p->smp, n);
        notice("normalized");
        changed();
        break;
    }
    case 2:                               /* the highs up: a new file, as NORMALIZE */
        if (!(n = edit_file("emphasis", 0, p->smp->frames, 0))) break;
        pads_replace(p->smp, n);
        notice("emphasis");
        changed();
        break;
    }
}

static void looper_menu(void)
{
    static const char *const it[] = { "play / stop", "clear", "undo / redo", "copy to pad", "free memory" };
    pl_loop_info_t li;
    int i = ui_menu("LOOPER", it, 5, 0);
    U.dirty = 1;
    pl_loop_info(&li);
    switch (i) {
    case 0: pl_loop_play(li.st == LP_STOP || li.st == LP_OFF); break;
    case 1: pl_loop_clear(); S.lp_rate = 1000; push_all(); notice("loop cleared"); break;
    case 2: notice(pl_loop_undo() ? "loop: undo" : "nothing to undo"); break;
    case 3: loop_to_pad(); break;
    case 4: pl_loop_clear(); looper_free(); notice("looper memory freed"); break;
    }
}

static void motion_drop(int kind);

/* PATTERN EDIT's VALUE menu (the motions here too: DEL + REVERSE are two pages of one key on this panel) */
static void pattern_menu(void)
{
    static const char *const it[] = { "DUPLICATE", "CROP", "QUANTIZE", "ERASE PAD'S HITS", "DELETE PATTERN", "UNDO",
                                      "ERASE EFX MOTION", "ERASE PAD MUTES" };
    pl_pat_t *p = pl_pat(S.pat);
    int i;
    uint32_t n;
    if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
    i = ui_menu("PATTERN EDIT", it, 8, 0);
    U.dirty = 1;
    switch (i) {
    case 0:
        pat_snapshot(S.pat);
        pl_seq_lock();
        if (seq_double(p)) notice("can't duplicate");
        pl_seq_unlock();
        changed();
        break;
    case 1:
        pat_snapshot(S.pat);
        pl_seq_lock();
        if (seq_crop(p)) notice("can't crop");
        else notice("CROP: %u bars", p->bars);
        pl_seq_unlock();
        U.from_bar = 0;
        changed();
        break;
    case 2: quantize_screen(); break;
    case 3:
        pat_snapshot(S.pat);
        pl_seq_lock();
        n = seq_erase(p, S.sel);
        pl_seq_unlock();
        notice("%u hits erased", (unsigned)n);
        changed();
        break;
    case 4:
        if (!p->n || !ui_confirm("DELETE", "the pattern's hits", "erased?")) break;
        pat_snapshot(S.pat);
        pl_seq_lock();
        seq_erase(p, -1);
        pl_seq_unlock();
        notice("pattern deleted");
        changed();
        break;
    case 5: pat_undo_swap(); break;
    case 6: motion_drop(PL_EV_FX); break;
    case 7: motion_drop(PL_EV_MUTE); break;
    }
}

/* BPM SET AUTO: the tempo from the length, or from the whole sample's attacks inside a range */
static void bpm_auto(void)
{
    static const char *const it[] = { "SX (Length)", "100-199", "80-159", "70-139", "50-99" };
    static const uint8_t LO[5] = { 0, 100, 80, 70, 50 }, HI[5] = { 0, 199, 159, 139, 99 };
    pl_pad_t *p = P();
    uint32_t b = 0;
    int i = ui_menu("BPM RANGE?", it, 5, 0);
    U.dirty = 1;
    if (i < 0 || !ui_confirm("BPM SET AUTO", it[i], p->name)) return;
    if (!i) b = smp_bpm_guess(p->end - p->start) * 10u;
    else {
        int32_t r = bpm_detect(p, LO[i], HI[i]);
        if (r < 0) { notice("no memory"); return; }
        b = (uint32_t)r;
    }
    if (!b) { notice("no tempo found"); return; }
    p->bpm_fine = 0;
    pad_bpm(p, i ? (b + 5u) / 10u * 10u : b);   /* (by 0.1, as MANU) */
    pl_pad_changed();
    changed();
    notice("BPM %u.%u", (unsigned)(p->bpm10 / 10), (unsigned)(p->bpm10 % 10));
}

/* PITCH/SPEED's VALUE press: BPM SET */
static void bpm_menu(void)
{
    static const char *const it[] = { "AUTO", "MANU   (0.1)", "MANU-F (0.01)" };
    int i, k;
    if (!P()->smp) { notice("the pad is empty"); return; }
    i = ui_menu("BPM SET", it, 3, P()->bpm_fine ? 2 : 1);
    if (i < 0) return;
    if (!i) { bpm_auto(); return; }
    P()->bpm_fine = i == 2;
    if (i == 1) P()->bpm_c = 0;
    pl_pad_changed();
    changed();
    for (k = 0; k < pg_n[PG_PITCH]; k++)
        if (PG_ROWS[PG_PITCH][k] == R_BPM) ui_list_set(&U.list[PG_PITCH], k);
}

/* VALUE pressed on a page: its menu */
static void page_menu(int pg)
{
    switch (pg) {
    case PG_PITCH: bpm_menu(); break;
    case PG_EDIT: edit_menu(); break;
    case PG_LOOPER: looper_menu(); break;
    case PG_PATTERN: pattern_menu(); break;
    case PG_FX: if (U.fx_lock) U.fx_sub ^= 1; break;   /* (kept: its other side) */
    case PG_SAMPLE: efx_input_screen(); break;   /* INPUT FX */
    case PG_DSP:                          /* the kernel's editor: the module, its parameters, the return, its rate */
        fxui_screen(idle, pad_event);
        S.ret = (uint8_t)dspfx.ret;
        push_all();
        ctl_reset();
        changed();
        break;
    }
    U.dirty = 1;
}

static void go_home(void)
{
    U.screen = SCR_HOME;
    U.dirty = 1;
    U.caught &= ~CT_PAGE;                 /* (the PAN knobs: the pads' pans again) */
}

/* a page's button: the page; again: back (the SP's screens) */
static void open_page(int pg)
{
    if (U.screen == SCR_PAGE && U.page == pg) { go_home(); return; }
    U.screen = SCR_PAGE;
    U.page = pg;
    U.dirty = 1;
    U.caught &= ~CT_PAGE;                 /* (the PAN knobs: this page's rows) */
}

/* ---------------------------------------------------------------- the faders, the knobs */
/* control c's target (ctl.h: 0-7 the faders, 8-15 PAN, 16-23 REV), as a position 0..127; -1 = none; -2 = a row the
 * jog sets (the knob selects it, no catch) */
static int ctl_pos(int c)
{
    int i = c & 7;
    if (c < 8) return pl_pad(S.bank * PL_PADS + i)->vol;
    if (c < 16) {
        int id;
        int32_t mn, mx;
        if (U.screen != SCR_PAGE) return (pl_pad(S.bank * PL_PADS + i)->pan + 50) * 127 / 100;
        if (i >= pg_rows(U.page)) return -1;
        id = pg_row(U.page, i);
        if (RD[id].f & RF_JOG) return -2; /* (selected only: row_knob) */
        mn = row_min(id);
        mx = row_max(id);
        return mx <= mn ? -1 : (int)muldiv((uint32_t)(row_get(id) - mn), 127u, (uint32_t)(mx - mn));
    }
    if (i < 6) return efx_pos(MFX_B1 + i / 3, fx_base(MFX_B1 + i / 3) + i % 3);
    return i == 6 ? S.send : S.ret;
}

static void ctl_set(int c, int v)
{
    int i = c & 7;
    pl_pad_t *p = pl_pad(S.bank * PL_PADS + i);
    if (c < 8) {
        p->vol = (uint8_t)v;
        pl_pad_changed();
        notice("%c%d VOLUME %d", 'A' + S.bank, i + 1, v);
    } else if (c < 16 && U.screen != SCR_PAGE) {
        p->pan = (int8_t)(v * 100 / 127 - 50);
        pl_pad_changed();
        notice("%c%d PAN %d", 'A' + S.bank, i + 1, p->pan);
    } else if (c < 16) {
        char t[16];
        int id = pg_row(U.page, i);
        row_knob(i, v);
        row_value(id, t, sizeof t);
        notice("%s %s", row_name(id), t);
        return;
    } else if (i < 6) {
        int e = MFX_B1 + i / 3, k = fx_base(e) + i % 3;
        char t[12];
        fx_used();
        efx_knob(e, k, v);
        efx_text(e, k, t, sizeof t);
        notice("%d %.10s %s", i / 3 + 1, mfx_pname(efx_type(e), k), t);
    } else if (i == 6) {
        S.send = (uint8_t)v;
        push_all();
        notice("dsp send %d", v);
    } else {
        S.ret = (uint8_t)v;
        dspfx_return(v);
        notice("dsp return %d", v);
    }
    changed();
}

/* control c moved from a to v: it drives its target once it passed the value ("Catch": no jump after a bank, a page or
 * a project change), or at once (Direct: Edit Knob Mode, EFX Knob Mode) */
static void ctl_move(int c, int a, int v)
{
    int cur;
    if (c == CTL_REV(3 * (S.fxbus & 1) + 2) && sp_down(SP_MFX)) {   /* MFX + CTRL 3: the MFX */
        int n;
        (void)mfx_list_direct(&n);
        U.caught &= ~(1u << c);
        mfx_to(v * n / 128);
        return;
    }
    cur = ctl_pos(c);
    if (cur == -1) return;
    if (cur >= 0 && !(U.caught >> c & 1) &&
        !(c >= CTL_REV(0) && c < CTL_REV(6) ? sess_file.efx_knob : sess_file.edit_direct)) {
        int lo = a < v ? a : v, hi = a < v ? v : a;
        if (cur < lo || cur > hi) {
            char b[12];
            if (c >= CTL_PAN(0) && c < CTL_PAN(0) + 8 && U.screen == SCR_PAGE)   /* (its row at once: the jog sets it) */
                ui_list_move(&U.list[U.page], (c & 7) - U.list[U.page].sel);
            notice("%s: %s to %d", ctl_name(c, b, sizeof b), v < cur ? "up" : "down", cur);
            return;
        }
    }
    U.caught |= 1u << c;
    ctl_set(c, v);
}

void bank_step(int d)
{
    S.bank = (uint8_t)((S.bank + PL_BANKS + d) % PL_BANKS);
    if (S.padmode != PM_PATTERN) S.sel = (uint8_t)(S.bank * PL_PADS + S.sel % PL_PADS);
    ctl_reset();                          /* (the faders: the new bank's pads) */
    E->bpm10 = (uint16_t)tempo_now();     /* (TEMPO SEL BANK: this bank's) */
    changed();
}

static void controls_poll(void)
{
    static uint8_t sub;
    uint32_t m = ctl_poll(&ctls);
    int i;
    if (sub != (U.val_held || (U.fx_lock && U.fx_sub))) {   /* the CTRLs: main <-> sub */
        sub ^= 1;
        U.caught &= ~(CT_FX | (U.page == PG_FX ? CT_PAGE : 0));
    }
    if (!m) return;
    for (i = 0; i < CTL_N; i++) {
        int v;
        if (!(m & (1u << i))) continue;
        v = ctl_value(i);
        if (i == CTL_MASTER) { master_set(v); notice("master %d", v); continue; }
        ctl_move(i, U.fader[i], v);
        U.fader[i] = (uint8_t)v;
    }
}

/* ---------------------------------------------------------------- LEDs */
/* the keys with an LED: the pads, REC, PHANTOM (PATTERN SELECT), INPUT (EXT SOURCE), ASSIGN (SHIFT), UN/REDO (HOLD);
 * the others' state is on the screen.  An LED is set only when it changes (keymap_dp008.c) */
static void leds(void)
{
    static uint32_t last;
    pl_loop_info_t li;
    int i, pat = pl_seq_playing(), fx = sp_down(SP_BUS_FX), b = MFX_B1 + (S.fxbus & 1);
    uint32_t mask = pl_playing(S.bank);
    if (uptime_ms() - last < 30) return;
    last = uptime_ms();
    for (i = 0; i < PL_PADS && !U.own_leds; i++) {
        int m, pad = S.bank * PL_PADS + i;
        if (fx)                           /* BUS FX held: DIRECT FX 1-5, the one that is on lit */
            m = i >= 5 ? LED_OFF : S.eo[b] && S.et[b] == S.dfx5[i] ? LED_ON : LED_BLINK;
        else if (U.stby == ST_PTN) m = pad == U.stby_pad ? LED_ON : ptn_free(pad) ? LED_BLINK : LED_OFF;
        else if (S.padmode == PM_PATTERN && !pl_seq_recording() && !(U.stby && U.stby_pad < 0))   /* lit: a pattern; blinking: playing; fast: next */
            m = pat == pad ? LED_BLINK : pl_seq_queued() == pad ? LED_FAST : pl_pat(pad)->n ? LED_ON : LED_OFF;
        else if (U.stby == ST_SB_PICK || ((U.stby == ST_REC || U.stby == ST_RESAMPLE) &&
                 (rec_from < 0 || pl_rec_on() == 1) && (pad == U.stby_pad || pad_free(pad))))
            m = pad == U.stby_pad ? LED_ON : pad_free(pad) ? LED_BLINK : LED_OFF;   /* sampling: the empty pads */
        else if (U.stby && pad == U.stby_pad) m = LED_FAST;   /* the one it goes to */
        else if (U.remain_held)           /* the bus (the SP's colours): BUS FX's bus lit, the other blinks, DRY dark */
            m = !pl_pad(pad)->smp || pl_pad(pad)->bus == PL_DRY ? LED_OFF :
                pl_pad(pad)->bus == PL_BUS1 + (S.fxbus & 1) ? LED_ON : LED_BLINK;
        else if (U.mute_latch || (U.shift && U.rev_down))   /* Pad MUTE: the muted pads */
            m = pad_muted(pad) ? LED_ON : LED_OFF;
        else if ((mask >> i & 1) || (U.held >> i & 1))
            m = LED_ON;
        else
            m = pad_muted(pad) ? LED_BLINK : LED_OFF;
        dev_pad_led(i, m);
    }
    pl_loop_info(&li);
    sp_led(SP_REC, rec_from >= 0 ? (pl_rec_on() == 2 ? LED_ON : LED_FAST) : U.stby ? LED_BLINK : pl_seq_recording() ? LED_ON :
           li.st == LP_REC ? LED_FAST : li.st == LP_ARMED || li.st == LP_DUB ? LED_BLINK : LED_OFF);
    sp_led(SP_PTN_SELECT, S.padmode == PM_PATTERN ? LED_ON : S.padmode == PM_CHROM || pat >= 0 ? LED_BLINK : LED_OFF);
    sp_led(SP_EXT_SRC, S.ext_on ? LED_ON : LED_OFF);
    sp_led(SP_SHIFT, U.shift ? LED_ON : U.mute_latch ? LED_BLINK : LED_OFF);
    sp_led(SP_HOLD, U.paused ? LED_BLINK : U.hold_held ? LED_ON : LED_OFF);
}

/* ---------------------------------------------------------------- SP actions */
/* STOP (EXIT x4, SHIFT + EXIT): every sample and the pattern; x4 also unmutes the pads (Pad MUTE) */
static void stop_all(int unmute)
{
    int i;
    pl_stop_all();
    if (sess_file.mark_fn == MK_LOOPER) pl_loop_play(0);   /* (the looper's STOP: SHIFT + EXIT, EXIT x4) */
    if (U.paused) { U.paused = 0; pl_pause(0); }
    U.roll_latch = 0;
    if (unmute) {
        for (i = 0; i < (PL_NPAD + 31) / 32; i++) E->pad_mute[i] = 0;
        U.mute_latch = 0;
    }
    notice("STOP");
}

/* the bank's samples' value: BPM SYNC / GATE ALL ON/OFF (SHIFT + the soft key): on unless the selected one is */
static void bank_all(int id, const char *what)
{
    int q, n = 0, v = !row_get(id), b = S.sel / PL_PADS;
    for (q = b * PL_PADS; q < (b + 1) * PL_PADS; q++) n += pad_row_set(q, id, v);
    pl_pad_changed();
    changed();
    notice("%s ALL %s (%d)", what, v ? "ON" : "OFF", n);
}

/* the soft keys: BPM SYNC, GATE, LOOP, REVERSE (the selected sample's; REMAIN / COPY held: its bank's, its mute
 * group's too) */
static void soft_key(int sp)
{
    const pl_pad_t *p = P();
    switch (sp) {
    case SP_BPM_SYNC:
        if (U.shift) { U.shift_used = 1; bank_all(R_SYNC, "SYNC"); }
        else row_set(R_SYNC, !p->sync);
        break;
    case SP_GATE:
        if (U.val_held) { U.val_used = 1; row_set(R_ONESHOT, !p->oneshot); }   /* VALUE + GATE: one-shot */
        else if (U.shift) { U.shift_used = 1; bank_all(R_GATE, "GATE"); }
        else if (p->oneshot) row_set(R_ONESHOT, 0);
        else row_set(R_GATE, !p->gate);
        break;
    case SP_LOOP:
        if (U.shift) { U.shift_used = 1; row_set(R_LOOP, p->loop == PL_LOOP_PP ? PL_LOOP_OFF : PL_LOOP_PP); }
        else row_set(R_LOOP, p->loop ? PL_LOOP_OFF : PL_LOOP_ON);
        break;
    case SP_REVERSE: row_set(R_REV, !p->rev); break;
    }
    U.dirty = 1;
}

/* REMAIN + pad: the sample between BUS FX's bus and DRY */
static void bus_toggle(int pad)
{
    pl_pad_t *p = pl_pad(pad);
    char l[8];
    if (!p->smp) return;
    p->bus = p->bus == PL_DRY ? (uint8_t)(PL_BUS1 + (S.fxbus & 1)) : (uint8_t)PL_DRY;
    pl_pad_changed();
    changed();
    pad_label(l, sizeof l, pad);
    notice("%s %s", l, BUS_NAME[p->bus % 3]);
}

static void bank_bus_toggle(void)         /* REMAIN + a bank button: the bank's samples, as the selected one goes */
{
    int q, b = S.bank, to = P()->bus == PL_DRY ? PL_BUS1 + (S.fxbus & 1) : PL_DRY;
    for (q = b * PL_PADS; q < (b + 1) * PL_PADS; q++)
        if (pl_pad(q)->smp) pl_pad(q)->bus = (uint8_t)to;
    pl_pad_changed();
    changed();
    notice("BANK %c %s", 'A' + b, BUS_NAME[to % 3]);
}

static void fx_swap(void)                 /* REMAIN + BUS FX: BUS 1's and BUS 2's effects trade (values kept) */
{
    efx_swap();
    U.caught &= ~CT_FX;
    notice("BUS 1 <-> BUS 2");
}

/* DEL: a sample (a pattern), "Press Pad", then confirm; DEL + EXIT: the bank */
static void del_key(int bank)
{
    int t, q, pat = S.padmode == PM_PATTERN;
    char l[8], m[22];
    if (bank) {
        snprintf(m, sizeof m, "bank %c's %s", 'A' + S.bank, pat ? "patterns" : "samples");
        if (S.protect >> S.bank & 1) { notice("BANK PROTECTED"); return; }
        if (!ui_confirm("DELETE BANK", m, "OK?")) return;
        for (q = S.bank * PL_PADS; q < (S.bank + 1) * PL_PADS; q++)
            if (pat) {
                pl_seq_lock();
                seq_erase(pl_pat(q), -1);
                pl_seq_unlock();
            } else {
                pad_clear(q);
                pl_pad(q)->name[0] = 0;
            }
        notice("bank %c deleted", 'A' + S.bank);
        changed();
        return;
    }
    if ((t = ask_pad(pat ? "DELETE PATTERN" : "DELETE SAMPLE", 0)) < 0) return;
    if (bank_protected(t)) { notice("BANK PROTECTED"); return; }
    pad_label(l, sizeof l, t);
    if (pat) {
        if (!pl_pat(t)->n || !ui_confirm("DELETE PATTERN", l, "OK?")) return;
        if (pl_seq_playing() == t) pl_seq_stop();
        pat_snapshot(t);
        pl_seq_lock();
        seq_erase(pl_pat(t), -1);
        pl_seq_unlock();
    } else {
        if ((!pl_pad(t)->smp && !pad_lost(t)) ||
            !ui_confirm("DELETE SAMPLE", l, pl_pad(t)->smp ? pl_pad(t)->name : pad_lost(t)))
            return;
        pad_clear(t);
        pl_pad(t)->name[0] = 0;
    }
    notice("%s deleted", l);
    changed();
}

/* a pad's sample and settings into project n's pad t (ask: "overwrite?").  0 ok */
static int copy_to_proj(int s, int n, int t, int ask)
{
    char name[16], path[48], l[TEXT_COLS + 1], a[8];
    const pl_smp_t *m = pl_pad(s)->smp;
    int r;
    pad_label(a, sizeof a, t);
    snprintf(l, sizeof l, "P%02d %s: overwrite?", n, a);
    if (ask && !ui_confirm("COPY to project", l, "")) return -1;
    proj_path(path, sizeof path, n, 0);
    if (!sys_storage_ok() || kf_mkdirs(path) < 0 || smp_new_name(n, name, sizeof name)) { notice("COPY: card error"); return -1; }
    proj_path(path, sizeof path, n, name);
    r = wav_copy(m, 0, m->frames, path, 4096u, write_progress);
    if (!r) r = proj_put_pad(n, t, pl_pad(s), name, &S);
    elog("copy to P%02d %s: %d", n, a, r);
    notice(r == -9 ? "BANK PROTECTED" : r == -4 ? "open P%02d once first" : r ? "COPY: card error" : "copied to P%02d", n);
    return r;
}

/* COPY: the source, then the destination ("Press Pad"); COPY + EXIT: the bank to another */
static void copy_key(int bank)
{
    int s, t, q, pat = S.padmode == PM_PATTERN, pr;
    char a[8], b[8];
    if (bank) {
        if (S.protect >> S.bank & 1) { notice("BANK PROTECTED"); return; }
        snprintf(a, sizeof a, "%c", 'A' + S.bank);
        U.ask_proj = (int8_t)U.proj;      /* UP / DOWN: the project */
        t = ask_pad("COPY BANK", "of the target bank");
        pr = U.ask_proj;
        U.ask_proj = -1;
        if (t < 0) return;
        t /= PL_PADS;
        if (pr != U.proj) {               /* into another project: its pads with a sample (patterns: all) */
            snprintf(b, sizeof b, "%c>%c", 'A' + S.bank, 'A' + t);
            if (!ui_confirm("COPY to project", b, "overwrite there?")) return;
            for (q = 0; q < PL_PADS; q++) {
                int from = S.bank * PL_PADS + q, to = t * PL_PADS + q, r = 0;
                if (pat) r = proj_put_pat(pr, to, pl_pat(from), &S);
                else if (pl_pad(from)->smp) r = copy_to_proj(from, pr, to, 0);
                if (r) { notice(r == -9 ? "BANK PROTECTED" : r == -4 ? "open P%02d once first" : "COPY: card error", pr); return; }
            }
            notice("bank %s P%02d", b, pr);
            return;
        }
        if (t == S.bank) return;
        if (S.protect >> t & 1) { notice("BANK PROTECTED"); return; }
        snprintf(b, sizeof b, "%c -> %c", 'A' + S.bank, 'A' + t);
        if (!ui_confirm("COPY BANK", b, "overwrite?")) return;
        for (q = 0; q < PL_PADS; q++) {
            int from = S.bank * PL_PADS + q, to = t * PL_PADS + q;
            if (pat) {
                pl_seq_lock();
                if (seq_copy(pl_pat(to), pl_pat(from))) notice("no memory");
                pl_seq_unlock();
            } else if (pl_pad(from)->smp) pad_copy(to, pl_pad(from));
            else pad_clear(to);
        }
        notice("bank %s", b);
        changed();
        return;
    }
    if (pat) { ptn_copy_screen(); return; }
    if ((s = ask_pad("COPY SAMPLE", "source")) < 0) return;
    if (bank_protected(s)) { notice("BANK PROTECTED"); return; }
    if (!pl_pad(s)->smp) { notice("empty"); return; }
    U.ask_proj = (int8_t)U.proj;          /* UP / DOWN: the project */
    t = ask_pad("COPY SAMPLE", "destination");
    pr = U.ask_proj;
    U.ask_proj = -1;
    if (t < 0 || (t == s && pr == U.proj)) return;
    if (pr != U.proj) { copy_to_proj(s, pr, t, 1); return; }
    pad_label(a, sizeof a, s);
    pad_label(b, sizeof b, t);
    if (pat) {
        if (bank_protected(t)) { notice("BANK PROTECTED"); return; }
        if (pl_pat(t)->n && !ui_confirm("COPY PATTERN", b, "overwrite?")) return;
        if (pl_seq_playing() == t) pl_seq_stop();
        pl_seq_lock();
        if (seq_copy(pl_pat(t), pl_pat(s))) notice("no memory");
        else notice("%s -> %s", a, b);
        pl_seq_unlock();
    } else {
        if (!pad_ok_to_fill(t, "COPY SAMPLE")) return;
        pad_copy(t, pl_pad(s));           /* (the same sample: two pads play it) */
        notice("%s -> %s", a, b);
    }
    changed();
}

static void protect_key(void)             /* SHIFT + COPY: BANK PROTECT on / off */
{
    char m[22];
    int on = S.protect >> S.bank & 1;
    snprintf(m, sizeof m, "%s bank %c?", on ? "unprotect" : "protect", 'A' + S.bank);
    if (!ui_confirm("PROTECT", m, "samples and patterns")) return;
    S.protect ^= (uint16_t)(1u << S.bank);
    changed();
    notice("bank %c %s", 'A' + S.bank, on ? "unprotected" : "PROTECTED");
}

static void exchange(void)                /* SHIFT + pad 5: two samples (two patterns, stopped) trade places */
{
    int a, b, pat = S.padmode == PM_PATTERN;
    if (pat && pl_seq_playing() >= 0) { notice("stop the pattern"); return; }
    if ((a = ask_pad("EXCHANGE", "the first pad")) < 0) return;
    if ((b = ask_pad("EXCHANGE", "the second pad")) < 0 || a == b) return;
    if (bank_protected(a) || bank_protected(b)) { notice("BANK PROTECTED"); return; }
    if (pat) {
        pl_pat_t t;
        pl_seq_lock();
        t = *pl_pat(a);
        *pl_pat(a) = *pl_pat(b);
        *pl_pat(b) = t;
        pl_seq_unlock();
        pat_undo_ok = 0;                  /* (its snapshot names a pattern that moved) */
    } else
        pads_swap(a, b);
    notice("EXCHANGE done");
    changed();
}

static void init_param(void)              /* SHIFT + pad 6: the sample's parameters, its points, its tempo */
{
    pl_pad_t *p = P();
    char l[8];
    if (!p->smp) { notice("the pad is empty"); return; }
    if (bank_protected(S.sel)) { notice("BANK PROTECTED"); return; }
    pad_label(l, sizeof l, S.sel);
    if (!ui_confirm("INIT PARAM", l, p->name)) return;
    pad_defaults(p);
    pad_region(S.sel, 0, p->smp->frames, 0);
    pad_bpm(p, smp_bpm_guess(p->smp->frames) * 10u);
    pl_pad_changed();
    changed();
    notice("INIT PARAM %s", l);
}

static void sys_changed(void)             /* a SYSTEM / CLICK value: to the engine, SESSION.BIN */
{
    push_all();
    if (sys_storage_ok() && rec_from < 0) sess_save();
    else changed();                       /* (a take has the card: later, with the project) */
    U.dirty = 1;
}

/* ---------------------------------------------------------------- UTILITY: SYSTEM, PAD SETTING, EFX SETTING */
static void click_label(char *b, int n) { snprintf(b, (size_t)n, "Click Level: %u", sess_file.click); }
static void click_pick(void)
{
    static const char *const opt[] = { "1", "2", "3", "4", "5" };
    int i = ui_menu("Click Level", opt, 5, sess_file.click ? sess_file.click - 1 : 0);
    if (i < 0) return;
    sess_file.click = (uint8_t)(i + 1);
    sys_changed();
}

static void voices_label(char *b, int n) { snprintf(b, (size_t)n, "Voices max: %u", S.max_voices); }
static void voices_pick(void)
{
    static const char *const opt[] = { "8", "12", "16", "20", "24" };
    int i = ui_menu("Voices max (CPU)", opt, 5, (S.max_voices - 8) / 4);
    if (i < 0) return;
    S.max_voices = (uint8_t)(8 + 4 * i);
    push_all();
    changed();
}

/* a list of "name: value" rows; pick(i) changes row i (list_done: the list closes after it); label(i, b, n)
 * writes it */
static int list_done;
static void list_loop(const char *t, int n, int (*rows)(void), void (*label)(int, char *, int), void (*pick)(int))
{
    char it[8][TEXT_COLS + 1];
    const char *ptr[8];
    int i = 0, k;
    list_done = 0;
    while (!list_done) {
        if (rows) n = rows();
        for (k = 0; k < n && k < 8; k++) {
            label(k, it[k], sizeof it[k]);
            ptr[k] = it[k];
        }
        if ((i = ui_menu(t, ptr, n, i)) < 0) break;
        pick(i);
    }
    U.dirty = 1;
}
static void list_menu(const char *t, int n, void (*label)(int, char *, int), void (*pick)(int))
{
    list_loop(t, n, 0, label, pick);
}
void list_rows(const char *t, int (*rows)(void), void (*label)(int, char *, int), void (*pick)(int))
{
    list_loop(t, 0, rows, label, pick);
}

static int atl_get(void) { return sess_file.atl; }
static void atl_set(int v) { sess_file.atl = (uint8_t)v; push_all(); }
static int sbl_get(void) { return sess_file.sbl_secs; }
static void sbl_set(int v) { sess_file.sbl_secs = (uint8_t)v; }

static void sys_label(int i, char *b, int n)
{
    switch (i) {
    case 0: snprintf(b, (size_t)n, "MARK Func: %s", MARK_NAME[sess_file.mark_fn % 3]); break;
    case 1: snprintf(b, (size_t)n, "Reverse Type: %s", sess_file.rev_type == PL_REV_303 ? "303" : "404"); break;
    case 2: snprintf(b, (size_t)n, "Auto Trig Level: %u", (unsigned)sess_file.atl); break;
    case 3: snprintf(b, (size_t)n, "SBS Long time: %u s", (unsigned)sess_file.sbl_secs); break;
    case 4: snprintf(b, (size_t)n, "PTN Change: %s", sess_file.ptn_sx ? "SX" : "MKII"); break;
    default: voices_label(b, n); break;
    }
}
static int lp_get(void) { return sess_file.load_proj; }
static void lp_set(int v) { sess_file.load_proj = (uint8_t)v; }
static void lp_show(int v, char *b, int n) { if (v) snprintf(b, (size_t)n, "P%02d", v - 1); else snprintf(b, (size_t)n, "Last"); }
static void gen_label(int i, char *b, int n)   /* SYSTEM > GENERAL, the knobs, the project, the tempo */
{
    static const char *const KM[3] = { "Catch", "Direct", "Manual" }, *const PU[3] = { "Normal", "Short", "OFF" };
    char t[8];
    switch (i) {
    case 0: snprintf(b, (size_t)n, "Edit Knob: %s", KM[sess_file.edit_direct]); break;
    case 1: snprintf(b, (size_t)n, "EFX Knob: %s", KM[sess_file.efx_knob]); break;
    case 2: lp_show(sess_file.load_proj, t, sizeof t); snprintf(b, (size_t)n, "Load Project: %s", t); break;
    case 3: snprintf(b, (size_t)n, "BPM Auto Dtct: %s", sess_file.bpm_auto ? "ON" : "OFF"); break;
    case 4: snprintf(b, (size_t)n, "BPM Rng: %u-%u", BPM_LO[sess_file.bpm_rng], BPM_HI[sess_file.bpm_rng]); break;
    case 5: snprintf(b, (size_t)n, "Pop-up Time: %s", PU[sess_file.popup]); break;
    default: snprintf(b, (size_t)n, "Bank Mute: %s", sess_file.bank_mute ? "ON" : "OFF"); break;
    }
}
static void gen_pick(int i)
{
    switch (i) {
    case 0: sess_file.edit_direct ^= 1; break;
    case 1: sess_file.efx_knob = (uint8_t)((sess_file.efx_knob + 1) % 3); break;
    case 2: value_screen("Load Project", lp_get, lp_set, 0, NPROJ, 0, lp_show); break;
    case 3: sess_file.bpm_auto ^= 1; break;
    case 4: sess_file.bpm_rng = (uint8_t)((sess_file.bpm_rng + 1) & 3); break;
    case 5: sess_file.popup = (uint8_t)((sess_file.popup + 1) % 3); break;
    default: sess_file.bank_mute ^= 1; break;
    }
    ctl_reset();
    sys_changed();
}
static void gain_label(int i, char *b, int n)
{
    static const char *const NG[5] = { "OFF", "-9dB", "-12dB", "-18dB", "-Inf" };
    if (!i) snprintf(b, (size_t)n, "Noise Gate: %s", NG[sess_file.ngate]);
    else snprintf(b, (size_t)n, "LINE OUT: %s", sess_file.out_sh == 2 ? "+12dB" : sess_file.out_sh ? "+6dB" : "0dB");
}
static void gain_pick(int i)
{
    if (!i) sess_file.ngate = (uint8_t)((sess_file.ngate + 1) % 5);
    else sess_file.out_sh = (uint8_t)((sess_file.out_sh + 1) % 3);
    sys_changed();
}
static void gain_menu(void) { list_menu("GAIN", 2, gain_label, gain_pick); }

static void sys_pick(int i)
{
    switch (i) {
    case 0:                               /* SBS Def, SBS Long, Looper */
        mark_set(sess_file.mark_fn == MK_SBS ? MK_SBS_LONG : sess_file.mark_fn == MK_SBS_LONG ? MK_LOOPER : MK_SBS);
        return;
    case 1: sess_file.rev_type = sess_file.rev_type == PL_REV_303 ? PL_REV_404 : PL_REV_303; break;
    case 2: value_screen("Auto Trig Level", atl_get, atl_set, 1, 10, 0, 0); break;
    case 3:
        if (U.stby) { notice(T_EXIT " first"); return; }
        value_screen("SBS Long time", sbl_get, sbl_set, SBL_MIN, SB_MAX, 0, 0);
        skipback_alloc();
        break;
    case 4: sess_file.ptn_sx = !sess_file.ptn_sx; break;
    default: voices_pick(); return;
    }
    sys_changed();
}

static void clk_label(int i, char *b, int n)   /* CLICK */
{
    switch (i) {
    case 0: click_label(b, n); break;
    case 1: snprintf(b, (size_t)n, "Metronome:REC: %s", sess_file.metro & PL_METRO_REC ? "ON" : "OFF"); break;
    case 2: snprintf(b, (size_t)n, "Metronome:PTN: %s", sess_file.metro & PL_METRO_PTN ? "ON" : "OFF"); break;
    case 3: snprintf(b, (size_t)n, "Count-In:REC: %s", CNTIN_NAME[sess_file.cnt_rec & 3]); break;
    default: snprintf(b, (size_t)n, "Count-In:PTN: %s", CNTIN_NAME[sess_file.cnt_ptn & 3]); break;
    }
}
static void clk_pick(int i)
{
    switch (i) {
    case 0: click_pick(); return;
    case 1: sess_file.metro ^= PL_METRO_REC; break;
    case 2: sess_file.metro ^= PL_METRO_PTN; break;
    case 3: sess_file.cnt_rec = (uint8_t)((sess_file.cnt_rec + 1) & 3); break;
    default: sess_file.cnt_ptn = (uint8_t)((sess_file.cnt_ptn + 1) & 3); break;
    }
    sys_changed();
}

uint8_t *app_mfx_top(void) { return &sess_file.mfx_top; }
void app_sys_changed(void) { sys_changed(); }
void app_fx_set(int b, int type, int on) { fx_set(b, type, on); }
void app_dsp_page(void) { U.screen = SCR_PAGE; U.page = PG_DSP; U.dirty = 1; }   /* (an extra) */

static void system_menu(void)             /* UTILITY > SYSTEM: the manual's tabs (GENERAL in two lists) */
{
    static const char *const it[] = { "GENERAL", "SAMPLING/PATTERN", "CLICK", "GAIN" };
    int i = 0;
    while ((i = ui_menu("SYSTEM", it, 4, i)) >= 0)
        switch (i) {
        case 0: list_menu("GENERAL", 7, gen_label, gen_pick); break;
        case 1: list_menu("SAMPLING/PATTERN", 6, sys_label, sys_pick); break;
        case 2: list_menu("CLICK", 5, clk_label, clk_pick); break;
        case 3: gain_menu(); break;
        }
    U.dirty = 1;
}

/* the kernel's system menu (status, USB, restart, power off): USB may take the card, so no file open, nothing read on it */
static void unit_menu(void)
{
    if (rec_from >= 0) rec_stop();
    stby_end();
    imports_finish();
    if (U.sess_dirty && sys_storage_ok()) project_save();
    efx_save(1);
    stop_all(0);
    disk_hold(1);
    sys_menu();
    disk_hold(0);
}

static void utility_menu(void)            /* SHIFT + pad 13 (VALUE pressed on the top screen too) */
{
    static const char *const it[] = { "PROJECT", "SYSTEM", "EFX SETTING", "IMPORT/EXPORT", "RENAME", "FACTORY RESET",
                                      "USB / POWER OFF" };
    int i = ui_menu("UTILITY", it, 7, 0);
    U.dirty = 1;
    switch (i) {
    case 0: project_menu(); break;
    case 1: system_menu(); break;
    case 2: efx_setting(); break;
    case 3: impexp_menu(); break;
    case 4: rename_menu(); break;
    case 5: factory_menu(); break;
    case 6: unit_menu(); break;
    }
}

/* SHIFT + pad n (0..15; 8-15: with the soft keys' page key held) */
static void shortcut(int n)
{
    switch (n) {
    case 0:                               /* FIXED VELOCITY */
        if (!P()->smp) { notice("the pad is empty"); break; }
        row_set(R_FIXVEL, !P()->fixvel);
        notice("FIXED VELOCITY %s", P()->fixvel ? "ON" : "OFF");
        break;
    case 1:                               /* 16 VELOCITY (8 steps here); EXIT ends it */
        U.mode = U.mode == MD_VEL16 ? MD_NONE : MD_VEL16;
        if (U.mode && S.padmode != PM_SAMPLE) S.padmode = PM_SAMPLE;
        notice("16 VELOCITY %s", U.mode ? "ON" : "OFF");
        break;
    case 2: notice("CUE: one output here"); break;
    case 3:                               /* CHROMATIC; EXIT ends it */
        S.padmode = S.padmode == PM_CHROM ? PM_SAMPLE : PM_CHROM;
        U.mode = MD_NONE;
        changed();
        break;
    case 4: exchange(); break;
    case 5: init_param(); break;
    case 6: group_screen(1); break;
    case 7: group_screen(0); break;
    case 8: {                             /* METRONOME: the patterns' (PATTERN SELECT) or the sampling's */
        int m = S.padmode == PM_PATTERN ? PL_METRO_PTN : PL_METRO_REC;
        sess_file.metro ^= (uint8_t)m;
        sys_changed();
        notice("METRONOME:%s %s", m == PL_METRO_PTN ? "PTN" : "REC", sess_file.metro & m ? "ON" : "OFF");
        break;
    }
    case 9: {                             /* COUNT-IN: the next one, the same way */
        uint8_t *c = S.padmode == PM_PATTERN ? &sess_file.cnt_ptn : &sess_file.cnt_rec;
        *c = (uint8_t)((*c + 1) & 3);
        sys_changed();
        notice("COUNT-IN %s", CNTIN_NAME[*c]);
        break;
    }
    case 10: tempo_screen(); break;
    case 11: gain_menu(); break;
    case 12: utility_menu(); break;
    case 13: impexp_menu(); break;
    case 14: notice("pads: no velocity"); break;   /* PAD SETTING: these are switches */
    case 15: efx_setting(); break;
    }
    U.dirty = 1;
}

/* what the pads asked for (a dialog may wait) */
static void requests(void)
{
    int sc, bus, pick, stop, lp;
    sc = U.sc_req;
    bus = U.bus_req;
    U.sc_req = -1;
    U.bus_req = 0;
    pick = U.stby_hit;
    stop = U.stby_stop;
    lp = U.lp_hit;
    U.stby_hit = U.lp_hit = 0;
    U.stby_stop = 0;
    if (stop && rec_from >= 0) {
        if (pl_rec_on() == 3) stby_rec();   /* (still counting in) */
        else take_done();
    }
    if (pick && U.stby == ST_SB_PICK) sb_save(pick - 1);
    else if (pick && U.stby) stby_pick(pick - 1);
    if (lp) looper_tempo(lp - 1);
    if (bus) bus_toggle(bus - 1);
    if (U.mfx_req) {
        int m = U.mfx_req - 1;
        U.mfx_req = 0;
        mfx_to(m);
    }
    if (sc >= 0) shortcut(sc);
    if (U.chain_req) {
        int c = U.chain_req - 1;
        U.chain_req = 0;
        chain_screen(c & 15);
    }
}

/* ---------------------------------------------------------------- ROLL */
static int roll_pos(int div)              /* div's place, longest first */
{
    int i;
    for (i = 0; i < PL_NROLL; i++)
        if (ROLL_BY_LEN[i] == div) return i;
    return 2;
}

/* ROLL let go (its release, or idle: one a dialog took): the held pads' rolls end, the interval is the set one
 * again; alone (pressed and let go): the samples that sound roll from now, or the rolls end (ROLL on / off) */
static void roll_up(int alone)
{
    int k;
    uint8_t r;
    U.roll_held = 0;
    r = U.rolled;
    U.rolled = 0;
    for (k = 0; k < PL_PADS; k++)
        if ((r >> k & 1) && U.held_pad[k] != 0xff) pl_roll(U.held_pad[k], 0);
    E->roll_div = S.roll_div;
    if (!alone) return;
    if (U.roll_latch) {
        U.roll_latch = 0;
        pl_roll_none();
        notice("ROLL OFF");
        return;
    }
    U.roll_latch = 1;
    for (k = 0; k < 4; k++) {             /* (the last pads hit that still sound: 4 at most, as the SP) */
        int p = U.recent[k];
        if (p < PL_NPAD && (pl_playing(p / PL_PADS) >> (p % PL_PADS) & 1)) pl_roll(p, 1);
    }
    notice("ROLL %s", PL_ROLL_NAME[S.roll_div % PL_NROLL]);
}

/* ---------------------------------------------------------------- keys */
/* a button let go with no combination: its own action.  held: the flag the press set */
static void sp_release(int sp)
{
    switch (sp) {
    case SP_SHIFT: U.shift = 0; break;
    case SP_ROLL:
        if (U.endpv) { endpv_off(); break; }
        if (U.roll_held) roll_up(!U.roll_used);
        break;
    case SP_HOLD: U.hold_held = 0; break;
    case SP_BUS_FX:                       /* alone: the other bus */
        if (U.bus_held && !U.bus_used) {
            S.fxbus ^= 1;
            changed();
            notice("BUS FX: BUS %d", S.fxbus + 1);
        }
        U.bus_held = 0;
        break;
    case SP_PADS_HI:                      /* alone: the soft keys' other page */
        if (U.hi_held && !U.hi_used) sp_soft_page();
        U.hi_held = 0;
        U.dirty = 1;
        break;
    case SP_REVERSE: U.rev_down = 0; break;
    case SP_PITCH: U.pitch_held = 0; break;
    case SP_REMAIN:
        if (U.remain_held && !U.remain_used && U.screen == SCR_PAGE && U.page == PG_EDIT) {
            U.edit_lock ^= 1;             /* START/END: the points stop at each other, or push */
            notice(U.edit_lock ? "points: locked" : "points: push");
        }
        U.remain_held = 0;
        U.remain_t = 0;
        U.dirty = 1;
        break;
    case SP_VALUE:
        if (!U.val_held) break;
        U.val_held = 0;
        if (U.val_used) break;
        if (U.shift) {                    /* SHIFT + VALUE press: MARK Function */
            U.shift_used = 1;
            if (U.stby) break;
            if (U.screen == SCR_PAGE && U.page == PG_EDIT) { edit_num(); break; }
            mark_set(sess_file.mark_fn == MK_LOOPER ? sess_file.mark_sbs : MK_LOOPER);
            notice("MARK: %s", MARK_NAME[sess_file.mark_fn % 3]);
        } else if (U.screen == SCR_PAGE) page_menu(U.page);
        else if (S.padmode == PM_CHROM) {   /* the next scale */
            S.scale = (uint8_t)((S.scale + 1) % 7);
            changed();
            notice("%s", SCALE_NAME[S.scale]);
        } else utility_menu();
        break;
    case SP_EXIT:
        if (!U.exit_held) break;
        U.exit_held = 0;
        if (U.exit_used) break;
        if (U.stby >= ST_SB_VIEW) sb_drop();
        else if (U.stby && U.page == PG_SAMPLE) { U.page = PG_STBY; ctl_reset(); }   /* the input's settings: back */
        else if (U.stby) stby_cancel();
        else if (U.screen == SCR_PAGE && U.page == PG_FX) fx_close();
        else if (U.screen == SCR_PAGE) go_home();
        else if (pl_seq_recording()) pat_rec_end();   /* EXIT once: recorded; again: stopped */
        else if (U.mute_latch) mute_latch_off();
        else if (U.mode) U.mode = MD_NONE;
        else if (S.padmode == PM_CHROM) { S.padmode = PM_SAMPLE; changed(); }
        else if (S.padmode == PM_PATTERN && pl_seq_playing() >= 0) { chain_stop(); pl_seq_stop(); }
        break;
    case SP_DEL:
        if (!U.del_held) break;
        U.del_held = 0;
        if (U.del_used) break;
        if (U.screen == SCR_PAGE && U.page == PG_LOOPER) {   /* the looper: cleared (stopped) */
            pl_loop_info_t li;
            pl_loop_info(&li);
            if (li.st != LP_STOP && li.st != LP_OFF) notice("stop the loop first");
            else if (li.len && ui_confirm("LOOPER", "clear the loop?", "")) { pl_loop_clear(); S.lp_rate = 1000; push_all(); notice("loop cleared"); }
        } else if (U.screen == SCR_PAGE && U.page == PG_EDIT) {   /* START/END: the points reset */
            if (P()->smp && !bank_protected(S.sel) && ui_confirm("START/END", "reset the points?", "")) {
                pad_region(S.sel, 0, P()->smp->frames, 0);
                changed();
            }
        } else if (U.screen == SCR_PAGE && U.page == PG_PATTERN) range_del_screen();   /* PATTERN EDIT: in the loop range */
        else del_key(0);
        break;
    case SP_COPY:
        if (!U.copy_held) break;
        U.copy_held = 0;
        if (U.copy_used) break;
        if (U.screen == SCR_PAGE && U.page == PG_LOOPER) {   /* the loop into a pad */
            int t = ask_pad("COPY LOOP", "destination");
            if (t >= 0) { S.sel = (uint8_t)t; loop_to_pad(); }
        } else copy_key(0);
        break;
    }
}

static void mute_latch_off(void)          /* Pad MUTE let go: the motions' mutes off again */
{
    const pl_pat_t *p = pl_pat(pl_seq_playing() >= 0 ? pl_seq_playing() : S.pat);
    int i, m = 0;
    U.mute_latch = 0;
    motion_push();
    for (i = 0; i < p->n; i++) m |= p->ev[i].pad == PL_EV_MUTE;
    if (!m) return;
    for (i = 0; i < (PL_NPAD + 31) / 32; i++) E->pad_mute[i] = U.mute_keep[i];
}

static void motion_drop(int kind)         /* PATTERN EDIT, DEL + MARK / DEL + REVERSE */
{
    uint32_t n;
    U.del_used = 1;
    if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
    pat_snapshot(S.pat);
    pl_seq_lock();
    n = seq_drop(pl_pat(S.pat), kind);
    pl_seq_unlock();
    if (n) changed();
    notice("Operation Completed!");
}

static void rec_mode_key(void)            /* RECORD SETTING, REMAIN: REC MODE */
{
    S.rec_tr ^= 1;
    changed();
    notice("REC MODE: %s", S.rec_tr ? "TR-REC" : "Real-Time");
}

static int live_blocks(int sp)            /* LIVE MODE: DEL, REC, RESAMPLE, COPY, MARK do nothing */
{
    if (!U.live || (sp != SP_DEL && sp != SP_REC && sp != SP_RESAMPLE && sp != SP_COPY && sp != SP_MARK)) return 0;
    notice("LIVE MODE");
    return 1;
}

/* the sampling standby's keys; 1: done (or not for it: refused) */
static int stby_key(int sp)
{
    if (!U.stby) return 0;
    if (U.stby == ST_PTN) {
        switch (sp) {
        case SP_REC:
            if (U.shift) return 0;
            if (U.stby_pad < 0) { notice("press an empty pad"); return 1; }
            stby_end();
            if (S.rec_tr) trrec_screen();
            else pat_rec_key();
            return 1;
        case SP_REC_SET: return 1;        /* (it is the screen once a pad is picked) */
        case SP_REMAIN: if (U.shift || U.stby_pad < 0) return 0; rec_mode_key(); return 1;
        case SP_EXT_SRC: if (!U.shift) return 0; break;
        case SP_DEL: case SP_COPY: case SP_MARK: case SP_PTN_SELECT: case SP_PTN_EDIT: case SP_PITCH:
        case SP_RESAMPLE: case SP_START_END: case SP_PLAY: case SP_PROJECT: break;
        default: return 0;
        }
        notice(T_EXIT " first");
        return 1;
    }
    switch (sp) {
    case SP_REC:
        if (U.shift) break;
        if (U.stby == ST_SB_VIEW) U.stby = ST_SB_PICK;
        else if (U.stby != ST_SB_PICK) stby_rec();
        return 1;
    case SP_RESAMPLE:                     /* (the input's settings: back to the standby) */
        if (U.stby < ST_SB_VIEW && U.page == PG_SAMPLE) { U.page = PG_STBY; ctl_reset(); }
        else if (U.stby == ST_RESAMPLE) stby_cancel();
        return 1;
    case SP_EXT_SRC:
        if (!U.shift) return 0;
        /* fall through */                /* (SHIFT + EXT SOURCE: the same settings) */
    case SP_REC_SET:
        if (U.stby >= ST_SB_VIEW) return 1;
        U.page = U.page == PG_SAMPLE ? PG_STBY : PG_SAMPLE;
        ctl_reset();
        return 1;
    case SP_START_END:
        if (U.stby >= ST_SB_VIEW) return 1;
        sess_file.end_snap ^= 1;
        if (sys_storage_ok() && rec_from < 0) sess_save();
        notice("END Snap %s", sess_file.end_snap ? "ON" : "OFF");
        return 1;
    case SP_DEL: case SP_COPY: case SP_MARK: case SP_PTN_SELECT: case SP_PTN_EDIT: case SP_PITCH: case SP_PROJECT:
        break;
    default: return 0;                    /* (EXIT, the banks, the rows, the effects, the transport ...: as always) */
    }
    notice(T_EXIT " first");
    return 1;
}

/* effect button sp (SP_FX1 .. SP_FX5, SP_MFX) pressed, let go */
static void fx_button(int sp, int on)
{
    int b = S.fxbus & 1, i = sp - SP_FX1;
    if (!on) {
        if (U.grab && i == U.grab - 1) {  /* EFFECT GRAB let go: as it was */
            U.grab = 0;
            fx_set(U.grab_b, U.grab_type, U.grab_on);
        } else if (sp == SP_MFX && U.mfx_sel) fx_set(b, S.mfx2[b], 1);   /* MFX let go after a pick: on */
        if (sp == SP_MFX) U.mfx_sel = U.mfx_pg = 0;
        return;
    }
    if (sp != SP_MFX && sp_down(SP_MFX)) {   /* MFX held + DJFX LOOPER / ISOLATOR: the pads pick from #17 / #33 */
        if (sp == SP_FX5 || sp == SP_FX4) {
            U.mfx_pg = sp == SP_FX5 ? 16 : 32;
            U.mfx_sel = 1;
            notice("MFX #%d-: pads", U.mfx_pg + 1);
        }
        return;
    }
    if (sp == SP_MFX) { U.mfx_pg = 0; U.mfx_sel = 0; }
    if (U.val_held) {                     /* EFFECT GRAB: on while held */
        U.val_used = 1;
        U.grab = (uint8_t)(i + 1);
        U.grab_type = S.et[MFX_B1 + b];
        U.grab_on = S.eo[MFX_B1 + b];
        U.grab_b = (uint8_t)b;
        fx_set(b, fx_of(i, b), 1);
    } else if (U.remain_held) {           /* REMAIN + an effect: its screen, kept */
        U.remain_used = 1;
        if (S.et[MFX_B1 + b] != fx_of(i, b)) fx_set(b, fx_of(i, b), S.eo[MFX_B1 + b]);
        fx_open(1);
    } else fx_pick(i);
}

static void sp_press(int sp, int rep)
{
    /* (what a modal screen or a pattern recording takes is above; here the SP's buttons one by one) */
    int k;
    if (rep) {                            /* auto-repeat: the bank buttons and the rows only */
        if (sp == SP_BANK_DN || sp == SP_BANK_UP) {
            if ((!U.shift || U.screen == SCR_PAGE) && !U.remain_held) bank_step(sp == SP_BANK_UP ? 1 : -1);
        } else if ((sp == SP_UP || sp == SP_DOWN) && U.screen == SCR_PAGE)
            ui_list_move(&U.list[U.page], sp == SP_UP ? 0 : 1);
        return;
    }
    if (live_blocks(sp) || stby_key(sp)) return;
    if (sp >= SP_FX1 && sp <= SP_MFX) { fx_button(sp, 1); return; }   /* the effect buttons */
    switch (sp) {
    case SP_SHIFT: U.shift = 1; U.shift_used = 0; break;
    case SP_VALUE: U.val_held = 1; U.val_used = 0; break;
    case SP_EXIT: {
        uint32_t now = uptime_ms();
        U.exit_held = 1;
        U.exit_used = 0;
        if (U.shift) { U.shift_used = 1; U.exit_used = 1; stop_all(0); break; }
        if (U.del_held) { U.del_used = 1; U.exit_used = 1; U.del_held = 0; del_key(1); break; }
        if (U.copy_held) { U.copy_used = 1; U.exit_used = 1; U.copy_held = 0; copy_key(1); break; }
        for (k = 3; k > 0; k--) U.exit_t[k] = U.exit_t[k - 1];
        U.exit_t[0] = now;
        if (U.exit_t[3] && now - U.exit_t[3] < 1200u) {   /* x4 quickly: STOP, the pads unmuted */
            memset(U.exit_t, 0, sizeof U.exit_t);
            U.exit_used = 1;
            stop_all(1);
        }
        break;
    }
    case SP_REMAIN:
        if (!U.shift && U.screen == SCR_PAGE && U.page == PG_RECSET) { rec_mode_key(); break; }
        U.remain_held = 1;
        U.remain_used = 0;
        if (!U.shift && U.fx_lock && U.screen == SCR_PAGE && U.page == PG_FX) fx_close();
        if (U.shift && U.rev_down) {      /* SHIFT + REVERSE + REMAIN: Pad MUTE kept down */
            U.shift_used = U.remain_used = 1;
            for (k = 0; k < (PL_NPAD + 31) / 32; k++) U.mute_keep[k] = E->pad_mute[k];
            U.mute_latch = 1;
            motion_push();
            notice(pl_seq_recording() ? "PAD MUTE (MOTION REC)" : "Pad MUTE ON (" T_EXIT ")");
        } else if (U.shift) {             /* SHIFT + REMAIN held 3 s: LIVE MODE (idle) */
            U.shift_used = U.remain_used = 1;
            U.remain_t = uptime_ms();
        } else if (S.padmode == PM_CHROM) {
            U.remain_used = 1;
            S.chrom = (uint8_t)((S.chrom + 1) % 3);
            changed();
            notice("%s", CHROM_NAME[S.chrom]);
        }
        U.dirty = 1;
        break;
    case SP_HOLD:
        if (U.shift) {                    /* PAUSE */
            U.shift_used = 1;
            U.paused ^= 1;
            pl_pause(U.paused);
            notice(U.paused ? "PAUSE" : "PLAY");
            break;
        }
        U.hold_held = 1;
        for (k = 0; k < PL_PADS; k++)     /* pad + HOLD: the held gate pads play on */
            if ((U.held >> k & 1) && U.held_pad[k] != 0xff) pl_pad_hold(U.held_pad[k]);
        break;
    case SP_DEL:
        if (pl_seq_recording()) {         /* erase mode: the hits (Pad MUTE kept: the mutes) of the pads held */
            uint8_t *m = U.mute_latch ? &U.mute_er : &U.ptn_erase;
            *m ^= 1;
            if (!*m) U.purge = 1;
            notice(U.mute_latch ? "PAD MUTE (%s)" : "ERASE %s", U.mute_latch ? (*m ? "M.ERASE" : "MOTION REC") : *m ? "ON" : "OFF");
            break;
        }
        U.del_held = 1;
        U.del_used = 0;
        break;
    case SP_COPY:
        if (U.shift) { U.shift_used = 1; protect_key(); break; }
        U.copy_held = 1;
        U.copy_used = 0;
        break;
    case SP_REC:
        if (U.shift) { U.shift_used = 1; if (pl_seq_playing() >= 0) S.pat = (uint8_t)pl_seq_playing(); if (S.padmode == PM_PATTERN) trrec_screen(); else notice("PATTERN SELECT first"); break; }
        if (U.screen == SCR_PAGE && U.page == PG_LOOPER) looper_rec_key();
        else if (pl_seq_recording()) pat_rec_key();   /* (a pattern recording: rehearsal / recording) */
        else if (S.padmode == PM_PATTERN) {
            int pl = pl_seq_playing();    /* (one playing: recorded over; else a new one) */
            if (pl < 0) ptn_enter();
            else if (bank_protected(pl)) notice("BANK PROTECTED");
            else pat_rec_key();
        } else stby_enter(ST_REC);
        break;
    case SP_RESAMPLE:
        if (U.shift) { U.shift_used = 1; merge_screen(); break; }
        if (U.screen == SCR_PAGE && U.page == PG_EDIT) { edit_snap_key(); break; }
        if (U.screen == SCR_PAGE && U.page == PG_LOOPER) { looper_dub_key(); break; }
        if (pl_seq_recording()) { notice("stop pattern rec"); break; }
        stby_enter(ST_RESAMPLE);
        break;
    case SP_MARK:
        if (U.del_held && U.screen == SCR_PAGE && U.page == PG_PATTERN) { motion_drop(PL_EV_FX); break; }
        if (pl_seq_recording()) {         /* EFX MOTION REC; SHIFT + MARK: what was recorded erased as it passes */
            if (U.shift) {
                U.shift_used = 1;
                E->motion ^= PL_MOT_FXERASE;
                if (!(E->motion & PL_MOT_FXERASE)) U.purge = 1;
                notice("MOTION ERASE %s", E->motion & PL_MOT_FXERASE ? "ON" : "OFF");
            } else {
                U.mot_rec ^= 1;
                mot_take(0);
                mot_take(1);
                notice("MOTION REC %s", U.mot_rec ? "START" : "END");
            }
            break;
        }
        if (U.shift) { U.shift_used = 1; U.mark_t = uptime_ms() | 1u; break; }   /* 3 s: SAVE EFX PARAMETER (idle) */
        if (U.screen == SCR_PAGE && U.page == PG_EDIT) { edit_mark(); break; }
        if (sess_file.mark_fn == MK_LOOPER) open_page(PG_LOOPER);   /* the looper: in / out */
        else sb_open();
        break;
    case SP_PTN_SELECT:
        if (U.shift) {                    /* UNDO (the looper's on its page) */
            pl_loop_info_t li;
            U.shift_used = 1;
            pl_loop_info(&li);
            if (U.screen == SCR_PAGE && U.page == PG_LOOPER && li.can_undo && pl_loop_undo())
                notice("loop: %s", li.undone ? "redo" : "undo");
            else if (pat_undo_ok) pat_undo_swap();
            else notice("nothing to undo");
            break;
        }
        S.padmode = S.padmode == PM_PATTERN ? PM_SAMPLE : PM_PATTERN;
        U.mode = MD_NONE;
        changed();
        elog("pads: %s", S.padmode == PM_PATTERN ? "PATTERN" : "SAMPLE");
        notice(S.padmode == PM_PATTERN ? "PATTERN SELECT" : "SAMPLE MODE");
        break;
    case SP_PROJECT: project_menu(); break;
    case SP_PTN_EDIT: open_page(PG_PATTERN); break;
    case SP_REC_SET:
        if (U.shift) { U.shift_used = 1; notice("no SOUND GENERATOR"); break; }
        if (U.screen == SCR_PAGE && U.page == PG_PATTERN) { quantize_screen(); break; }
        open_page(PG_RECSET);
        break;
    case SP_START_END:
        if (U.shift) { U.shift_used = 1; marker_screen(); break; }
        if (S.padmode == PM_PATTERN && U.screen == SCR_HOME) {   /* EFX MOTION PLAY */
            S.mot_off ^= 1;
            motion_push();
            changed();
            notice("EFX MOTION PLAY %s", S.mot_off ? "OFF" : "ON");
            break;
        }
        U.mark_end = 0;
        open_page(PG_EDIT);
        break;
    case SP_PITCH:
        if (U.shift) { U.shift_used = 1; open_page(PG_ENV); break; }
        if (U.screen == SCR_PAGE && U.page == PG_LOOPER) { U.pitch_held = 1; break; }   /* + a pad: its tempo */
        open_page(PG_PITCH);
        break;
    case SP_BPM_SYNC: case SP_GATE: case SP_LOOP:
        if (sp == SP_GATE && sp_down(SP_EXT_SRC)) {   /* EXT SOURCE + GATE: the input while held */
            U.ext_mom ^= 1;
            notice("EXT SOURCE GATE %s", U.ext_mom ? "ON" : "OFF");
            break;
        }
        soft_key(sp);
        break;
    case SP_REVERSE:
        if (U.del_held && U.screen == SCR_PAGE && U.page == PG_PATTERN) { motion_drop(PL_EV_MUTE); break; }
        U.rev_down = 1;
        if (U.shift) { U.shift_used = 1; break; }   /* SHIFT + REVERSE + pads: Pad MUTE */
        soft_key(sp);
        break;
    case SP_ROLL:
        if (!U.shift && U.screen == SCR_PAGE && U.page == PG_EDIT) { endpv_on(); break; }
        if (!U.shift && U.screen == SCR_PAGE && (U.page == PG_PITCH || U.page == PG_GROOVE)) {   /* Groove */
            U.page = U.page == PG_PITCH ? PG_GROOVE : PG_PITCH;
            ctl_reset();
            break;
        }
        if (U.shift) {                    /* ROLL SET: the next interval */
            U.shift_used = 1;
            S.roll_div = (uint8_t)((S.roll_div + 1) % PL_NROLL);
            push_all();
            changed();
            notice("ROLL %s", PL_ROLL_NAME[S.roll_div]);
            break;
        }
        U.roll_held = 1;
        U.roll_used = 0;
        U.roll_cur = (uint8_t)roll_pos(S.roll_div);
        break;
    case SP_EXT_SRC:
        if (U.shift) { U.shift_used = 1; open_page(PG_SAMPLE); break; }   /* INPUT SETTING */
        if (U.remain_held) {              /* REMAIN + EXT SOURCE: the input's bus */
            U.remain_used = 1;
            S.ext_bus = (uint8_t)(S.ext_bus == PL_DRY ? PL_BUS1 : S.ext_bus == PL_BUS1 ? PL_BUS2 : PL_DRY);
            push_all();
            changed();
            notice("EXT SOURCE %s", BUS_NAME[S.ext_bus % 3]);
            break;
        }
        S.ext_on = U.ext_mom ? 1 : !S.ext_on;
        push_all();
        changed();
        notice("EXT SOURCE %s", S.ext_on ? "ON" : "OFF");
        break;
    case SP_BUS_FX:
        U.bus_held = 1;                   /* (+ pads 1-5: the effects; alone, at its release: the other bus) */
        U.bus_used = 0;
        if (U.shift) {                    /* MUTE BUS */
            U.shift_used = U.bus_used = 1;
            if (E->mute_bus) {            /* off: heard again, and their effects off */
                int q, m = E->mute_bus;
                for (q = 0; q < 2; q++)
                    if ((m >> q & 1) && S.eo[MFX_B1 + q]) { S.eo[MFX_B1 + q] = 0; efx_push(MFX_B1 + q); }
                E->mute_bus = 0;
                changed();
            } else E->mute_bus = S.mute_one ? (uint8_t)(1u << (S.fxbus & 1)) : 3;
            notice("MUTE BUS %s", E->mute_bus ? "ON" : "OFF");
        } else if (U.val_held) { U.val_used = U.bus_used = 1; efx_b34_off(); notice("BUS 3/4 EFX OFF"); }
        else if (U.remain_held) { U.remain_used = U.bus_used = 1; fx_swap(); }
        break;
    case SP_PADS_HI: U.hi_held = 1; U.hi_used = 0; break;
    case SP_FOOT:                         /* the footswitch: the looper's REC (MARK Function Looper) */
        if (sess_file.mark_fn == MK_LOOPER) looper_rec_key();
        else notice("MARK Func: Looper");
        break;
    case SP_BANK_DN: case SP_BANK_UP:
        if (U.shift && U.screen != SCR_PAGE) {   /* BANK VOLUME (on a page SHIFT + it is the bank) */
            U.shift_used = 1;
            value_screen("BANK VOLUME", bankvol_get, bankvol_set, 0, 127, 1, 0);
        } else if (U.remain_held) { U.remain_used = 1; bank_bus_toggle(); }
        else bank_step(sp == SP_BANK_UP ? 1 : -1);
        break;
    case SP_PLAY:
        if (pl_seq_playing() == S.pat) break;
        chain_stop();
        pl_seq_play_from(S.pat, U.from_bar);
        notice("PTN %c%d", 'A' + S.pat / PL_PADS, S.pat % PL_PADS + 1);
        break;
    case SP_STOP:
        chain_stop();
        if (pl_seq_playing() >= 0) pl_seq_stop();
        else U.from_bar = 0;
        break;
    case SP_REW: case SP_FF:
        if (pl_seq_playing() >= 0) pl_seq_seek(sp == SP_FF ? 1 : -1);
        else if (sp == SP_REW) U.from_bar = 0;
        else if (U.from_bar + 1 < pl_pat(S.pat)->bars) U.from_bar++;
        break;
    case SP_UP: case SP_DOWN:
        if (U.screen == SCR_PAGE) ui_list_move(&U.list[U.page], sp == SP_UP ? 0 : 1);
        break;
    }
}

/* VALUE turned */
static void jog(int d)
{
    if (U.roll_held) {
        U.roll_used = 1;
        if (S.padmode == PM_CHROM) {      /* ROLL + VALUE: the root */
            S.root = (uint8_t)((S.root + 12 + (d > 0 ? 1 : -1)) % 12);
            changed();
            notice("root %s", NOTE_NAME[S.root]);
            return;
        }
        {                                 /* shorter clockwise; back no longer than the set one */
            int p = U.roll_cur + (d > 0 ? 1 : -1), min = roll_pos(S.roll_div);
            if (p < min) p = min;
            if (p >= PL_NROLL) p = PL_NROLL - 1;
            U.roll_cur = (uint8_t)p;
            E->roll_div = ROLL_BY_LEN[p];
            notice("ROLL %s", PL_ROLL_NAME[ROLL_BY_LEN[p]]);
        }
        return;
    }
    if (U.remain_held && U.screen == SCR_HOME) {   /* REMAIN + VALUE: RENAME */
        U.remain_used = 1;
        rename_menu();
        return;
    }
    if (sp_down(SP_MFX)) {                /* MFX held + VALUE: the MFX of the bus */
        mfx_to(mfx_at() + (d > 0 ? 1 : -1));
        return;
    }
    if (U.screen == SCR_PAGE) {
        struct ui_list *l = &U.list[U.page];
        if (l->n > 0) row_jog(pg_row(U.page, l->sel), d);
        return;
    }
    if (S.padmode == PM_CHROM) {          /* the key range */
        int o = S.chrom_ofs + (d > 0 ? 1 : -1);
        if (o >= -24 && o <= 24) { S.chrom_ofs = (int8_t)o; changed(); }
        return;
    }
    bank_step(d > 0 ? 1 : -1);
}

static void sp_event(const struct panel_event *e)
{
    int sp;
    if (e->type == EV_JOG) { jog(e->value); return; }
    if (sp_pad(e->code) >= 0) { pad_event(e); return; }
    sp = e->type == EV_RELEASE ? sp_key_up(e->code) : sp_key(e->code);
    if (sp == SP_NONE) return;
    if (e->type == EV_PRESS) sp_press(sp, 0);
    else if (e->type == EV_REPEAT) sp_press(sp, 1);
    else if (e->type == EV_RELEASE) {
        if (sp == SP_MFX) fx_button(sp, 0);
        if (sp == SP_EXT_SRC && U.ext_mom && S.ext_on) {
            S.ext_on = 0;
            push_all();
            changed();
        }
        sp_release(sp);
    }
}

/* a button (a pad) whose release a dialog or the system took: its flag down (the panel's own state says), no action (a
 * pad: let go) */
static uint8_t ev_none;                   /* reads of the event queue that found it empty, one after the other (3: and the
                                           * keys looked at since) */
static void held_check(void)
{
    static uint32_t seen;                 /* the keys at the last look */
    uint32_t now;
    int k;
    if (ev_none < 2) return;              /* (events may wait: the panel is ahead of them) */
    now = sp_state();
    if (now != seen) { seen = now; ev_none = 1; return; }   /* (one moved: its event may have just come: the queue first) */
    if (ev_none == 3) goto held;          /* (no event, no key moved since: nothing to put right) */
    ev_none = 3;
    sp_sync();
    for (k = 0; k < PL_PADS; k++)
        if ((U.held >> k & 1) && !sp_pad_down(k)) {
            struct panel_event e = { EV_RELEASE, (uint8_t)(K_REC1 + k), 0 };
            pad_event(&e);
        }
    if (U.bus_held && !sp_down(SP_BUS_FX)) U.bus_held = 0;
    if (U.hi_held && !sp_down(SP_PADS_HI)) U.hi_held = 0;
    if (U.shift && !sp_down(SP_SHIFT)) U.shift = 0;
    if (U.endpv && !sp_down(SP_ROLL)) endpv_off();
    if (U.roll_held && !sp_down(SP_ROLL)) roll_up(0);
    if (U.val_held && !sp_down(SP_VALUE)) U.val_held = 0;
    if (U.remain_held && !sp_down(SP_REMAIN)) { U.remain_held = 0; U.dirty = 1; }
    if (U.hold_held && !sp_down(SP_HOLD)) U.hold_held = 0;
    if (U.exit_held && !sp_down(SP_EXIT)) U.exit_held = 0;
    if (U.del_held && !sp_down(SP_DEL)) U.del_held = 0;
    if (U.copy_held && !sp_down(SP_COPY)) U.copy_held = 0;
    if (U.rev_down && !sp_down(SP_REVERSE)) U.rev_down = 0;
    if (U.pitch_held && !sp_down(SP_PITCH)) U.pitch_held = 0;
held:
    if (U.remain_held && U.remain_t && uptime_ms() - U.remain_t >= 3000u) {   /* SHIFT + REMAIN 3 s */
        U.remain_t = 0;
        U.live ^= 1;
        notice("LIVE MODE %s", U.live ? "ON" : "OFF");
    }
}

static void log_poll(void)
{
#ifdef PL_CPULOG
    static uint32_t prev[5];
    uint32_t k[5];
    struct cpulog_app a;
    pl_loop_info_t li;
    pl_loop_info(&li);
    k[0] = (uint32_t)U.proj | (uint32_t)S.bank << 8 | (uint32_t)S.padmode << 16 | (uint32_t)li.st << 24;
    k[1] = (uint32_t)(pl_seq_playing() & 0xff) | (uint32_t)(pl_seq_recording() & 0xff) << 8 | (uint32_t)S.send << 16;
    k[2] = li.len;
    k[3] = (uint32_t)S.et[0] | (uint32_t)S.et[1] << 8 | (uint32_t)S.et[2] << 16 | (uint32_t)S.eo[1] << 24 |
           (uint32_t)S.eo[2] << 25 | (uint32_t)S.route_b << 26 | (uint32_t)S.ext_on << 27;
    k[4] = S.in_mode | (uint32_t)S.fav << 8;
    if (memcmp(k, prev, sizeof k)) {      /* (the line only when the state moved: no formatting each loop) */
        char c[200];
        memcpy(prev, k, sizeof k);
        snprintf(c, sizeof c, "proj P%02u bank %c mode %u pat %d rec %d loop %s len %u in %s b1 %s%s b2 %s%s fav %u route %c send %u ext %u",
                 (unsigned)U.proj, 'A' + S.bank, (unsigned)S.padmode, pl_seq_playing(), pl_seq_recording(),
                 LP_ST[li.st % 6], (unsigned)li.len, mfx_name(S.et[0]), mfx_name(S.et[1]), S.eo[1] ? "*" : "",
                 mfx_name(S.et[2]), S.eo[2] ? "*" : "", (unsigned)S.fav, S.route_b ? 'B' : 'A', (unsigned)S.send,
                 (unsigned)S.ext_on);
        cpulog_context(c);
    }
    a.app_us = app_us_tot;
    a.ld_mean = ld_pct;
    a.ld_worst = ld_max;
    a.voices = (uint8_t)pl_voices();
    a.max_voices = E->max_voices;
    a.shed = E->shed;
    a.in_on = U.in_on;
    a.pool_free = pool_free_bytes();
    cpulog_poll(&a);
#endif
}

static void idle(void)
{
    log_poll();
    held_check();
    fxmem_poll();
    if (U.mark_t && !sp_down(SP_MARK)) U.mark_t = 0;
    if (U.mark_t && uptime_ms() - U.mark_t >= 3000u) {
        U.mark_t = 0;
        efx_save_main();
        notice("SAVE EFX PARAMETER");
    }
    if (U.screen == SCR_PAGE && U.page == PG_FX && !U.fx_lock) {   /* the effect's screen goes by itself */
        if (U.val_held || U.grab || sp_down(SP_MFX)) U.fx_t = uptime_ms();
        else if (uptime_ms() - U.fx_t >= 3000u) fx_close();
    }
    efx_save(0);
    controls_poll();
    leds();
    cpu_guard();
    pat_drain();
    motion_poll();
    chain_poll();
    hits_apply();
    if (rec_from >= 0 && !pl_rec_on() && pl_rec_frames()) take_done();   /* LENGTH's end, or full */
    if (U.rearm_t && uptime_ms() - U.rearm_t > 300u) {   /* RESAMPLE waits and its settings changed: opened again */
        U.rearm_t = 0;
        if (U.stby == ST_RESAMPLE && rec_from >= 0 && pl_rec_on() == 1) { rec_stop_to(0); resample_arm(); }
    }
    imports_poll();                       /* (before the save below: a new file is a pad's before it is cleaned) */
    input_update();
    if (!pads_poll(U.heads && uptime_ms() - U.changed > HEAD_MS) && uptime_ms() - U.changed > HEAD_MS)
        U.heads = 0;                      /* (a streamed pad's head made again once its region stops moving) */
    if (U.sess_dirty && uptime_ms() - U.changed > SAVE_MS && sys_storage_ok() && rec_from < 0 && !U.endpv) project_save();
    note_expire();
    requests();
}

/* ---------------------------------------------------------------- system */
/* the card came back (USB, a card in): its files may have changed: the project read again */
static void storage_back(void)
{
    audio_start(RATE, render_cb, 0);
    if (rec_from >= 0) rec_stop();
    stby_end();
    if (!sys_storage_ok()) { proj_clear(); return; }
    names_load();                         /* (none read yet when it started with no card) */
    efx_init();
    project_load(U.proj);
}

/* the shutdown hook (power off, the restart into TASCAM): in this task, from sys_get_event or a menu */
static void power_off(void)
{
    pv_stop();                            /* (the pads' own state saved, not a preview's) */
    endpv_off();
    smpedit_restore();
    audio_input_stop();
    if (rec_from >= 0) rec_stop();
    imports_finish();
    if (sys_storage_ok()) {
        if (!proj_foreign) proj_save(U.proj, &S);
        sess_save();
        efx_save(1);
    }
    pl_stop_all();
    disk_hold(1);
    cpulog_flush();
}

/* what the UI's other files use (appi.h) */
sess_t *app_sess(void) { return &S; }
void app_pads(int take) { U.ask_hit = -1; U.asking = U.own_leds = take != 0; U.dirty = 1; }
int app_proj(void) { return U.proj; }
void app_chain_end(void) { if (rec_from == RS_RESAMPLE && pl_rec_on() == 2) take_done(); }
int app_tempo(void) { return tempo_now(); }
void app_tempo_step(int d) { row_set(R_TEMPO, tempo_now() + d * (sp_down(SP_SHIFT) ? 1 : 10)); }
const char *app_scale_name(void) { return SCALE_NAME[S.scale % 7]; }
void app_scale_next(void) { S.scale = (uint8_t)((S.scale + 1) % 7); changed(); }
int app_in_scale(int note)
{
    int i, k = ((note - S.root) % 12 + 12) % 12, sc = S.scale % 7;
    for (i = 0; i < SCALE_LEN[sc]; i++) if (SCALE[sc][i] == k) return 1;
    return 0;
}
void app_pat_snapshot(int pat) { pat_snapshot(pat); }
static uint8_t key_shift(void) { return sp_down(SP_SHIFT) != 0; }
void app_quiet(void)
{
    chain_stop();
    pl_loop_play(0);
    pl_stop_all();
    efx_bypass(1);
    E->ext_on = 0;
    E->metro = 0;
    E->motion = 0;
    E->send = 0;
    delay_ms(60);                         /* (the fades, the effects' ends) */
}
void app_offline(int on)                  /* (no effects, manual p. 88) */
{
    if (on) offline = 1;
    delay_ms(10);                         /* (the block in flight) */
    if (!on) offline = 0;
}
void app_restore(void) { push_all(); }
int app_get(struct panel_event *e, uint32_t ms)
{
    int k;
    sp_context(CTX_MODAL);
    k = sys_get_event(e, U.ask_hit >= 0 ? 0 : ms);
    ev_none = k ? 0 : ev_none < 2 ? (uint8_t)(ev_none + 1) : ev_none;
    if (!k) return 0;
    if (e->type == EV_JOG) return 1;
    if (sp_pad(e->code) >= 0) { pad_event(e); return 0; }
    if (e->type == EV_RELEASE) (void)sp_key_up(e->code);
    else (void)sp_key(e->code);           /* (held from now; the screen asks again what it is) */
    U.shift = key_shift();
    return 1;
}
int app_event(struct panel_event *e, uint32_t ms)
{
    idle();
    return app_get(e, ms);
}
int app_pads_hit(void)
{
    int k = U.ask_hit;
    U.ask_hit = -1;
    return k;
}
const char *app_note(void)
{
    note_expire();
    return U.note;
}

void app_main(void)
{
    struct panel_event e;
    uint32_t last = 0;
    char path[40];
    int i;
    E = pl_ctl();
    for (i = 0; i < PL_PADS; i++) {       /* (no pad held: a release with no press seen starts nothing) */
        U.held_pad[i] = 0xff;
        U.held_note[i] = NO_NOTE;
        U.fx_pad[i] = -1;
    }
    for (i = 0; i < PG_COUNT; i++) {
        for (pg_n[i] = 0; PG_ROWS[i][pg_n[i]] >= 0; pg_n[i]++)
            ;
        ui_list_init(&U.list[i], pg_rows(i), pg_high(i));
    }
    rec_from = -1;
    pl_init();
    pl_emac_check();                      /* CHECK=1 builds: the EMAC loops on this chip (no fallback: a fault stops) */
    prefetch_init();                      /* DMA3 brings each pass's sample windows into SRAM (prefetch.c) */
    disk_start();                         /* the streams' reads, the takes' writes */
    imp_start();                          /* imports, below the UI */
    sess_defaults();
    efx_init();
    snprintf(path, sizeof path, "%s/SESSION.BIN", app_dir());
    sys_defaults();
    {                                     /* (none, or not ours: the defaults; "PLS1"'s project kept; a shorter one:
                                           * the defaults past its end) */
        static uint8_t b[sizeof sess_file];
        uint32_t m = 0;
        int n = kf_read(path, b, sizeof b);
        if (n >= 8) memcpy(&m, b, 4);
        if (m == SESS_MAGIC && n >= SYS_MIN) memcpy(&sess_file, b, (size_t)n);
        else if (m == 0x504C5331u) sess_file.proj = b[4];
        if (sess_file.proj < NPROJ) U.proj = sess_file.proj;
        sys_check();
        if (sess_file.load_proj) U.proj = (uint8_t)(sess_file.load_proj - 1);
        names_load();
    }
    ctl_sync(&ctls);
    for (i = 0; i < CTL_MASTER; i++) U.fader[i] = ctl_value(i);
    master_set(ctl_value(CTL_MASTER));
    audio_post(post_cb, 0);
    cpulog_init();
    if (sys_storage_ok()) project_load(U.proj);
    else { sess_check(); push_all(); skipback_alloc(); }
    S.mfx2[0] = S.mfx2[1] = sess_file.mfx_top;   /* MFX TOP */
    input_set();
    audio_start(RATE, render_cb, 0);
    dspfx_rate(PL_SR_HZ == 22050 ? 2 : 1);   /* the DSP effect at the engine's rate (44.1: as the drum machine) */
    push_all();
    sys_set_pad_handler(pad_event);
    sys_set_shutdown_hook(power_off);
    sys_add_app_item(voices_label, voices_pick);
    sys_add_app_item(click_label, click_pick);
    U.storage_gen = sys_storage_gen();
    U.dirty = 1;
    for (;;) {
        if (sys_storage_gen() != U.storage_gen) {   /* the card came and went (USB mode) */
            U.storage_gen = sys_storage_gen();
            storage_back();
            U.dirty = 1;
        }
        if (uptime_ms() - last >= DRAW_MS) {   /* only what changed: a key, or live_sig() at most every LIVE_MS */
            uint32_t g = live_sig();
            if (U.dirty || (g != U.sig && uptime_ms() - last >= LIVE_MS)) {
                U.dirty = 0;
                redraw();
                U.sig = g;
                last = uptime_ms();
            }
        }
        idle();
        if (!sys_get_event(&e, U.dirty ? 5 : 20)) {
            if (ev_none < 2) ev_none++;
            continue;
        }
        ev_none = 0;
        hits_apply();                     /* (a hit before this key: REC records into the pad just hit) */
        U.dirty = 1;
        requests();                       /* (a shortcut asked before this key: in order) */
        sp_event(&e);
    }
}
