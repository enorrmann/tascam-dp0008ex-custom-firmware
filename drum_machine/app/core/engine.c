/* Polyphonic sample playback engine (see engine.h). */
#include <string.h>
#include "engine.h"
#include "tables.h"
#include "mixspan.h"
#include "sstream.h"
#include "wavetable.h"
#include "fltemac.h"

enum { ST_OFF, ST_ATTACK, ST_DECAY, ST_SUSTAIN, ST_RELEASE, ST_FADE };

#define ENV_ONE   (1L << 24)
#define ENV_END   (1L << 14)        /* -60 dB: release ends */
#define FADE_LEN  64                /* frames of a stolen / choked voice */

struct voice {
    uint8_t  stage, pad, ch, loop, reverse, choke, held, chan;
    uint8_t  inst;                  /* kit sample; pad = inst % DM_PADS (meters) */
    const int16_t *data;
    uint32_t base, len;             /* play region: data index base, frames */
    uint32_t pos, frac;             /* virtual position (0 = first frame played) */
    uint32_t step;                  /* Q16 */
    uint32_t lstart, lend;          /* loop region in virtual frames */
    int32_t  env, env_inc, sus;
    uint32_t dk, rk;                /* one-pole coefficients, Q15 */
    int32_t  gl, gr;                /* Q15 */
    uint32_t gate;                  /* frames to note-off, 0 = none */
    uint32_t age;
    const struct sample *smp;
    const struct sound_params *sp;  /* live: vol / pan followed while it sounds */
    int32_t  vg;                    /* velocity gain, Q15 */
    int32_t  tl, tr;                /* live vol / pan targets of this block (voice_targets) */
    int32_t  sg, sg2;               /* effect send gains (reverb, delay), Q15, live like vol */
    uint32_t pgen;                  /* E.pgen when tl / tr were computed */
    uint8_t  strm;                  /* streamed sample: frames via sframe() */
    struct dm_stream *ss;           /* streamed: frames from hlen on come from ss */
    uint32_t hlen;                  /* streamed: frames of the play order in the head */
    /* wavetable (PM_WAVE): pos/frac run inside one frame of wlen samples */
    uint8_t  wt;                    /* 1 = wavetable oscillator */
    int8_t   aamt;                  /* Env>Amp: envelope to level, -127..127; 127 = as is,
                                     * 0 = full level (the envelope moves nothing), < 0 inverted */
    int32_t  rl0, rg;               /* aamt != 127, release: level at its start, release gain (Q24) */
    int8_t   wamt;                  /* envelope to position, -127..127 */
    uint32_t wlen, wnf;             /* frame size, frames in the table */
    uint32_t wbase;                 /* data index of the frame playing */
    uint32_t wnext;                 /* frame the envelope asks for: taken at the
                                     * end of the cycle (frames connect at phase 0) */
    int32_t  wq0;                   /* position at envelope 0, Q14 (0..16384) */
    uint8_t  xf;                    /* real-time crossfade between neighbour frames */
    int32_t  wt0, wt1;              /* crossfade: table position (frames, Q14) at the
                                     * start / end of the sub-block */
    const void *tab;                /* struct wtable read by the voice, 0 = the sample */
    /* filter (on / off at the start; type, cutoff, reso, env amount live) */
    uint8_t  flt;
    uint8_t  fch;                   /* channels the filter runs on */
    int16_t  fofs;                  /* cutoff offset of this note: key follow + velocity, 1/8 steps */
    int32_t  s1[2], s2[2];          /* state per channel (SVF; ladder: stages 1, 2) */
    int32_t  s3[2], s4[2];          /* ladder: stages 3, 4 */
    /* filter envelope (its own ADSR, drives the cutoff x Env>Flt) */
    uint8_t  fst, fmode;            /* stage (ST_*), mode (EM_*) */
    int32_t  fe, finc, fsus;        /* Q24 */
    uint32_t fdk, frk;
    /* amplitude envelope mode, pitch envelope */
    uint8_t  emode;                 /* EM_* */
    uint8_t  pst, pmode;            /* pitch envelope stage (ST_*), mode (EM_*) */
    int32_t  pe, pinc, psus;        /* pitch envelope, Q24 */
    uint32_t pdk, prk;
    int32_t  pcents;                /* pitch at envelope 1.0 above the sustain level, cents; 0 = none */
    uint32_t bstep;                 /* step without the pitch envelope */
    uint32_t pmul;                  /* pitch envelope factor now, Q16 */
    int16_t  panv;                  /* auto pan: this voice's pan, -1 = the sample's (live) */
    int8_t   upan;                  /* unison: pan offset of this voice, added to the pan */
    /* granular (PM_GRAIN): grains in G[voice]; the head is at the g_pos
     * point + hoff and moves at g_speed */
    uint8_t  gmode;                 /* 1 = grain voice */
    uint8_t  nu;                    /* unison oscillators in this voice (UO), 0 = none */
    uint8_t  gcnt;                  /* grains started (auto pan alt / swing) */
    int32_t  hoff;                  /* head offset from the g_pos point, frames */
    uint32_t hfrac;                 /* Q16 */
    int32_t  hrate;                 /* head frames per output frame at speed 1.00, Q16 */
    uint32_t gstep;                 /* grain step of the note (rate, tune, note), Q16 */
    int32_t  gcents;                /* the note's pitch, cents (grain key follow) */
    uint32_t gwait;                 /* frames until the next grain starts */
    /* paraphonic filter (form_groups): the notes of a chord share one filter */
    uint32_t born;                  /* frame the note started (eng_clk) */
    uint8_t  grp;                   /* 0 alone, 1 member (into GB, unfiltered), 2 leader (filters GB) */
    uint8_t  gb;                    /* the group's buffer */
    uint8_t  gsh;                   /* group of 3+: input halved, output doubled */
    uint8_t  glead;                 /* member: its leader's slot */
};

/* granular: grains of each voice (on-chip SRAM1, not cleared: engine_init) */
#define GR_MAX 8
struct grain {
    uint32_t pos, frac;             /* data index (frames) and fraction (Q16) */
    uint32_t step;                  /* Q16 */
    uint32_t n, t;                  /* length, frames played (output frames) */
    uint32_t wait;                  /* frames of the sub-block before it starts */
    int16_t  gl, gr;                /* pan x level, Q15 */
    uint8_t  on, rev;
};
static struct grain G[DM_MAX_VOICES + 1][GR_MAX] DM_SRAM1HI_BSS;   /* + the freeze voice */

/* paraphonic filter: a group's notes summed before its one filter */
#define GRP_MAX 4
#define GRP_N   64                      /* frames per segment (the device renders 64 per call) */
static int32_t GB[GRP_MAX][2 * GRP_N] DM_SRAM1_BSS;
static uint32_t eng_clk, eng_now;       /* frames rendered; start frame of new notes */
static int eng_groups;                  /* groups in the last segment (tests) */

/* unison inside a voice (every mode but grain): nu oscillators read the
 * sample, each at its own position and pitch, summed into the voice's
 * buffer at their own level / pan; one envelope, one filter for all.  The
 * voice's pos / frac / step / wbase hold oscillator 0 between blocks; the
 * render swaps each one in.  SDRAM: read once per sub-block. */
struct uosc {
    uint32_t pos, frac, wbase;
    uint32_t ratio;                 /* pitch from the voice's step, Q16 */
    int32_t  ul, ur;                /* level x pan (centre = 1), Q15 */
    uint8_t  on;                    /* 0 = ended (one-shot past the end) */
};
static struct uosc UO[DM_MAX_VOICES + 1][UNI_MAX];

/* frames [lo, lo + n) of the array src are at view[(i - lo) * ch] */
struct pfwin { const int16_t *src, *view; uint32_t lo, n; };

enum { C_TRIG, C_TRIGEV, C_OFF, C_MASTER, C_POLY, C_KILL, C_KILLSMP, C_FADEALL, C_PREVIEW, C_NOP };
#define ENG_PEND 128               /* events in one render block */
struct cmd { uint8_t type, a, b; int8_t c; const void *p; uint32_t gate; };
#define CMDQ 64

static struct {
    uint32_t rate;
    struct kit *kit;
    engine_src_fn src;              /* event source (tracker), 0 = none */
    void *src_ctx;
    struct voice v[DM_MAX_VOICES + 1];      /* the last one: freeze render (UI task), never mixed */
    const struct kit_slot *pv;              /* browser preview (ENG_PREVIEW), 0 = none */
    int      poly;
    int32_t  master;                /* Q15 */
    uint32_t age;
    struct cmd q[CMDQ];
    volatile uint32_t qh, qt;       /* head: UI writes, tail: engine */
    volatile int running;
    /* prefetch (engine_set_prefetch): the voice's frames of this segment are
     * copied (DMA) into on-chip SRAM while the previous voice is mixed */
    engine_pf_start_fn pf_start;
    engine_pf_wait_fn pf_wait;
    int16_t *pf_buf[2];
    uint32_t pf_cap;                        /* bytes per buffer */
    int pf_on;
    int env_off;                            /* test: no ADSR (full level, note-off fades out) */
    volatile uint32_t pgen;                 /* bumped when a volume / pan setting changes */
    uint32_t pf_err, pf_hits;
    const struct pfwin *cw;                 /* window of the voice being mixed, 0 = none */
    /* meters */
    volatile uint16_t clips;
    volatile uint8_t trig, nvoices;
    /* events of the block being rendered */
    struct { uint32_t off; struct dm_event ev; } evs[ENG_PEND];
    int nev;
    uint32_t rng;                           /* xorshift32: detune, auto pan, jitter, grains */
    uint8_t  apc[DM_KIT_CAP];               /* auto pan: notes played per kit sample */
    int32_t mix[2 * ENG_BLOCK];
    int32_t *smix;                          /* send bus of the block, 0 = no send output */
    volatile int send_mode;                 /* engine_set_send_mode */
    int nsend;                              /* voices that sent something this block */
    int32_t ftmp[2 * 128];                  /* a filtered voice's sub-block before the filter */
    /* CPU guard (cpu_guard) */
    engine_clock_fn clock;                  /* microseconds, 0 = no guard */
    int cap;                                /* polyphony the CPU allows now (<= poly) */
    int calm, cool;                         /* calls under LOAD_LO / until the next shed */
    int load;                               /* render time, % of real time x 16, averaged */
    volatile uint16_t shed;                 /* voices dropped for CPU (meters) */
} E DM_FAST_DATA;

/* frames idx .. idx+cnt-1 of the array base: from the prefetched copy in
 * SRAM when the current window holds them, else where they are */
DM_INLINE const int16_t *pf_ptr(const int16_t *base, uint32_t idx, uint32_t cnt, int ch)
{
    const struct pfwin *w = E.cw;
    if (w && w->src == base && idx >= w->lo && idx + cnt <= w->lo + w->n) {
        E.pf_hits++;
        return w->view + (idx - w->lo) * ch;
    }
    return base + idx * ch;
}

/* ---------------------------------------------------------------- */
static uint32_t mulq16(uint32_t a, uint32_t b)
{
    uint32_t ah = a >> 16, al = a & 0xffff, bh = b >> 16, bl = b & 0xffff;
    return ah * bh * 65536 + ah * bl + al * bh + ((al * bl) >> 16);
}

DM_INLINE int32_t mulq15(int32_t x, int32_t g)          /* x * g / 32768, x any int32 */
{
    return (x >> 15) * g + (((x & 0x7fff) * g) >> 15);
}

static uint32_t pow2_cents(int32_t c)                 /* 2^(c/1200), Q16 */
{
    int32_t oct = 0;
    uint32_t v;
    while (c < 0) { c += 1200; oct--; }
    while (c >= 1200) { c -= 1200; oct++; }
    v = mulq16(tab_semi[c / 100], tab_cents[c % 100]);
    return oct >= 0 ? v << oct : v >> -oct;
}

static uint32_t rate_ratio(uint32_t src, uint32_t dst)  /* src/dst, Q16 */
{
    uint32_t q = (src << 10) / dst, r = (src << 10) % dst;
    return (q << 6) + (r << 6) / dst;
}

static uint32_t coef(uint8_t t)                       /* T60 time -> one-pole k, Q15 */
{
    uint32_t ms = tab_time_ms[t], tau;
    if (!ms) return 32767;
    tau = ms * (E.rate / 100) / 69;                   /* samples / 6.9 */
    return 32768 / (tau + 1) + 1;
}

DM_INLINE int32_t approach(int32_t env, int32_t target, uint32_t k)
{
    int32_t d = target - env, a = d < 0 ? -d : d, step;
    step = (a >> 15) * (int32_t)k + (((a & 0x7fff) * (int32_t)k) >> 15);
    if (!step) step = 1;
    if (step > a) step = a;
    return d < 0 ? env - step : env + step;
}

DM_INLINE uint32_t rnd(void)
{
    uint32_t x = E.rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return E.rng = x;
}
static int32_t rnd_pm(int32_t a)                     /* -a .. a */
{
    return a ? (int32_t)(rnd() % (uint32_t)(2 * a + 1)) - a : 0;
}
static int32_t rnd_pct(int32_t pct)                  /* 0 .. pct */
{
    return pct ? (int32_t)(rnd() % (uint32_t)(pct + 1)) : 0;
}

/* auto pan: the pan of note number k (per kit sample, or per grain) */
static int auto_pan(int mode, uint32_t k)
{
    static const uint8_t sw[8] = { 16, 40, 64, 88, 112, 88, 64, 40 };
    switch (mode) {
    case AP_ALT:   return k & 1 ? 112 : 16;
    case AP_SWING: return sw[k & 7];
    case AP_RND:   return 16 + (int)(rnd() % 97);
    }
    return 64;
}

/* ---------------------------------------------------------------- */
/* a voice that is off, or about to be reused, gives its stream back */
DM_INLINE void drop_stream(struct voice *v)
{
    if (v->ss) {
        v->ss->state = SS_STOP;
        v->ss = 0;
    }
}

/* Streamed sample (only its head in memory): the voice plays the head, then
 * the ring of a stream slot, which the service fills in play order (looping
 * by itself).  Forward only.  No free slot: the head alone. */
