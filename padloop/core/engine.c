/* PADLOOP: the engine (pl.h).
 *
 * The block (PL_BLK frames at PL_SR, the kernel's render call):
 *   pl_render  commands (pad on / off, stop, rolls, the sequencer's transport) -> the beat clock: each tick of the
 *              block (the sequencer's events, the rolls, the metronome) at its frame -> the voices into the buses
 *              (BUS 1, BUS 2, DRY) -> the input (its ring read a measured lag behind, INPUT FX) into its bus -> MUTE
 *              BUS -> the effects (core/mfxcf.c: BUS 1 .. 4 and the side chain; TYPE A: bus 1 into bus 2, TYPE B:
 *              side by side) -> the mix and the DSP effect's send
 *   pl_post    (after the DSP's return) the capture point: sampling / RESAMPLE from the mix, skip-back, the
 *              looper's input -> the looper's playback -> the metronome -> the master level, clipped
 *   pl_input   the codec's input (real time): sampling from the input, the monitor's ring, the meter
 *
 * A voice (PORTING.md rules 1, 2, 7, 14, 20): the pad's fields read once a block; its window of the sample (SDRAM)
 * brought into SRAM by 16-byte lines (cf_lines: ~9 cycles a long, against 24 for a single read), then the
 * drum machine's EMAC loop (app/core/mixspan_cf.S: interpolation, gain ramp, into the bus; checked on the chip,
 * OPTIMIZATIONS.md 2c) on the SRAM copy.  At its own pitch (step 1, no fraction) the loop without interpolation.
 * Reverse runs the same loop with a negative step (its position arithmetic wraps as the C model's).
 * A streamed sample's voice (OPTIMIZATIONS.md 6) reads its pad's head, then a stream slot's ring (core/strm.c), in
 * play order: forward only, the reader makes the loops and the reverse.  A frame not read yet: the voice holds still
 * (its first ones: the attack is kept, it starts late; later: a gap), counted for the CPU log.
 * Prefetch (OPTIMIZATIONS.md 3b): DMA copies the next voice's window into SRAM1 while the CPU mixes this one; a span
 * whose frames are in it reads it there, else the CPU's lines as above.
 * VARI MODE / Groove (ts_run): the time and the pitch apart, samples in memory only.  The place a splice goes to is
 * looked for on windows of the sample brought into SRAM by lines, one search a block at most (all voices).
 */
#include <string.h>
#include "silence.h"
#include "pl.h"
#include "mfxcf.h"
#include "mixspan.h"
#include "cfint.h"
#include "dsplib.h"
#include "plsec.h"
#include "plmath.h"
#include "strm.h"

#if defined(__mcoldfire__)
#include "kernel.h"
#ifdef PL_CPULOG
#define PL_T()   prof_t()                 /* the CPU log's engine sections: LOG=1 only */
#else
#define PL_T()   0
#endif
static void pl_wait_block(void) { delay_ms(2); }
#else
#define PL_T()   0
static void pl_wait_block(void) {}
#endif
#define ENV1 (1 << 30)                    /* a voice's envelope at full */
#define DECLICK 64u                       /* frames of the short fade (a stop, a choke, a gate let go): ~3 ms */
#define STAGE_BYTES 2080u                 /* a voice's window in SRAM: 510 stereo frames and the two lines' edges */
#define STAGE_SPAN  508u                  /* source frames a span may step over: its window (+ 2) fits the stage; a
                                           * block of 128 at a step up to 4, beyond it in two or more (voice_t kmax) */
#define STEP_MAX 0x80000u                 /* 8x */
#define STEP_MIN 0x1000u                  /* 1/16 */
#define GLIDE_FR PL_MS(80)                /* CHROMATIC LEGATO: the portamento's time */

const uint8_t PL_ROLL_DIV[PL_NROLL] = { 96, 48, 24, 12, 6, 32, 16, 8, 4 };
const char *const PL_ROLL_NAME[PL_NROLL] = { "1/4", "1/8", "1/16", "1/32", "1/64", "3/8", "3/16", "3/32", "3/64" };

/* ------------------------------------------------------------------ state */
static pl_pad_t pads[PL_NPAD];            /* SDRAM: a trigger and a voice's block read them (a few words) */
static pl_pat_t pats[PL_NPAT];            /* SDRAM: the sequencer reads an event at its tick */
static pl_ctl_t ctl PL_FAST = { .bpm10 = 900, .roll_div = 2, .master = 23170, .ext_bus = PL_DRY, .ext_gain = 32767,
                                .metro_vol = 3, .max_voices = 16, .sb_gate = 1, .trig_lvl = 600,
                                .bank_vol = { 127, 127, 127, 127, 127, 127, 127, 127, 127, 127 } };

enum { VS_OFF, VS_PLAY, VS_REL, VS_KILL };
typedef struct {
    const int16_t *pcm;
    int32_t pos;                          /* frame (signed: reverse steps below the region before it wraps) */
    uint32_t frac;                        /* 16-bit fraction */
    uint32_t step;                        /* 16.16 */
    int32_t a, b, l;                      /* the region [a, b) and the loop point */
    int32_t lo;                           /* reverse: the low bound now (a, then l once it looped) */
    uint32_t played, rel_at, end_at;      /* frames out; where the release starts (HOLD); where it stops */
    int32_t env, att, rel;                /* Q30 envelope; its steps a frame */
    int32_t gl, gr;                       /* the last block's gains, Q15 (the ramps start there) */
    int32_t tl, tr;                       /* level x velocity x pan, Q15 (before the envelope): from the pad */
    uint32_t age;
    uint16_t delay;                       /* frames of the next block before it starts (its tick's frame) */
    uint16_t pgen;                        /* the pad's generation its step was computed for */
    uint16_t kmax;                        /* frames a span of it may have (STAGE_SPAN at its step) */
    uint16_t kat;                         /* a cut or a release at a frame of this block: that frame + 1, 0 = none;
                                           * up to it the voice goes on as it was (kon, krel) */
    uint8_t kon;
    int32_t krel;
    uint8_t on, pad, st, rev, bus, held, loopm, gate, vel, sync;
    int8_t note;
    int16_t gofs, gstep;                  /* LEGATO: cents still to glide to the note, and a block's step */
    uint8_t sm;                           /* streamed: pos is the play order's frame, [a, b) = [0, the play's end) */
    const int16_t *head;                  /* streamed: its pad's head (play order); 0 once past it */
    pl_ss_t *ss;                          /* streamed: its slot, 0 none */
    uint32_t hlen, r0;                    /* streamed: frames in the head; ring frame 0's play frame */
    /* VARI / Groove (ts_run): pos is then the time, moving at step; the sound is read at rstep by reader 0, spliced
     * to the time every hop (reader 1: the old one, fading out) */
    uint8_t ts, tinit, xsh;               /* on; readers placed; a crossfade's length, 1 << xsh */
    uint8_t rrev[2];
    uint8_t side;                         /* PAN MONO: 1 the left channel to both sides, 2 the right */
    uint16_t tx, tn;                      /* frames of the crossfade left; frames to the next splice */
    uint32_t rstep, flen;                 /* flen: the sample's frames */
    uint16_t rkmax;                       /* kmax at rstep */
    int32_t rp[2];
    uint32_t rf[2];
} voice_t;
static voice_t V[PL_VOICES] PL_S1H;          /* ((k2.2) SRAM1's top, as fast: 2.8 KB of SRAM0 for the engine's code;
                                              * not loaded: pl_init clears it) */
static uint8_t v_ready PL_FAST;              /* V cleared once (before it, not a voice to let go) */
static uint16_t ev_at PL_FAST;               /* the frame of the block the event being handled is at (a tick's; 0: a command) */
static uint8_t v_live PL_FAST;               /* (k2.1) a voice on: voice_start sets it, voices() keeps it (the silence test, no scan) */
static uint32_t v_age PL_FAST;
static volatile uint16_t pad_gen PL_FAST;   /* the UI changed a pad: voices read it again (step, gains) */
static uint16_t tempo_seen PL_FAST;

static int32_t bus[PL_NBUS][2 * PL_BLK] PL_S1H;    /* the buses' block, 24-bit scale ((k2.2) SRAM1's top: 1.5 KB at
                                                    * 64 frames, SRAM0 is the code's; zeroed every block it is used) */
/* (k2.2) where each bus's voices mix this block: its block above, or straight the render's output when nothing
 * stands between a bus and the mix (no bus effect on, no bus muted): the three blocks not zeroed, not summed */
static int32_t *busp[PL_NBUS] PL_FAST = { bus[0], bus[1], bus[2] };
static int16_t stage[STAGE_BYTES / 2] PL_S1;       /* a voice's window (16-aligned: cf_lines) */
static int32_t inblk[2 * PL_BLK] PL_S1H;           /* the input as heard this block (the looper's input source) */
static uint8_t inblk_ok PL_FAST;
static uint8_t play_mask[PL_BANKS] PL_FAST;   /* (render) which pads sound, for the UI */
static volatile uint32_t blk_n PL_FAST;   /* blocks rendered */
static volatile uint8_t paused PL_FAST;

/* commands, UI -> render (one producer: the UI task) */
enum { C_ON, C_OFF, C_HOLD, C_STOPALL, C_PADSTOP, C_ROLL, C_KILL, C_SEQ_PLAY, C_SEQ_NOW, C_SEQ_STOP, C_SEQ_REC,
       C_RETRIG, C_REV, C_NOTE_LEG, C_NOTE_MONO, C_NOTE_POLY, C_NOTE_OFF, C_SEQ_SEEK, C_TAKE };
typedef struct { uint8_t c, a, v; int8_t b; } cmd_t;
#define NCMD 64u
static cmd_t cq[NCMD];
static volatile uint32_t cq_w PL_FAST, cq_r PL_FAST;

/* the beat clock: tick + rem / den, den = 600 PL_SR, a frame adds num = bpm10 x PL_PPQN (exact) */
#define CLK_DEN (600u * PL_SR)
#define CLK_K ((uint32_t)(4294967296.0 / (600.0 * PL_SR_HZ)))   /* 2^32 / CLK_DEN */
static struct {
    uint32_t tick, rem, num;
    uint32_t next;                        /* the next tick to act on */
} clk PL_FAST;

/* rolls */
static struct { uint8_t on, pad; uint32_t t0; } roll[PL_ROLLS] PL_FAST;   /* t0: the tick it was hit */

/* the sequencer */
#define NOFF 16
static struct {
    int8_t pat, next;
    uint8_t pass, rec;                    /* rec: pl_seq_recording */
    uint32_t start;                       /* clock tick of the pattern's tick 0 */
    uint32_t len, base;                   /* ticks that play, from the pattern's tick base (LOOP START) */
    uint32_t idx;                         /* next event */
    uint32_t pos;                         /* the pattern tick now */
    uint32_t done;                        /* the first pattern tick whose events are not played yet */
    volatile uint8_t lock, reseek;
    struct { uint8_t pad; uint16_t left; } off[NOFF];
} sq PL_FAST;
#define NRQ 64u
static pl_rec_ev_t rq[NRQ];
static volatile uint32_t rq_w PL_FAST, rq_r PL_FAST;

/* the metronome (render finds the beat, post sounds it) */
static struct { int32_t at; uint8_t acc; uint32_t ph, inc; int32_t amp, dec; uint32_t left; } clk_snd PL_FAST;

/* the input: a ring of packed L:R int16 pairs, written in real time, read by the render a measured lag behind
 * (echofield/core/engine.c in_mix: the render runs ~5 blocks ahead of the output; the lag is measured, not
 * guessed: silent for IN_MEAS after a start while the worst slack is kept, then the read moves to IN_MARGIN frames
 * of slack and fades in; checked again each IN_WIN; a read without its frames cuts and measures again) */
#define IN_RING 1024u
#define IN_MARGIN 24
#define IN_LAG0 384
#define IN_MEAS (PL_SR / 4u)
#define IN_WIN PL_SR
#define IN_FADE ((int32_t)(32768u / (PL_SR / 100u)) + 1)   /* 10 ms */
enum { IN_OFF, IN_MEASURE, IN_RUN };
static uint32_t in_ring[IN_RING] PL_S1;
static volatile uint32_t in_w PL_FAST;
static volatile uint8_t in_feed PL_FAST;  /* the render wants the ring (EXT SOURCE, the looper from the input) */
static struct { uint32_t r, t, st; int32_t g, jump, worst; } in PL_FAST;
static volatile int32_t in_pk[2] PL_FAST;
static int32_t dc_x[2] PL_FAST, dc_y[2] PL_FAST;   /* the input's DC blocker (one pole ~14 Hz), for sampling */

/* sampling / RESAMPLE */
static struct {
    int16_t *buf;                         /* a ring of cap frames (a power of 2) the disk task empties */
    uint32_t cap, max, lost;
    volatile uint32_t n, done;            /* frames written / on the card (the writer's) */
    uint8_t fx;                           /* the input after INPUT FX: taken in the render (take_in) */
    uint8_t src, stereo, ch, wait_pad, beats;   /* wait_pad: 1 a hit or a sound starts it, 2 a hit only, 3 C_TAKE does */
    volatile uint8_t st, stop;            /* st: 0 off, 1 waiting (a sound; wait_pad: or a live hit), 2 on, 3 count-in */
    uint32_t at;                          /* the clock tick it starts at (count-in), or started at: its bar 1 */
    uint16_t skip;                        /* the mix's frames of this block before it starts (the count-in's end) */
} rc PL_FAST;
static volatile uint8_t sq_snd PL_FAST;   /* a pattern's WAIT: a sound came in (pl_input), the render starts it */
static volatile uint8_t clk0 PL_FAST;     /* a take or a loop started at a sound: the beat from here (commands) */

/* prefetch: the windows the DMA brings, the one this voice may read */
typedef struct { uintptr_t src; uint32_t bytes; const int16_t *view; } pfwin_t;
static struct {
    pl_pf_start_fn start;
    pl_pf_wait_fn wait;
    int16_t *buf[2];
    uint32_t cap;
    const pfwin_t *cw;
} pf PL_FAST;

/* skip-back */
static struct { int16_t *ring; uint32_t len, w, held, quiet; volatile uint8_t pause; } sb PL_FAST;

/* the looper */
enum { LQ_NONE, LQ_REC, LQ_NEXT, LQ_DUB_ON, LQ_DUB_OFF, LQ_PLAY, LQ_STOP, LQ_CLEAR, LQ_SWAP };
static struct {
    int16_t *buf, *undo;
    uint32_t cap, len, pos, reclen, frac;   /* frac: PLAY-RATE's fraction of a frame (16 bits) */
    uint32_t cp;                          /* PLAY-RATE's overdub: the frame its undo copy was taken of last */
    uint8_t st, dub_after, gate, src, can_undo, undone;
    uint32_t visited, take0;
    int32_t play_g, rec_g, fb;
    volatile uint8_t req, req_arg;
} lp PL_FAST = { .play_g = 32767, .rec_g = 32767, .fb = 32767, .src = PL_SRC_MIX };

/* measurements */
static struct {
    uint32_t cyc[6], blocks, voice_blocks, stage_lines, kills;
    uint32_t pf_plans, pf_hits, ss_reqs, ss_busy, ss_wait, ss_under;
    int32_t pk_bus[PL_NBUS], pk_mix, pk_out, pk_in;
    uint32_t in_cuts, in_moves;
    int32_t in_worst, in_lag;
} st PL_FAST;

/* ------------------------------------------------------------------ small helpers */
INL int32_t iabs(int32_t x) { return x < 0 ? -x : x; }
/* (the hot code's own: memset / memcpy are calls into the SDRAM) */
INL void zero32(int32_t *d, uint32_t n) { while (n--) *d++ = 0; }
INL void copy32(int32_t *d, const int32_t *s, uint32_t n) { while (n--) *d++ = *s++; }
/* one compare in range, the clamp out of line (a forward branch not taken: what the V2 predicts) */
INL int32_t clamp16(int32_t x)
{
    if (__builtin_expect((uint32_t)(x + 32767) > 65534u, 0)) x = x < 0 ? -32767 : 32767;
    return x;
}
INL int32_t clamp24(int32_t x)
{
    if (__builtin_expect((uint32_t)(x + 0x7fffff) > 0xfffffeu, 0)) x = x < 0 ? -0x7fffff : 0x7fffff;
    return x;
}
/* the log's peaks (LOG=1 builds: DM_RTSTATS), in the loops that already read the samples */
#ifdef DM_RTSTATS
#define PK(p, x) do { int32_t a_ = iabs(x); if (a_ > (p)) (p) = a_; } while (0)
#define PK_TO(d, p) ((d) = cf_max((d), (p) >> 8))
#else
#define PK(p, x) ((void)0)
#define PK_TO(d, p) ((void)(p))
#endif

/* The SDRAM moved by lines only (PORTING rule 25), at any frame: the 16-byte lines a span covers, through an SRAM
 * stage.  sd_view: the span's lines into the stage, a pointer to its first byte there (sd_back writes the lines
 * back: the bytes around the span as they were read); sd_put: bytes to the SDRAM, the edge lines read first (their
 * other bytes written back unchanged: a reader of the same buffer, the disk task, sees the same words).  At most
 * SD_MAXB bytes a call: a block's stereo frames (the post's), the input's call (64). */