static void start_stream(struct voice *v, const struct sample *s, uint32_t st, uint32_t en,
                         uint32_t ls, uint32_t le, int loop)
{
    uint32_t lim, h;
    int i;
    struct dm_stream *d = 0;
    loop = loop && le > ls + 1;
    lim = loop ? le : en;
    h = s->loaded > st ? s->loaded - st : 0;
    if (h > lim - st) h = lim - st;
    v->strm = 1;
    v->base = st;
    v->reverse = 0;
    v->loop = 0;                          /* the stream wraps, not the voice */
    v->hlen = h;
    v->len = loop ? 0xffffffffu : en - st;
    if (!loop && h >= en - st)            /* the region fits in the head */
        return;
    for (i = 0; i < SS_COUNT; i++)
        if (dm_streams[i].state == SS_FREE && dm_streams[i].ring) { d = &dm_streams[i]; break; }
    if (!d) {                             /* head only */
        ss_stats.busy++;
        v->len = h ? h : 1;
        return;
    }
    d->smp = s;
    d->first = st + h;
    d->end = en;
    d->ls = ls;
    d->le = le;
    d->loop = (uint8_t)loop;
    d->wr = d->rd = 0;
    d->mask = SS_RING_BYTES / (2u * s->channels) - 1;   /* mono: twice the frames */
    __asm volatile ("" ::: "memory");
    d->state = SS_REQ;
    v->ss = d;
    ss_stats.reqs++;
}

/* Wavetable voice: the frame the envelope asks for (no crossfade); it
 * starts playing when the current cycle ends (span_wave) */
DM_INLINE void wt_select(struct voice *v, int32_t e)
{
    int32_t q = v->wq0 + ((e >> 10) * v->wamt) / 127;     /* Q14 */
    if (q < 0) q = 0;
    if (q > 16384) q = 16384;
    v->wnext = v->base + (((uint32_t)q * (v->wnf - 1) + 8192) >> 14) * v->wlen;
}

DM_INLINE int32_t wt_q(const struct voice *v, int32_t e)    /* position, Q14 */
{
    int32_t q = v->wq0 + ((e >> 10) * v->wamt) / 127;
    return q < 0 ? 0 : q > 16384 ? 16384 : q;
}

/* crossfade: the table position (frames, Q14) at e0 and at e1; span_wave
 * moves between them across the sub-block, changing the pair of frames
 * exactly where the position crosses a frame */
DM_INLINE void wt_pair(struct voice *v, int32_t e0, int32_t e1)
{
    v->wt0 = wt_q(v, e0) * (int32_t)(v->wnf - 1);
    v->wt1 = wt_q(v, e1) * (int32_t)(v->wnf - 1);
}
/* Q16 step that plays an n-sample cycle at C-4 (261.626 Hz) */
static uint32_t c4_step(uint32_t n)
{
    const uint32_t c4 = 17146184;                 /* 261.626 Hz, Q16 */
    return (c4 / E.rate) * n + (c4 % E.rate) * n / E.rate;
}

/* Level (Q24) of a voice at envelope e, after Env>Amp: 127 = e, 0 = 1.0,
 * -127 = 1 - e, in between a mix.  In the release (aamt != 127) the level
 * at the note-off times a release gain going 1 -> 0: the release always
 * fades to silence, whatever the amount. */
DM_INLINE int32_t amp_level(const struct voice *v, int32_t e)
{
    int32_t a = v->aamt, d;
    uint32_t x;
    if (a == 127) return e;
    if (v->stage == ST_RELEASE)
        return (int32_t)((((uint32_t)v->rl0 >> 9) * ((uint32_t)v->rg >> 9)) >> 6);
    d = a > 0 ? ENV_ONE - e : e;                      /* how far below the top */
    if (a < 0) a = -a;
    if (d < 0) d = 0;
    x = (((uint32_t)d >> 7) * (uint32_t)a * 129u) >> 7;   /* d * a / 127 */
    return x >= ENV_ONE ? 0 : ENV_ONE - (int32_t)x;
}

DM_INLINE void enter_release(struct voice *v)      /* before stage = ST_RELEASE */
{
    if (v->aamt != 127 && v->stage != ST_RELEASE) {
        v->rl0 = amp_level(v, v->env);
        v->rg = ENV_ONE;
    }
}

static void fade(struct voice *v)
{
    if (v->stage == ST_OFF || v->stage == ST_FADE)
        return;
    if (v->aamt != 127) {                  /* from the level it sounds at */
        v->env = amp_level(v, v->env);
        v->aamt = 127;
    }
    v->stage = ST_FADE;
    v->env_inc = v->env / FADE_LEN + 1;
}

static void release(struct voice *v)
{
    if (E.env_off) { fade(v); return; }    /* test without envelope: short fade */
    if (v->stage != ST_OFF && v->stage != ST_FADE) {
        enter_release(v);
        v->stage = ST_RELEASE;
    }
    if (v->pst != ST_OFF)
        v->pst = ST_RELEASE;
    if (v->fst != ST_OFF)
        v->fst = ST_RELEASE;
}

/* ---------------------------------------------------------------- */
/* Granular voice: a grain plays g_size of the region from where it was
 * cut (around the head), at the note's pitch, under its window; up to
 * GR_MAX at a time.  Size, density, shape, spread, speed, randomness are
 * read when each grain starts: they follow the settings live. */

/* grain length in output frames: 2 ms .. 2 s, key follow shortens it on
 * high notes (127 = the same samples of the source on every note) */
static uint32_t grain_len(const struct voice *v)
{
    const struct sound_params *sp = v->sp;
    uint32_t n = mulq16(2 * E.rate, pow2_cents((int32_t)sp->g_size * 9417 / 100)) / 1000;
    if (sp->g_keyf) n = mulq16(n, pow2_cents(-v->gcents * (int32_t)sp->g_keyf / 127));
    if (n < 16) n = 16;
    if (n > (1u << 18)) n = 1u << 18;
    return n;
}

static uint32_t grain_ivl(const struct voice *v, uint32_t n)   /* frames between grains */
{
    const struct sound_params *sp = v->sp;
    int32_t ivl = (int32_t)(2 * n / (sp->g_dens ? sp->g_dens : 1));
    if (sp->g_jit) ivl += ivl * rnd_pm(sp->g_jit) / 100;
    return ivl < 1 ? 1 : (uint32_t)ivl;
}

/* start a grain: wait = frames of this sub-block before it, t0 = frames
 * of its window already gone (hot start) */
static void grain_start(struct voice *v, uint32_t wait, uint32_t t0)
{
    const struct sound_params *sp = v->sp;
    struct grain *g = 0, *gs = G[v - E.v];
    uint32_t len = v->len, n = grain_len(v), span, hp, st, sstep;
    int32_t h;
    int i, pan;
    for (i = 0; i < GR_MAX; i++) if (!gs[i].on) { g = &gs[i]; break; }
    if (!g) return;                                   /* all busy: skip this one */
    g->step = v->gstep;
    if (sp->detune) g->step = mulq16(g->step, pow2_cents(rnd_pm(sp->detune)));
    if (g->step > (1u << 20)) g->step = 1u << 20;
    if (!g->step) g->step = 1;
    sstep = g->step >> 8;
    if (!sstep) sstep = 1;
    if (len < 4) return;
    span = (n >> 8) * sstep + ((n & 255) * sstep >> 8) + 2;   /* source frames it reads */
    if (span >= len - 2) {                            /* longer than the region: shorter grain */
        n = (len - 4) / sstep * 256;
        if (n < 2) return;
        span = (n >> 8) * sstep + 2;
    }
    h = (int32_t)(len / 127 * sp->g_pos + len % 127 * sp->g_pos / 127) + v->hoff;
    hp = h < 0 ? 0 : (uint32_t)h >= len ? len - 1 : (uint32_t)h;
    if (sp->g_spread) {
        uint32_t r = len / 100 * sp->g_spread + len % 100 * sp->g_spread / 100;
        r = r ? rnd() % r : 0;
        hp = sp->g_speed < 0 ? (hp + len - r % len) % len : (hp + r) % len;
    }
    g->rev = sp->g_rev && (int32_t)(rnd() % 100) < sp->g_rev;
    st = v->base + hp;
    if (!g->rev) { if (hp + span >= len) st = v->base + len - 1 - span; }
    else         { if (hp < span) st = v->base + span; }
    g->pos = st;
    g->frac = 0;
    g->n = n;
    g->t = t0 < n ? t0 : 0;
    g->wait = wait;
    pan = sp->auto_pan ? auto_pan(sp->auto_pan, v->gcnt) : 64;
    v->gcnt++;
    g->gl = (int16_t)(sp->auto_pan ? ((int32_t)tab_pan_l[pan] * 32767 / tab_pan_l[64] > 32767 ? 32767
                                      : (int32_t)tab_pan_l[pan] * 32767 / tab_pan_l[64]) : 32767);
    g->gr = (int16_t)(sp->auto_pan ? ((int32_t)tab_pan_r[pan] * 32767 / tab_pan_r[64] > 32767 ? 32767
                                      : (int32_t)tab_pan_r[pan] * 32767 / tab_pan_r[64]) : 32767);
    if (sp->lvl_jit) {
        int32_t k = 100 - rnd_pct(sp->lvl_jit);
        g->gl = (int16_t)(g->gl * k / 100);
        g->gr = (int16_t)(g->gr * k / 100);
    }
    g->on = 1;
}

/* pitch envelope -> step: the sustain level is the note's own pitch */
static void pitch_now(struct voice *v)
{
    int32_t c = (((v->pe - v->psus) >> 10) * v->pcents) >> 14;
    v->pmul = c ? pow2_cents(c) : 0x10000;
    if (!v->gmode) {
        v->step = v->pmul == 0x10000 ? v->bstep : mulq16(v->bstep, v->pmul);
        if (!v->step) v->step = 1;
    }
}

#define ENV_NEAR (ENV_ONE >> 7)            /* ADR / cyclic: "reached the sustain level" */

/* filter envelope: as the pitch envelope (cyclic / ADR modes the same) */
DM_INLINE void fenv_advance(struct voice *v, uint32_t m)
{
    uint32_t k;
    int32_t d;
    switch (v->fst) {
    case ST_ATTACK:
        if (!v->finc) v->fe = ENV_ONE;
        else v->fe += v->finc * (int32_t)m;
        if (v->fe >= ENV_ONE) { v->fe = ENV_ONE; v->fst = ST_DECAY; }
        break;
    case ST_DECAY:
        k = v->fdk * m;
        v->fe = approach(v->fe, v->fsus, k > 32768 ? 32768 : k);
        d = v->fe - v->fsus;
        if (v->fmode != EM_ADSR && d < ENV_NEAR && d > -ENV_NEAR)
            v->fst = v->fmode == EM_CYCLIC ? ST_ATTACK : ST_RELEASE;
        else if (!d)
            v->fst = ST_SUSTAIN;
        break;
    case ST_RELEASE:
        k = v->frk * m;
        v->fe = approach(v->fe, 0, k > 32768 ? 32768 : k);
        if (!v->fe) v->fst = ST_OFF;
        break;
    }
}

DM_INLINE void penv_advance(struct voice *v, uint32_t m)
{
    uint32_t k;
    int32_t d;
    switch (v->pst) {
    case ST_ATTACK:
        if (!v->pinc) v->pe = ENV_ONE;
        else v->pe += v->pinc * (int32_t)m;
        if (v->pe >= ENV_ONE) { v->pe = ENV_ONE; v->pst = ST_DECAY; }
        break;
    case ST_DECAY:
        k = v->pdk * m;
        v->pe = approach(v->pe, v->psus, k > 32768 ? 32768 : k);
        d = v->pe - v->psus;
        if (v->pmode != EM_ADSR && d < ENV_NEAR && d > -ENV_NEAR)
            v->pst = v->pmode == EM_CYCLIC ? ST_ATTACK : ST_RELEASE;
        else if (!d)
            v->pst = ST_SUSTAIN;
        break;
    case ST_RELEASE:
        k = v->prk * m;
        v->pe = approach(v->pe, 0, k > 32768 ? 32768 : k);
        if (!v->pe) v->pst = ST_OFF;
        break;
    }
}

static int32_t vel_gain(int vel, int sens)
{
    int32_t one_minus = 16129 - vel * vel;
    return 32767 - ((one_minus * sens) / 127) * 32767 / 16129;
}

/* unison: what one of the note's voices adds (init_voice) */
struct uni { int32_t cents; int32_t gain; int8_t pan; uint8_t n, k; };
static void init_voice(struct voice *v, const struct kit_slot *ks, const struct dm_event *ev, int off,
                       const struct uni *u);

/* unison voice j of n: detune and pan spread evenly from one side to the
 * other, level / sqrt(n) (detuned voices add as power) */
static void uni_make(struct uni *u, int j, int n, const struct sound_params *tp)
{
    static const int16_t ugain[UNI_MAX + 1] = {
        32767, 32767, 23170, 18919, 16384, 14654, 13377, 12385, 11585, 10923, 10362 };
    int32_t x = n > 1 ? (2 * j - (n - 1)) * 1024 / (n - 1) : 0;   /* -1024..1024 */
    u->cents = x * tp->uni_detune / 1024;
    u->pan = (int8_t)(x * 40 / 1024);
    u->gain = ugain[n];
    u->n = (uint8_t)n;
    u->k = (uint8_t)j;
}

/* the voice's pan now: its own (auto pan) or the sample's, + unison offset */
DM_INLINE int voice_pan(const struct voice *v)
{
    int pan = (v->panv >= 0 ? v->panv : v->sp->pan & 127) + v->upan;
    return pan < 0 ? 0 : pan > 127 ? 127 : pan;
}

/* the frozen copy a note of ks plays instead of the sample (freeze on) */
DM_INLINE const struct sample *frozen(const struct kit_slot *ks)
{
    const struct sample *f = ks->p.freeze ? ks->fz : 0;
    return f && f->data && f->loaded ? f : 0;
}

static void start_voice(const struct dm_event *ev)
{
    const struct kit_slot *ks;
    const struct sound_params *tp;
    const struct sample *s;
    struct voice *v, *victim = 0;
    int i, j, n, lim, active = 0;

    if (ev->inst == ENG_PREVIEW) {        /* browser preview: its own slot */
        if (!E.pv) return;
        ks = E.pv;
    } else {
        if (!E.kit || ev->inst >= E.kit->size || ev->inst >= DM_KIT_CAP)
            return;
        ks = &E.kit->s[ev->inst];
    }
    tp = &ks->p;
    s = ks->smp;
    if (!frozen(ks) && (!s || !s->data || !s->loaded))
        return;
    /* unison: grains play it as voices (each its own cloud), the rest as
     * oscillators inside one voice (init_voice); frozen: in the copy; not
     * on a streamed sample; never more voices than the polyphony */
    n = tp->unison >= 2 && tp->mode == PM_GRAIN && !frozen(ks) && !s->sf
        ? (tp->unison > UNI_MAX ? UNI_MAX : tp->unison) : 1;
    lim = E.poly < E.cap ? E.poly : E.cap;   /* the CPU guard's cap */
    if (n > lim) n = lim;

    /* mono channel (tracker track): the new note ends the previous one
     * (not a chord's other notes: nocut) */
    if (ev->chan && !ev->nocut)
        for (i = 0; i < DM_MAX_VOICES; i++)
            if (E.v[i].stage != ST_OFF && E.v[i].chan == ev->chan)
                fade(&E.v[i]);

    /* choke group */
    if (tp->choke)
        for (i = 0; i < DM_MAX_VOICES; i++)
            if (E.v[i].stage != ST_OFF && E.v[i].choke == tp->choke)
                fade(&E.v[i]);

    /* polyphony limit: steal the oldest releasing voice, else the oldest,
     * until there is room for the new ones */
    for (;;) {
        active = 0;
        victim = 0;
        for (i = 0; i < DM_MAX_VOICES; i++) {
            struct voice *x = &E.v[i];
            if (x->stage == ST_OFF || x->stage == ST_FADE)
                continue;
            active++;
            if (!victim || (x->stage == ST_RELEASE) > (victim->stage == ST_RELEASE) ||
                ((x->stage == ST_RELEASE) == (victim->stage == ST_RELEASE) && x->age < victim->age))
                victim = x;
        }
        if (active + n <= lim || !victim)
            break;
        fade(victim);
    }

    for (j = 0; j < n; j++) {
        struct uni u;
        uni_make(&u, j, n, tp);
        /* a free voice, or the oldest fading one */
        v = 0;
        for (i = 0; i < DM_MAX_VOICES; i++)
            if (E.v[i].stage == ST_OFF) { v = &E.v[i]; break; }
        if (!v)
            for (i = 0; i < DM_MAX_VOICES; i++)
                if (!v || E.v[i].age < v->age) v = &E.v[i];
        init_voice(v, ks, ev, 0, n > 1 ? &u : 0);
    }
}

/* Set up voice v for note ev of kit sample ks.  off = freeze render
 * (engine_freeze_render): unity gain and centre (vol / pan / velocity
 * are applied when the frozen copy plays), no per-note randomness, no
 * meters, the sample itself even when a frozen copy exists. */
static void init_voice(struct voice *v, const struct kit_slot *ks, const struct dm_event *ev, int off,
                       const struct uni *u)
{
    const struct sound_params *tp = &ks->p;
    const struct sample *s = ks->smp, *fz = off ? 0 : frozen(ks);
    uint32_t total, st, en, ls, le;
    int pan;
    int32_t g, cents;

    drop_stream(v);
    memset(v, 0, sizeof *v);
    memset(G[v - E.v], 0, sizeof G[0]);
    v->smp = s;
    v->sp = tp;
    v->data = s->data;
    v->ch = s->channels;
    v->inst = ev->inst;
    v->pad = (uint8_t)(ev->inst % DM_PADS);
    v->chan = ev->chan;
    v->choke = tp->choke;
    v->reverse = tp->reverse;
    v->age = ++E.age;
    v->born = eng_now;
    v->panv = -1;
    v->pmul = 0x10000;
    v->emode = tp->env_mode;

    if (fz) {
        /* frozen: the copy already holds tune, region, reverse, chop-free
         * mode, filter, both envelopes' shape, wavetable / grains; only the
         * note's pitch, detune, level, pan and the release are applied */
        v->smp = fz;
        v->data = fz->data;
        v->ch = fz->channels;
        v->reverse = 0;
        v->emode = EM_ADSR;
        v->base = 0;
        v->len = fz->loaded;
        cents = ev->pitch * 100 + (tp->detune ? rnd_pm(tp->detune) : 0);
        v->step = mulq16(rate_ratio(fz->rate, E.rate), pow2_cents(cents));
        if (!v->step) v->step = 1;
        v->bstep = v->step;
        goto gain;
    }

    /* the note's pitch (cents from the sample's own); chop: the note picks
     * the slice instead (C-4 = the first, wrapping) */
    cents = (tp->tune + ev->pitch) * 100 + tp->fine;
    total = s->sf ? s->frames : s->loaded;
    st = ks->start < total ? ks->start : 0;
    en = ks->end && ks->end <= total ? ks->end : total;
    if (en <= st) { st = 0; en = total; }
    ls = ks->loop_start ? ks->loop_start : (s->has_loop ? s->loop_start : st);
    le = ks->loop_end ? ks->loop_end : (s->has_loop ? s->loop_end : en);
    if (ls < st) ls = st;
    if (le > en) le = en;
    if (tp->chop >= 2 && !PM_RAM_ONLY(tp->mode) && en - st >= tp->chop) {
        uint32_t len = en - st, nsl = tp->chop, k = (uint32_t)(((ev->pitch % (int)nsl) + (int)nsl) % (int)nsl);
        uint32_t a = st + len / nsl * k + len % nsl * k / nsl;
        uint32_t b = st + len / nsl * (k + 1) + len % nsl * (k + 1) / nsl;
        st = ls = a;
        en = le = b;
        cents = tp->tune * 100 + tp->fine;
    }
    if (tp->detune && tp->mode != PM_GRAIN && !off)  /* grains: each its own */
        cents += rnd_pm(tp->detune);
    if (u) cents += u->cents;                         /* unison spread */

    if (s->sf) {
        start_stream(v, s, st, en, ls, le, tp->mode == PM_LOOP);
        goto pitch;
    }
    v->base = st;
    v->len = en - st;
    v->loop = tp->mode == PM_LOOP && le > ls + 1;
    if (v->reverse) { v->lstart = en - le; v->lend = en - ls; }
    else            { v->lstart = ls - st; v->lend = le - st; }
    if (tp->mode == PM_GRAIN && en - st >= 64) {
        /* granular: the voice only holds the head and the envelope; the
         * grains do the reading (grain_start) */
        v->gmode = 1;
        v->reverse = 0;
        v->loop = 0;
        v->gcents = cents;
        v->gstep = mulq16(rate_ratio(s->rate, E.rate), pow2_cents(cents));
        v->hrate = (int32_t)rate_ratio(s->rate, E.rate);
        v->step = v->bstep = 0x10000;
        goto gain;
    }
    if (tp->mode == PM_WAVE && en - st >= 2) {
        /* wavetable: one frame of the region loops as a single cycle,
         * C-4 (261.626 Hz) at tune 0 whatever the frame size */
        uint32_t n = tp->wt_size ? 128u << (tp->wt_size - 1) : (s->wt_frame ? s->wt_frame : 2048);
        uint32_t pw = pow2_cents(cents);
        const struct wtable *t = ks->wt;
        if (n > en - st) n = en - st;
        v->wt = 1;
        v->xf = tp->wt_xfade;
        v->wamt = tp->env_pos;
        v->wq0 = (int32_t)tp->wt_pos * 16384 / 127;
        v->reverse = 0;
        v->loop = 0;
        if (t && t->smp == s && t->sdata == s->data) {   /* precalculated frames / mipmaps */
            int L = wt_level(t, mulq16(c4_step(t->n), pw));
            v->tab = t;
            v->data = t->lv[L];
            v->base = 0;
            v->wlen = t->len[L];
            v->wnf = t->nf;
        } else {
            v->base = st;
            v->wlen = n;
            v->wnf = (en - st) / n;
        }
        v->wbase = v->base;
        v->step = mulq16(c4_step(v->wlen), pw);
        if (!v->step) v->step = 1;
        v->bstep = v->step;
        if (u && u->n > 1)                   /* unison: free-running phases (supersaw);
                                              * freeze: spread the same way every time */
            v->pos = off ? (((u->k * 40503u) & 0xffff) * v->wlen) >> 16 : rnd() % v->wlen;
        goto gain;
    }

pitch:
    v->step = mulq16(rate_ratio(s->rate, E.rate), pow2_cents(cents));
    if (!v->step) v->step = 1;
    v->bstep = v->step;

gain:
    v->flt = fz ? FT_OFF : tp->filter;
    v->fch = v->ch == 1 && !v->gmode ? 1 : 2;           /* grains are panned: both channels */
    {   /* key follow (semitones of the note: ~8.63 eighth steps each) + velocity */
        int32_t fo = (cents / 100) * 863 * tp->flt_key / (100 * 127) + (int32_t)tp->flt_vel * (ev->vel - 64) / 8;
        v->fofs = (int16_t)(fo < -1016 ? -1016 : fo > 1016 ? 1016 : fo);
    }
    v->vg = vel_gain(ev->vel, tp->vel_sens);
    if (tp->lvl_jit && !v->gmode && !off)
        v->vg = v->vg * (100 - rnd_pct(tp->lvl_jit)) / 100;
    if (u && u->n > 1) v->vg = mulq15(v->vg, u->gain);
    if (tp->auto_pan && !off) {                       /* grains: each its own, the voice centred */
        static int16_t apv;                           /* unison: one auto pan for the note */
        if (!u || !u->k)
            apv = (int16_t)(v->gmode ? 64 : auto_pan(tp->auto_pan, E.apc[ev->inst % DM_KIT_CAP]++));
        v->panv = apv;
    }
    if (u) v->upan = u->pan;
    pan = voice_pan(v);
    g = mulq15(v->vg, tab_vol[tp->vol & 127]);
    v->gl = mulq15(g, tab_pan_l[pan]);
    v->gr = mulq15(g, tab_pan_r[pan]);
    if (off) {                                       /* unity: sample * 256 in the mix */
        v->vg = v->gl = v->gr = 32767;
        if (u && u->n > 1) {                         /* unison voice: its level and pan
                                                      * (centre = unity; level <= 1/sqrt2
                                                      * leaves room for the side) */
            int32_t l = (int32_t)tab_pan_l[pan] * u->gain / tab_pan_l[64];
            int32_t r = (int32_t)tab_pan_r[pan] * u->gain / tab_pan_r[64];
            v->gl = l > 32767 ? 32767 : l;
            v->gr = r > 32767 ? 32767 : r;
        }
    }
    v->tl = v->gl;                          /* targets as of now */
    v->tr = v->gr;
    v->sg = !off && tp->send & 127 ? tab_vol[tp->send & 127] : 0;
    v->sg2 = !off && tp->send2 & 127 ? tab_vol[tp->send2 & 127] : 0;
    v->pgen = E.pgen;

    {
        uint32_t ams = tab_time_ms[tp->attack], an = ams * (E.rate / 100) / 10;
        v->stage = ST_ATTACK;
        v->env = an ? 0 : ENV_ONE;
        v->env_inc = an ? (int32_t)(ENV_ONE / an) + 1 : 0;
        if (!an) v->stage = ST_DECAY;
        v->sus = (int32_t)tp->sustain << 17;          /* 127 -> ~1.0 */
        if (tp->sustain == 127) v->sus = ENV_ONE;
        v->dk = coef(tp->decay);
        v->rk = coef(tp->release);
        v->aamt = (int8_t)(tp->amp_env < -127 ? -127 : tp->amp_env);
        if (E.env_off || fz) {               /* test: full level at once, stays there;
                                              * frozen: the shape is in the copy */
            v->stage = ST_SUSTAIN;
            v->env = v->sus = ENV_ONE;
            v->aamt = 127;
        }
        if (v->wt) {                         /* first cycle: the frame of the envelope now */
            wt_select(v, v->env);
            v->wbase = v->wnext;
            if (v->xf) wt_pair(v, v->env, v->env);
        }
    }
    if (v->flt) {                            /* filter envelope; Env off (test): stays at 1 */
        uint32_t fn = tab_time_ms[tp->f_attack] * (E.rate / 100) / 10;
        v->fmode = tp->f_mode;
        v->fst = fn ? ST_ATTACK : ST_DECAY;
        v->fe = fn ? 0 : ENV_ONE;
        v->finc = fn ? (int32_t)(ENV_ONE / fn) + 1 : 0;
        v->fsus = tp->f_sustain == 127 ? ENV_ONE : (int32_t)tp->f_sustain << 17;
        v->fdk = coef(tp->f_decay);
        v->frk = coef(tp->f_release);
        if (E.env_off) { v->fst = ST_SUSTAIN; v->fe = v->fsus = ENV_ONE; }
    }
    if (tp->pe_depth && !fz) {               /* pitch envelope */
        uint32_t pn = tab_time_ms[tp->pe_attack] * (E.rate / 100) / 10;
        int32_t d = (int32_t)tp->pe_depth * 100;
        d = d * (127 - (int32_t)tp->pe_vel * (127 - ev->vel) / 127) / 127;
        v->pcents = d;
        v->pmode = tp->pe_mode;
        v->pst = pn ? ST_ATTACK : ST_DECAY;
        v->pe = pn ? 0 : ENV_ONE;
        v->pinc = pn ? (int32_t)(ENV_ONE / pn) + 1 : 0;
        v->psus = tp->pe_sustain == 127 ? ENV_ONE : (int32_t)tp->pe_sustain << 17;
        v->pdk = coef(tp->pe_decay);
        v->prk = coef(tp->pe_release);
        pitch_now(v);
    }
    if (v->gmode) {                          /* first grains: hot = full density at once */
        uint32_t n = grain_len(v), ivl = grain_ivl(v, n), k, cnt = tp->g_hot ? (n + ivl - 1) / ivl : 1;
        if (cnt > GR_MAX) cnt = GR_MAX;
        for (k = 0; k < cnt; k++)
            grain_start(v, 0, k * ivl);
        v->gwait = ivl;
    }
    /* an event with a length (tracker) ends there in every mode; without
     * one, one-shot plays to the end and gate / loop wait for a note-off */
    v->gate = ev->gate;
    if (tp->mode != PM_ONESHOT)
        v->held = ev->gate == 0;
    if (!off && ev->inst != ENG_PREVIEW)
        E.trig |= (uint8_t)(1 << v->pad);
    if (!u && tp->unison >= 2 && !fz && !v->gmode && !v->strm) {
        /* unison oscillators: spread in pitch and pan, level / sqrt(n);
         * wave: phases free (live) or spread the same way every time
         * (freeze) */
        struct uosc *o = UO[v - E.v];
        int j, nu = tp->unison > UNI_MAX ? UNI_MAX : tp->unison;
        for (j = 0; j < nu; j++, o++) {
            struct uni q;
            int pn;
            int32_t l, r;
            uni_make(&q, j, nu, tp);
            pn = 64 + q.pan;
            l = (int32_t)tab_pan_l[pn] * q.gain / tab_pan_l[64];
            r = (int32_t)tab_pan_r[pn] * q.gain / tab_pan_r[64];
            o->ul = l > 32767 ? 32767 : l;
            o->ur = r > 32767 ? 32767 : r;
            o->ratio = pow2_cents(q.cents);
            o->pos = v->pos;
            o->frac = v->frac;
            o->wbase = v->wbase;
            o->on = 1;
            if (v->wt && j)
                o->pos = off ? (((j * 40503u) & 0xffff) * v->wlen) >> 16 : rnd() % v->wlen;
        }
        v->nu = (uint8_t)nu;
        v->fch = 2;                          /* spread across the stereo field */
    }
}