#define SD_MAXB  (PL_BLK * 4u > 256u ? PL_BLK * 4u : 256u)
#define SD_STAGE (SD_MAXB + 32u)
static int16_t sdst[2][SD_STAGE / 2] PL_S1;

INL void copy16(int16_t *d, const int16_t *s, uint32_t n) { while (n--) *d++ = *s++; }

INL int16_t *sd_view(int16_t *stg, const void *src, uint32_t bytes, uintptr_t *a0, uint32_t *lines)
{
    uintptr_t a = (uintptr_t)src, lo = a & ~(uintptr_t)15u, hi = (a + bytes + 15u) & ~(uintptr_t)15u;
    *a0 = lo;
    *lines = (uint32_t)(hi - lo) >> 4;
    cf_lines(stg, (const void *)lo, *lines);
    return (int16_t *)(void *)((uint8_t *)stg + (a - lo));
}
INL void sd_back(const int16_t *stg, uintptr_t a0, uint32_t lines) { cf_lines((void *)a0, stg, lines); }

static PL_HOT void sd_put(int16_t *stg, void *dst, const void *src, uint32_t bytes)
{
    uintptr_t d = (uintptr_t)dst, lo = d & ~(uintptr_t)15u, hi = (d + bytes + 15u) & ~(uintptr_t)15u;
    uint32_t off = (uint32_t)(d - lo), lines = (uint32_t)(hi - lo) >> 4;
    if (!bytes) return;
    if (!((off | bytes | (uint32_t)(uintptr_t)src) & 15u)) {   /* lined up: straight */
        cf_lines(dst, src, bytes >> 4);
        return;
    }
    if (off) cf_lines(stg, (const void *)lo, 1);                  /* the first line's bytes before dst */
    if ((d + bytes) & 15u) cf_lines((uint8_t *)stg + 16u * (lines - 1u), (const void *)(hi - 16u), 1);   /* after */
    if (!((off | bytes | (uint32_t)(uintptr_t)src) & 3u))
        copy32((int32_t *)(void *)((uint8_t *)stg + off), (const int32_t *)src, bytes >> 2);
    else
        copy16((int16_t *)(void *)((uint8_t *)stg + off), (const int16_t *)src, bytes >> 1);
    cf_lines((void *)lo, stg, lines);
}

/* 2^(cents / 1200) in 16.16 (cents -4800..4800) */
static PL_HOT uint32_t cents_step(int32_t cents)
{
    int32_t o = cents * 65536 / 1200, i = o >> 16, sh = 15 - i;
    uint32_t m = dsp_exp2_frac((uint32_t)o & 0xffffu);
    return sh >= 32 ? 0 : sh >= 0 ? m >> sh : m << -sh;
}

enum { VS_BOTH, VS_TIME, VS_PITCH };      /* a record's step; the speed's part alone; the pitch's */
static PL_HOT uint32_t voice_step(const pl_pad_t *p, int note, int32_t ofs, int part)
{
    uint32_t s = part == VS_TIME ? 0x10000u : cents_step(100 * ((int32_t)p->pitch + note) + p->fine + ofs);
    uint32_t sp = p->speed >= 50 && p->speed <= 150 ? p->speed : 100;
    if (part == VS_PITCH) return s < STEP_MIN ? STEP_MIN : s > STEP_MAX ? STEP_MAX : s;
    s = s / 100u * sp + (s % 100u) * sp / 100u;
    if (p->sync && p->bpm10 >= 200) {     /* (hundredths: BPM SET MANU-F) */
        uint32_t t = (uint32_t)ctl.bpm10 * 10u, b = (uint32_t)p->bpm10 * 10u + p->bpm_c % 10u;
        if (t > 4 * b) t = 4 * b;         /* 1/4 .. 4x */
        if (4 * t < b) t = b / 4;
        s = cf_umulsh(s, (t << 16) / b, 16);   /* (t / b in 16.16: t < 2^15) */
    }
    return s < STEP_MIN ? STEP_MIN : s > STEP_MAX ? STEP_MAX : s;
}

/* what a voice takes from its pad while it plays (at the trigger, and again when the UI changes a pad) */
static PL_HOT void voice_pad(voice_t *v, const pl_pad_t *pd)
{
    int32_t vol = pd->vol, pan = pd->pan, vg, bv = ctl.bank_vol[v->pad / PL_PADS % PL_BANKS];
    vg = (vol * vol * 2) * v->vel / 127;  /* (vol / 127)^2 x vel / 127, Q15 */
    vg = vg * (bv * bv) / 16129;          /* x (BANK VOLUME / 127)^2 */
    v->side = pan == PL_PAN_ML ? 1 : pan == PL_PAN_MR ? 2 : 0;
    if (v->side) pan = 0;
    if (!v->st) v->side = 0;              /* (a mono sample: both sides have it) */
    v->tl = vg * (pan > 0 ? 50 - pan : 50) / 50;
    v->tr = vg * (pan < 0 ? 50 + pan : 50) / 50;
    v->ts = !v->sm && (pd->vari || ((pd->groove || pd->hum) && pd->bpm10));
    v->step = voice_step(pd, v->note, v->gofs, v->ts && pd->vari ? VS_TIME : VS_BOTH);
    if (!v->ts) v->tinit = 0;
    if (v->ts) v->rstep = pd->vari ? voice_step(pd, v->note, v->gofs, VS_PITCH) : v->step;
    v->xsh = pd->vari == PL_VARI_ENSEMBLE ? 10 : 9;
    v->kmax = (uint16_t)((STAGE_SPAN << 16) / v->step + 1u);   /* (step >= 1/16: under 2^16) */
    v->rkmax = v->ts ? (uint16_t)((STAGE_SPAN << 16) / v->rstep + 1u) : 0;
    v->sync = pd->sync;
    v->pgen = pad_gen;
}

/* 0..127 -> frames, square law, 127 = 3 s */
static PL_HOT uint32_t env_frames(uint32_t v)
{
    return v * v * (3u * PL_SR) / 16129u;
}

/* ------------------------------------------------------------------ voices */
/* (k2.2) A fade starts at its event's frame (ev_at), not at the block's first: the voice as it was up to there
 * (voice_block).  The first one of a block keeps its frame. */
INL void voice_turn(voice_t *v)
{
    if (v->kat) return;
    v->kat = (uint16_t)(ev_at + 1u);
    v->kon = v->on;
    v->krel = v->rel;
}

static PL_HOT void voice_release(voice_t *v, uint32_t frames)
{
    int32_t d;
    if (v->on == VS_OFF || v->on == VS_KILL) return;
    if (frames < DECLICK) frames = DECLICK;
    d = (int32_t)((uint32_t)ENV1 / frames);
    if (v->on == VS_REL && v->rel >= d) return;   /* already going faster */
    voice_turn(v);
    v->rel = d;
    v->on = VS_REL;
}

static PL_HOT void voice_kill(voice_t *v)       /* the short fade */
{
    if (v->on == VS_OFF) return;
    voice_turn(v);
    v->rel = (int32_t)((uint32_t)ENV1 / DECLICK);
    v->on = VS_KILL;
}

/* off now: its stream slot let go */
INL void voice_off(voice_t *v)
{
    v->on = VS_OFF;
    v->head = 0;
    if (v->ss) {
        v->ss->want = 0;
        v->ss = 0;
    }
}

static PL_HOT voice_t *voice_alloc(void)
{
    uint32_t lim = ctl.max_voices > ctl.shed ? ctl.max_voices - ctl.shed : 1, n = 0, i;
    voice_t *best = 0, *rel = 0;
    if (lim > PL_VOICES) lim = PL_VOICES;
    for (i = 0; i < PL_VOICES; i++) {
        voice_t *v = &V[i];
        if (v->on == VS_OFF) { if (!best) best = v; continue; }
        n++;
        if (v->on != VS_PLAY && (!rel || v->age < rel->age)) rel = v;
    }
    if (best && n < lim) return best;
    /* at the limit: a releasing voice first, else the oldest (hard: its memory is reused now) */
    if (!rel)
        for (i = 0; i < PL_VOICES; i++)
            if (V[i].on != VS_OFF && (!rel || V[i].age < rel->age)) rel = &V[i];
    st.kills++;
    if (rel) voice_off(rel);
    return rel ? rel : best;
}

/* a streamed sample's voice: its head (if made for this region), a slot for the rest; 0 = it cannot sound */
static PL_HOT int stream_start(voice_t *v, const pl_pad_t *pd, const pl_smp_t *sp, int32_t a, int32_t b, int32_t l)
{
    uint32_t len = (uint32_t)(b - a), h = 0, i;
    int loop = pd->loop != PL_LOOP_OFF;
    const int16_t *hd = pd->head;
    pl_ss_t *d = 0;
    if (hd && pd->head_a == (uint32_t)a && pd->head_b == (uint32_t)b && pd->head_rev == pd->rev)
        h = pd->head_n < len ? pd->head_n : len;
    if (h < 2) { h = 0; hd = 0; }
    v->sm = 1;
    v->pcm = 0;
    v->head = hd;
    v->hlen = h;
    v->r0 = h ? h - 1u : 0u;              /* the ring starts on the head's last frame (a span never straddles) */
    v->ss = 0;
    v->a = v->l = v->lo = 0;
    v->b = loop ? 0x7ff00000 : (int32_t)len;
    v->rev = 0;
    v->loopm = 0;
    if (!loop && h >= len) return 1;      /* the region is in the head */
    for (i = 0; i < PL_STREAMS; i++)
        if (!pl_ss[i].want && pl_ss[i].state == SS_FREE && pl_ss[i].ring) { d = &pl_ss[i]; break; }
    if (!d) {                             /* no slot: the head alone */
        st.ss_busy++;
        v->b = (int32_t)h;
        return h != 0;
    }
    d->smp = sp;
    d->ch = sp->stereo ? 2u : 1u;
    d->a = a;
    d->b = b;
    d->l = l;
    d->loopm = pd->loop;
    d->rev0 = pd->rev;
    d->skip = v->r0;
    d->mask = PL_SS_RING / (2u * d->ch) - 1u;
    d->wr = d->rd = 0;
    d->eof = 0;                           /* (its last use's: FREE with no want, the reader leaves it alone) */
    __asm volatile("" ::: "memory");      /* the request before want */
    d->want = 1;
    v->ss = d;
    st.ss_reqs++;
    if (pl_ss_kick) pl_ss_kick();
    return 1;
}

/* start pad p at frame `at` of this block; live: a press (LOOP toggles, ONE-SHOT ignores), else the sequencer or
 * a roll (retrigger); poly: the pad's voices at other notes go on (CHROMATIC POLY) */
static PL_HOT void trigger_x(int p, int vel, int note, uint32_t at, int live, int poly)
{
    pl_pad_t *pd;
    const pl_smp_t *sp;
    voice_t *v;
    uint32_t i, len;
    int32_t a, b, l;
    if (p < 0 || p >= PL_NPAD) return;
    pd = &pads[p];
    sp = pd->smp;
    if (!sp || (!sp->pcm && !sp->fh) || pd->end <= pd->start + 2 || pd->end > sp->frames) return;
    if (pd->fixvel) vel = 127;            /* FIXED VELOCITY */
    for (i = 0; i < PL_VOICES; i++) {     /* this pad playing */
        v = &V[i];
        if (v->on != VS_PLAY || v->pad != p || (poly && v->note != note)) continue;
        if (pd->oneshot) return;
        if (live && pd->loop && !pd->gate) {   /* a loop: a press stops it */
            voice_release(v, env_frames(pd->rel));
            return;
        }
        voice_kill(v);
    }
    if (ctl.bank_mute)                    /* Bank Mute: the other banks' stop */
        for (i = 0; i < PL_VOICES; i++) {
            v = &V[i];
            if (v->on != VS_OFF && v->pad / PL_PADS != p / PL_PADS) voice_kill(v);
        }
    if (pd->mgrp)                         /* mute group: the others stop */
        for (i = 0; i < PL_VOICES; i++) {
            v = &V[i];
            if (v->on != VS_OFF && v->pad != p && pads[v->pad].mgrp == pd->mgrp) voice_kill(v);
        }
    if (!(v = voice_alloc())) return;
    a = (int32_t)pd->start;
    b = (int32_t)pd->end;
    l = pd->loop && pd->lpt >= pd->start && pd->lpt + 1 < pd->end ? (int32_t)pd->lpt : a;
    v->st = sp->stereo;
    if (sp->pcm) {
        v->sm = 0;
        v->pcm = sp->pcm;
        v->head = 0;
        v->ss = 0;
        v->a = a;
        v->b = b;
        v->l = l;
        v->lo = a;
        v->rev = pd->rev;
        v->loopm = pd->loop;
        v->flen = sp->frames;
    } else if (!stream_start(v, pd, sp, a, b, l)) {
        v->on = VS_OFF;
        return;
    }
    v->gate = pd->gate;
    v->held = pd->gate;
    v->bus = pd->bus < PL_NBUS ? pd->bus : PL_BUS1;
    v->pad = (uint8_t)p;
    v->vel = (uint8_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel);
    v->note = (int8_t)note;
    v->gofs = v->gstep = 0;
    voice_pad(v, pd);
    v->pos = v->sm ? 0 : pd->rev ? b - 1 : a;
    v->frac = 0;
    v->played = 0;
    v->age = ++v_age;
    v->delay = (uint16_t)at;
    v->kat = 0;
    v->tinit = 0;
    v->gl = v->gr = 0;
    i = env_frames(pd->att);
    v->att = i ? (int32_t)((uint32_t)ENV1 / i) : ENV1;
    v->env = i ? 0 : ENV1;
    i = env_frames(pd->rel);
    v->rel = (int32_t)((uint32_t)ENV1 / (i < DECLICK ? DECLICK : i));
    v->rel_at = v->end_at = 0xffffffffu;
    if (!pd->loop) {                      /* HOLD: how much of the region plays; the release ends there */
        uint32_t h = pd->hold >= 1 && pd->hold <= 100 ? pd->hold : 100;
        len = (uint32_t)(b - a);
        len = len / 100u * h + len % 100u * h / 100u;   /* source frames */
        len = cf_udiv64(len >> 16, len << 16, v->step, 0);   /* out frames (inline: no call from SRAM) */
        if (h < 100) {                    /* (the fade, the short one at least, ends there) */
            if (i < DECLICK) i = DECLICK;
            v->end_at = len;
            v->rel_at = len > i ? len - i : 0;
        } else if (i > DECLICK) {
            v->rel_at = len > i ? len - i : 0;
        }
    }
    v->on = VS_PLAY;
    v_live = 1;
}

static PL_HOT void trigger(int p, int vel, int note, uint32_t at, int live) { trigger_x(p, vel, note, at, live, 0); }

/* the pad's newest voice that sounds (VS_PLAY), 0 none */
static PL_COOL voice_t *pad_voice(int p)
{
    voice_t *b = 0;
    uint32_t i;
    for (i = 0; i < PL_VOICES; i++)
        if (V[i].on == VS_PLAY && V[i].pad == p && (!b || V[i].age > b->age)) b = &V[i];
    return b;
}

/* REVERSE pressed while pad p sounds (its rev flag is the new one): 404 from the region's end point (forward: its
 * start) again; 303 turned where it is (a streamed voice reads in one direction only: again, as 404) */
static PL_COOL void pad_reverse(int p)
{
    const pl_pad_t *pd = &pads[p];
    voice_t *last = 0;
    uint32_t i;
    for (i = 0; i < PL_VOICES; i++) {
        voice_t *v = &V[i];
        if (v->on != VS_PLAY || v->pad != p) continue;
        if (ctl.rev_type == PL_REV_303 && !v->sm) {
            if (v->loopm == PL_LOOP_PP) v->rev ^= 1;   /* (back and forth: the way it goes turned) */
            else if (v->rev != pd->rev) {
                v->rev = pd->rev;
                v->tn = 0;                /* (VARI: spliced to it at once) */
                if (v->rev) v->lo = v->a; /* (down to the start, then the loop as a reverse loop runs) */
            }
            continue;
        }
        if (!last || v->age > last->age) last = v;
    }
    if (!last) return;
    {
        int vel = last->vel, note = last->note;
        for (i = 0; i < PL_VOICES; i++)   /* (a ONE-SHOT starts again too) */
            if (V[i].on == VS_PLAY && V[i].pad == p) voice_kill(&V[i]);
        trigger(p, vel, note, 0, 0);
    }
}

/* CHROMATIC LEGATO: the newest voice of p glides to note (no new attack); none sounding: a new one */
static PL_COOL void pad_legato(int p, int vel, int note)
{
    voice_t *v = pad_voice(p);
    int32_t d;
    if (!v || v->note == note) { trigger(p, vel, note, 0, 1); return; }
    d = v->gofs + 100 * (v->note - note);
    if (d > 4800) d = 4800;
    if (d < -4800) d = -4800;
    v->gofs = (int16_t)d;
    d = (d < 0 ? -d : d) * (int32_t)PL_BLK / (int32_t)GLIDE_FR;
    v->gstep = (int16_t)(d < 1 ? 1 : d);
    v->note = (int8_t)note;
    v->pgen = (uint16_t)(pad_gen - 1u);   /* (its step again at its next block) */
}