/* ---------------------------------------------------------------- */
/* Rendering works in sub-blocks of up to SUB frames: the envelope and the
 * gate are advanced once per sub-block and the gain is ramped linearly
 * across it, so the per-frame loop (mixspan.h) only interpolates, scales
 * and accumulates. */
#define SUB 32                      /* 0.7 ms at 44.1 kHz (was 16: half the per-block work) */

/* Envelope after m more frames.  Attack and fade are linear (exact); decay
 * and release apply the one-pole step once with k*m (capped at 1), which
 * is close to (1-k)^m for the slow envelopes and reaches the target for
 * the fast ones. */
DM_INLINE void env_advance(struct voice *v, uint32_t m)
{
    uint32_t k;
    switch (v->stage) {
    case ST_ATTACK:
        if (!v->env_inc) v->env = ENV_ONE;               /* attack 0 (cyclic: back at the top) */
        else v->env += v->env_inc * (int32_t)m;
        if (v->env >= ENV_ONE) { v->env = ENV_ONE; v->stage = ST_DECAY; }
        break;
    case ST_DECAY:
        k = v->dk * m;
        v->env = approach(v->env, v->sus, k > 32768 ? 32768 : k);
        if (v->emode != EM_ADSR && v->env - v->sus < ENV_NEAR && v->env - v->sus > -ENV_NEAR) {
            if (v->emode == EM_CYCLIC) v->stage = ST_ATTACK;   /* cyclic / ADR */
            else { enter_release(v); v->stage = ST_RELEASE; }
            break;
        }
        if (v->env == v->sus) {
            v->stage = ST_SUSTAIN;
            if (!v->sus && v->aamt == 127) v->stage = ST_OFF;   /* silent for good */
        }
        break;
    case ST_RELEASE:
        k = v->rk * m;
        if (k > 32768) k = 32768;
        v->env = approach(v->env, 0, k);
        if (v->aamt != 127) {             /* the level fades on its own gain */
            v->rg = approach(v->rg, 0, k);
            if (v->rg < ENV_END) v->stage = ST_OFF;
        } else if (v->env < ENV_END) v->stage = ST_OFF;
        break;
    case ST_FADE:
        v->env -= v->env_inc * (int32_t)m;
        if (v->env <= 0) { v->env = 0; v->stage = ST_OFF; }
        break;
    }
}

/* Q31 gain (Q15 << 16) of a voice channel at envelope e */
DM_INLINE int32_t chan_gain(int32_t e, int32_t g)
{
    return (((e >> 9) * g) >> 15) << 16;
}

/* Generic per-frame path for what the fast span does not cover: reverse,
 * the frames next to the end, a loop wrap inside the sub-block.  Same
 * arithmetic as mixspan.h.  Returns 0 when the sample ended. */
DM_FAST1_CODE static int span_generic(struct voice *v, int32_t *mix, uint32_t m,
                        int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    const int16_t *d = v->data;
    uint32_t last = v->len - 1, i;
    for (i = 0; i < m; i++) {
        uint32_t idx, nx;
        int32_t f = (int32_t)(v->frac >> 1), l, r;
        if (!v->reverse) { idx = v->base + v->pos; nx = v->pos < last ? idx + 1 : idx; }
        else             { idx = v->base + last - v->pos; nx = v->pos < last ? idx - 1 : idx; }
        if (v->ch == 1) {
            l = r = mix_interp(d[idx], d[nx], f);
        } else {
            l = mix_interp(d[2 * idx], d[2 * nx], f);
            r = mix_interp(d[2 * idx + 1], d[2 * nx + 1], f);
        }
        gl += dgl;
        gr += dgr;
        mix[2 * i] += mix_gain(l, gl);
        mix[2 * i + 1] += mix_gain(r, gr);

        v->frac += v->step & 0xffff;
        v->pos += (v->step >> 16) + (v->frac >> 16);
        v->frac &= 0xffff;
        if (v->loop && v->stage != ST_RELEASE && v->stage != ST_FADE) {
            if (v->pos >= v->lend)
                v->pos = v->lstart + (v->pos - v->lend) % (v->lend - v->lstart);
        } else if (v->pos > last) {
            return 0;
        }
    }
    return 1;
}

/* Streamed voice: frame f of the play order (f < len), from the head or
 * the ring; a frame the service has not delivered yet reads as silence */
static const int16_t ss_zero[2];
DM_INLINE const int16_t *sframe(const struct voice *v, uint32_t f, int *miss)
{
    const struct dm_stream *d = v->ss;
    if (f < v->hlen) return v->data + (v->base + f) * v->ch;
    f -= v->hlen;
    if (!d || f >= d->wr) { *miss = 1; return ss_zero; }
    return d->ring + (f & d->mask) * v->ch;
}

DM_FAST1_CODE static int span_stream_generic(struct voice *v, int32_t *mix, uint32_t m,
                        int32_t gl, int32_t dgl, int32_t gr, int32_t dgr, int *miss)
{
    uint32_t last = v->len - 1, i;
    for (i = 0; i < m; i++) {
        const int16_t *a = sframe(v, v->pos, miss);
        const int16_t *b = v->pos < last ? sframe(v, v->pos + 1, miss) : a;
        int32_t f = (int32_t)(v->frac >> 1), l, r;
        if (v->ch == 1) {
            l = r = mix_interp(a[0], b[0], f);
        } else {
            l = mix_interp(a[0], b[0], f);
            r = mix_interp(a[1], b[1], f);
        }
        gl += dgl;
        gr += dgr;
        mix[2 * i] += mix_gain(l, gl);
        mix[2 * i + 1] += mix_gain(r, gr);
        v->frac += v->step & 0xffff;
        v->pos += (v->step >> 16) + (v->frac >> 16);
        v->frac &= 0xffff;
        if (v->pos > last)
            return 0;
    }
    return 1;
}

/* the span of a streamed voice: contiguous in the head or in the ring
 * (guard) -> the fast loop, else frame by frame.  span = offset of the last
 * frame read; it reads one more for the interpolation. */
DM_FAST1_CODE static int span_stream(struct voice *v, int32_t *mix, uint32_t m, uint32_t span,
                        int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    struct dm_stream *d = v->ss;
    uint32_t p0 = v->pos, need = p0 + span + 1, last = v->len - 1;
    const int16_t *src = 0;
    int alive = 1, miss = 0;
    if (need <= last && need >= p0) {
        if (need < v->hlen)
            src = pf_ptr(v->data, v->base + p0, span + 2, v->ch);
        else if (d && p0 >= v->hlen && need - v->hlen < d->wr && span + 1 < SS_GUARD)
            src = pf_ptr(d->ring, (p0 - v->hlen) & d->mask, span + 2, v->ch);
    }
    if (src) {
        uint32_t p = (v->step == 0x10000 && !v->frac ? (v->ch == 1 ? mix_span_mono_u : mix_span_stereo_u)
                                                     : (v->ch == 1 ? mix_span_mono : mix_span_stereo))
                     (src, v->frac, v->step, mix, m, gl, dgl, gr, dgr);
        v->pos += p >> 16;
        v->frac = p & 0xffff;
        if (v->pos > last) alive = 0;
    } else {
        alive = span_stream_generic(v, mix, m, gl, dgl, gr, dgr, &miss);
        ss_stats.slow++;
        if (miss) ss_stats.underruns++;
    }
    if (d && v->pos > v->hlen)
        d->rd = v->pos - v->hlen;         /* frames before pos are done */
    return alive;
}


/* m frames of one frame (d, n samples) looping: the fast loop up to the
 * frame's last sample, the wrap (last -> first) frame by frame.  At the
 * wrap the cycle goes on in dn (the next frame, or d itself): a frame
 * change happens only there, where the frames of a table meet (switching
 * mid-cycle jumps between different waveforms: PWM ~half the range).
 * Returns 1 if it wrapped (the caller's frame is now dn). */
DM_FAST1_CODE static int wave_run(const int16_t *d, const int16_t *dn, uint32_t n, int ch, uint32_t step,
                                 uint32_t *pp, uint32_t *pf, int32_t *mix, uint32_t m,
                                 int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    uint32_t pos = *pp, frac = *pf;
    int wrapped = 0;
    while (m) {
        uint32_t room = n - 1 - pos, k = 0;               /* pos < n */
        if (room) {                                        /* frames whose sample + next are inside */
            k = ((room << 16) - frac + step - 1) / step;
            if (k > m) k = m;
        }
        if (k) {
            uint32_t p = (ch == 1 ? mix_span_mono : mix_span_stereo)
                         (d + pos * ch, frac, step, mix, k, gl, dgl, gr, dgr);
            pos += p >> 16;
            frac = p & 0xffff;
            gl += dgl * (int32_t)k;
            gr += dgr * (int32_t)k;
            mix += 2 * k;
            m -= k;
        } else {
            const int16_t *nx = pos + 1 < n ? d + (pos + 1) * ch : dn;   /* last: next cycle's first */
            int32_t f = (int32_t)(frac >> 1), l, r;
            if (ch == 1) {
                l = r = mix_interp(d[pos], nx[0], f);
            } else {
                l = mix_interp(d[2 * pos], nx[0], f);
                r = mix_interp(d[2 * pos + 1], nx[1], f);
            }
            gl += dgl;
            gr += dgr;
            mix[0] += mix_gain(l, gl);
            mix[1] += mix_gain(r, gr);
            frac += step & 0xffff;
            pos += (step >> 16) + (frac >> 16);
            frac &= 0xffff;
            mix += 2;
            m--;
        }
        if (pos >= n) {                                    /* cycle done: the next frame */
            pos %= n;
            d = dn;
            wrapped = 1;
        }
    }
    *pp = pos;
    *pf = frac;
    return wrapped;
}

/* gain g (Q31) scaled by w (Q14, 0..16384) */
DM_INLINE int32_t gain_w(int32_t g, int32_t w)
{
    return ((g >> 16) * w) << 2;
}

/* Wavetable voice for m frames.  Without crossfade: the frame at wbase,
 * the one at wnext from the next cycle on.  With crossfade: the position
 * moves from wt0 to wt1; each piece between two frames i, i+1 mixes them
 * with weights 1 - t, t (gains ramped: two passes of the voice loop), a new
 * piece starts where the position crosses a frame. */
DM_FAST1_CODE static void span_wave(struct voice *v, int32_t *mix, uint32_t m,
                                   int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    const int16_t *a = v->data + v->wbase * v->ch;
    int32_t f0 = v->wt0, f1 = v->wt1, sl, top;
    uint32_t done = 0;
    if (!v->xf) {
        if (wave_run(a, v->data + v->wnext * v->ch, v->wlen, v->ch, v->step, &v->pos, &v->frac,
                     mix, m, gl, dgl, gr, dgr))
            v->wbase = v->wnext;
        return;
    }
    if (v->wnf < 2) {                                      /* one frame: nothing to mix */
        wave_run(a, a, v->wlen, v->ch, v->step, &v->pos, &v->frac, mix, m, gl, dgl, gr, dgr);
        return;
    }
    top = (int32_t)(v->wnf - 2);                           /* last pair */
    sl = (f1 - f0) / (int32_t)m;                           /* per frame */
    while (done < m) {
        int32_t fa = done ? f0 + sl * (int32_t)done : f0, fb, lo, i = fa >> 14, ta, tb;
        int32_t ga_l = gl + dgl * (int32_t)done, ga_r = gr + dgr * (int32_t)done, gb_l, gb_r;
        int32_t al, ar, bl, br, dal, dar, dbl, dbr;
        uint32_t end = m, k, pos, frac;
        const int16_t *pa, *pb;
        if (i > top) i = top;
        if (f1 < f0 && i > 0 && fa == i << 14) i--;        /* going down from a frame: the pair below */
        lo = i << 14;
        if (sl > 0 && f1 > lo + 16384) {                   /* crosses frame i + 1 */
            end = (uint32_t)((lo + 16384 - f0 + sl - 1) / sl);
            if (i == top) end = m;
        } else if (sl < 0 && f1 < lo) {                    /* crosses frame i */
            end = (uint32_t)((f0 - lo + (-sl) - 1) / (-sl));
            if (i == 0) end = m;
        }
        if (end <= done) end = done + 1;
        if (end > m) end = m;
        k = end - done;
        fb = end == m ? f1 : f0 + sl * (int32_t)end;
        ta = fa - lo; tb = fb - lo;
        ta = ta < 0 ? 0 : ta > 16384 ? 16384 : ta;
        tb = tb < 0 ? 0 : tb > 16384 ? 16384 : tb;
        gb_l = gl + dgl * (int32_t)end; gb_r = gr + dgr * (int32_t)end;
        al = gain_w(ga_l, 16384 - ta); ar = gain_w(ga_r, 16384 - ta);
        bl = gain_w(ga_l, ta);         br = gain_w(ga_r, ta);
        dal = gain_w(gb_l, 16384 - tb) - al; dar = gain_w(gb_r, 16384 - tb) - ar;
        dbl = gain_w(gb_l, tb) - bl;         dbr = gain_w(gb_r, tb) - br;
        if (k == SUB) { dal >>= 5; dar >>= 5; dbl >>= 5; dbr >>= 5; }
        else if (k > 1) { dal /= (int32_t)k; dar /= (int32_t)k; dbl /= (int32_t)k; dbr /= (int32_t)k; }
        pa = v->data + (v->base + (uint32_t)i * v->wlen) * v->ch;
        pb = pa + v->wlen * v->ch;
        if (ta < 16384 || tb < 16384) {                    /* frame i (skipped at weight 0) */
            pos = v->pos; frac = v->frac;
            wave_run(pa, pa, v->wlen, v->ch, v->step, &pos, &frac, mix, k, al, dal, ar, dar);
        }
        if (ta || tb) {                                    /* frame i + 1 */
            pos = v->pos; frac = v->frac;
            wave_run(pb, pb, v->wlen, v->ch, v->step, &pos, &frac, mix, k, bl, dbl, br, dbr);
        }
        v->pos = pos; v->frac = frac;
        mix += 2 * k;
        done = end;
    }
}

/* one sub-block step of a gain towards its target: a full-scale change
 * takes 64 sub-blocks (~23 ms), so moving a fader does not click */
#define GAIN_STEP (32768 / 32)     /* per SUB frames: full scale in ~23 ms */
DM_INLINE int32_t gain_toward(int32_t g, int32_t t)
{
    if (t > g + GAIN_STEP) return g + GAIN_STEP;
    if (t < g - GAIN_STEP) return g - GAIN_STEP;
    return t;
}

/* live volume / pan: targets from the sample's settings now (the kit and
 * the tables are in SDRAM: read before a prefetch copy starts) */
DM_FAST1_CODE static void voice_targets(struct voice *v)
{
    int32_t g;
    int pan;
    if (v->pgen == E.pgen) return;          /* no fader / setting moved since */
    v->pgen = E.pgen;
    pan = voice_pan(v);
    g = mulq15(v->vg, tab_vol[v->sp->vol & 127]);
    v->tl = mulq15(g, tab_pan_l[pan]);
    v->tr = mulq15(g, tab_pan_r[pan]);
    v->sg = v->sp->send & 127 ? tab_vol[v->sp->send & 127] : 0;
    v->sg2 = v->sp->send2 & 127 ? tab_vol[v->sp->send2 & 127] : 0;
}

/* ---------------------------------------------------------------- */
/* Resonant low-pass: state-variable filter, trapezoidal (TPT / Simper),
 * stable at any cutoff and resonance, integer only.  Per frame and
 * channel: 4 coefficient products (2 MULS each), states in 32 bits.
 * Cutoff 0..127 (20 Hz .. 18 kHz, flt_g) + envelope x amount, in 1/8
 * steps; coefficients once per sub-block.  The voice is rendered at unity
 * gain into E.ftmp, filtered (mono: one channel), then panned / scaled
 * into the mix with the usual gain ramps. */
extern const uint32_t flt_g[129];

DM_INLINE int32_t mulsh(int32_t x, int32_t c, int sh)   /* x * c >> sh, no 64-bit */
{
    return (x >> sh) * c + (((x & ((1 << sh) - 1)) * c) >> sh);
}

#define FLT_UNITY ((int32_t)32767 << 16)   /* render gain into ftmp: sample * 256 */

/* soft clip, unity slope at 0: u - u^3 / 3L^2 up to |u| = L = 2^ls, then
 * 2L/3 (full scale: SVF 2^21, ladder 2^23) */
DM_INLINE int32_t fsat(int32_t u, int ls)
{
    int32_t a = u >> (ls - 15), a2;
    if (a >= 32768) return (2 << ls) / 3;
    if (a <= -32768) return -((2 << ls) / 3);
    a2 = (a * a) >> 15;
    return u - (((a * a2) >> 15) * 10923 >> 15) * (1 << (ls - 15));
}

/* Analog-style 4-pole ladder (ladder / acid / warm): four TPT one-poles,
 * the feedback solved without delay for the linear part (y4 from the
 * stage states: Zavalishin), the ladder input u soft-clipped (resonance
 * saturates and self-oscillates without blowing up):
 *   S' = G (G (G s1 + s2) + s3) + s4           B = 1 / (1 + g), G = g B
 *   y4 = (G^4 xm + B S') / (1 + k G^4),  u = sat(xm - k y4)
 *   xm = x (1 + k cmp): cmp = how much of the bass the resonance keeps
 * Folded per call (1 - k G^4 D = D, D = 1 / (1 + k G^4)):
 *   u = sat(A x - KB S'),  A = (1 + k cmp) D,  KB = k D B
 * ladder: cmp 1/4, k to 4.5 (self-oscillates from reso ~113 on); acid:
 * output after 3 stages (18 dB), cmp 0.6, k to 3.9 (rings, does not
 * whistle), driven 2x harder; warm: cmp 1, k to 4.5.
 * Per frame: 5 split products (S', A x, KB S'), the clip (3) and 4 stages
 * (2 each, their fractions carried); 1.6 had 8 split products (28 MULS). */
#define LSTAGE(in, s, e) do { int32_t d_ = (in) - s, l_ = (d_ & 0x7fff) * G + e; \
        w = (d_ >> 15) * G + (l_ >> 15); e = l_ & 0x7fff; y = w + s; s = y + w; } while (0)

__attribute__((always_inline)) static inline void
ladder_ch(int32_t *o, uint32_t m, int32_t *st, int32_t G, int32_t A, int32_t KB, uint32_t *nzp, const int acid)
{
    int32_t s1 = st[0], s2 = st[1], s3 = st[2], s4 = st[3];
    int32_t e1 = 0, e2 = 0, e3 = 0, e4 = 0;   /* fractions carried (Q15): at low cutoffs a
                                                * stage moves < 1 unit per frame; without them
                                                * small signals never get through */
    uint32_t nz = *nzp;
    int32_t *end = o + 2 * m;
    for (; o < end; o += 2) {
        int32_t S, u, w, y;
        nz = nz * 1664525u + 1013904223u;          /* noise floor (~-100 dB): what starts a real
                                                    * ladder oscillating, and no dead band */
        S = mulsh(mulsh(mulsh(s1, G, 15) + s2, G, 15) + s3, G, 15) + s4;
        u = mulsh(*o, A, 12) + ((int32_t)nz >> 25) - mulsh(S, KB, 12);
        u = fsat(u, acid ? 23 : 24);               /* runs at sample * 256 (2^23 full scale) */
        LSTAGE(u, s1, e1);
        LSTAGE(y, s2, e2);
        LSTAGE(y, s3, e3);
        if (acid) *o = y >> 2;
        LSTAGE(y, s4, e4);
        if (!acid) *o = y >> 2;
    }
    st[0] = s1; st[1] = s2; st[2] = s3; st[3] = s4;
    *nzp = nz;
}
#undef LSTAGE

__attribute__((optimize("O2"), noinline))     /* SDRAM: on-chip SRAM0 is full; the loop
                                                * is small, it runs from the cache */
static void ladder_run(struct voice *v, int32_t *t, uint32_t m, uint32_t g24, int ty)
{
    int32_t B = (int32_t)((1u << 30) / ((((uint32_t)1 << 24) + g24) >> 9)), G, G4, k12, m12, D, A, KB;
    int ch;
    static uint32_t nz = 1;
    if (B > 32767) B = 32767;
    G = 32768 - B;
    G4 = (G * G) >> 15;
    G4 = (G4 * G4) >> 15;
    k12 = (int32_t)v->sp->reso * (ty == FT_ACID ? 15974 : 18432) / 127;   /* k Q12: 3.9 / 4.5 */
    m12 = 4096 + (k12 * (ty == FT_WARM ? 4096 : ty == FT_ACID ? 2458 : 1024) >> 12);
    D = (int32_t)((1u << 27) / (uint32_t)(4096 + ((k12 * G4) >> 15)));    /* 1 / (1 + k G^4), Q15 */
    if (D > 32767) D = 32767;
    A = (m12 * D) >> 15;                                                  /* Q12 */
    KB = (int32_t)(((k12 * D) >> 15) * B >> 15);                          /* Q12 */
    if (flt_ladder) {                          /* EMAC (fltemac.h): states at sample * 4096 */
        static uint32_t nzx = 0x2545f491;      /* xorshift32 */
        struct flt_lad k;
        int32_t kg = KB * G;                   /* Q27 */
        k.g = G << 16;
        k.ax = A << 16;                        /* A / 8, Q31 */
        k.c4 = -(KB << 12);                    /* KB / 128, Q31 */
        k.c3 = -(kg >> 3);
        kg = (kg >> 15) * G;
        k.c2 = -(kg >> 3);
        kg = (kg >> 15) * G;
        k.c1 = -(kg >> 3);
        for (ch = 0; ch < v->fch; ch++) {
            int32_t st[4] = { v->s1[ch], v->s2[ch], v->s3[ch], v->s4[ch] };
            flt_ladder(t + ch, m, st, &k, &nzx, ty == FT_ACID);
            v->s1[ch] = st[0]; v->s2[ch] = st[1]; v->s3[ch] = st[2]; v->s4[ch] = st[3];
        }
        return;
    }
    for (ch = 0; ch < v->fch; ch++) {
        int32_t st[4] = { v->s1[ch], v->s2[ch], v->s3[ch], v->s4[ch] };
        if (ty == FT_ACID) ladder_ch(t + ch, m, st, G, A, KB, &nz, 1);
        else ladder_ch(t + ch, m, st, G, A, KB, &nz, 0);
        v->s1[ch] = st[0]; v->s2[ch] = st[1]; v->s3[ch] = st[2]; v->s4[ch] = st[3];
    }
}

__attribute__((optimize("O2")))
DM_FAST1_CODE static void filter_mix(struct voice *v, const int32_t *t, int32_t *mix, uint32_t m,
                                    int32_t gl, int32_t dgl, int32_t gr, int32_t dgr, int32_t env)
{
    const struct sound_params *sp = v->sp;
    int32_t c = (int32_t)sp->cutoff * 8 + (((env >> 10) * sp->env_flt) >> 11) + v->fofs;
    uint32_t g24, i;
    int32_t k12, g12, kg, h, gm, ge = 0, ch, rnd;
    int ty = sp->filter ? sp->filter : v->flt;            /* type live, on / off at the note start */
    if (c < 0) c = 0;
    if (c > 1016) c = 1016;
    g24 = flt_g[c >> 3] + (((flt_g[(c >> 3) + 1] - flt_g[c >> 3]) * (uint32_t)(c & 7)) >> 3);
    if (FT_IS_LADDER(ty)) {
        ladder_run(v, (int32_t *)t, m, g24, ty);
        goto out;
    }
    /* k = 1/Q: 2 .. 0.06 (scream: .. 0.01, the clip holds it) */
    k12 = 8192 - (int32_t)sp->reso * (ty == FT_SCREAM ? 8150 : 7946) / 127;
    g12 = (int32_t)(g24 >> 12);
    kg = k12 + g12;
    h = (int32_t)((1u << 30) / ((((uint32_t)1 << 24) + (uint32_t)g12 * (uint32_t)kg) >> 9));
    if (h > 32767) h = 32767;                               /* 1 / (1 + g (g + k)), Q15 */
    if (flt_svf) {                                          /* EMAC (fltemac.h): states at sample * 1024 */
        struct flt_svf k;
        int fty = ty == FT_HPF ? FSVF_HPF : ty == FT_BPF ? FSVF_BPF : ty == FT_PEAK ? FSVF_PEAK
                : ty == FT_SCREAM ? FSVF_SCREAM : FSVF_LPF;
        k.ax = h << 14;                                     /* h / 4 */
        k.a2 = -(h << 14);
        k.a1 = -((h * kg) << 2);                            /* h (k + g) / 4: <= 1/2 */
        k.g4 = (int32_t)(g24 << 5);                         /* g / 4 */
        k.ob = fty == FSVF_PEAK ? 3 * (k12 << 15) : k12 << 15;   /* k / 16, 3k / 16 */
        for (ch = 0; ch < v->fch; ch++) {
            int32_t st[2] = { v->s1[ch], v->s2[ch] };
            flt_svf((int32_t *)t + ch, m, st, &k, fty);
            v->s1[ch] = st[0]; v->s2[ch] = st[1];
        }
        goto out;
    }
    if (g24 >= (1u << 23)) gm = (int32_t)(g24 >> 10);       /* g = gm / 2^(14 + ge) */
    else {
        while (ge < 10 && (g24 >> (10 - ge)) < 8192) ge++;
        gm = (int32_t)(g24 >> (10 - ge));
    }
    rnd = ge ? 1 << (ge - 1) : 0;
    for (ch = 0; ch < v->fch; ch++) {
        int32_t s1 = v->s1[ch], s2 = v->s2[ch];
        int32_t *o = (int32_t *)t + ch;                       /* in place: output over the input */
        for (i = 0; i < m; i++, o += 2) {
            int32_t x = *o >> 2, hp, w, bp, lp;
            hp = mulsh(x - mulsh(s1, kg, 12) - s2, h, 15);
            w = (mulsh(hp, gm, 14) + rnd) >> ge;
            bp = w + s1; s1 = w + bp;
            if (ty == FT_SCREAM) s1 = fsat(s1, 22);          /* resonance saturates */
            w = (mulsh(bp, gm, 14) + rnd) >> ge;
            lp = w + s2; s2 = w + lp;
            switch (ty) {                                     /* k * bp: unity gain at the centre */
            case FT_HPF:  *o = hp; break;
            case FT_BPF:  *o = mulsh(bp, k12, 12); break;
            case FT_PEAK: *o = x + 3 * mulsh(bp, k12, 12); break;   /* +12 dB at the cutoff */
            default:      *o = lp; break;
            }
        }
        v->s1[ch] = s1; v->s2[ch] = s2;
    }
out:
    if (v->gsh)                                               /* group of 3+: input was halved */
        for (i = 0; i < 2 * m; i++) ((int32_t *)t)[i] <<= 1;
    /* into the mix: output ~ sample * 64, gains as mix_gain: sample * g / 128 */
    if (flt_mix) {                                            /* EMAC */
        flt_mix(t, mix, m, v->fch == 2, gl, dgl, gr, dgr);
        return;
    }
    for (i = 0; i < m; i++) {
        int32_t l = t[2 * i], r = v->fch == 1 ? l : t[2 * i + 1];
        gl += dgl;
        gr += dgr;
        mix[2 * i] += mulsh(l, gl >> 16, 13);
        mix[2 * i + 1] += mulsh(r, gr >> 16, 13);
    }
}