static PL_HOT void pad_off(int p)
{
    uint32_t i;
    for (i = 0; i < PL_VOICES; i++) {
        voice_t *v = &V[i];
        if (v->on == VS_PLAY && v->pad == p && v->gate && v->held)
            voice_release(v, env_frames(pads[p].rel));
    }
}

/* one span of k frames: its frames from the prefetched window, else into SRAM by lines; the EMAC loop on them.
 * src: a streamed voice's frame pos (head or ring), 0 = the sample in memory */
INL void span(voice_t *v, const int16_t *src, int32_t *mix, uint32_t k, int32_t gl, int32_t dgl, int32_t gr,
              int32_t dgr)
{
    const pfwin_t *w = pf.cw;
    uint32_t ch = v->st ? 2u : 1u, lo, hi, t = (k - 1u) * v->step, prel;
    uintptr_t a0, a1, alo;
    const int16_t *d;
    mix_span_fn fn;
    uint32_t stp = v->step;
    if (!v->rev) {
        lo = (uint32_t)v->pos;
        hi = (uint32_t)v->pos + ((v->frac + t) >> 16) + 1u;
        prel = v->frac;
    } else {
        uint32_t back = (t + 0xffffu - v->frac) >> 16;   /* frames the last position is below pos's frame */
        lo = (uint32_t)v->pos - back;
        hi = (uint32_t)v->pos + 1u;
        prel = (back << 16) | v->frac;
        stp = (uint32_t)-(int32_t)stp;
    }
    alo = src ? (uintptr_t)src : (uintptr_t)(v->pcm + lo * ch);   /* (streamed: forward, lo = pos) */
    a1 = alo + (hi + 1u - lo) * ch * 2u;  /* frames lo .. hi */
    if (w && alo >= w->src && a1 <= w->src + w->bytes) {
        d = (const int16_t *)((const uint8_t *)w->view + (alo - w->src));
        st.pf_hits++;
    } else {
        a0 = alo & ~(uintptr_t)15;
        a1 = (a1 + 15u) & ~(uintptr_t)15;
        cf_lines(stage, (const void *)a0, (uint32_t)(a1 - a0) >> 4);
        st.stage_lines += (uint32_t)(a1 - a0) >> 4;
        d = (const int16_t *)((const uint8_t *)stage + (alo - a0));
    }
    if (v->side) {                        /* PAN MONO: that channel alone, a mono sample in the stage */
        const int16_t *q = d + (v->side - 1);
        int16_t *o = stage;               /* (in place when the frames are there already: never ahead of the read) */
        uint32_t c = hi + 1u - lo;
        do { *o++ = *q; q += 2; } while (--c);
        d = stage;
        ch = 1;
    }
    if (v->step == 0x10000u && !v->frac && !v->rev)
        fn = ch == 2u ? mix_span_stereo_u : mix_span_mono_u;
    else
        fn = ch == 2u ? mix_span_stereo : mix_span_mono;
    fn(d, prel, stp, mix, k, gl, dgl, gr, dgr);
}

/* advance the position by k frames (as the loop did) */
INL void advance(voice_t *v, uint32_t k)
{
    uint32_t t = k * v->step, f;
    if (!v->rev) {
        f = v->frac + t;
        v->pos += (int32_t)(f >> 16);
        v->frac = f & 0xffffu;
    } else {
        int32_t back = (int32_t)((t + 0xffffu - v->frac) >> 16);
        v->pos -= back;
        v->frac = (uint32_t)((back << 16) + (int32_t)v->frac - (int32_t)t) & 0xffffu;
    }
}

/* frames until the position leaves the region (or m if it does not in m) */
INL uint32_t to_edge(const voice_t *v, uint32_t m)
{
    uint32_t span_f = (m * v->step >> 16) + 2u, dist;
    if (!v->rev) {
        if (v->pos >= v->b) return 0;
        if ((uint32_t)(v->b - v->pos) > span_f) return m;
        dist = ((uint32_t)(v->b - v->pos) << 16) - v->frac;     /* > 0 */
        dist = (dist - 1u) / v->step + 1u;
    } else {
        if (v->pos < v->lo) return 0;
        if ((uint32_t)(v->pos - v->lo) > span_f) return m;
        dist = ((uint32_t)(v->pos - v->lo) << 16) + v->frac;
        dist = dist / v->step + 1u;
    }
    return dist < m ? dist : m;
}

/* frames (at most m) whose reads stay at or below frame lim (forward: the interpolation reads pos + 1) */
INL uint32_t to_lim(const voice_t *v, uint32_t lim, uint32_t m)
{
    uint32_t ip = (uint32_t)v->pos, dist;
    if (lim <= ip) return 0;
    if (lim - ip > (m * v->step >> 16) + 2u) return m;
    dist = ((lim - ip) << 16) - v->frac;
    dist = (dist - 1u) / v->step + 1u;
    return dist < m ? dist : m;
}

/* a streamed voice's frame ip: where it is (*src, 0 = not read yet) and the last frame readable in one piece */
INL uint32_t s_lim(const voice_t *v, uint32_t ip, const int16_t **src)
{
    uint32_t ch = v->st ? 2u : 1u;
    const pl_ss_t *d = v->ss;
    if (v->head && (ip + 1u < v->hlen || (!d && ip < v->hlen))) {   /* (no slot: the head's next frame too) */
        *src = v->head + ip * ch;
        return d ? v->hlen - 1u : v->hlen;
    }
    if (d) {
        uint32_t j = ip - v->r0, w = d->wr, si, a, b;
        if (j + 1u < w) {
            si = (d->z + j) & d->mask;
            *src = d->ring + si * ch;
            a = w - 1u - j;               /* read */
            b = d->mask + PL_SS_GUARD - si;   /* in one piece (the guard) */
            return ip + (a < b ? a : b);
        }
    }
    *src = 0;
    return 0;
}

/* at the edge: wrap (LOOP), turn (forward and back), or end; 0 = the voice ended */
INL int edge(voice_t *v)
{
    if (!v->loopm) return 0;
    if (!v->rev) {
        if (v->loopm == PL_LOOP_PP) {     /* mirrored about b - 1/2 (the last frame twice): back down to l */
            v->rev = 1;
            v->lo = v->l;
            if (v->frac) { v->pos = 2 * v->b - 2 - v->pos; v->frac = 0x10000u - v->frac; }
            else v->pos = 2 * v->b - 1 - v->pos;
        } else
            v->pos -= v->b - v->l;
        return 1;
    }
    if (v->loopm == PL_LOOP_PP) {         /* mirrored about lo - 1/2: forward again */
        v->rev = 0;
        if (v->frac) { v->pos = 2 * v->lo - 2 - v->pos; v->frac = 0x10000u - v->frac; }
        else v->pos = 2 * v->lo - 1 - v->pos;
        return 1;
    }
    v->pos += v->b - v->lo;               /* reverse loop: to the top again, then down to l */
    v->lo = v->l;
    return 1;
}

/* ---- VARI MODE and Groove: the time and the pitch apart ----
 * The voice's pos is the time (loops, the end, HOLD: as any voice), reader 0 the sound, at the pitch's step.  They
 * drift apart; every hop the reader goes back to the time, crossfaded, at the place around it where the wave is
 * most like what the reader would have played on (the least absolute difference over 32 points, 8 frames apart).
 * The search reads the left channel, every second frame (all its offsets are even): both windows in SRAM first, by
 * lines (a single read of the SDRAM is ~24 cycles, 4,600 of them a search). */
#define TS_PTS 32
#define TS_EXT (TS_PTS * 8)               /* the frames the points span */
#define TS_REF ((TS_PTS - 1) * 4 + 1)     /* ... every second one of them */
#define TS_SEARCH 1                       /* searches a block, all voices: past them a splice waits */
static uint32_t ts_left PL_FAST;
/* cnt frames of the left channel from x on, every second one, into d */
static PL_HOT1 void ts_get(const voice_t *v, int32_t x, int16_t *d, uint32_t cnt)
{
    uint32_t ch = v->st ? 2u : 1u, most = SD_MAXB / (4u * ch), nl;
    const int16_t *p = v->pcm + (uint32_t)x * ch;
    uintptr_t a0;
    while (cnt) {
        uint32_t c = cnt < most ? cnt : most, i;
        const int16_t *w = sd_view(sdst[0], p, c * 4u * ch, &a0, &nl);
        for (i = c; i; i--) { *d++ = *w; w += 2u * ch; }
        p += 2u * ch * c;
        cnt -= c;
    }
}
/* the difference of the two at 32 points; m or more: given up there */
INL uint32_t ts_diff(const int16_t *p, const int16_t *q, uint32_t m)
{
    uint32_t s = 0;
    int i, k;
    for (i = TS_PTS / 8; i; i--) {
        for (k = 8; k; k--) {
            int32_t e = *p - *q;
            p += 4;
            q += 4;
            s += (uint32_t)(e < 0 ? -e : e);
        }
        if (s >= m) break;
    }
    return s;
}

/* now: it cannot wait (the reader is at its end) */
static PL_HOT1 void ts_splice(voice_t *v, int now)
{
    int32_t w = v->xsh == 10 ? 512 : 256, t = v->pos, r = v->rp[0], best = 0, c, b0;
    int32_t dr = r - t;
    if (!ts_left && !now && v->rrev[0] == v->rev && dr > -4096 && dr < 4096) { v->tn = 64; return; }
    v->tn = (uint16_t)(v->xsh == 10 ? 6144 : pads[v->pad].vari == PL_VARI_BACKING ? 2048 : 1024);
    if (v->rrev[0] == v->rev && dr > -24 && dr < 24) return;   /* (together still) */
    if (ts_left && v->rrev[0] == v->rev && r - TS_EXT > 0 && r + TS_EXT < (int32_t)v->flen && t - w - TS_EXT > 0 &&
        t + w + TS_EXT < (int32_t)v->flen) {
        /* (the stage: free between two spans.  Its first words the reader's points, then the time's window) */
        int16_t *a = stage, *b = stage + TS_REF + 1;
        int32_t back = v->rev ? (TS_PTS - 1) * 8 : 0, o = (w + 6) / 2;   /* b[o]: the offset 0 */
        uint32_t m = 0xffffffffu, e;
        ts_left--;
        ts_get(v, r - back, a, TS_REF);
        ts_get(v, t - w - 6 - back, b, (uint32_t)(w + 6) + TS_REF);
        for (c = -w; c <= w; c += 8)
            if ((e = ts_diff(a, b + o + c / 2, m)) < m) { m = e; best = c; }
        b0 = best;
        for (c = b0 - 6; c <= b0 + 6; c += 2)
            if ((e = ts_diff(a, b + o + c / 2, m)) < m) { m = e; best = c; }
        if (t + best < v->a || t + best >= v->b) best = 0;
    }
    v->rp[1] = v->rp[0];
    v->rf[1] = v->rf[0];
    v->rrev[1] = v->rrev[0];
    v->rp[0] = t + best;
    v->rf[0] = v->frac;
    v->rrev[0] = v->rev;
    v->tx = (uint16_t)(1u << v->xsh);
}
_Static_assert((TS_REF + 1 + 512 + 6 + TS_REF) * 2 <= STAGE_BYTES, "ts_splice: the two windows in the stage");

/* reader i's k frames, its gains x the fade's f0 .. f1 (Q15); a loop it goes round by itself, else silent past the
 * region */
static PL_HOT1 void ts_read(voice_t *v, int i, int32_t *mix, uint32_t k, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr,
                           int32_t f0, int32_t f1)
{
    int32_t pos = v->pos, lo = v->lo;
    uint32_t frac = v->frac, step = v->step, q, wraps;
    uint8_t rev = v->rev;
    v->pos = v->rp[i];
    v->frac = v->rf[i];
    v->step = v->rstep;
    v->rev = v->rrev[i];
    if (!v->loopm) v->lo = v->a;
    else if (v->loopm == PL_LOOP_PP && v->pos >= v->l) v->lo = v->l;
    if (f0 != 32768 || f1 != 32768) {
        int32_t a = (gl >> 15) * f0, b = ((gl + dgl * (int32_t)k) >> 15) * f1;
        gl = a;
        dgl = (b - a) / (int32_t)k;
        a = (gr >> 15) * f0;
        b = ((gr + dgr * (int32_t)k) >> 15) * f1;
        gr = a;
        dgr = (b - a) / (int32_t)k;
    }
    for (wraps = 0;;) {
        uint32_t qe = v->pos < 0 ? 0 : to_edge(v, k);
        q = qe > v->rkmax ? v->rkmax : qe;    /* (a high step: by the stage's window) */
        if (q) {
            span(v, 0, mix, q, gl, dgl, gr, dgr);
            advance(v, q);
        }
        if (!(k -= q)) break;
        gl += dgl * (int32_t)q;
        gr += dgr * (int32_t)q;
        mix += 2 * q;
        if (q < qe) continue;
        if (!v->loopm || ++wraps > 8) {
            v->pos = v->rev ? v->a - 1 : v->b;   /* (at its end: it stays there) */
            break;
        }
        if (v->loopm == PL_LOOP_PP) {     /* (turned: mirrored, as edge()) */
            v->pos = v->rev ? 2 * v->lo - 1 - v->pos : 2 * v->b - 1 - v->pos;
            v->rev ^= 1;
            v->lo = v->l;
        } else v->pos += v->rev ? v->b - v->l : v->l - v->b;
    }
    v->rp[i] = v->pos;
    v->rf[i] = v->frac;
    v->rrev[i] = v->rev;
    v->pos = pos;
    v->frac = frac;
    v->step = step;
    v->rev = rev;
    v->lo = lo;
}

/* Groove: the time's step now.  A template moves the off-beat (8: the beat's middle; 16: the half beat's) later (>)
 * or earlier (<): the first half plays slower and the second faster, or the other way; Humanize: by a random part,
 * the same each time a place of the sample plays */
static PL_COOL uint32_t ts_groove(const voice_t *v, const pl_pad_t *p)
{
    static const int8_t AMT[9] = { 0, -1, -2, 1, 2, -1, -2, 1, 2 };
    uint32_t per, at = (uint32_t)(v->pos - v->a), j, ph;
    int32_t g, h = 0;
    if (v->rev || p->bpm10 < 200) return v->step;
    per = PL_SR * 600u / p->bpm10;        /* the sample's frames a beat */
    if (p->groove >= 5) per >>= 1;
    j = at / per;
    ph = at - j * per;
    g = AMT[p->groove % 9u] * (int32_t)(p->grate ? p->grate : 8) * 27;   /* the off-beat's place / period, Q12: 1/10, 1/5 */
    if (p->hum) {
        j = (j + 1u) * 2654435761u;
        h = ((int32_t)(j >> 20) - 2048) * p->hum / 26;   /* +- 0.02 a step (Low, Mid, High) */
    }
    g += h;
    g = g > 1228 ? 1228 : g < -1228 ? -1228 : g;
    return ph < per / 2u ? cf_umulsh(v->step, (2048u << 12) / (uint32_t)(2048 + g), 12)
                         : cf_umulsh(v->step, (2048u << 12) / (uint32_t)(2048 - g), 12);
}

static PL_HOT1 void ts_run(voice_t *v, int32_t *mix, uint32_t m, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    const pl_pad_t *p = &pads[v->pad];
    uint32_t step = v->step, k, wraps = 0;
    if (!v->tinit) {                      /* (the attack as it is: the first hop is the sample itself) */
        v->tinit = 1;
        v->rp[0] = v->pos;
        v->rf[0] = v->frac;
        v->rrev[0] = v->rev;
        v->tx = 0;
        v->tn = (uint16_t)(1024u + (v->age & 7u) * PL_BLK);   /* (not every voice's splice in one block) */
    }
    if (p->groove || p->hum) v->step = ts_groove(v, p);
    while (m) {
        int end;
        if (!(k = to_edge(v, m))) {
            if (++wraps > 8 || !edge(v)) { voice_off(v); break; }
            continue;                     /* (the readers go round by themselves) */
        }
        end = v->loopm ? 0 : v->rrev[0] ? v->rp[0] < v->a : v->rp[0] >= v->b;
        end = end && (v->rev ? v->pos - v->lo : v->b - v->pos) > 64;
        if (!v->tx && (!v->tn || end)) ts_splice(v, end);
        if (v->tx) {
            int32_t f0, f1;
            if (k > v->tx) k = v->tx;
            f0 = 32768 - ((int32_t)v->tx << (15 - v->xsh));
            f1 = f0 + ((int32_t)k << (15 - v->xsh));
            ts_read(v, 1, mix, k, gl, dgl, gr, dgr, 32768 - f0, 32768 - f1);
            ts_read(v, 0, mix, k, gl, dgl, gr, dgr, f0, f1);
            v->tx = (uint16_t)(v->tx - k);
        } else {
            if (k > v->tn) k = v->tn;
            ts_read(v, 0, mix, k, gl, dgl, gr, dgr, 32768, 32768);
            v->tn = (uint16_t)(v->tn - k);
        }
        advance(v, k);
        gl += dgl * (int32_t)k;
        gr += dgr * (int32_t)k;
        mix += 2 * k;
        m -= k;
    }
    v->step = step;
}