/* grain window at frame t of n, Q14: shape 0 = flat (short ramps), else
 * up to the peak at shape % of the grain, then down */
DM_INLINE int32_t ratio14(uint32_t a, uint32_t b)
{
    while (b > 0x1ffff) { a >>= 1; b >>= 1; }
    return b ? (int32_t)((a << 14) / b) : 16384;
}
static int32_t grain_win(uint32_t t, uint32_t n, int shape)
{
    uint32_t p, r;
    if (t >= n) return 0;
    if (!shape) {
        r = n / 8 > 256 ? 256 : n / 8 + 1;
        p = t < n - t ? t : n - t;
        return p >= r ? 16384 : ratio14(p, r);
    }
    p = n / 100 * (uint32_t)shape + n % 100 * (uint32_t)shape / 100;
    r = n / 32 + 8;                                    /* shortest ramp: no click */
    if (r > n / 2) r = n / 2;
    if (p < r) p = r;
    if (p > n - r) p = n - r;
    return t < p ? ratio14(t, p) : ratio14(n - t, n - p);
}

/* gain g (Q31) x window w (Q14) x pan / level q (Q15) */
DM_INLINE int32_t gmul(int32_t g, int32_t w, int32_t q)
{
    return ((((g >> 16) * w) >> 14) * q >> 15) << 16;
}

/* Grain voice for m frames: new grains when due, every grain mixed under
 * its window (ramped per sub-block) and the voice gain, the head moved. */
DM_FAST1_CODE static void span_grain(struct voice *v, int32_t *mix, uint32_t m,
                                    int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    const struct sound_params *sp = v->sp;
    struct grain *gs = G[v - E.v];
    const int16_t *d = v->data;
    uint32_t lo = v->base, hi = v->base + v->len - 1, i;
    int32_t hs, acc, h;
    int ch = v->ch, shape = sp->g_shape;
    /* grains due in this sub-block */
    if (v->stage != ST_FADE)                          /* the release keeps the cloud going */
        while (v->gwait < m) {
            uint32_t at = v->gwait;
            grain_start(v, at, 0);
            v->gwait = at + grain_ivl(v, grain_len(v));
        }
    v->gwait = v->gwait >= m ? v->gwait - m : 0;
    for (i = 0; i < GR_MAX; i++) {
        struct grain *g = &gs[i];
        uint32_t s0, k, step, span;
        int32_t w0, w1, al, ar, bl, br;
        if (!g->on) continue;
        if (g->wait >= m) { g->wait -= m; continue; }
        s0 = g->wait;
        g->wait = 0;
        k = m - s0;
        if (k > g->n - g->t) k = g->n - g->t;
        step = v->pmul == 0x10000 ? g->step : mulq16(g->step, v->pmul);
        if (!step) step = 1;
        if (step > (1u << 22)) step = 1u << 22;
        span = (g->frac + k * step) >> 16;             /* frames moved; reads one more */
        if (!g->rev ? g->pos + span + 1 > hi : g->pos < lo + span + 1) {   /* would leave the region */
            g->on = 0;
            continue;
        }
        w0 = grain_win(g->t, g->n, shape);
        w1 = grain_win(g->t + k, g->n, shape);
        al = gmul(gl + dgl * (int32_t)s0, w0, g->gl);
        ar = gmul(gr + dgr * (int32_t)s0, w0, g->gr);
        bl = gmul(gl + dgl * (int32_t)(s0 + k), w1, g->gl);
        br = gmul(gr + dgr * (int32_t)(s0 + k), w1, g->gr);
        if (!g->rev) {
            uint32_t p = (ch == 1 ? mix_span_mono : mix_span_stereo)
                         (d + g->pos * ch, g->frac, step, mix + 2 * s0, k,
                          al, (bl - al) / (int32_t)k, ar, (br - ar) / (int32_t)k);
            g->pos += p >> 16;
            g->frac = p & 0xffff;
        } else {                                       /* backwards, frame by frame */
            int32_t *o = mix + 2 * s0, dl = (bl - al) / (int32_t)k, dr = (br - ar) / (int32_t)k;
            uint32_t j, pos = g->pos, frac = g->frac;
            for (j = 0; j < k; j++, o += 2) {
                int32_t f = (int32_t)(frac >> 1), l, r;
                if (ch == 1) l = r = mix_interp(d[pos], d[pos - 1], f);
                else {
                    l = mix_interp(d[2 * pos], d[2 * pos - 2], f);
                    r = mix_interp(d[2 * pos + 1], d[2 * pos - 1], f);
                }
                al += dl; ar += dr;
                o[0] += mix_gain(l, al);
                o[1] += mix_gain(r, ar);
                frac += step & 0xffff;
                pos -= (step >> 16) + (frac >> 16);
                frac &= 0xffff;
            }
            g->pos = pos;
            g->frac = frac;
        }
        g->t += k;
        if (g->t >= g->n) g->on = 0;
    }
    /* the head: g_speed x 0.05, back to the g_pos point past either end */
    hs = (int32_t)sp->g_speed * (v->hrate / 20);
    acc = (int32_t)v->hfrac + hs * (int32_t)m;
    v->hoff += acc >> 16;
    v->hfrac = (uint32_t)acc & 0xffff;
    h = (int32_t)(v->len / 127 * sp->g_pos + v->len % 127 * sp->g_pos / 127) + v->hoff;
    if (h < 0 || h >= (int32_t)v->len) { v->hoff = 0; v->hfrac = 0; }
}

static int32_t fz_ftmp[2 * 128];           /* E.ftmp of the freeze voice (UI task) */
/* effect send: the bus, and one voice's frames before they go to the mix and the bus */
static int32_t send_mix[2 * ENG_BLOCK] DM_SRAM1HI_BSS;
static int32_t send_tmp[2 * ENG_BLOCK] DM_SRAM1HI_BSS;

/* Q31 gain x Q15 factor (both < 1: no overflow) */
DM_INLINE int32_t uo_gain(int32_t g, int32_t u)
{
    return ((g >> 16) * u) * 2;
}

/* the voice's sample for m frames into dst at the given gains (ramps);
 * returns 0 when it ended */
DM_FAST1_CODE static int span_one(struct voice *v, int32_t *dst, uint32_t m, int looping,
                                 int32_t sgl, int32_t sdgl, int32_t sgr, int32_t sdgr)
{
    uint32_t last = v->len - 1;
    int alive = 1;
    if (v->wt) {
        span_wave(v, dst, m, sgl, sdgl, sgr, sdgr);
    } else if (v->gmode) {
        span_grain(v, dst, m, sgl, sdgl, sgr, sdgr);
    } else if (v->strm) {
        uint32_t span = (v->frac + (m - 1) * v->step) >> 16;
        alive = span_stream(v, dst, m, span, sgl, sdgl, sgr, sdgr);
    } else {
        /* fast span: forward, and every frame read (and the one after
         * it) before the sample end and before a loop end */
        uint32_t span = (v->frac + (m - 1) * v->step) >> 16;   /* last frame offset */
        uint32_t lim = looping && v->lend - 1 < last ? v->lend - 1 : last;
        if (!v->reverse && v->pos + span < lim) {
            const int16_t *d = pf_ptr(v->data, v->base + v->pos, span + 2, v->ch);
            uint32_t p = (v->step == 0x10000 && !v->frac
                          ? (v->ch == 1 ? mix_span_mono_u : mix_span_stereo_u)
                          : (v->ch == 1 ? mix_span_mono : mix_span_stereo))
                         (d, v->frac, v->step, dst, m, sgl, sdgl, sgr, sdgr);
            v->pos += p >> 16;
            v->frac = p & 0xffff;
            if (looping) {
                if (v->pos >= v->lend)
                    v->pos = v->lstart + (v->pos - v->lend) % (v->lend - v->lstart);
            } else if (v->pos > last) {
                alive = 0;
            }
        } else {
            alive = span_generic(v, dst, m, sgl, sdgl, sgr, sdgr);
        }
    }
    return alive;
}

static void grp_orphan(struct voice *v, int32_t *g, int32_t *mix, uint32_t rest, int32_t gl, int32_t gr, int32_t ef);

DM_FAST1_CODE static void render_voice(struct voice *v, int32_t *mix, uint32_t n)
{
    int32_t tl = v->tl, tr = v->tr, *gp = v->grp ? GB[v->gb] : 0;
    while (n && v->stage != ST_OFF) {
        uint32_t m = n < SUB ? n : SUB;
        int32_t e0, e1, gl, gr, dgl, dgr, ef, sgl, sdgl, sgr, sdgr, lv0;
        int32_t *dst = mix;
        int looping, fading, alive = 1;
        /* steady: sustain and the gains at their targets: nothing changes
         * frame to frame, so the whole rest of the block in one span (the
         * same result as in SUB pieces: the ramps are 0) */
        if (v->stage == ST_SUSTAIN && v->gl == tl && v->gr == tr && !v->gmode &&
            (v->pst == ST_OFF || v->pst == ST_SUSTAIN) && (v->fst == ST_OFF || v->fst == ST_SUSTAIN)) {
            m = n > 128 ? 128 : n;
            while (m > SUB && ((v->frac + (m - 1) * v->step) >> 16) + 2 >= SS_GUARD) m >>= 1;
        }

        if (v->gate && v->gate < m) m = v->gate;        /* note-off exactly on time */
        looping = v->loop && v->stage != ST_RELEASE && v->stage != ST_FADE;
        e0 = v->env;
        ef = v->fe;                                       /* the filter's own envelope */
        if (v->flt) fenv_advance(v, m);
        fading = v->stage == ST_FADE;
        lv0 = v->aamt != 127 ? amp_level(v, e0) : 0;     /* Env>Amp: the level now */
        if (v->wt && !fading && !v->xf) wt_select(v, e0);   /* a fade keeps its frame */
        if (v->pcents) { pitch_now(v); penv_advance(v, m); }
        env_advance(v, m);
        e1 = v->stage == ST_OFF ? 0 : v->env;           /* ends with a ramp to 0 */
        if (v->wt && v->xf) {
            if (!fading) wt_pair(v, e0, v->stage == ST_FADE || v->stage == ST_OFF ? e0 : v->env);
            else v->wt0 = v->wt1;
        }
        if (v->aamt != 127 && !fading) {                 /* Env>Amp: levels, ramp to 0 at the end */
            e0 = lv0;
            e1 = v->stage == ST_OFF ? 0 : amp_level(v, v->env);
        }
        if (v->gate && !(v->gate -= m))
            release(v);

        gl = chan_gain(e0, v->gl);
        gr = chan_gain(e0, v->gr);
        v->gl = gain_toward(v->gl, tl);                 /* ramps with the envelope */
        v->gr = gain_toward(v->gr, tr);
        dgl = chan_gain(e1, v->gl) - gl;
        dgr = chan_gain(e1, v->gr) - gr;
        if (!dgl && !dgr) ;                              /* steady */
        else if (m == SUB) { dgl >>= 5; dgr >>= 5; }   /* SUB = 32 */
        else               { dgl /= (int32_t)m; dgr /= (int32_t)m; }
        sgl = gl; sdgl = dgl; sgr = gr; sdgr = dgr;
        if (v->flt) {                                    /* unity gain into ftmp, then the filter */
            if (gp) dst = gp;                            /* a group: summed in its buffer */
            else {
                dst = v == &E.v[DM_MAX_VOICES] ? fz_ftmp : E.ftmp;   /* freeze: not shared with audio */
                memset(dst, 0, m * 2 * sizeof *dst);
            }
            sgl = sgr = FLT_UNITY >> v->gsh;
            sdgl = sdgr = 0;
        }

        if (v->nu) {                                     /* unison: each oscillator in turn */
            struct uosc *o = UO[v - E.v];
            uint32_t step0 = v->step, j;
            int32_t el = sgl + sdgl * (int32_t)m, er = sgr + sdgr * (int32_t)m;
            if (el < 0) el = 0;                          /* rounding of the ramps */
            if (er < 0) er = 0;
            alive = 0;
            for (j = 0; j < v->nu; j++, o++) {
                int32_t al, ar, dl, dr;
                if (!o->on) continue;
                v->pos = o->pos; v->frac = o->frac; v->wbase = o->wbase;
                v->step = mulq16(step0, o->ratio);
                if (!v->step) v->step = 1;
                al = uo_gain(sgl, o->ul); dl = uo_gain(el, o->ul) - al;
                ar = uo_gain(sgr, o->ur); dr = uo_gain(er, o->ur) - ar;
                dl /= (int32_t)m; dr /= (int32_t)m;      /* toward 0: never below 0 */
                if (span_one(v, dst, m, looping, al, dl, ar, dr)) alive = 1;
                else o->on = 0;
                o->pos = v->pos; o->frac = v->frac; o->wbase = v->wbase;
            }
            o = UO[v - E.v];
            v->step = step0; v->pos = o->pos; v->frac = o->frac; v->wbase = o->wbase;
        } else {
            alive = span_one(v, dst, m, looping, sgl, sdgl, sgr, sdgr);
        }
        if (v->flt && v->grp != 1)                       /* a member: its leader filters */
            filter_mix(v, dst, mix, m, gl, dgl, gr, dgr, ef);

        if (!alive) {
            if (v->grp == 2) grp_orphan(v, gp + 2 * m, mix + 2 * m, n - m, gl + dgl * (int32_t)m,
                                        gr + dgr * (int32_t)m, ef);
            v->stage = ST_OFF;
            break;
        }
        mix += 2 * m;
        if (gp) gp += 2 * m;
        n -= m;
    }
}

/* soft clipper: linear up to 0.7 FS, then smoothly towards FS */
#define KNEE   ((ENG_FS / 10) * 7)
DM_INLINE int32_t softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x;
    uint32_t r = ENG_FS - KNEE, d, dd, rr, f;
    if (a <= KNEE)
        return x;
    E.clips++;
    d = (uint32_t)(a - KNEE);
    if (d > 16 * r) d = 16 * r;
    dd = d >> 8;
    rr = r >> 8;
    f = dd * 16383u / (dd + rr);                       /* d / (d + r), Q14 */
    a = KNEE + (int32_t)(((r >> 4) * f) >> 10);
    return x < 0 ? -a : a;
}

static void apply_cmds(void)
{
    while (E.qt != E.qh) {
        struct cmd *c = &E.q[E.qt % CMDQ];
        int i;
        switch (c->type) {
        case C_TRIG: {
            struct dm_event ev = { c->a, 100, 0, 0, 0, 0 };
            ev.vel = (uint8_t)((uintptr_t)c->p & 127);
            ev.pitch = c->c;
            start_voice(&ev);
            break;
        }
        case C_TRIGEV: {                    /* with a length and a mono channel */
            struct dm_event ev = { c->a, 100, 0, 0, 0, 0 };
            ev.vel = (uint8_t)((uintptr_t)c->p & 127);
            ev.pitch = c->c;
            ev.gate = c->gate;
            ev.chan = c->b & 0x7f;
            ev.nocut = c->b >> 7;
            start_voice(&ev);
            break;
        }
        case C_OFF:
            for (i = 0; i < DM_MAX_VOICES; i++)
                if (E.v[i].inst == c->a && E.v[i].held) release(&E.v[i]);
            break;
        case C_MASTER: E.master = tab_vol[c->a & 127]; break;
        case C_POLY:   E.poly = c->a; break;
        case C_FADEALL:                    /* every voice out in FADE_LEN frames, no click */
            for (i = 0; i < DM_MAX_VOICES; i++) fade(&E.v[i]);
            break;
        case C_KILL:
            for (i = 0; i < DM_MAX_VOICES; i++) { E.v[i].stage = ST_OFF; drop_stream(&E.v[i]); }
            break;
        case C_PREVIEW:                    /* the preview's voices stop, new slot */
            for (i = 0; i < DM_MAX_VOICES; i++)
                if (E.v[i].inst == ENG_PREVIEW && E.v[i].stage != ST_OFF) {
                    E.v[i].stage = ST_OFF;
                    drop_stream(&E.v[i]);
                }
            E.pv = (const struct kit_slot *)c->p;
            break;
        case C_KILLSMP:
            for (i = 0; i < DM_MAX_VOICES; i++)
                if ((const void *)E.v[i].smp == c->p || E.v[i].tab == c->p) {   /* sample or wavetable */
                    E.v[i].stage = ST_OFF;
                    drop_stream(&E.v[i]);
                }
            break;
        }
        E.qt++;
    }
}

/* events of the block, kept in time order */
static void collect(void *ctx, uint32_t off, const struct dm_event *ev)
{
    int i;
    (void)ctx;
    if (E.nev >= ENG_PEND)
        return;
    i = E.nev++;
    while (i > 0 && E.evs[i - 1].off > off) {
        E.evs[i] = E.evs[i - 1];
        i--;
    }
    E.evs[i].off = off;
    E.evs[i].ev = *ev;
}


/* Where the fast loop of voice v will read in the next n frames, as one
 * window to prefetch; 0 = none (reverse, straddling head and ring, ...) */
DM_FAST1_CODE static int pf_plan(const struct voice *v, uint32_t n, struct pfwin *w, int16_t *buf)
{
    uint32_t span = (v->frac + (n - 1) * v->step) >> 16, cnt = span + 2, idx;
    const int16_t *base;
    if (v->reverse || v->stage == ST_OFF || v->wt || v->gmode) return 0;
    if (!v->strm) {
        base = v->data;
        idx = v->base + v->pos;
        if (v->pos >= v->len) return 0;
        if (cnt > v->len - v->pos) cnt = v->len - v->pos;
    } else {
        const struct dm_stream *d = v->ss;
        if (v->pos + cnt <= v->hlen) {
            base = v->data;
            idx = v->base + v->pos;
        } else if (d && v->pos >= v->hlen && v->pos + cnt - v->hlen <= d->wr) {
            base = d->ring;
            idx = (v->pos - v->hlen) & d->mask;
            if (idx + cnt > d->mask + 1 + SS_GUARD) cnt = d->mask + 1 + SS_GUARD - idx;
        } else {
            return 0;
        }
    }
    if (cnt * v->ch * 2 + 4 > E.pf_cap) cnt = (E.pf_cap - 4) / (v->ch * 2u);
    if (cnt < 2) return 0;
    w->src = base;
    w->lo = idx;
    w->n = cnt;
    w->view = (const int16_t *)E.pf_start(buf, base + idx * v->ch, cnt * v->ch * 2u);
    return 1;
}

/* one voice into the mix and, if it sends, into the send bus too (post
 * volume / pan: its frames once more, x the send level) */
DM_FAST1_CODE static void voice_out(struct voice *v, int32_t *mix, uint32_t n)
{
    int md = E.send_mode;
    int32_t ga = v->sg, gb = v->sg2, g = md == 2 ? gb : ga, *t = send_tmp, *sm;
    uint32_t i;
    if (v->grp == 1 || !E.smix || md == 4 || (md == 3 ? !(ga | gb) : !g)) {   /* member: nothing to mix */
        render_voice(v, mix, n);
        return;
    }
    sm = E.smix + (mix - E.mix);
    memset(t, 0, n * 2 * sizeof *t);
    render_voice(v, t, n);
    if (md == 3) {                        /* L = mono x reverb send, R = mono x delay send */
        for (i = 0; i < 2 * n; i += 2) {
            int32_t m = (t[i] >> 1) + (t[i + 1] >> 1);
            mix[i] += t[i];
            mix[i + 1] += t[i + 1];
            sm[i] += mulq15(m, ga);
            sm[i + 1] += mulq15(m, gb);
        }
    } else {
        for (i = 0; i < 2 * n; i++) {
            mix[i] += t[i];
            sm[i] += mulq15(t[i], g);
        }
    }
    E.nsend++;
}

/* the voices of one segment, each one's frames copied into SRAM (DMA)
 * while the one before is mixed */
DM_FAST1_CODE static void render_segment_pf(int32_t *mix, uint32_t n)
{
    struct pfwin w[2];
    int ok[2] = { 0, 0 }, list[DM_MAX_VOICES], nl = 0, i, cur = 0, k;
    for (k = 0; k < DM_MAX_VOICES; k++)
        if (E.v[k].stage != ST_OFF) list[nl++] = k;
    if (nl) ok[0] = pf_plan(&E.v[list[0]], n, &w[0], E.pf_buf[0]);
    for (i = 0; i < nl; i++) {
        if (ok[cur] && E.pf_wait()) {           /* DMA failed: no more prefetch */
            ok[cur] = 0;
            E.pf_on = 0;
            E.pf_err++;
        }
        voice_targets(&E.v[list[i]]);           /* SDRAM reads while no copy runs */
        ok[cur ^ 1] = i + 1 < nl && E.pf_on ? pf_plan(&E.v[list[i + 1]], n, &w[cur ^ 1], E.pf_buf[cur ^ 1]) : 0;
        E.cw = ok[cur] ? &w[cur] : 0;
        voice_out(&E.v[list[i]], mix, n);
        E.cw = 0;
        cur ^= 1;
    }
    if (ok[cur]) E.pf_wait();                   /* never leave a copy running */
}

/* ---------------------------------------------------------------- */
/* Paraphonic filter.  The notes of a chord (tracker channel, same sound,
 * started on the same frame with the same velocity and pan) have the same
 * envelopes, so their unity-gain signals are summed into one buffer and
 * filtered once by the group's leader (its last voice in render order)
 * with the leader's cutoff (key follow: the leader's note), then scaled by
 * the shared envelope and pan as one voice.  Linear filters (lpf, bpf,
 * hpf, peak) sound the same as one filter per note; the saturating ones
 * (ladder, acid, warm, scream) saturate the chord as a whole, as an analog
 * paraphonic synth.  3+ notes go in at half level (out doubled), so the
 * drive is about that of one note.  A note whose envelope parts from the
 * others (stolen, cut by the CPU guard) leaves the group with an empty
 * filter; the group's state stays with the leader. */
static int grp_ok(const struct voice *v)
{
    return v->stage != ST_OFF && v->flt && v->chan && !v->nu && !v->gmode;
}

static int grp_same(const struct voice *a, const struct voice *b)
{
    return a->sp == b->sp && a->chan == b->chan && a->born == b->born && a->fch == b->fch &&
           a->flt == b->flt && a->vg == b->vg && a->panv == b->panv && a->stage == b->stage &&
           a->env == b->env && a->fe == b->fe && a->gl == b->gl && a->gr == b->gr &&
           a->gate == b->gate && a->tl == b->tl && a->tr == b->tr;
}

static void flt_state(struct voice *to, struct voice *from, int add)
{
    int ch;
    for (ch = 0; ch < 2; ch++) {
        if (add) {                          /* a joining note: its state into the group's */
            to->s1[ch] += from->s1[ch]; to->s2[ch] += from->s2[ch];
            to->s3[ch] += from->s3[ch]; to->s4[ch] += from->s4[ch];
            from->s1[ch] = from->s2[ch] = from->s3[ch] = from->s4[ch] = 0;
        } else {
            to->s1[ch] = from->s1[ch]; to->s2[ch] = from->s2[ch];
            to->s3[ch] = from->s3[ch]; to->s4[ch] = from->s4[ch];
        }
    }
}

__attribute__((noinline))                  /* SDRAM: once per segment */
static void form_groups(uint32_t n)
{
    uint8_t pg[DM_MAX_VOICES], pl[DM_MAX_VOICES], ps[DM_MAX_VOICES];
    int i, j, g = 0, nf = 0, cnt;
    for (i = 0; i < DM_MAX_VOICES; i++) {
        struct voice *v = &E.v[i];
        pg[i] = v->grp; pl[i] = v->glead; ps[i] = v->gsh;
        v->grp = 0;
        v->gsh = 0;
        nf += grp_ok(v);
    }
    eng_groups = 0;
    if (nf < 2) return;
    for (i = DM_MAX_VOICES - 1; i > 0 && g < GRP_MAX; i--) {
        struct voice *L = &E.v[i];
        if (L->grp || !grp_ok(L)) continue;
        for (cnt = 0, j = i - 1; j >= 0; j--) {
            struct voice *m = &E.v[j];
            if (m->grp || !grp_ok(m) || !grp_same(m, L)) continue;
            if (!cnt) {                                     /* L leads */
                L->grp = 2;
                L->gb = (uint8_t)g;
                if (pg[i] == 2) L->gsh = ps[i];             /* as it was */
                else if (pg[i] == 1 && pl[i] != i) {        /* its leader left: the state comes over */
                    struct voice *P = &E.v[pl[i]];
                    if (P->born == L->born && P->sp == L->sp && P->chan == L->chan) {
                        flt_state(L, P, 0);
                        L->gsh = P->gsh ? P->gsh : ps[pl[i]];
                    }
                }
            }
            if (!(pg[j] == 1 && pl[j] == i)) flt_state(L, m, 1);   /* joins */
            m->grp = 1;
            m->gb = (uint8_t)g;
            m->glead = (uint8_t)i;
            cnt++;
        }
        if (!cnt) continue;
        if (pg[i] != 2 && !(pg[i] == 1 && pl[i] != i)) L->gsh = cnt >= 2;   /* a new group */
        for (j = 0; j < i; j++)
            if (E.v[j].grp == 1 && E.v[j].gb == g) E.v[j].gsh = L->gsh;
        memset(GB[g], 0, n * 2 * sizeof(int32_t));
        g++;
    }
    eng_groups = g;
}

/* the leader's sample ended inside the segment: the members' frames still
 * in the buffer are filtered (its gains of then), and another member takes
 * the filter state and leads */
__attribute__((noinline))
static void grp_orphan(struct voice *v, int32_t *g, int32_t *mix, uint32_t rest, int32_t gl, int32_t gr, int32_t ef)
{
    int i;
    if (rest) filter_mix(v, g, mix, rest, gl, 0, gr, 0, ef);
    for (i = DM_MAX_VOICES - 1; i >= 0; i--) {
        struct voice *m = &E.v[i];
        if (m->grp == 1 && m->glead == (uint8_t)(v - E.v) && m->stage != ST_OFF) {
            flt_state(m, v, 0);
            m->grp = 2;
            break;
        }
    }
}

int engine_filter_groups(void)
{
    return eng_groups;
}

DM_FAST1_CODE static void render_block(int32_t *out, int32_t *sout, uint32_t frames)
{
    uint32_t pos = 0, i, clk0 = eng_clk;
    int e = 0, k, nv = 0;

    eng_clk += frames;
    eng_now = clk0;
    apply_cmds();
    E.nev = 0;
    if (E.src)
        E.src(E.src_ctx, frames, collect, 0);
    if (!E.nev) {                         /* nothing sounds and nothing starts: silence, no mixing */
        for (k = 0; k < DM_MAX_VOICES && E.v[k].stage == ST_OFF; k++)
            drop_stream(&E.v[k]);
        if (k == DM_MAX_VOICES) {
            memset(out, 0, frames * 2 * sizeof(int32_t));
            if (sout) memset(sout, 0, frames * 2 * sizeof(int32_t));
            E.nvoices = 0;
            return;
        }
    }
    memset(E.mix, 0, frames * 2 * sizeof(int32_t));
    E.smix = sout ? send_mix : 0;
    E.nsend = 0;
    if (sout) memset(send_mix, 0, frames * 2 * sizeof(int32_t));
    while (pos < frames) {
        uint32_t end = e < E.nev ? E.evs[e].off : frames;
        if (end > frames) end = frames;
        if (end > pos + GRP_N) end = pos + GRP_N;     /* the group buffers' size */
        if (end > pos) {
            form_groups(end - pos);
            if (E.pf_on) render_segment_pf(E.mix + 2 * pos, end - pos);
            else
                for (k = 0; k < DM_MAX_VOICES; k++)
                    if (E.v[k].stage != ST_OFF) {
                        voice_targets(&E.v[k]);
                        voice_out(&E.v[k], E.mix + 2 * pos, end - pos);
                    }
            pos = end;
        }
        eng_now = clk0 + pos;                     /* a chord's notes: the same start */
        while (e < E.nev && E.evs[e].off <= pos)
            start_voice(&E.evs[e++].ev);
    }
    for (i = 0; i < 2 * frames; i += 2) {
        int32_t l = softclip(mulq15(E.mix[i], E.master));
        int32_t r = softclip(mulq15(E.mix[i + 1], E.master));
        out[i] = l;
        out[i + 1] = r;
    }
    if (sout && E.send_mode == 4) {       /* insert: everything to the effect, nothing dry */
        memcpy(sout, out, frames * 2 * sizeof(int32_t));
        memset(out, 0, frames * 2 * sizeof(int32_t));
    } else if (sout) {                    /* send bus: after the master, clipped hard */
        if (!E.nsend)
            memset(sout, 0, frames * 2 * sizeof(int32_t));
        else
            for (i = 0; i < 2 * frames; i++) {
                int32_t x = mulq15(send_mix[i], E.master);
                sout[i] = x > ENG_FS ? ENG_FS : x < -ENG_FS ? -ENG_FS : x;
            }
    }
    E.smix = 0;
    for (k = 0; k < DM_MAX_VOICES; k++) {
        nv += E.v[k].stage != ST_OFF;
        if (E.v[k].stage == ST_OFF) drop_stream(&E.v[k]);
    }
    E.nvoices = (uint8_t)nv;
}