/* a voice's piece of the block: the frames from its delay to n, the envelope as a ramp over them; it stops at the
 * frame its fade or its hold ends.  0: it held still (nothing moved) */
INL int voice_seg(voice_t *v, uint32_t n)
{
    uint32_t o = v->delay, m, k, wraps = 0;
    int first = v->played == 0;
    int32_t e0, e1, g0l, g0r, g1l, g1r, dgl, dgr, gl, gr, *mix;
    const int16_t *src = 0;
    if (paused) return 0;                 /* every voice holds still */
    if (o >= n) { v->delay = (uint16_t)(o - n); return 0; }
    if (v->sm && v->pos < v->b) {         /* streamed: nothing read at pos yet: it holds still this block */
        s_lim(v, (uint32_t)v->pos, &src);
        if (!src) {
            if (v->ss && v->ss->eof) voice_off(v);   /* (a card read failed) */
            else if (v->played) st.ss_under++;
            else st.ss_wait++;
            return 0;
        }
    }
    v->delay = 0;
    m = n - o;
    if (v->end_at - v->played < m) {      /* the hold's end */
        m = v->played < v->end_at ? v->end_at - v->played : 0;
        if (!m) { voice_off(v); return 1; }
    }
    if (v->gofs) {                        /* LEGATO: a block's step of the glide */
        int32_t g = v->gofs, s = v->gstep;
        v->gofs = (int16_t)(g > s ? g - s : g < -s ? g + s : 0);
        v->pgen = (uint16_t)(pad_gen - 1u);
    }
    if (v->pgen != pad_gen || (v->sync && tempo_seen != ctl.bpm10))   /* (rule 14: the pad read here, once) */
        voice_pad(v, &pads[v->pad]);
    /* the envelope at the block's end */
    e0 = v->env;
    if (v->on == VS_PLAY && v->played >= v->rel_at) v->on = VS_REL;
    if (v->on == VS_PLAY) {
        e1 = e0 >= ENV1 || v->att >= (ENV1 - e0) / (int32_t)m ? ENV1 : e0 + v->att * (int32_t)m;
    } else {                              /* (rel x m: up to 2^24 x 128, unsigned) */
        uint32_t d = (uint32_t)v->rel * m;
        if (d >= (uint32_t)e0) {          /* the fade ends in this piece: at its frame, the voice off there */
            uint32_t q = ((uint32_t)e0 + (uint32_t)v->rel - 1u) / (uint32_t)v->rel;
            if (!q) { voice_off(v); return 1; }
            if (q < m) m = q;
            e1 = 0;
        } else e1 = e0 - (int32_t)d;
    }
    v->env = e1;
    v->played += m;
    /* the gains: the pad's (level x velocity x pan) x the envelope, Q15; a ramp only where they move */
    g1l = v->tl * (e1 >> 15) >> 15;
    g1r = v->tr * (e1 >> 15) >> 15;
    if (ctl.pad_mute[v->pad >> 5] >> (v->pad & 31) & 1u) g1l = g1r = 0;   /* Pad MUTE: on, silent (a ramp) */
    g0l = first && e0 == ENV1 ? g1l : v->gl;   /* no attack: the first frame at its level */
    g0r = first && e0 == ENV1 ? g1r : v->gr;
    v->gl = g1l;
    v->gr = g1r;
    dgl = g1l == g0l ? 0 : m == PL_BLK ? ((g1l - g0l) << 16) / (int32_t)PL_BLK : ((g1l - g0l) << 16) / (int32_t)m;
    dgr = g1r == g0r ? 0 : m == PL_BLK ? ((g1r - g0r) << 16) / (int32_t)PL_BLK : ((g1r - g0r) << 16) / (int32_t)m;
    gl = g0l << 16;
    gr = g0r << 16;
    mix = busp[v->bus] + 2 * o;
    if (v->ts) {
        ts_run(v, mix, m, gl, dgl, gr, dgr);
        m = 0;
    }
    while (m) {
        uint32_t ke = to_edge(v, m);
        k = ke;
        if (k > v->kmax) k = v->kmax;     /* (a step over 4 in a block of 128: by the stage's window) */
        if (k && v->sm) {                 /* streamed: as far as the head / the ring holds */
            k = to_lim(v, s_lim(v, (uint32_t)v->pos, &src), k);
            if (!k) { st.ss_under++; break; }   /* (the rest of the block silent) */
        }
        if (k) {
            span(v, v->sm ? src : 0, mix, k, gl, dgl, gr, dgr);
            advance(v, k);
            if (v->sm) {
                uint32_t ip = (uint32_t)v->pos;
                if (ip >= v->hlen || (v->ss && ip + 1u >= v->hlen)) v->head = 0;   /* past it: the UI may free it */
                if (v->ss && ip >= v->r0) v->ss->rd = ip - v->r0;
            }
            gl += dgl * (int32_t)k;
            gr += dgr * (int32_t)k;
            mix += 2 * k;
            m -= k;
        }
        if (k < ke) continue;             /* (streamed: the head's end or the ring's piece, not an edge: on from there) */
        if (m && (++wraps > 8 || !edge(v))) { voice_off(v); break; }   /* (a region shorter than a step) */
    }
    if ((v->on != VS_PLAY && e1 == 0) || v->played >= v->end_at) voice_off(v);
    st.voice_blocks++;
    return 1;
}

/* A voice's block.  (k2.2) Its envelope turns at the frame it does, whatever the block's size (128 frames: it was
 * the block's first frame, a fade shorter than the block stretched over it): the block in pieces at a cut's or a
 * release's frame (kat: the tick's that asked), the attack's end and the release's start before the hold's end
 * (rel_at).  A voice that plays on has one piece: three tests more than voice_seg. */
static PL_HOT void voice_block(voice_t *v, uint32_t n)
{
    uint32_t kf = n;
    uint8_t on = 0, pieces = 0;
    int32_t rel = 0;
    if (v->kat) {
        kf = v->kat - 1u;
        v->kat = 0;
        if (kf > v->delay && kf < n && !paused) {   /* as it was up to there */
            on = v->on;
            rel = v->rel;
            v->on = v->kon;
            v->rel = v->krel;
        } else kf = n;
    }
    for (;;) {
        uint32_t o = v->delay, e = kf;
        if (v->on == VS_PLAY && o < e) {
            if (v->env < ENV1 && v->att < ENV1) {    /* the attack's end */
                uint32_t q = ((uint32_t)(ENV1 - v->env) + (uint32_t)v->att - 1u) / (uint32_t)v->att;
                if (q && q < e - o) e = o + q;
            }
            if (v->played < v->rel_at && v->rel_at - v->played < e - o) e = o + (v->rel_at - v->played);
        }
        if (!voice_seg(v, e)) {           /* it holds still (a stream's frames not read): no gap left behind */
            if (pieces) v->delay = 0;
            break;
        }
        if (v->on == VS_OFF || e == n) return;
        v->delay = (uint16_t)e;
        pieces = 1;
        if (e == kf) break;
    }
    if (kf == n || v->on == VS_OFF) return;
    if (on == VS_KILL || v->on == VS_PLAY || rel > v->rel) {   /* the cut / the release from kf on */
        v->on = on;
        v->rel = rel;
    }
    if (v->delay == kf && !voice_seg(v, n)) v->delay = 0;   /* (the rest: a fade's piece) */
}

/* ------------------------------------------------------------------ commands */
static void cmd_put(int c, int a, int b, int vv)
{
    uint32_t w = cq_w;
    if (w - cq_r >= NCMD) return;
    cq[w % NCMD].c = (uint8_t)c;
    cq[w % NCMD].a = (uint8_t)a;
    cq[w % NCMD].b = (int8_t)b;
    cq[w % NCMD].v = (uint8_t)vv;
    __asm volatile("" ::: "memory");      /* the command before the count */
    cq_w = w + 1;
}
void pl_pad_on(int pad, int vel, int note) { cmd_put(C_ON, pad, note, vel); }
void pl_pad_off(int pad) { cmd_put(C_OFF, pad, 0, 0); }
void pl_pad_hold(int pad) { cmd_put(C_HOLD, pad, 0, 0); }
void pl_pad_retrig(int pad, int vel) { cmd_put(C_RETRIG, pad, 0, vel); }
void pl_pad_reverse(int pad) { cmd_put(C_REV, pad, 0, 0); }
void pl_note_on(int pad, int vel, int note, int mode)
{
    cmd_put(mode == PL_CH_LEGATO ? C_NOTE_LEG : mode == PL_CH_POLY ? C_NOTE_POLY : C_NOTE_MONO, pad, note, vel);
}
void pl_note_off(int pad, int note) { cmd_put(C_NOTE_OFF, pad, note, 0); }
void pl_stop_all(void) { cmd_put(C_STOPALL, 0, 0, 0); }
void pl_pad_stop(int pad) { cmd_put(C_PADSTOP, pad, 0, 0); }
void pl_roll(int pad, int on) { cmd_put(C_ROLL, pad, on, 0); }
void pl_roll_none(void) { cmd_put(C_ROLL, 0xff, 0, 0); }

/* REMAIN: read while the render runs (a glance: a voice may move or end meanwhile, the screen's next look sees it) */
int32_t pl_pad_pos(int pad)
{
    const voice_t *o = 0;
    uint32_t i;
    for (i = 0; i < PL_VOICES; i++)
        if (V[i].on == VS_PLAY && V[i].pad == pad && (!o || V[i].age > o->age)) o = &V[i];
    if (!o || (o->sm && o->loopm)) return -1;
    if (!o->sm) return o->pos;
    return o->rev ? (int32_t)pads[pad].end - 1 - o->pos : (int32_t)pads[pad].start + o->pos;
}

uint32_t pl_pad_left(int pad, int *loop)
{
    const voice_t *o = 0;
    uint32_t i, st;
    int32_t d;
    *loop = 0;
    for (i = 0; i < PL_VOICES; i++)
        if (V[i].on == VS_PLAY && V[i].pad == pad && (!o || V[i].age > o->age)) o = &V[i];
    if (!o) return 0;
    if (o->loopm) { *loop = 1; return 0; }
    d = o->rev ? o->pos - o->lo : o->b - o->pos;
    st = o->step ? o->step : 0x10000u;
    return d <= 0 ? 0 : cf_udiv64((uint32_t)d >> 16, (uint32_t)d << 16, st, 0);   /* (d < 2^28, st >= 1/16) */
}
void pl_pause(int on) { paused = (uint8_t)(on != 0); }
void pl_seq_play(int pat) { cmd_put(C_SEQ_PLAY, pat, 0, 0); }
void pl_seq_play_now(int pat) { cmd_put(C_SEQ_NOW, pat, 0, 0); }
void pl_seq_stop(void) { cmd_put(C_SEQ_STOP, 0, 0, 0); }
void pl_seq_play_from(int pat, int bar) { cmd_put(C_SEQ_NOW, pat, bar < 0 ? 0 : bar > 127 ? 127 : bar, 0); }
void pl_seq_seek(int bars) { cmd_put(C_SEQ_SEEK, 0, bars < -64 ? -64 : bars > 64 ? 64 : bars, 0); }
void pl_seq_rec(int on, int count_in) { cmd_put(C_SEQ_REC, on, count_in, 0); }

/* waits for the render to run two blocks (it took the commands); 0 if the audio does not run */
static int pl_sync(void)
{
    uint32_t b = blk_n, k;
    for (k = 0; k < 50; k++) {
        if (blk_n - b >= 2) return 1;
        pl_wait_block();
    }
    return 0;
}

void pl_kill(int pad)
{
    uint32_t i;
    cmd_put(C_KILL, pad, 0, 0);
    if (!pl_sync())                       /* no audio: nobody reads them */
        for (i = 0; i < PL_VOICES; i++)
            if (V[i].pad == pad) voice_off(&V[i]);
}

/* ------------------------------------------------------------------ the sequencer */
static PL_HOT void rq_put(uint32_t tick, int pad, int vel, int note, int off)
{
    uint32_t w = rq_w;
    pl_rec_ev_t *e;
    if (w - rq_r >= NRQ) return;
    e = &rq[w % NRQ];
    e->tick = tick;
    e->pat = (uint8_t)sq.pat;
    e->pad = (uint8_t)pad;
    e->vel = (uint8_t)vel;
    e->note = (int8_t)note;
    e->pass = sq.pass;
    e->off = (uint8_t)off;
    __asm volatile("" ::: "memory");
    rq_w = w + 1;
}
int pl_rec_get(pl_rec_ev_t *e)
{
    if (rq_r == rq_w) return 0;
    *e = rq[rq_r % NRQ];
    rq_r++;
    return 1;
}

/* the pattern tick now (block start), for a live hit */
static PL_COOL uint32_t seq_now(void)
{
    uint32_t t = clk.tick + (clk.rem * 2u >= CLK_DEN ? 1u : 0u);   /* rounded */
    if ((int32_t)(t - sq.start) < 0) return 0;   /* (started at the tick about to come) */
    return sq.base + (sq.len ? (t - sq.start) % sq.len : 0);
}