/* ---------------------------------------------------------------- */
/* CPU guard.  The audio task runs above everything else: when rendering
 * takes longer than real time it never sleeps and the whole unit freezes
 * (ladder filters on many voices did).  The output queue holds 512 frames
 * ahead, so a short peak (a chord change: the old chord fading while the
 * new one starts) is absorbed: the time over real time is counted as debt
 * and paid back by lighter calls.  The costliest sounding voice fades out
 * and the polyphony is capped one below what sounded when the debt passes
 * DEBT_BLK calls' worth and still grows, or the load averaged over ~16
 * calls passes LOAD_HI % (the other tasks need the rest) and this call is
 * heavy too.  After LOAD_CALM calls under LOAD_LO % the cap goes back up
 * one voice at a time. */
#define LOAD_HI   88
#define LOAD_LO   70
#define LOAD_CALM 64               /* calls (64 frames: ~0.1 s) */
#define DEBT_BLK  3                /* calls' worth (192 of the 512 frames queued) */
#define SHED_COOL 8                /* calls after a shed: its fade, the average moving */

static int voice_cost(const struct voice *v)
{
    int ty = v->sp->filter ? v->sp->filter : v->flt, c = 2;
    if (v->flt && v->grp != 1) c += FT_IS_LADDER(ty) ? 6 : 2;   /* a group member: no filter */
    if (v->sp->mode == PM_GRAIN || v->sp->mode == PM_WAVE) c += 2;
    return c * (v->fch ? v->fch : 1) + (v->stage == ST_RELEASE);
}

__attribute__((noinline))                  /* SDRAM (I-cache): SRAM0 is nearly full */
static void cpu_guard(uint32_t dt, uint32_t frames)
{
    uint32_t budget = frames * 1000000u / E.rate + 1;
    struct voice *victim = 0;
    int i, active = 0, vc = 0, c, pct;
    static uint32_t debt;                    /* us behind real time */
    if (dt > budget * 4) dt = budget * 4;
    pct = (int)(dt * 100 / budget);
    E.load += (pct * 16 - E.load) / 16;      /* Q4, ~16 calls */
    debt = debt + dt > budget ? debt + dt - budget : 0;
    if (debt > 8 * budget) debt = 8 * budget;
    if (!(debt > DEBT_BLK * budget && pct > 100) && !(E.load > LOAD_HI * 16 && pct > LOAD_HI)) {
        if (E.cool) E.cool--;
        if (pct >= LOAD_LO) E.calm = 0;
        else if (E.cap < E.poly && ++E.calm >= LOAD_CALM) { E.cap++; E.calm = 0; }
        return;
    }
    E.calm = 0;
    if (E.cool) { E.cool--; return; }       /* the last one is still fading out */
    for (i = 0; i < DM_MAX_VOICES; i++) {
        struct voice *x = &E.v[i];
        if (x->stage == ST_OFF || x->stage == ST_FADE) continue;
        active++;
        c = voice_cost(x);
        if (!victim || c > vc || (c == vc && x->age < victim->age)) { victim = x; vc = c; }
    }
    if (!victim) return;
    fade(victim);
    E.cap = active > 1 ? active - 1 : 1;
    E.cool = SHED_COOL;
    E.shed++;
}

void engine_set_clock(engine_clock_fn fn)
{
    E.clock = fn;
}

DM_FAST1_CODE void engine_render_send(int32_t *lr, int32_t *send, uint32_t frames)
{
    uint32_t t0 = E.clock ? E.clock() : 0, all = frames;
    while (frames) {
        uint32_t n = frames > ENG_BLOCK ? ENG_BLOCK : frames;
        render_block(lr, send, n);
        lr += 2 * n;
        if (send) send += 2 * n;
        frames -= n;
    }
    if (E.clock) cpu_guard(E.clock() - t0, all);
}

void engine_render(int32_t *lr, uint32_t frames)
{
    engine_render_send(lr, 0, frames);
}

/* ---------------------------------------------------------------- */
void engine_init(uint32_t rate)
{
    memset(&E, 0, sizeof E);
    E.rate = rate;
    E.poly = DM_DEF_POLY;
    E.cap = DM_MAX_VOICES;
    E.master = tab_vol[100];
    E.send_mode = 1;
    E.env_off = 1;                          /* default: no envelopes (projects say otherwise) */
    E.rng = 0x2545f491;
    memset(G, 0, sizeof G);
}

uint32_t engine_grain_ms10(int k)             /* grain size setting k -> tenths of ms */
{
    return mulq16(20, pow2_cents(k * 9417 / 100));
}

void engine_set_kit(struct kit *k)   { E.kit = k; }
void engine_set_source(engine_src_fn fn, void *ctx) { E.src_ctx = ctx; E.src = fn; }
void engine_set_running(int on)       { E.running = on; }

static void post_g(uint8_t type, uint8_t a, uint8_t b, int8_t c, const void *p, uint32_t gate)
{
    struct cmd *q;
    while (E.qh - E.qt >= CMDQ) {
        if (!E.running) { apply_cmds(); break; }
        dm_sleep_ms(1);
    }
    q = &E.q[E.qh % CMDQ];
    q->type = type; q->a = a; q->b = b; q->c = c; q->p = p; q->gate = gate;
    __asm volatile ("" ::: "memory");
    E.qh++;
}

static void post(uint8_t type, uint8_t a, uint8_t b, int8_t c, const void *p)
{
    post_g(type, a, b, c, p, 0);
}

void engine_trigger(int inst, int vel, int pitch)
{
    post(C_TRIG, (uint8_t)inst, 0, (int8_t)pitch, (const void *)(uintptr_t)(vel & 127));
}
void engine_trigger_gate(int inst, int vel, int pitch, uint32_t gate, int chan)
{
    post_g(C_TRIGEV, (uint8_t)inst, (uint8_t)chan, (int8_t)pitch, (const void *)(uintptr_t)(vel & 127), gate);
}
void engine_note_off(int inst)  { post(C_OFF, (uint8_t)inst, 0, 0, 0); }
void engine_set_master(int v)   { post(C_MASTER, (uint8_t)v, 0, 0, 0); }
void engine_set_poly(int n)
{
    if (n < 1) n = 1;
    if (n > DM_MAX_POLY) n = DM_MAX_POLY;
    post(C_POLY, (uint8_t)n, 0, 0, 0);
}
void engine_kill_all(void)      { post(C_KILL, 0, 0, 0, 0); engine_sync(); }
void engine_fade_all(void)      { post(C_FADEALL, 0, 0, 0, 0); }

void engine_sync(void)
{
    uint32_t target = E.qh, n = 0;
    if (!E.running) { apply_cmds(); return; }
    while ((int32_t)(E.qt - target) < 0 && n++ < 200)
        dm_sleep_ms(1);
    if ((int32_t)(E.qt - target) < 0)    /* render stalled: apply here */
        apply_cmds();
}

void engine_kill_sample(const struct sample *s)
{
    post(C_KILLSMP, 0, 0, 0, s);
    engine_sync();
}

void engine_preview(const struct kit_slot *ks)
{
    post(C_PREVIEW, 0, 0, 0, ks);
    engine_sync();
}

/* Freeze: one note of ks (C-4, velocity 127) rendered in the UI task on
 * the spare voice E.v[DM_MAX_VOICES], which render_block never touches.
 * Its only shared scratch, ftmp, is its own (fz_ftmp); the audio task
 * may run in between, the voice does not notice. */
uint32_t engine_freeze_render(const struct kit_slot *ks, int16_t *out, int ch, uint32_t cap, uint32_t hold)
{
    /* unison: its voices take turns on the spare slot, 128 frames each
     * (state + grains swapped in and out), into one int32 mix.  Their sum
     * can pass 16-bit full scale (in phase at the start: sqrt(n) x): a
     * first pass only measures the peak, the second renders scaled down
     * to fit (the live engine has the headroom, the copy does not) */
    static struct voice uv[UNI_MAX];
    static struct grain ug[UNI_MAX][GR_MAX];
    static int32_t mix[2 * 128];
    struct voice *v = &E.v[DM_MAX_VOICES];
    struct dm_event ev = { 0, 127, 0, 0, 0, 0 };
    const struct sample *s = ks->smp;
    uint32_t done = 0, lim = hold && hold < cap ? hold : cap, i, n, peak = 0;
    /* unison: grains as voices in turn here, the rest inside the voice */
    int nu = ks->p.unison >= 2 && ks->p.mode == PM_GRAIN ? (ks->p.unison > UNI_MAX ? UNI_MAX : ks->p.unison) : 1;
    int j, live = 0, pass, many = ks->p.unison >= 2;
    int32_t sc = 32768;                   /* Q15 scale of the mix, 32768 = as is */
    if (!s || !s->data || !s->loaded || s->sf || !lim) return 0;
    for (pass = many ? 0 : 1; pass < 2; pass++) {
        for (j = 0; j < nu; j++) {
            struct uni u;
            uni_make(&u, j, nu, &ks->p);
            init_voice(v, ks, &ev, 1, nu > 1 ? &u : 0);
            v->held = 1;                  /* gate / loop / wave / grain: held all along */
            if (ks->p.mode == PM_ONESHOT) v->held = 0;
            if (nu > 1) { uv[j] = *v; memcpy(ug[j], G[DM_MAX_VOICES], sizeof ug[j]); }
        }
        if (pass && peak > 32767u * 256)  /* would clip: scale to full scale */
            sc = (int32_t)(8388352u / (peak >> 15));
        done = 0;
        live = nu;
        while (done < lim && live) {
            n = lim - done > 128 ? 128 : lim - done;
            memset(mix, 0, n * 2 * sizeof mix[0]);
            if (nu == 1) {
                render_voice(v, mix, n);
                live = v->stage != ST_OFF;
            } else {
                for (j = live = 0; j < nu; j++) {
                    if (uv[j].stage == ST_OFF) continue;
                    *v = uv[j];
                    memcpy(G[DM_MAX_VOICES], ug[j], sizeof ug[j]);
                    render_voice(v, mix, n);
                    uv[j] = *v;
                    memcpy(ug[j], G[DM_MAX_VOICES], sizeof ug[j]);
                    live += v->stage != ST_OFF;
                }
            }
            if (!pass) {                  /* measure only */
                for (i = 0; i < 2 * n; i++) {
                    uint32_t a = (uint32_t)(mix[i] < 0 ? -mix[i] : mix[i]);
                    if (a > peak) peak = a;
                }
                done += n;
                continue;
            }
            for (i = 0; i < n; i++) {
                int32_t l = mix[2 * i], r = mix[2 * i + 1];
                if (sc != 32768) { l = mulq15(l, sc); r = mulq15(r, sc); }
                l = (l + 128) >> 8; r = (r + 128) >> 8;
                l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
                r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
                if (ch == 1) out[done + i] = (int16_t)l;
                else { out[2 * (done + i)] = (int16_t)l; out[2 * (done + i) + 1] = (int16_t)r; }
            }
            done += n;
        }
        v->stage = ST_OFF;
    }
    if (live) {                           /* cut while sounding: short fade, no click */
        uint32_t f = done < 256 ? done : 256;
        for (i = 0; i < f; i++) {
            uint32_t k = done - f + i, c;
            for (c = 0; c < (uint32_t)ch; c++)
                out[k * ch + c] = (int16_t)(out[k * ch + c] * (int32_t)(f - i) / (int32_t)f);
        }
    }
    v->stage = ST_OFF;
    drop_stream(v);
    return done;
}

void engine_kill_table(const void *t)
{
    post(C_KILLSMP, 0, 0, 0, t);
    engine_sync();
}

int engine_voices(void) { return E.nvoices; }

void engine_set_prefetch(engine_pf_start_fn start, engine_pf_wait_fn wait, int16_t *buf0, int16_t *buf1,
                         uint32_t bytes)
{
    E.pf_start = start;
    E.pf_wait = wait;
    E.pf_buf[0] = buf0;
    E.pf_buf[1] = buf1;
    E.pf_cap = bytes;
    E.pf_on = start && wait && buf0 && buf1;
}

void engine_params_changed(void) { E.pgen++; }
void engine_set_send_mode(int m)  { E.send_mode = m >= 1 && m <= 4 ? m : 1; }

void engine_set_env(int on) { E.env_off = !on; }
int  engine_env_on(void) { return !E.env_off; }

void engine_prefetch_on(int on) { E.pf_on = on && E.pf_start; }
int  engine_prefetch_state(uint32_t *errors, uint32_t *hits)
{
    if (errors) *errors = E.pf_err;
    if (hits) *hits = E.pf_hits;
    return E.pf_on;
}

void engine_meters(struct engine_meters *m)
{
    m->clips = E.clips; E.clips = 0;
    m->voices = E.nvoices;
    m->trig = E.trig; E.trig = 0;
    m->shed = E.shed; E.shed = 0;
}