static PL_COOL uint32_t seek(const pl_pat_t *p, uint32_t tick)
{
    uint32_t lo = 0, hi = p->ev ? p->n : 0;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (p->ev[mid].tick < tick) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* the part of the pattern that plays, from its first event (seq_tick looks for it: not while the UI edits) */
static PL_COOL void seq_top(const pl_pat_t *p)
{
    uint32_t bar = (uint32_t)(p->beats ? p->beats : 4) * PL_PPQN, n = p->bars ? p->bars : 1;
    uint32_t a = p->ls < n ? p->ls : 0, l = p->ll && p->ll < n - a ? p->ll : n - a;
    sq.base = a * bar;
    sq.len = l * bar;
    sq.idx = 0;
    sq.done = sq.base;
    sq.reseek = 1;
}

static PL_COOL void seq_start(int pat, uint32_t at_tick)
{
    pl_pat_t *p = &pats[pat];
    sq.pat = (int8_t)pat;
    sq.start = at_tick;
    seq_top(p);                           /* (the tempo: the UI's, the project's or the bank's, TEMPO SEL) */
    sq.pos = 0xffffffffu;
    sq.pass = (uint8_t)((sq.pass + 1u) % 250u);
}

static PL_COOL void seq_offs_all(void)
{
    int i;
    for (i = 0; i < NOFF; i++)
        if (sq.off[i].left) { pad_off(sq.off[i].pad); sq.off[i].left = 0; }
}

static PL_COOL void seq_stop(void)
{
    seq_offs_all();
    sq.pat = sq.next = -1;
    sq.rec = 0;
}

/* a motion event: an effect's switch or knob, a pad's mute (single words: the UI's writers mask interrupts, as
 * mute_set: a read, a change and a write of the same word) */
static PL_COOL void seq_motion(pl_ev_t *e)
{
    uint32_t n = (uint8_t)e->note, b = n >> 4, k = n & 15u;
    if (e->pad == PL_EV_FX) {
        if (ctl.motion & PL_MOT_FXERASE) { e->pass = PL_PASS_GONE; return; }
        if (!(ctl.motion & PL_MOT_FX) || b >= 2u) return;
        b += MFX_B1;
        if (!k) {
            int16_t v[MFX_NPAR];
            uint32_t t = e->rsv < MFX_N ? e->rsv : 0;
            if (t != ctl.fx_type[b]) {    /* (its values as the UI keeps them; the CTRLs' own events follow) */
                if (ctl.fx_get) ctl.fx_get((int)b, (int)t, v);
                else for (k = 0; k < MFX_NPAR; k++) v[k] = (int16_t)mfx_def((int)t, (int)k);
                for (k = 0; k < MFX_NPAR; k++) ctl.fx_v[b][k] = v[k];
                ctl.fx_type[b] = (uint8_t)t;
            }
            ctl.fx_on[b] = e->vel != 0;
        } else if (k <= 3u) {
            int min, max, x = (int)((uint32_t)e->rsv << 7 | (e->vel & 127u)) - 32768;
            int16_t v[MFX_NPAR];
            uint32_t q;
            for (q = 0; q < MFX_NPAR; q++) v[q] = ctl.fx_v[b][q];
            mfx_range(ctl.fx_type[b], (int)k - 1, v, &min, &max);
            ctl.fx_v[b][k - 1u] = (int16_t)(x < min ? min : x > max ? max : x);
        }
        ctl.fx_dirty[b] = 1;
    } else if (e->pad == PL_EV_MUTE && n < PL_NPAD) {
        uint32_t m = 1u << (n & 31u);
        if (ctl.mute_erase[n >> 5] & m) { e->pass = PL_PASS_GONE; return; }
        if (!(ctl.motion & PL_MOT_MUTE)) return;
        if (e->vel) ctl.pad_mute[n >> 5] |= m;
        else ctl.pad_mute[n >> 5] &= ~m;
    }
}

/* tick T (clock) at frame f: the pattern's events, its gate offs */
static PL_HOT void seq_tick(uint32_t T, uint32_t f)
{
    pl_pat_t *p;
    uint32_t P;
    int i;
    if (sq.pat < 0) return;
    if ((int32_t)(T - sq.start) < 0) return;          /* counting in */
    if (sq.rec == 2 && T == sq.start) sq.rec = 1;
    P = T - sq.start;
    if (P >= sq.len) {                    /* the end: again, or the next one */
        if (sq.next >= 0) {
            int nx = sq.next;
            sq.next = -1;
            seq_offs_all();
            if (nx == PL_SEQ_END) { seq_stop(); return; }
            if (nx != sq.pat && !ctl.ptn_sx)   /* PTN Change Mode MKII: the samples end with the pattern */
                for (i = 0; i < PL_VOICES; i++) if (V[i].on == VS_PLAY) voice_kill(&V[i]);
            if (sq.rec == 4 || sq.rec == 5) sq.rec = 0;
            seq_start(nx, T);
        } else {                          /* (its length now: the UI may have changed it) */
            sq.start = T;
            seq_top(&pats[(int)sq.pat]);
            sq.pass = (uint8_t)((sq.pass + 1u) % 250u);
            if (sq.rec == 4) sq.rec = 1;  /* "Wait for REC": from the top */
        }
        P = T - sq.start;
    }
    P += sq.base;
    sq.pos = P;
    for (i = 0; i < NOFF; i++)
        if (sq.off[i].left && !--sq.off[i].left) pad_off(sq.off[i].pad);
    if (sq.lock) return;                  /* the UI edits it: its events wait (they come late, not lost) */
    p = &pats[(int)sq.pat];
    if (sq.reseek) {
        sq.reseek = 0;
        sq.idx = seek(p, sq.done);
    }
    sq.done = P + 1;
    while (p->ev && sq.idx < p->n && p->ev[sq.idx].tick <= P) {
        pl_ev_t *e = &p->ev[sq.idx++];
        if (e->pass == sq.pass) { e->pass = 0xff; continue; }   /* recorded this pass: heard already */
        if (e->pad >= PL_NPAD) { seq_motion(e); continue; }
        if (ctl.erase[e->pad >> 5] >> (e->pad & 31) & 1u) { e->pass = PL_PASS_GONE; continue; }
        if (e->pass == PL_PASS_GONE || (ctl.solo && ctl.solo != e->pad + 1)) continue;
        trigger(e->pad, e->vel, e->note, f, 0);
        if (e->len && e->pad < PL_NPAD && pads[e->pad].gate)
            for (i = 0; i < NOFF; i++)
                if (!sq.off[i].left) { sq.off[i].pad = e->pad; sq.off[i].left = e->len; break; }
    }
}

void pl_seq_lock(void) { sq.lock = 1; }
void pl_seq_unlock(void) { sq.reseek = 1; __asm volatile("" ::: "memory"); sq.lock = 0; }
int pl_seq_playing(void) { return sq.pat; }
int pl_seq_queued(void) { return sq.next; }
int pl_seq_recording(void) { return sq.pat >= 0 ? sq.rec : 0; }
uint32_t pl_seq_tick(void) { return sq.pos == 0xffffffffu ? 0 : sq.pos; }
int pl_cmds(void) { return cq_r != cq_w; }
uint32_t pl_clock_tick(void) { return clk.tick; }

/* ------------------------------------------------------------------ commands, at the block's start */
/* the clock at a beat now: the next tick a multiple of PL_PPQN, at the block's first frames (the rolls keep their
 * place) */
static PL_COOL void clk_beat(void)
{
    uint32_t d = (PL_PPQN - clk.next % PL_PPQN) % PL_PPQN, i;
    clk.next += d;
    clk.tick = clk.next - 1u;
    clk.rem = CLK_DEN - 1u;
    for (i = 0; i < PL_ROLLS; i++) roll[i].t0 += d;
}

/* a waiting take starts at this block; with no pattern playing the beat (its bar 1) starts with it */
static PL_COOL void take_go(void)
{
    if (sq.pat < 0) clk_beat();
    rc.at = clk.next;
    rc.st = 2;
}

/* a pattern's WAIT is over: from its top now */
static PL_COOL void seq_wait_go(void)
{
    clk_beat();
    sq.start = clk.next;
    seq_top(&pats[(int)sq.pat]);
    sq.pos = 0xffffffffu;
    sq.rec = 1;
}

/* a live hit (a pad, a note): what waits for one starts (COUNT-IN WAIT: a take's, a pattern recording's) */
static PL_COOL void live_hit(void)
{
    if (rc.st == 1 && (rc.wait_pad == 1 || rc.wait_pad == 2)) take_go();
    if (sq.rec == 3 && sq.pat >= 0) seq_wait_go();
}

static PL_COOL void commands(void)
{
    if (sq_snd) {                         /* a pattern's WAIT: a sound came in */
        sq_snd = 0;
        if (sq.rec == 3 && sq.pat >= 0) seq_wait_go();
    }
    if (clk0) {
        clk0 = 0;
        if (sq.pat < 0) clk_beat();
        if (rc.st == 2) rc.at = clk.next;
    }
    while (cq_r != cq_w) {
        cmd_t c = cq[cq_r % NCMD];
        uint32_t i;
        cq_r++;
        switch (c.c) {
        case C_ON:
            live_hit();
            trigger(c.a, c.v, c.b, 0, 1);
            if (sq.rec == 1 && sq.pat >= 0) rq_put(seq_now(), c.a, c.v, c.b, 0);
            break;
        case C_OFF:
            pad_off(c.a);
            if (sq.rec == 1 && sq.pat >= 0 && c.a < PL_NPAD && pads[c.a].gate) rq_put(seq_now(), c.a, 0, 0, 1);
            break;
        case C_HOLD:
            for (i = 0; i < PL_VOICES; i++)
                if (V[i].on == VS_PLAY && V[i].pad == c.a) V[i].held = 0;
            break;
        case C_RETRIG:
            live_hit();
            trigger(c.a, c.v, 0, 0, 0);
            if (sq.rec == 1 && sq.pat >= 0) rq_put(seq_now(), c.a, c.v, 0, 0);
            break;
        case C_REV:
            if (c.a < PL_NPAD) pad_reverse(c.a);
            break;
        case C_NOTE_LEG: case C_NOTE_MONO: case C_NOTE_POLY:
            live_hit();
            if (c.c == C_NOTE_LEG) pad_legato(c.a, c.v, c.b);
            else trigger_x(c.a, c.v, c.b, 0, 1, c.c == C_NOTE_POLY);
            if (sq.rec == 1 && sq.pat >= 0) rq_put(seq_now(), c.a, c.v, c.b, 0);
            break;
        case C_NOTE_OFF:                  /* (that note's gate voices; a legato voice that glided: its note now) */
            for (i = 0; i < PL_VOICES; i++) {
                voice_t *v = &V[i];
                if (v->on == VS_PLAY && v->pad == c.a && v->note == c.b && v->gate && v->held)
                    voice_release(v, env_frames(pads[c.a].rel));
            }
            if (sq.rec == 1 && sq.pat >= 0 && c.a < PL_NPAD && pads[c.a].gate) rq_put(seq_now(), c.a, 0, 0, 1);
            break;
        case C_STOPALL:
            for (i = 0; i < PL_VOICES; i++) voice_kill(&V[i]);
            for (i = 0; i < PL_ROLLS; i++) roll[i].on = 0;
            seq_stop();
            break;
        case C_PADSTOP:
            for (i = 0; i < PL_VOICES; i++)
                if (V[i].pad == c.a) voice_kill(&V[i]);
            break;
        case C_KILL:
            for (i = 0; i < PL_VOICES; i++)
                if (V[i].pad == c.a && V[i].on != VS_OFF) voice_off(&V[i]);
            break;
        case C_ROLL:
            for (i = 0; i < PL_ROLLS; i++)   /* (0xff: every roll) */
                if (roll[i].on && (roll[i].pad == c.a || c.a == 0xff)) roll[i].on = 0;
            if (c.b)                      /* the first hit now, then on the grid */
                for (i = 0; i < PL_ROLLS; i++)
                    if (!roll[i].on) {
                        roll[i].on = 1;
                        roll[i].pad = c.a;
                        roll[i].t0 = clk.tick;
                        trigger(c.a, 127, 0, 0, 0);
                        if (sq.rec == 1 && sq.pat >= 0) rq_put(seq_now(), c.a, 127, 0, 0);
                        break;
                    }
            break;
        case C_SEQ_PLAY:
            if (c.a == PL_SEQ_END) { if (sq.pat >= 0) sq.next = PL_SEQ_END; break; }
            if (c.a >= PL_NPAT) break;
            if (sq.pat >= 0) sq.next = (int8_t)c.a;
            else { live_hit(); seq_start(c.a, clk.next); }
            break;
        case C_TAKE:                      /* a take from the UI: now, or after c.b bars of count-in */
            if (rc.st != 1 || rc.wait_pad != 3) break;
            if (!c.b) { take_go(); break; }
            if (sq.pat < 0) clk_beat();
            rc.at = clk.next + PL_PPQN - 1u;
            rc.at -= rc.at % PL_PPQN;
            rc.at += (uint32_t)c.b * rc.beats * PL_PPQN;
            rc.st = 3;
            break;
        case C_SEQ_NOW:
            if (c.a >= PL_NPAT) break;
            live_hit();                   /* (RESAMPLE of a pattern: the take starts with it) */
            seq_offs_all();
            seq_start(c.a, clk.next);
            if (c.b > 0) {                /* from bar b (inside the pattern): its events before it not played */
                uint32_t bar = (uint32_t)(pats[c.a].beats ? pats[c.a].beats : 4) * PL_PPQN, at = (uint32_t)c.b * bar;
                if (at >= sq.base && at - sq.base < sq.len) {
                    sq.start = clk.next - (at - sq.base);
                    sq.done = at;
                    sq.reseek = 1;
                }
            }
            break;
        case C_SEQ_SEEK:                  /* (not while recording or counting in) */
            if (sq.pat >= 0 && !sq.rec && (int32_t)(clk.next - sq.start) >= 0) {
                const pl_pat_t *p = &pats[(int)sq.pat];
                uint32_t bar = (uint32_t)(p->beats ? p->beats : 4) * PL_PPQN, nb = sq.len / bar, at;
                int32_t b;
                at = (clk.next - sq.start) % sq.len;
                b = (int32_t)(at / bar) + c.b;
                if (b < 0) b = 0;
                if (nb && b > (int32_t)nb - 1) b = (int32_t)nb - 1;
                at = (uint32_t)b * bar + at % bar;
                seq_offs_all();
                sq.start = clk.next - at;
                sq.done = at + sq.base;
                sq.reseek = 1;            /* (seq_tick finds the event: not while the UI holds the lock) */
            }
            break;
        case C_SEQ_STOP:
            seq_stop();
            break;
        case C_SEQ_REC:
            if (!c.a) { sq.rec = 0; break; }
            if (sq.pat < 0) break;
            if (c.a != PL_REC_ON) { sq.rec = c.a == PL_REC_REHEARSE ? 5 : 1; break; }
            if (c.b < 0) {                /* WAIT: held before its start until a live hit or a sound */
                seq_offs_all();
                sq.start = clk.next + 0x40000000u;
                seq_top(&pats[(int)sq.pat]);
                sq_snd = 0;
                sq.rec = 3;
            } else if (c.b > 0) {                /* count in: b bars (COUNT-IN 1MEAS / 2MEAS), then from the pattern's start */
                const pl_pat_t *p = &pats[(int)sq.pat];
                seq_offs_all();
                sq.start = clk.next + (uint32_t)c.b * (uint32_t)(p->beats ? p->beats : 4) * PL_PPQN;
                seq_top(p);
                sq.rec = 2;
            } else                        /* (one under way: at its top) */
                sq.rec = (int32_t)(clk.next - sq.start) < (int32_t)(PL_PPQN / 8) ? 1 : 4;
            break;
        }
    }
}

/* ------------------------------------------------------------------ the clock's ticks in this block */
static PL_HOT void metro_click(uint32_t f, int acc)
{
    clk_snd.at = (int32_t)f;
    clk_snd.acc = (uint8_t)acc;
}

static PL_HOT int metro_wanted(void)
{
    if (rc.st == 3 || sq.rec == 2) return 1;   /* a count-in: always heard */
    if ((ctl.metro & PL_METRO_REC) &&
        (rc.st == 2 || lp.st == LP_REC || lp.st == LP_DUB))
        return 1;                         /* (waiting for a hit or a sound: silent, the beat starts there) */
    return (ctl.metro & PL_METRO_PTN) && (sq.rec == 1 || sq.rec >= 4);
}

static PL_HOT void ticks(uint32_t n)
{
    uint32_t r0 = clk.rem, t0 = clk.tick, num = clk.num, T, i;
    uint32_t r = r0 + n * num;
    while (r >= CLK_DEN) {                /* (a block's n num is under CLK_DEN: no division) */
        r -= CLK_DEN;
        clk.tick++;
    }
    clk.rem = r;
    for (T = clk.next; (int32_t)(T - clk.tick) <= 0; T++) {
        uint32_t f = (int32_t)(T - t0) <= 0 ? 0u : ((T - t0) * CLK_DEN - r0 + num - 1u) / num;
        int tk = rc.st && sq.pat < 0, beats = sq.pat >= 0 ? pats[(int)sq.pat].beats : tk ? rc.beats : 4;
        if (f >= n) break;                /* reached with the block's last frame: the next block's first (the same
                                           * frame at every block size) */
        ev_at = (uint16_t)f;
        if (rc.st == 3 && T == rc.at) {   /* the take's count-in is over: from this frame */
            rc.skip = (uint16_t)f;
            rc.st = 2;
        }
        if (T % PL_PPQN == 0 && metro_wanted()) {
            uint32_t bar = (uint32_t)(beats ? beats : 4) * PL_PPQN;
            int32_t d = sq.pat >= 0 ? (int32_t)(T - sq.start) : tk ? (int32_t)(T - rc.at) : (int32_t)(T % bar);
            metro_click(f, (d < 0 ? (uint32_t)-d : (uint32_t)d) % bar == 0);   /* (d < 0: the count-in) */
        }
        for (i = 0; i < PL_ROLLS; i++)    /* (not a grid line within half a step of the first hit) */
            if (roll[i].on && T % PL_ROLL_DIV[ctl.roll_div < PL_NROLL ? ctl.roll_div : 2] == 0 &&
                T - roll[i].t0 >= PL_ROLL_DIV[ctl.roll_div < PL_NROLL ? ctl.roll_div : 2] / 2u) {
                trigger(roll[i].pad, 127, 0, f, 0);
                if (sq.rec == 1 && sq.pat >= 0) rq_put((T - sq.start) % sq.len, roll[i].pad, 127, 0, 0);
            }
        seq_tick(T, f);
    }
    ev_at = 0;
    clk.next = T;
}

/* ------------------------------------------------------------------ the input monitor (render) */
static void in_restart(void)
{
    in.r = in_w - IN_LAG0;
    in.g = 0;
    in.jump = 0;
    in.worst = 0x7fffffff;
    in.t = 0;
    in.st = IN_MEASURE;
}

/* the input's gains, Q15: LEVEL (ext_gain) x PAN (in_pan: the other side down, as a balance) */
static PL_HOT1 void in_gains(int32_t *gl, int32_t *gr)
{
    int32_t p = ctl.in_pan, eg = ctl.ext_gain;
    if (p < -50) p = -50;
    if (p > 50) p = 50;
    *gl = p > 0 ? eg * (50 - p) / 50 : eg;
    *gr = p < 0 ? eg * (50 + p) / 50 : eg;
}

/* the input's n frames into inblk (24-bit scale, the channels as ext_ch, x LEVEL and PAN); 0 = none this block */
static PL_HOT1 int in_read(uint32_t n)
{
    uint32_t r, i, w = in_w, chm = ctl.ext_ch;
    int32_t avail, slack, g, tg, xl, xr, egl, egr;
    if (!in_feed) {
        in.st = IN_OFF;
        return 0;
    }
    if (in.st == IN_OFF) in_restart();
    if (!in.g && in.jump) {
        in.r += (uint32_t)in.jump;
        in.jump = 0;
        in.worst = 0x7fffffff;
        in.t = 0;
    }
    r = in.r;
    avail = (int32_t)(w - r);
    slack = avail - (int32_t)n;
    st.in_lag = avail;
    if (slack < 0 || avail > (int32_t)IN_RING) {
        st.in_cuts++;
        in_restart();
        return 0;
    }
    if (slack < in.worst) in.worst = slack;
    in.t += n;
    if (in.t >= (in.st == IN_MEASURE ? IN_MEAS : IN_WIN)) {
        if (in.st == IN_MEASURE || in.worst > IN_MARGIN + 64 || in.worst < IN_MARGIN / 2) {
            if (in.st == IN_RUN) st.in_moves++;
            in.jump = in.worst - IN_MARGIN;
            in.st = IN_RUN;
        }
        st.in_worst = in.worst;
        in.worst = 0x7fffffff;
        in.t = 0;
    }
    g = in.g;
    tg = in.st == IN_RUN && !in.jump ? 32768 : 0;
    in_gains(&egl, &egr);
    xl = cf_q15(egl << 1, g >> 1);        /* Q15 x Q15 -> Q15: floor(eg (g >> 1) / 2^14), again only while g moves */
    xr = cf_q15(egr << 1, g >> 1);
    for (i = 0; i < n; i++) {
        uint32_t wd = in_ring[(r + i) & (IN_RING - 1u)];
        int32_t l = (int16_t)(wd >> 16), rr = (int16_t)wd;
        if (g != tg) {
            g = g < tg ? (g + IN_FADE > tg ? tg : g + IN_FADE) : (g - IN_FADE < tg ? tg : g - IN_FADE);
            xl = cf_q15(egl << 1, g >> 1);
            xr = cf_q15(egr << 1, g >> 1);
        }
        if (chm == PL_IN_A) rr = l;
        else if (chm == PL_IN_B) l = rr;
        else if (chm == PL_IN_AB) l = rr = (l + rr) >> 1;
        cf_q31p(l << 8, xl << 16, rr << 8, xr << 16, &inblk[2 * i], &inblk[2 * i + 1]);   /* 16-bit x Q15 >> 7 */
    }
    in.g = g;
    in.r = r + n;
    return g || tg;
}

/* ------------------------------------------------------------------ render */
/* where voice v reads in this block, at most: one window for the DMA (its first span's; a wrap or a turn goes on
 * by lines); 0 = none */
static PL_HOT int pf_plan(voice_t *v, uint32_t n, pfwin_t *w, int16_t *buf)
{
    uint32_t ch = v->st ? 2u : 1u, m, cnt, lim;
    const int16_t *src;
    if (paused || v->delay >= n || v->pgen != pad_gen || v->ts) return 0;   /* (a step about to change, two readers: by
                                                                             * lines) */
    m = n - v->delay;
    if (m > v->kmax) m = v->kmax;         /* (its first span's: voice_block) */
    cnt = ((v->frac + (m - 1u) * v->step) >> 16) + 2u;   /* frames from pos (forward) */
    if (v->sm) {
        if (v->pos >= v->b) return 0;
        lim = s_lim(v, (uint32_t)v->pos, &src);
        if (!src) return 0;
        if (cnt > lim - (uint32_t)v->pos + 1u) cnt = lim - (uint32_t)v->pos + 1u;
    } else if (!v->rev) {
        if (v->pos < v->a || v->pos >= v->b) return 0;
        if (cnt > (uint32_t)(v->b - v->pos) + 1u) cnt = (uint32_t)(v->b - v->pos) + 1u;
        src = v->pcm + (uint32_t)v->pos * ch;
    } else {
        uint32_t back = ((m - 1u) * v->step + 0xffffu - v->frac) >> 16;
        int32_t lo = v->pos - (int32_t)back;
        if (v->pos < v->lo || v->pos >= v->b) return 0;
        if (lo < v->lo) lo = v->lo;
        cnt = (uint32_t)(v->pos - lo) + 2u;
        src = v->pcm + (uint32_t)lo * ch;
    }
    if (cnt * ch * 2u > pf.cap) cnt = pf.cap / (ch * 2u);
    w->src = (uintptr_t)src;
    w->bytes = cnt * ch * 2u;
    w->view = (const int16_t *)pf.start(buf, src, w->bytes);
    st.pf_plans++;
    return 1;
}

static PL_HOT void voices(uint32_t n)
{
    uint32_t i, lim = ctl.max_voices > ctl.shed ? ctl.max_voices - ctl.shed : 1, cnt = 0;
    uint8_t mask[PL_BANKS];
    ts_left = TS_SEARCH;
    for (i = 0; i < PL_BANKS; i++) mask[i] = 0;
    for (i = 0; i < PL_VOICES; i++)       /* the guard took voices away: the oldest go */
        if (V[i].on == VS_PLAY) cnt++;
    while (cnt > lim) {
        voice_t *o = 0;
        for (i = 0; i < PL_VOICES; i++)
            if (V[i].on == VS_PLAY && (!o || V[i].age < o->age)) o = &V[i];
        if (!o) break;
        voice_kill(o);
        st.kills++;
        cnt--;
    }
    cnt = 0;                              /* (now: the voices mixed) */
    if (!pf.start) {
        for (i = 0; i < PL_VOICES; i++) {
            voice_t *v = &V[i];
            if (v->on == VS_OFF) continue;
            cnt++;
            voice_block(v, n);
            if (v->on != VS_OFF) mask[v->pad / PL_PADS] |= (uint8_t)(1u << (v->pad % PL_PADS));
        }
    } else {                              /* each voice's window copied (DMA) while the one before is mixed */
        pfwin_t w[2];
        voice_t *list[PL_VOICES];
        uint32_t nl = 0, cur = 0;
        int ok[2] = { 0, 0 };
        for (i = 0; i < PL_VOICES; i++)
            if (V[i].on != VS_OFF) list[nl++] = &V[i];
        if (nl) ok[0] = pf_plan(list[0], n, &w[0], pf.buf[0]);
        for (i = 0; i < nl; i++) {
            voice_t *v = list[i];
            if (ok[cur]) pf.wait();
            ok[cur ^ 1u] = i + 1u < nl ? pf_plan(list[i + 1u], n, &w[cur ^ 1u], pf.buf[cur ^ 1u]) : 0;
            pf.cw = ok[cur] ? &w[cur] : 0;
            voice_block(v, n);
            pf.cw = 0;
            if (v->on != VS_OFF) mask[v->pad / PL_PADS] |= (uint8_t)(1u << (v->pad % PL_PADS));
            cur ^= 1u;
        }
        if (ok[cur]) pf.wait();           /* (never a copy left running) */
        cnt = nl;
    }
    for (i = 0; i < PL_BANKS; i++) play_mask[i] = mask[i];
    v_live = cnt != 0;                    /* (a voice mixed: one block more after the last one ends, no scan) */
    tempo_seen = ctl.bpm10;
}

/* the effects' clock: the beat at the block's first frame (2^32 = 48 quarter notes), the frames a tick (Q16) ((k2.1)
 * tick, rem taken before ticks() moves them; computed only for an effect that runs) */
#define BEAT_TICKS (48u * PL_PPQN)
static uint32_t fpt_bpm PL_FAST;          /* MFX_W_FPT is that tempo's */
static PL_HOT1 void beat_words(uint32_t tick, uint32_t rem)
{
    uint32_t q = tick % BEAT_TICKS;
    if (fpt_bpm != ctl.bpm10) {           /* SR 600 / (bpm10 PPQN) x 2^16 */
        uint32_t a = PL_SR_HZ * 25u, d = (fpt_bpm = ctl.bpm10) * 4u;
        mfxr_w[MFX_W_FPT] = d ? (a / d << 16) + (a % d << 16) / d : 1u << 24;
    }
    mfxr_w[MFX_W_BEAT] = q * (0xffffffffu / BEAT_TICKS) + (q * 36408u >> 16) + rem * CLK_K / BEAT_TICKS;
}
_Static_assert(PL_PPQN == 96, "beat_words: 2^32 / 4608 = 932067 + 36408 / 65536; mfx_wire.h's ticks");

/* the words of the effects that changed (mfx.c: the SP's parameters -> an algorithm and its arguments) */
static PL_COOL void fx_words(void)
{
    uint32_t k, off = ctl.fx_bypass;
    for (k = 0; k < MFX_NI; k++) {
        int16_t v[MFX_NPAR];
        uint32_t i;
        if (!ctl.fx_dirty[k]) continue;
        ctl.fx_dirty[k] = 0;              /* (first: a change while it is read here comes again) */
        __asm volatile("" ::: "memory");
        for (i = 0; i < MFX_NPAR; i++) v[i] = ctl.fx_v[k][i];
        mfx_wire(off ? MFX_BYPASS : ctl.fx_type[k], !off && ctl.fx_on[k], v, mfxr_w + k * MFX_NW);
        mfxr_new((int)k);
    }
}
INL int fx_dirty(void)
{
    return ctl.fx_dirty[0] | ctl.fx_dirty[1] | ctl.fx_dirty[2] | ctl.fx_dirty[3] | ctl.fx_dirty[4];
}
_Static_assert(MFX_NI == 5, "fx_dirty");

#ifdef DM_RTSTATS
static void pk_blk(int32_t *d, const int32_t *x, uint32_t n)
{
    int32_t p = 0;
    for (n *= 2; n; n--, x++) PK(p, *x);
    PK_TO(*d, p);
}
#else
#define pk_blk(d, x, n) ((void)0)
#endif
INL void add32(int32_t *d, const int32_t *s, uint32_t n) { while (n--) *d++ += *s++; }

/* the buses through their effects and the side chain, into lr (n frames).  act: the effects that run */
static PL_HOT1 void fx_chain(int32_t *lr, uint32_t n, uint32_t act)
{
    int32_t *b1 = bus[PL_BUS1], *b2 = bus[PL_BUS2], *bd = bus[PL_DRY];
    uint32_t sc = ctl.sc_tgt, i;
    if (ctl.mute_bus & 1) zero32(b1, 2 * n);
    if (ctl.mute_bus & 2) zero32(b2, 2 * n);
    if (sc) mfxr_side(1, ctl.sc_src, sc, ctl.sc, bd, n);
    if (act & 1u << MFX_B1) mfxr_run(MFX_B1, b1, n);
    if (sc) mfxr_side(2, ctl.sc_src, sc, ctl.sc, b1, n);
    pk_blk(&st.pk_bus[0], b1, n);
    if (!ctl.route_b) add32(b2, b1, 2 * n);   /* TYPE A: bus 1 goes through bus 2's effect too */
    if (act & 1u << MFX_B2) mfxr_run(MFX_B2, b2, n);
    if (sc) mfxr_side(3, ctl.sc_src, sc, ctl.sc, b2, n);
    pk_blk(&st.pk_bus[1], b2, n);
    pk_blk(&st.pk_bus[2], bd, n);
    if (ctl.route_b) add32(b2, b1, 2 * n);
    if (ctl.dry_b3) add32(b2, bd, 2 * n);     /* DRY Routing: through BUS 3 and 4 */
    if (act & 1u << MFX_B3) mfxr_run(MFX_B3, b2, n);
    if (sc) mfxr_side(4, ctl.sc_src, sc, ctl.sc, b2, n);
    if (act & 1u << MFX_B4) mfxr_run(MFX_B4, b2, n);
    if (sc) mfxr_side(5, ctl.sc_src, sc, ctl.sc, b2, n);
    if (ctl.dry_b3) copy32(lr, b2, 2 * n);
    else for (i = 0; i < 2 * n; i++) lr[i] = b2[i] + bd[i];
}

/* (k2.1) Silence (audio.h: the render writes nothing, the kernel takes zeros): no voice on, the input not heard,
 * and the mix under PL_QUIET (1 LSB of the 16-bit output) for PL_QUIET_BLK blocks in a row with those quiet: the
 * buses' effects have rung out (filters, envelopes, the slicer's gate: no delay line, their memory short) and nothing
 * runs on them until a voice or the input comes back.  With an effect on, PL_QUIET_FX of them (a delay's repeats are
 * seconds apart).  The clock, the pattern, the commands and the input's reading go on every block. */
#define PL_QUIET     256
#define PL_QUIET_BLK (PL_SR / 1000u * 23u / PL_BLK)   /* 23 ms */
#define PL_QUIET_FX  (PL_SR / PL_BLK * 12u)           /* 12 s */
static uint32_t quiet_n PL_FAST;
static void take_in(uint32_t n);

/* 0: silence, lr and send not written; AUDIO_DRY (2): lr written, the send silent and not written */
static PL_HOT int render_block(int32_t *lr, int32_t *send, uint32_t n)
{
    uint32_t t0 = PL_T(), t1, t2, t3, t4, ti, i, ct, cr, act;
    int32_t sg = ctl.send;
    int direct, ih, live;
    if (cq_r != cq_w || sq_snd || clk0) commands();   /* (first: what starts here is in this block's ticks) */
    clk.num = (uint32_t)ctl.bpm10 * PL_PPQN;
    ct = clk.tick;                        /* (the block's first frame: before the ticks move the clock) */
    cr = clk.rem;
    ticks(n);
    if (fx_dirty()) { fx_words(); quiet_n = 0; }
    act = mfxr_act;
    ti = PL_T();
    ih = in_read(n);                      /* (the input's ring read every block: its lag kept) */
    ti = PL_T() - ti;
    st.cyc[3] += (uint16_t)ti;            /* (the input's time: kept out of cyc[0]; nothing live across the mix) */
    t0 += ti;
    live = ih && (ctl.ext_on || (act & 1u << MFX_IN));
    if (quiet_n >= (act ? PL_QUIET_FX : PL_QUIET_BLK) && !v_live && !live) {
        for (i = 0; i < PL_BANKS; i++) play_mask[i] = 0;
        tempo_seen = ctl.bpm10;
        inblk_ok = (uint8_t)ih;
        if (rc.fx) take_in(n);
        st.cyc[0] += (uint16_t)(PL_T() - t0);
        return 0;
    }
    if (act) beat_words(ct, cr);
    if (act & 1u << MFX_IN) {             /* INPUT FX: what the bus, a take and the looper hear of the input */
        if (!ih) zero32(inblk, 2 * n);
        mfxr_run(MFX_IN, inblk, n);
        ih = 1;                           /* (its tail) */
    }
    inblk_ok = (uint8_t)ih;
    if (rc.fx) take_in(n);
    direct = !((act & ~(1u << MFX_IN)) | ctl.mute_bus | ctl.sc_tgt);   /* every bus as it is into the mix */
    if (direct) {                         /* (k2.2) the voices and the input straight into lr */
        busp[PL_BUS1] = busp[PL_BUS2] = busp[PL_DRY] = lr;
        zero32(lr, 2 * n);
    } else {
        busp[PL_BUS1] = bus[PL_BUS1];
        busp[PL_BUS2] = bus[PL_BUS2];
        busp[PL_DRY] = bus[PL_DRY];
        zero32(&bus[0][0], PL_NBUS * 2 * PL_BLK);
    }
    t1 = PL_T();
    voices(n);
    t2 = PL_T();
    if (ih && ctl.ext_on) add32(busp[ctl.ext_bus < PL_NBUS ? ctl.ext_bus : PL_DRY], inblk, 2 * n);
    t3 = PL_T();
    if (!direct) fx_chain(lr, n, act);
    if (v_live || live)                   /* the effects' tails: how long the mix stays under PL_QUIET */
        quiet_n = 0;
    else {
        for (i = 0; i < 2 * n && iabs(lr[i]) < PL_QUIET; i++) ;
        quiet_n = i == 2 * n ? quiet_n + 1u : 0;
    }
    t4 = PL_T();
    i = AUDIO_DRY;                        /* (k2.2) nothing to the DSP's effect: the send not written (audio.h) */
    if (send && ctl.fx_insert) {          /* an insert module: the whole mix through it, the dry muted */
        copy32(send, lr, 2 * n);
        zero32(lr, 2 * n);
        i = 1;
    } else if (send && sg) {              /* the DSP's effect (BUS 3 / 4: reverb, delay...): a send of the mix */
        for (i = 0; i < 2 * n; i++) send[i] = cf_q15(lr[i], sg);
        i = 1;
    }
    st.cyc[0] += (uint16_t)(t1 - t0);
    st.cyc[1] += (uint16_t)(t2 - t1);
    st.cyc[3] += (uint16_t)(t3 - t2);
    st.cyc[2] += (uint16_t)(t4 - t3);
    return (int)i;
}

/* (k2.1) 0: silence, nothing written (audio.h; dsplib/silence.h) */
PL_HOT int pl_render(int32_t *lr, int32_t *send, uint32_t n)
{
#if CF_EMAC
    uint32_t m = cf_emac_frac();
#endif
    uint32_t t0 = PL_T(), at = 0;
    snd_pieces sp = SND_PIECES;
    while (at < n) {
        uint32_t k = n - at > PL_BLK ? PL_BLK : n - at;
        snd_piece(&sp, lr, send, at, k, render_block(lr + 2 * at, send ? send + 2 * at : 0, k));
        at += k;
        st.blocks++;
    }
    blk_n++;
    st.cyc[5] += (uint16_t)(PL_T() - t0);
#if CF_EMAC
    cf_emac_restore(m);
#endif
    return snd_done(&sp);
}

static int16_t tk16[2 * (PL_BLK > 64u ? PL_BLK : 64u)] PL_S1H;  /* a take's frames this call (the input's; the mix's mono), then
                                                                  * by lines */

/* m frames of tk16 (or src) into the take's ring at rc.n (two pieces at its end), then counted */
static PL_HOT void take_put(const int16_t *src, uint32_t m)
{
    uint32_t w = rc.n & (rc.cap - 1u), k = rc.cap - w < m ? rc.cap - w : m, ch = rc.stereo ? 2u : 1u;
    sd_put(sdst[0], rc.buf + w * ch, src, k * ch * 2u);
    if (m > k) sd_put(sdst[0], rc.buf, src + k * ch, (m - k) * ch * 2u);
    rc.n += m;
}

/* ------------------------------------------------------------------ the input (real time) */
/* Noise Gate: the input down by its setting while it stays under -50 dBFS (-56 to close again) for 100 ms; the block's
 * peak is known before its frames are used, so an attack is not cut */
static const uint16_t NG_RED[5] = { 32767, 11626, 8231, 4125, 0 };
static int32_t ng_g PL_FAST = 32767;
static uint32_t ng_hold PL_FAST;
static PL_HOT1 int32_t ng_target(const int32_t *lr, uint32_t n)
{
    int32_t pk = 0;
    uint32_t i;
    if (!ctl.ngate || ctl.ngate > 4u) return 32767;
    for (i = 0; i < 2 * n; i++) if (iabs(lr[i] >> 8) > pk) pk = iabs(lr[i] >> 8);
    if (pk >= 104 || (ng_hold && pk >= 52)) ng_hold = PL_SR / 10u;
    else ng_hold = ng_hold > n ? ng_hold - n : 0;
    return ng_hold ? 32767 : NG_RED[ctl.ngate];
}

PL_HOT void pl_input(const int32_t *lr, uint32_t n)
{
    uint32_t i, w = in_w, m = 0;          /* m: the take's frames this call, in tk16 (then to the ring by lines) */
    int32_t pa = in_pk[0], pb = in_pk[1], gl, gr;
    int feed = in_feed, rec = (rc.st == 1 || rc.st == 2) && rc.src == PL_SRC_INPUT && !rc.fx, end = 0, wait = sq.rec == 3;
    int32_t ng = ctl.ngate ? ng_target(lr, n) : 32767;
    if (rec) in_gains(&gl, &gr);          /* (LEVEL and PAN: the take hears what the monitor hears) */
    else gl = gr = 0;
    for (i = 0; i < n; i++) {
        int32_t l = lr[2 * i] >> 8, r = lr[2 * i + 1] >> 8;   /* 24-bit scale -> 16 bits */
        if (ng_g != ng) ng_g = ng > ng_g ? (ng - ng_g > 512 ? ng_g + 512 : ng) : (ng_g - ng > 8 ? ng_g - 8 : ng);
        if (ng_g != 32767) { l = l * ng_g >> 15; r = r * ng_g >> 15; }   /* (no EMAC mode here: the input's callback) */
        if (iabs(l) > pa) pa = iabs(l);
        if (iabs(r) > pb) pb = iabs(r);
        if (wait && (iabs(l) >= ctl.trig_lvl || iabs(r) >= ctl.trig_lvl)) sq_snd = 1;   /* a pattern's WAIT */
        if (feed) in_ring[w++ & (IN_RING - 1u)] = (uint32_t)clamp16(l) << 16 | ((uint32_t)clamp16(r) & 0xffffu);
        if (rec) {
            int32_t x[2] = { l, r }, k;
            for (k = 0; k < 2; k++) {     /* no DC (one pole at ~14 Hz) */
                dc_y[k] += ((x[k] - dc_x[k]) << 8) - (dc_y[k] >> 8);
                dc_x[k] = x[k];
                x[k] = clamp16(dc_y[k] >> 8);
            }
            if (rc.ch == PL_IN_A) x[1] = x[0];
            else if (rc.ch == PL_IN_B) x[0] = x[1];
            x[0] = x[0] * gl >> 15;
            x[1] = x[1] * gr >> 15;
            if (rc.st == 1) {
                if (rc.wait_pad >= 2 || (iabs(x[0]) < ctl.trig_lvl && iabs(x[1]) < ctl.trig_lvl)) continue;
                rc.st = 2;
                clk0 = 1;
            }
            if (rc.n + m - rc.done >= rc.cap) { rc.lost++; continue; }   /* (the card behind: the ring full) */
            if (rc.stereo) {
                tk16[2 * m] = (int16_t)x[0];
                tk16[2 * m + 1] = (int16_t)x[1];
            } else
                tk16[m] = (int16_t)(rc.ch == PL_IN_AB || rc.ch == PL_IN_STEREO ? (x[0] + x[1]) >> 1 : x[0]);
            if (rc.n + ++m >= rc.max) { end = 1; rec = 0; }
            if (m == 64u) { take_put(tk16, m); m = 0; }   /* (the kernel gives 64 at most: a longer call) */
        }
    }
    if (m) take_put(tk16, m);             /* (counted after it is in the ring: the disk task reads up to rc.n) */
    if (end) rc.st = 0;
    __asm volatile("" ::: "memory");      /* the frames before the count */
    in_w = w;
    in_pk[0] = pa;
    in_pk[1] = pb;
    if (rc.stop && rc.src == PL_SRC_INPUT) { rc.st = 0; rc.stop = 0; }
}

/* the take of the input through INPUT FX: the render's block (24-bit scale, LEVEL and PAN in it already) */
static PL_HOT1 void take_in(uint32_t n)
{
    uint32_t i, m = 0, end = 0, s = rc.skip < n ? rc.skip : 0;
    if (rc.src != PL_SRC_INPUT || (rc.st != 1 && rc.st != 2)) return;
    rc.skip = 0;
    for (i = s; i < n; i++) {
        int32_t l = inblk_ok ? clamp16(inblk[2 * i] >> 8) : 0, r = inblk_ok ? clamp16(inblk[2 * i + 1] >> 8) : 0;
        if (rc.st == 1) {
            if (rc.wait_pad >= 2 || (iabs(l) < ctl.trig_lvl && iabs(r) < ctl.trig_lvl)) continue;
            rc.st = 2;
            clk0 = 1;
        }
        if (rc.stereo) {
            tk16[2 * m] = (int16_t)l;
            tk16[2 * m + 1] = (int16_t)r;
        } else tk16[m] = (int16_t)((l + r) >> 1);
        if (rc.n + ++m >= rc.max) { end = 1; break; }
    }
    if (rc.n + m - rc.done > rc.cap) { rc.lost += m; return; }   /* (the card behind: the ring full) */
    if (m) take_put(tk16, m);
    if (end) rc.st = 0;
}

void pl_in_peak(int32_t *a, int32_t *b)
{
    *a = in_pk[0];
    *b = in_pk[1];
    in_pk[0] = in_pk[1] = 0;
}

/* ------------------------------------------------------------------ post: capture, looper, metronome, master */
static int16_t cap16[2 * PL_BLK] PL_S1;   /* the block as int16 stereo (16-aligned: lines to the SDRAM) */


static PL_HOT void rec_mix(uint32_t n)
{
    uint32_t i, s = rc.skip < n ? rc.skip : 0;   /* (the count-in ended at frame s of the block) */
    rc.skip = 0;
    if (rc.st == 1) {                     /* wait for a sound (or a hit only: live_hit) */
        if (rc.wait_pad >= 2) return;
        for (i = 0; i < 2 * n; i++)
            if (iabs(cap16[i]) >= ctl.trig_lvl) break;
        if (i == 2 * n) return;
        rc.st = 2;
        clk0 = 1;
    }
    n -= s;
    if (rc.n + n > rc.max) n = rc.max - rc.n;
    if (rc.n + n - rc.done > rc.cap) { rc.lost += n; return; }   /* (the card behind: the ring full) */
    if (rc.stereo)
        take_put(cap16 + 2 * s, n);
    else {
        for (i = 0; i < n; i++) tk16[i] = (int16_t)((cap16[2 * (s + i)] + cap16[2 * (s + i) + 1]) >> 1);
        take_put(tk16, n);
    }
    if (rc.n >= rc.max) rc.st = 0;
}

/* quiet: (k2.1) a block of silence (pl_post with nothing to add): cap16 zero (cap_zero: zeroed once, until a block
 * of sound fills it again), no scan */
static uint8_t cap_zero PL_FAST;
static PL_HOT void skipback(uint32_t n, int quiet)
{
    uint32_t i;
    int loud = 0;
    if (!sb.ring || sb.pause) return;
    if (!quiet)
        for (i = 0; i < 2 * n && !loud; i++)
            if (iabs(cap16[i]) >= ctl.trig_lvl) loud = 1;
    if (loud) sb.quiet = 0;
    else if (sb.quiet < 4u * PL_SR) sb.quiet += n;
    if (ctl.sb_gate && sb.quiet >= 3u * PL_SR) return;   /* 3 s quiet: it pauses (AUTO TRIG) */
    if (quiet && !cap_zero) {
        zero32((int32_t *)(void *)cap16, PL_BLK);
        cap_zero = 1;
    }
    if (sb.w + n > sb.len) sb.w = 0;      /* (len a multiple of the block) */
    sd_put(sdst[0], sb.ring + 2 * sb.w, cap16, n * 4u);
    sb.w += n;
    if (sb.w >= sb.len) sb.w = 0;
    if (sb.held < sb.len) sb.held = sb.held + n > sb.len ? sb.len : sb.held + n;
}

static PL_COOL void loop_req(void)
{
    uint8_t r = lp.req;
    if (!r) return;
    lp.req = 0;
    switch (r) {
    case LQ_REC:
        if (!lp.buf) break;
        lp.len = lp.reclen ? (lp.reclen > lp.cap ? lp.cap : lp.reclen) & ~3u : 0;
        lp.pos = 0;
        lp.st = lp.gate ? LP_ARMED : LP_REC;
        if (!lp.gate) clk0 = 1;
        lp.can_undo = lp.undone = 0;
        break;
    case LQ_NEXT:
        if (lp.st == LP_REC || lp.st == LP_ARMED) {
            if (!lp.len) lp.len = lp.pos & ~3u;       /* free: this is its length */
            if (lp.len < 4u * PL_BLK) { lp.st = LP_OFF; lp.len = 0; break; }
            lp.pos = 0;
            if (lp.dub_after) { lp.st = LP_DUB; lp.take0 = 0; lp.visited = 0; lp.cp = ~0u; lp.can_undo = 1; lp.undone = 0; }
            else lp.st = LP_PLAY;
        } else if (lp.st == LP_PLAY || lp.st == LP_STOP) {
            if (lp.st == LP_STOP) lp.pos = 0;
            lp.st = LP_DUB;
            lp.take0 = lp.pos;
            lp.visited = 0; lp.cp = ~0u;
            lp.can_undo = 1;
            lp.undone = 0;
        } else if (lp.st == LP_DUB)
            lp.st = LP_PLAY;
        break;
    case LQ_DUB_ON:
        if (lp.st == LP_REC || lp.st == LP_ARMED) lp.dub_after = 1;   /* (RESAMPLE lit during the first pass) */
        if (lp.st == LP_PLAY) { lp.st = LP_DUB; lp.take0 = lp.pos; lp.visited = 0; lp.cp = ~0u; lp.can_undo = 1; lp.undone = 0; }
        break;
    case LQ_DUB_OFF:
        if (lp.st == LP_REC || lp.st == LP_ARMED) lp.dub_after = 0;
        if (lp.st == LP_DUB) lp.st = LP_PLAY;
        break;
    case LQ_PLAY:
        if (lp.len && (lp.st == LP_STOP || lp.st == LP_OFF)) { lp.pos = 0; lp.st = LP_PLAY; }
        break;
    case LQ_STOP:
        if (lp.st == LP_REC || lp.st == LP_ARMED) { lp.st = LP_OFF; lp.len = 0; }
        else if (lp.len) lp.st = LP_STOP;
        break;
    case LQ_CLEAR:
        lp.st = LP_OFF;
        lp.len = lp.pos = 0;
        lp.can_undo = 0;
        break;
    case LQ_SWAP: {
        int16_t *t = lp.buf;
        lp.buf = lp.undo;
        lp.undo = t;
        lp.undone ^= 1;
        break;
    }
    }
}

/* PLAY-RATE not 100 %: the loop read between its frames (linear), rate / 1000 frames a frame.  An overdub writes
 * the frame the read is on: under 100 % a frame is written several times in turn (the last stays), over 100 % the
 * frames passed over keep what they hold; each frame's undo copy is taken before its first write of the take.
 * By pieces that stay inside the loop, each one's frames in the stage (by lines) and back when they were written */
static PL_COOL void loop_rate(int32_t *out, uint32_t n, uint32_t rate)
{
    uint32_t len = lp.len, step = (rate << 16) / 1000u, done = 0;
    int32_t pg = lp.play_g << 16, fb = lp.fb << 16, rg = lp.rec_g << 16;
    while (done < n) {
        uint32_t p = lp.pos, f = lp.frac, k = n - done, room = len - p, last, i, nl, np;
        int wrap, dub = lp.st == LP_DUB;
        uintptr_t a0;
        int16_t *w, k0 = 0, k1 = 0, *nx;
        if ((f + (k - 1u) * step) >> 16 >= room) k = ((room << 16) - f - 1u) / step + 1u;   /* (room < 2^9 here) */
        last = (f + (k - 1u) * step) >> 16;   /* the frames the piece is on: p .. p + last, and one more to read */
        wrap = p + last + 1u >= len;
        w = sd_view(stage, lp.buf + 2 * p, (last + (wrap ? 1u : 2u)) * 4u, &a0, &nl);
        nx = w + 2 * (last + 1u);
        if (wrap) {                       /* (the one more is the loop's first: put there while it plays) */
            k0 = nx[0];
            k1 = nx[1];
            nx[0] = lp.buf[0];
            nx[1] = lp.buf[1];
        }
        np = p + ((f + k * step) >> 16);
        if (dub && lp.visited < len) {    /* the frames written or passed over for the first time in this take */
            uint32_t u0 = p == lp.cp ? p + 1u : p, u1 = np > p + last + 1u ? np : p + last + 1u;
            if (u1 > len) u1 = len;
            if (u1 > u0) {
                uint32_t c = u1 - u0;
                if (c > len - lp.visited) c = len - lp.visited;
                sd_put(sdst[1], lp.undo + 2 * u0, w + 2 * (u0 - p), c * 4u);
                lp.visited += c;
            }
        }
        for (i = 0; i < k; i++) {
            int16_t *b = w + 2 * (f >> 16);
            int32_t fr = (int32_t)((f & 0xffffu) >> 1), a, c;
            int32_t l = b[0] + (((b[2] - b[0]) * fr) >> 15), r = b[1] + (((b[3] - b[1]) * fr) >> 15);
            cf_q31p(l << 8, pg, r << 8, pg, &a, &c);
            out[0] += a;
            out[1] += c;
            out += 2;
            if (dub) {                    /* what was there x feedback + the capture x rec */
                cf_q31p(b[0], fb, cap16[2 * (done + i)], rg, &a, &c);
                b[0] = (int16_t)clamp16(a + c);
                cf_q31p(b[1], fb, cap16[2 * (done + i) + 1], rg, &a, &c);
                b[1] = (int16_t)clamp16(a + c);
            }
            f += step;
        }
        if (wrap) { nx[0] = k0; nx[1] = k1; }
        if (dub) {
            sd_back(stage, a0, nl);
            lp.cp = p + last;
        }
        if (np >= len) {
            np -= len;
            for (i = 0; dub && i < np && lp.visited < len; i++) {   /* (over 100 %: passed over past the loop's start) */
                lp.undo[2 * i] = lp.buf[2 * i];
                lp.undo[2 * i + 1] = lp.buf[2 * i + 1];
                lp.visited++;
            }
        }
        lp.pos = np;
        lp.frac = f & 0xffffu;
        done += k;
    }
}

/* the looper on this block: in = the capture (cap16, int16 stereo); out += its playback (24-bit) */
static PL_HOT void looper(int32_t *out, uint32_t n)
{
    uint32_t i, done = 0;
    if (lp.req) loop_req();
    if (lp.st == LP_ARMED) {
        for (i = 0; i < 2 * n; i++)
            if (iabs(cap16[i]) >= ctl.trig_lvl) break;
        if (i == 2 * n) return;
        lp.st = LP_REC;
        clk0 = 1;
    }
    if (lp.st == LP_REC) {
        uint32_t lim = lp.len ? lp.len : lp.cap & ~3u, k = n;
        if (lp.pos + k > lim) k = lim - lp.pos;
        sd_put(sdst[0], lp.buf + 2 * lp.pos, cap16, k * 4u);
        lp.pos += k;
        if (lp.pos >= lim) {              /* the first pass is done (or the buffer full) */
            lp.req = LQ_NEXT;
            loop_req();
        }
        return;
    }
    if ((lp.st != LP_PLAY && lp.st != LP_DUB) || !lp.len) return;
    if (ctl.lp_rate && ctl.lp_rate != 1000u) { loop_rate(out, n, ctl.lp_rate); return; }
    lp.frac = 0;
    while (done < n) {
        uint32_t k = n - done, p = lp.pos, nl;
        uintptr_t a0;
        int16_t *w;
        int32_t pg = lp.play_g << 16;
        if (p + k > lp.len) k = lp.len - p;
        w = sd_view(sdst[0], lp.buf + 2 * p, k * 4u, &a0, &nl);
        for (i = 0; i < k; i++) {         /* x play level: floor(s g / 2^7), 24-bit scale */
            int32_t a, b;
            cf_q31p((int32_t)w[2 * i] << 8, pg, (int32_t)w[2 * i + 1] << 8, pg, &a, &b);
            out[2 * (done + i)] += a;
            out[2 * (done + i) + 1] += b;
        }
        if (lp.st == LP_DUB) {
            int32_t fb = lp.fb << 16, rg = lp.rec_g << 16;
            if (lp.visited < lp.len) {    /* the take's first pass: what was there, for undo */
                sd_put(sdst[1], lp.undo + 2 * p, w, k * 4u);
                lp.visited += k;
            }
            for (i = 0; i < 2 * k; i++) { /* what was there x feedback + the capture x rec level, Q15 each */
                int32_t a, b;
                cf_q31p(w[i], fb, cap16[2 * done + i], rg, &a, &b);
                w[i] = (int16_t)clamp16(a + b);
            }
            sd_back(sdst[0], a0, nl);
        }
        done += k;
        lp.pos = p + k >= lp.len ? 0 : p + k;
    }
}

static PL_HOT void metronome(int32_t *lr, uint32_t n)
{
    uint32_t i;
    if (clk_snd.at >= 0) {                /* a click starts at this frame */
        uint32_t f = (uint32_t)clk_snd.at;
        static const int32_t VOL[6] = { 0, 600, 1200, 2400, 4800, 9600 };
        clk_snd.at = -1;
        clk_snd.ph = 0;
        clk_snd.inc = (clk_snd.acc ? 2000u : 1000u) * (0xffffffffu / PL_SR);
        clk_snd.amp = VOL[ctl.metro_vol <= 5 ? ctl.metro_vol : 3] << 15;   /* 16-bit x 2^15 */
        clk_snd.dec = clk_snd.amp / (int32_t)PL_MS(30);
        clk_snd.left = PL_MS(30);
        lr += 2 * f;
        n -= f;
    }
    for (i = 0; i < n && clk_snd.left; i++, clk_snd.left--) {
        int32_t s = cf_q15((clk_snd.amp >> 15) << 8, pl_sin(clk_snd.ph));   /* Q15 x 16-bit >> 7: 24-bit */
        lr[2 * i] += s;
        lr[2 * i + 1] += s;
        clk_snd.ph += clk_snd.inc;
        clk_snd.amp -= clk_snd.dec;
    }
}

/* (k2.1) sound 0: the mix is silence, lr not written (audio.h).  Nothing here to add or to record from it (no take
 * of the mix, the looper off or stopped, no click due): the skip-back's timeline goes on with zeros and the output is
 * silence too (0).  Else lr zeroed and the block as always. */
PL_HOT int pl_post(int32_t *lr, uint32_t *out, uint32_t n, int sound)
{
#if CF_EMAC
    uint32_t m;
#endif
    uint32_t t0 = PL_T(), i;
    int32_t g = ctl.master, pk = 0, pm = 0, gs = ctl.out_sh > 2u ? 2 : ctl.out_sh;   /* gs: LINE OUT, +6 dB a step */
    if (!sound) {
        if (rc.stop && rc.src == PL_SRC_MIX) { rc.st = 0; rc.stop = 0; }
        if (lp.buf && lp.req) loop_req();
        if (!((rc.st == 1 || rc.st == 2) && rc.src == PL_SRC_MIX) && clk_snd.at < 0 && !clk_snd.left &&
            (!lp.buf || lp.st == LP_OFF || lp.st == LP_STOP)) {
            for (; n; n -= i) {           /* the skip-back's timeline, by blocks as always */
                i = n > PL_BLK ? PL_BLK : n;
                skipback(i, 1);
            }
            st.cyc[4] += (uint16_t)(PL_T() - t0);
            return 0;
        }
        zero32(lr, 2 * n);
    }
#if CF_EMAC
    m = cf_emac_frac();
#endif
    cap_zero = 0;
    while (n) {
        uint32_t k = n > PL_BLK ? PL_BLK : n;
        for (i = 0; i < 2 * k; i++) {
            int32_t x = lr[i];
            PK(pm, x);                    /* (the log's mix peak: here, the sample already read) */
            cap16[i] = (int16_t)clamp16(x >> 8);
        }
        if (rc.stop && rc.src == PL_SRC_MIX) { rc.st = 0; rc.stop = 0; }
        if ((rc.st == 1 || rc.st == 2) && rc.src == PL_SRC_MIX) rec_mix(k);
        skipback(k, 0);
        if (lp.src == PL_SRC_INPUT) {     /* the looper from the input: what the monitor read this block */
            for (i = 0; i < 2 * k; i++) cap16[i] = inblk_ok ? (int16_t)clamp16(inblk[i] >> 8) : 0;
        }
        if (lp.buf) looper(lr, k);
        metronome(lr, k);
        if (out) {                        /* (k2.2) the master level, then straight to the converter's words (the
                                           * kernel's pass over the block gone: audio.h AUDIO_PACKED); lr not written */
            for (i = 0; i < k; i++) {
                int32_t l = cf_q15(lr[2 * i], g) << gs, r = cf_q15(lr[2 * i + 1], g) << gs;
                PK(pk, clamp24(l));
                PK(pk, clamp24(r));
                out[i] = cf_pack_dac(l, r);
            }
            out += k;
        } else
            for (i = 0; i < 2 * k; i++) { /* the master level, then the converter's range */
                int32_t x = clamp24(cf_q15(lr[i], g) << gs);
                PK(pk, x);
                lr[i] = x;
            }
        lr += 2 * k;
        n -= k;
    }
    PK_TO(st.pk_out, pk);
    PK_TO(st.pk_mix, pm);
    st.cyc[4] += (uint16_t)(PL_T() - t0);
#if CF_EMAC
    cf_emac_restore(m);
#endif
    return out ? AUDIO_PACKED : 1;
}

/* ------------------------------------------------------------------ capture API (UI) */
void pl_rec_start(int16_t *ring, uint32_t ring_frames, uint32_t max, int src, int stereo, int ch, int how, int bars,
                  int beats)
{
    rc.st = 0;
    __asm volatile("" ::: "memory");
    rc.buf = ring;
    rc.cap = ring_frames;
    rc.max = max;
    rc.n = rc.done = rc.lost = 0;
    rc.src = (uint8_t)src;
    rc.stereo = (uint8_t)(stereo != 0);
    rc.ch = (uint8_t)ch;
    rc.wait_pad = (uint8_t)(how == PL_RS_WAIT ? 1 : how == PL_RS_PAD ? 2 : 0);
    rc.beats = (uint8_t)(beats >= 1 && beats <= 7 ? beats : 4);
    rc.stop = 0;
    rc.skip = 0;
    rc.fx = src == PL_SRC_INPUT && ctl.fx_type[MFX_IN] != MFX_BYPASS;
    dc_x[0] = dc_x[1] = dc_y[0] = dc_y[1] = 0;
    if (how == PL_RS_NOW || how == PL_RS_COUNT) rc.wait_pad = 3;   /* (C_TAKE starts it: the clock is the render's) */
    __asm volatile("" ::: "memory");
    rc.st = ring ? 1 : 0;
    if (ring && rc.wait_pad == 3) cmd_put(C_TAKE, 0, how == PL_RS_COUNT ? bars : 0, 0);
}

void pl_rec_go(int bars, int beats)
{
    if (rc.st != 1) return;
    rc.beats = (uint8_t)(beats >= 1 && beats <= 7 ? beats : 4);
    rc.wait_pad = 3;
    cmd_put(C_TAKE, 0, bars, 0);
}

uint32_t pl_rec_stop(void)
{
    uint32_t k;
    if (rc.st) {
        rc.stop = 1;
        for (k = 0; k < 50 && rc.st; k++) pl_wait_block();
        rc.st = 0;
        rc.stop = 0;
    }
    pl_sync();                            /* (the audio task out of take_put: the ring's owner may free it) */
    return rc.n;
}
int pl_rec_on(void) { return rc.st; }
uint32_t pl_rec_frames(void) { return rc.n; }
void pl_rec_done(uint32_t frames) { rc.done = frames; }
uint32_t pl_rec_lost(void) { return rc.lost; }

void pl_sb_set(int16_t *ring, uint32_t frames, uint32_t held)
{
    sb.ring = 0;
    pl_sync();
    sb.len = frames / PL_BLK * PL_BLK;
    sb.held = held / PL_BLK * PL_BLK;
    if (sb.held > sb.len) sb.held = sb.len;
    sb.w = sb.len ? sb.held % sb.len : 0;
    sb.quiet = 4u * PL_SR;
    __asm volatile("" ::: "memory");
    sb.ring = sb.len ? ring : 0;
}

uint32_t pl_sb_avail(void) { return sb.ring ? sb.held : 0; }

const int16_t *pl_sb_hold(uint32_t want, uint32_t *a, uint32_t *n, uint32_t *len)
{
    uint32_t h;
    *n = 0;
    if (!sb.ring) return 0;
    sb.pause = 1;                         /* (still while the UI writes it out) */
    pl_sync();
    h = sb.held;
    if (want > h) want = h;
    *a = (sb.w + sb.len - want) % sb.len; /* the oldest frame */
    *n = want;
    *len = sb.len;
    return sb.ring;
}

void pl_sb_release(void) { sb.pause = 0; }

/* the looper (post takes its requests at its next block) */
static void lp_ask(int r)
{
    lp.req = (uint8_t)r;
    if (!pl_sync()) loop_req();           /* no audio: now */
}
void pl_loop_set(int16_t *buf, int16_t *undo, uint32_t cap)
{
    lp.buf = 0;
    pl_sync();
    lp.st = LP_OFF;
    lp.len = lp.pos = 0;
    lp.can_undo = lp.undone = 0;
    lp.undo = undo;
    lp.cap = cap & ~3u;
    __asm volatile("" ::: "memory");
    lp.buf = buf;
}
void pl_loop_rec(uint32_t len, int dub_after, int gate)
{
    lp.reclen = len;
    lp.dub_after = (uint8_t)(dub_after != 0);
    lp.gate = (uint8_t)(gate != 0);
    lp_ask(LQ_REC);
}
void pl_loop_next(void) { lp_ask(LQ_NEXT); }
void pl_loop_dub(int on) { lp_ask(on ? LQ_DUB_ON : LQ_DUB_OFF); }
void pl_loop_play(int on) { lp_ask(on ? LQ_PLAY : LQ_STOP); }
void pl_loop_clear(void) { lp_ask(LQ_CLEAR); }
int pl_loop_undo(void)
{
    uint32_t a, b;
    if (!lp.can_undo || (lp.st != LP_PLAY && lp.st != LP_STOP) || !lp.undo) return 0;
    if (!lp.undone && lp.visited < lp.len) {   /* a part take: the rest of undo is the loop as it is */
        a = (lp.take0 + lp.visited) % lp.len;
        b = lp.take0;
        if (a < b)
            memcpy(lp.undo + 2 * a, lp.buf + 2 * a, (b - a) * 4u);
        else {
            memcpy(lp.undo + 2 * a, lp.buf + 2 * a, (lp.len - a) * 4u);
            memcpy(lp.undo, lp.buf, b * 4u);
        }
        lp.visited = lp.len;
    }
    lp_ask(LQ_SWAP);
    return 1;
}
void pl_loop_info(pl_loop_info_t *i)
{
    i->st = lp.st;
    i->src = lp.src;
    i->can_undo = lp.can_undo;
    i->undone = lp.undone;
    i->pos = lp.pos;
    i->len = lp.len;
}
void pl_loop_param(int32_t play_q15, int32_t rec_q15, int32_t fb_q15, int src)
{
    lp.play_g = play_q15;
    lp.rec_g = rec_q15;
    lp.fb = fb_q15;
    lp.src = (uint8_t)src;
}

/* ------------------------------------------------------------------ the rest of the API */
void pl_init(void)
{
    int i;
    if (v_ready)
        for (i = 0; i < PL_VOICES; i++) voice_off(&V[i]);
    memset(V, 0, sizeof V);
    v_ready = 1;
    memset(pads, 0, sizeof pads);
    memset(pats, 0, sizeof pats);
    memset(stage, 0, sizeof stage);
    memset(in_ring, 0, sizeof in_ring);
    memset(inblk, 0, sizeof inblk);
    memset(cap16, 0, sizeof cap16);
    memset(&sq, 0, sizeof sq);
    memset(&clk, 0, sizeof clk);
    memset(&rc, 0, sizeof rc);
    memset(&sb, 0, sizeof sb);
    memset(&lp, 0, sizeof lp);
    lp.play_g = lp.rec_g = lp.fb = 32767;
    lp.src = PL_SRC_MIX;
    memset(&in, 0, sizeof in);
    in_w = 0;
    cq_r = cq_w = rq_r = rq_w = 0;
    sq_snd = clk0 = 0;
    paused = 0;
    quiet_n = 0;
    fpt_bpm = 0;
    ng_g = 32767;
    ng_hold = 0;
    memset(&st, 0, sizeof st);
    memset(roll, 0, sizeof roll);
    sq.pat = sq.next = -1;
    sq.pos = 0xffffffffu;
    clk_snd.at = -1;
    clk_snd.left = 0;
    for (i = 0; i < PL_NPAD; i++) {
        pl_pad_t *p = &pads[i];
        p->vol = 100;
        p->speed = 100;
        p->hold = 100;
        p->bus = PL_BUS1;
    }
    for (i = 0; i < PL_NPAT; i++) {
        pats[i].bars = 1;
        pats[i].beats = 4;
        pats[i].bpm10 = 900;
    }
    for (i = 0; i < MFX_NI; i++) ctl.fx_dirty[i] = 1;   /* (all Bypass) */
    in_feed = 0;
    in.st = IN_OFF;
    mfxr_init(stage);                     /* (the effects' scratch: the voices are done when they run) */
}

pl_ctl_t *pl_ctl(void) { return &ctl; }
void pl_pad_changed(void) { pad_gen++; }
uint32_t pl_fx_need(int k) { return k >= 0 && k < MFX_NI ? mfxr_need(k) : 0; }
uint32_t pl_fx_have(int k) { return k >= 0 && k < MFX_NI ? mfxr_have(k) : 0; }
void pl_fx_mem(int k, void *mem, uint32_t bytes)
{
    if (k < 0 || k >= MFX_NI) return;
    mfxr_mem(k, 0, 0);
    pl_sync();                            /* (the render out of the old lines) */
    if (mem && bytes) mfxr_mem(k, mem, bytes);
}
pl_pad_t *pl_pad(int i) { return &pads[i < 0 ? 0 : i >= PL_NPAD ? PL_NPAD - 1 : i]; }
pl_pat_t *pl_pat(int i) { return &pats[i < 0 ? 0 : i >= PL_NPAT ? PL_NPAT - 1 : i]; }
uint32_t pl_playing(int bank) { return bank >= 0 && bank < PL_BANKS ? play_mask[bank] : 0; }
int pl_voices(void)
{
    int i, n = 0;
    for (i = 0; i < PL_VOICES; i++) n += V[i].on != VS_OFF;
    return n;
}
void pl_in_feed(int on) { in_feed = (uint8_t)(on != 0); }

void pl_stats(pl_stats_t *s)
{
    int i;
    memcpy(s->cyc, st.cyc, sizeof s->cyc);
    s->blocks = st.blocks;
    s->voice_blocks = st.voice_blocks;
    for (i = 0; i < PL_NBUS; i++) { s->pk_bus[i] = st.pk_bus[i]; st.pk_bus[i] = 0; }
    s->pk_mix = st.pk_mix;
    s->pk_out = st.pk_out;
    s->pk_in = cf_max(in_pk[0], in_pk[1]);
    st.pk_mix = st.pk_out = 0;
    s->in_cuts = st.in_cuts;
    s->in_moves = st.in_moves;
    s->in_worst = st.in_worst;
    s->in_lag = st.in_lag;
    s->stage_lines = st.stage_lines;
    s->shed_kills = st.kills;
    s->pf_plans = st.pf_plans;
    s->pf_hits = st.pf_hits;
    s->ss_reqs = st.ss_reqs;
    s->ss_busy = st.ss_busy;
    s->ss_wait = st.ss_wait;
    s->ss_under = st.ss_under;
}

int pl_head_users(const int16_t *head)
{
    int i, n = 0;
    for (i = 0; i < PL_VOICES; i++) n += V[i].on != VS_OFF && V[i].head == head;
    return n;
}

void pl_prefetch(pl_pf_start_fn start, pl_pf_wait_fn wait, int16_t *b0, int16_t *b1, uint32_t bytes)
{
    pf.start = 0;                         /* (off first: the render may be in voices) */
    pl_sync();
    pf.wait = wait;
    pf.buf[0] = b0;
    pf.buf[1] = b1;
    pf.cap = bytes;
    pf.cw = 0;
    __asm volatile("" ::: "memory");
    pf.start = start && wait && b0 && b1 && bytes ? start : 0;
}
