/*
 * Delay core (included by delay.c and revdly.c): one stereo line (int16
 * L R pairs) as long as the memory left allows, feedback through a
 * one-pole low-pass ("Damp") and a tilt filter.  Types:
 *   stereo    L and R echo themselves (needs a stereo input)
 *   pingpong  mono in, the echo alternates L / R
 *   mono      centred
 *   tape      mono, the read point wobbles (Wow: up to +-3 ms at ~0.6 Hz),
 *             soft saturation in the feedback, darker
 *   multitap  mono in, taps at 1/4 (L), 1/2 (R) and 1 x Time (both)
 *   slapback  one short repeat (Time / 4, at most 120 ms), no feedback
 *   reverse   every echo backwards (blocks of Time, two crossfaded heads);
 *             the feedback turns each repeat around again
 * In every type, on what goes into the line (each repeat gets it once more):
 *   Pitch  -12..+12 per repeat: semitones ("chromatic") or steps of the
 *          Scale (major, minor, pentatonic, minor pent, whole tone: the
 *          repeats walk the scale; octaves / fifths: +-12 / +-7)
 *   Bits   16 (off) .. 2 bit crusher;  Decim 1 (off) .. 16 sample-and-hold
 *   Tilt   -100 (each repeat darker) .. +100 (each repeat thinner)
 * And:
 *   Sync    off or a note value: the main CPU sets Time from the BPM
 *   Freeze  on: the line loops as it is (no input, no decay)
 *   Duck    the echoes get quieter while the send plays, back in the gaps
 *   Chorus  L / R read points modulated in opposite phase (~0.8 Hz)
 * "Time" carries FXF_TIMECOMP: the main CPU takes the send/return latency
 * off it, so the echo lands on time.
 */
#include "ps.h"

enum { DL_TYPE, DL_TIME, DL_FB, DL_DAMP, DL_WOW, DL_LEVEL, DL_PITCH, DL_BITS, DL_DECIM,
       DL_SYNC, DL_SCALE, DL_TILT, DL_FREEZE, DL_DUCK, DL_CHORUS, DL_NP };
enum { DLT_STEREO, DLT_PINGPONG, DLT_MONO, DLT_TAPE, DLT_MULTI, DLT_SLAP, DLT_REVERSE, DLT_N };
enum { SC_CHROM, SC_MAJOR, SC_MINOR, SC_PENT, SC_MPENT, SC_WHOLE, SC_OCT, SC_FIFTH, SC_N };
#define DL_P_TYPE(n)   { n, 0, DLT_N - 1, DLT_PINGPONG, FXU_LIST, 0, dl_types }
#define DL_P_TIME(n)   { n, 1, 2000, 375, FXU_MS, FXF_TIMECOMP, 0 }
#define DL_P_FB(n)     { n, 0, 100, 40, FXU_PCT, 0, 0 }
#define DL_P_DAMP(n)   { n, 0, 100, 30, FXU_PCT, 0, 0 }
#define DL_P_WOW(n)    { n, 0, 100, 30, FXU_PCT, 0, 0 }
#define DL_P_LEVEL(n)  { n, 0, 127, 100, FXU_NONE, 0, 0 }
#define DL_P_PITCH(n)  { n, -12, 12, 0, FXU_ST, 0, 0 }
#define DL_P_BITS(n)   { n, 2, 16, 16, FXU_BITS, 0, 0 }
#define DL_P_DECIM(n)  { n, 1, 16, 1, FXU_DIV, 0, 0 }
#define DL_P_SYNC(n)   { n, 0, 12, 0, FXU_LIST, FXF_SYNC, dl_sync }
#define DL_P_SCALE(n)  { n, 0, SC_N - 1, SC_CHROM, FXU_LIST, 0, dl_scales }
#define DL_P_TILT(n)   { n, -100, 100, 0, FXU_NONE, 0, 0 }
#define DL_P_FREEZE(n) { n, 0, 1, 0, FXU_LIST, 0, dl_onoff }
#define DL_P_DUCK(n)   { n, 0, 100, 0, FXU_PCT, 0, 0 }
#define DL_P_CHORUS(n) { n, 0, 100, 0, FXU_PCT, 0, 0 }
#define DL_PARAMS(T, TI, FB, DA, WO, LE, PI, BI, DE, SY, SC, TL, FR, DU, CH) \
    DL_P_TYPE(T), DL_P_TIME(TI), DL_P_FB(FB), DL_P_DAMP(DA), DL_P_WOW(WO), DL_P_LEVEL(LE), \
    DL_P_PITCH(PI), DL_P_BITS(BI), DL_P_DECIM(DE), DL_P_SYNC(SY), DL_P_SCALE(SC), DL_P_TILT(TL), \
    DL_P_FREEZE(FR), DL_P_DUCK(DU), DL_P_CHORUS(CH)
static const char dl_types[] = "stereo|pingpong|mono|tape|multitap|slapback|reverse";
static const char dl_sync[] = FX_SYNC_LIST;
static const char dl_scales[] = "chromatic|major|minor|pentatonic|minor pent|whole tone|octaves|fifths";
static const char dl_onoff[] = "off|on";
static const uint8_t dl_sc_n[SC_N] = { 12, 7, 7, 5, 5, 6, 1, 1 };
static const uint8_t dl_sc[SC_N][7] = {
    { 0 }, { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 }, { 0, 2, 4, 7, 9 },
    { 0, 3, 5, 7, 10 }, { 0, 2, 4, 6, 8, 10 }, { 0 }, { 0 },
};

static int16_t *dl_buf;                /* L R pairs */
static uint32_t dl_len, dl_wp, dl_dv;
static int32_t dl_par[DL_NP];
static int32_t dl_d8, dl_fbk, dl_k, dl_gain, dl_lpl, dl_lpr, dl_wow8, dl_cho8, dl_md;
static uint32_t dl_ph, dl_phinc, dl_ph2, dl_phinc2;
static int32_t dl_mask = -1, dl_dec = 1, dl_hc, dl_hl, dl_hr;
static struct ps dl_ps[2];
static void (*dl_io)(void);
static int32_t dl_semis, dl_deg, dl_pc;     /* scale walk: degree, samples into this pass */
static int32_t dl_tk, dl_thp, dl_tl, dl_tr, dl_hpl, dl_hpr;   /* tilt: coef, high-pass?, states */
static int32_t dl_frz, dl_duckq, dl_env, dl_envrel;
static uint32_t dl_rc, dl_rinv;             /* reverse: position in the block, 2^24 / block */

FX_COLD static int32_t dl_scale_pos(int sc, int32_t i)
{
    int32_t n = dl_sc_n[sc], o = 0;
    while (i < 0) { i += n; o -= 12; }
    while (i >= n) { i -= n; o += 12; }
    return o + dl_sc[sc][i];
}

/* the shift of the next pass (scale walk) or the fixed one */
static void dl_pass(void)
{
    int sc = dl_par[DL_SCALE], st = dl_par[DL_PITCH];
    int32_t s;
    if (!st) s = 0;
    else if (sc == SC_OCT) s = st > 0 ? 12 : -12;
    else if (sc == SC_FIFTH) s = st > 0 ? 7 : -7;
    else if (sc <= SC_CHROM || sc >= SC_N) s = st;
    else {
        int32_t n = dl_sc_n[sc];
        s = dl_scale_pos(sc, dl_deg + st) - dl_scale_pos(sc, dl_deg);
        dl_deg += st;                  /* mod n without a divide */
        while (dl_deg >= n) dl_deg -= n;
        while (dl_deg < 0) dl_deg += n;
    }
    if (s > 12) s = 12;
    if (s < -12) s = -12;
    dl_semis = s;
    ps_set(&dl_ps[0], s);
    ps_set(&dl_ps[1], s);
}

FX_COLD static void dl_update(void)
{
    int32_t d, t;
    dl_md = dl_par[DL_TYPE];
    d = (int32_t)ms_samples((uint32_t)(dl_par[DL_TIME] < 1 ? 1 : dl_par[DL_TIME]), dl_dv);
    if (dl_md == DLT_SLAP) {
        int32_t mx = (int32_t)ms_samples(120, dl_dv);
        d >>= 2;
        if (d > mx) d = mx;
    }
    dl_wow8 = dl_md == DLT_TAPE ? (int32_t)((ms_samples(3, dl_dv) * (uint32_t)pctq(dl_par[DL_WOW])) >> 7) : 0;
    dl_cho8 = (int32_t)((ms_samples(2, dl_dv) * (uint32_t)pctq(dl_par[DL_CHORUS])) >> 7);
    if (d < 2 + ((dl_wow8 + dl_cho8) >> 8) + 1) d = 2 + ((dl_wow8 + dl_cho8) >> 8) + 1;   /* (the read never ahead of the write) */
    if (d + ((dl_wow8 + dl_cho8) >> 8) + 2 > (int32_t)dl_len - 1) d = (int32_t)dl_len - 3 - ((dl_wow8 + dl_cho8) >> 8);
    if (dl_md == DLT_REVERSE && 2 * d + 4 > (int32_t)dl_len) d = ((int32_t)dl_len - 4) >> 1;
    dl_d8 = d << 8;
    dl_rinv = udiv(1u << 24, (uint32_t)d);
    if (dl_rc >= (uint32_t)d) dl_rc = 0;
    dl_fbk = dl_md == DLT_SLAP ? 0 : (pctq(dl_par[DL_FB]) * 31130) >> 15;   /* at most 0.95 */
    dl_k = 32768 - ((pctq(dl_par[DL_DAMP]) * 29491) >> 15);
    if (dl_md == DLT_TAPE) dl_k = (dl_k * 22938) >> 15;
    dl_gain = dl_par[DL_LEVEL] * 258;                                     /* 127 = 1.0 */
    t = dl_par[DL_TILT];
    dl_thp = t > 0;
    if (t < 0) dl_tk = 32768 - ((pctq(-t) * 29491) >> 15);               /* extra low-pass */
    else if (t > 0) dl_tk = (pctq(t) * 9830) >> 15;                       /* high-pass corner */
    else dl_tk = 32768;                                                   /* 0: no tilt */
    {
        int32_t b = dl_par[DL_BITS];
        if (b < 2) b = 2;
        dl_mask = b >= 16 ? -1 : (int32_t)(~0u << (16 - b));
        dl_dec = dl_par[DL_DECIM] < 1 ? 1 : dl_par[DL_DECIM];
    }
    dl_frz = dl_par[DL_FREEZE] != 0;
    dl_duckq = pctq(dl_par[DL_DUCK]);
    dl_pass();
}

/* the line takes what is left (bytes = h->avail()) */
FX_COLD static int dl_init(const struct fx_host *h, const struct fx_param *defs)
{
    uint32_t i, av;
    dl_dv = h->div;
    dl_io = h->io;
    for (i = 0; i < 2; i++) {          /* pitch shifter lines (small: the smaller pool first) */
        dl_ps[i].b = (int16_t *)h->alloc(PS_N * 2);
        if (!dl_ps[i].b) return -1;
    }
    av = h->avail();
    if (av < 4096) return -1;
    dl_len = av / 4 - 4;
    dl_buf = (int16_t *)h->alloc(dl_len * 4);
    if (!dl_buf) return -1;
    dl_phinc = 58436u * dl_dv;         /* ~0.6 Hz */
    dl_phinc2 = 77914u * dl_dv;        /* ~0.8 Hz */
    dl_envrel = dl_dv > 1 ? 10 : 11;   /* ducking release ~50 ms */
    for (i = 0; i < DL_NP; i++) dl_par[i] = defs[i].def;
    dl_update();
    return 0;
}

FX_COLD static void dl_set(uint32_t id, int32_t v)
{
    if (id >= DL_NP) return;
    dl_par[id] = v;
    if (id == DL_PITCH || id == DL_SCALE) dl_deg = 0;
    dl_update();
}

static inline const int16_t *dl_at(uint32_t d)
{
    uint32_t rp = dl_wp >= d ? dl_wp - d : dl_wp + dl_len - d;
    return dl_buf + 2 * rp;
}

static inline int32_t dl_soft(int32_t x)
{
    int32_t x2;
    x = sat16(x);
    x2 = (x * x) >> 15;
    return x - (((x2 * x) >> 15) * 10923 >> 15);
}

static inline int32_t dl_tri(uint32_t *ph, uint32_t inc)
{
    int32_t t = (int32_t)(*ph >> 16) - 32768;
    *ph += inc;
    return (t < 0 ? -t : t) * 2 - 32768;
}

static inline int32_t dl_read(uint32_t pos8, int ch)
{
    uint32_t ip = pos8 >> 8, fr = pos8 & 255;
    int32_t a = dl_at(ip)[ch], b = dl_at(ip + 1)[ch];
    return a + (((b - a) * (int32_t)fr) >> 8);
}

/* one frame, stereo in / out */
static inline void dl_run(int32_t inl, int32_t inr, int32_t *outl, int32_t *outr)
{
    int32_t x = (inl + inr) >> 1, dl, dr, wl, wr, fl, fr, m = 0, mc = 0, ax;
    uint32_t d = (uint32_t)dl_d8 >> 8;
    if (dl_wow8) m = (dl_tri(&dl_ph, dl_phinc) * dl_wow8) >> 15;
    if (dl_cho8) mc = (dl_tri(&dl_ph2, dl_phinc2) * dl_cho8) >> 15;
    if (dl_md == DLT_REVERSE) {        /* the last block, backwards, two heads */
        uint32_t c1 = dl_rc, c2 = c1 + (d >> 1);
        int32_t t, g;
        const int16_t *a, *b;
        if (c2 >= d) c2 -= d;
        t = (int32_t)((c1 * dl_rinv) >> 7) - 65536;
        if (t < 0) t = -t;
        g = (65536 - t) >> 1;
        a = dl_at(2 * c1 + 1);
        b = dl_at(2 * c2 + 1);
        dl = (a[0] * g + b[0] * (32768 - g)) >> 15;
        dr = (a[1] * g + b[1] * (32768 - g)) >> 15;
        if (++dl_rc >= d) dl_rc = 0;
    } else {
        dl = dl_read((uint32_t)(dl_d8 + m + mc), 0);
        dr = dl_read((uint32_t)(dl_d8 + m - mc), 1);
    }
    if (dl_frz) {                      /* the line loops as it is */
        const int16_t *f = dl_at(d);
        wl = f[0];
        wr = f[1];
    } else {
        dl_lpl += ((dl - dl_lpl) * dl_k) >> 15;
        dl_lpr += ((dr - dl_lpr) * dl_k) >> 15;
        fl = dl_lpl;
        fr = dl_lpr;
        if (dl_thp) {                  /* tilt up: high-pass */
            dl_hpl += ((fl - dl_hpl) * dl_tk) >> 15;
            dl_hpr += ((fr - dl_hpr) * dl_tk) >> 15;
            fl -= dl_hpl;
            fr -= dl_hpr;
        } else if (dl_tk < 32768) {    /* tilt down: one more low-pass */
            dl_tl += ((fl - dl_tl) * dl_tk) >> 15;
            dl_tr += ((fr - dl_tr) * dl_tk) >> 15;
            fl = dl_tl;
            fr = dl_tr;
        }
        switch (dl_md) {
        case DLT_PINGPONG: wl = x + mq15(fr, dl_fbk); wr = mq15(fl, dl_fbk); break;
        case DLT_STEREO:
        case DLT_REVERSE:  wl = inl + mq15(fl, dl_fbk); wr = inr + mq15(fr, dl_fbk); break;
        case DLT_TAPE:     wl = wr = dl_soft(x + mq15(fl, dl_fbk)); break;
        default:           wl = wr = x + mq15(fl, dl_fbk); break;
        }
        if (dl_par[DL_PITCH]) {
            if (++dl_pc >= (int32_t)d) { dl_pc = 0; dl_pass(); }   /* next pass of the walk */
            if (dl_semis) {
                wl = ps_run(&dl_ps[0], wl);
                wr = dl_md == DLT_STEREO || dl_md == DLT_PINGPONG || dl_md == DLT_REVERSE
                     ? ps_run(&dl_ps[1], wr) : wl;
            }
        }
        if (dl_dec > 1) {
            if (dl_hc == 0) { dl_hl = wl; dl_hr = wr; }
            wl = dl_hl; wr = dl_hr;
            if (++dl_hc >= dl_dec) dl_hc = 0;
        }
        if (dl_mask != -1) {
            wl = sat16(wl) & dl_mask;
            wr = sat16(wr) & dl_mask;
        }
    }
    dl_buf[2 * dl_wp] = (int16_t)sat16(wl);
    dl_buf[2 * dl_wp + 1] = (int16_t)sat16(wr);
    if (dl_md == DLT_MULTI) {
        int32_t q = dl_at(d >> 2 ? d >> 2 : 1)[0], hh = dl_at(d >> 1 ? d >> 1 : 1)[0];
        dr = (dl * 21845 + hh * 10922) >> 15;
        dl = (dl * 21845 + q * 10922) >> 15;
    } else if (dl_md != DLT_STEREO && dl_md != DLT_PINGPONG && dl_md != DLT_REVERSE) {
        dr = dl;
    }
    if (++dl_wp >= dl_len) dl_wp = 0;
    ax = x < 0 ? -x : x;               /* ducking: follow the send */
    if (ax > dl_env) dl_env = ax;
    else dl_env -= dl_env >> dl_envrel;
    {
        int32_t g = dl_gain;
        if (dl_duckq) {
            int32_t e = dl_env > 16383 ? 16383 : dl_env;
            g = mq15(g, 32768 - ((dl_duckq * e) >> 14));
        }
        *outl = mq15(dl, g);
        *outr = mq15(dr, g);
    }
}

/* a block (kernel 1.58, FXH_BLOCK): its frames in order (the echo may be shorter than the block), a look at the link
 * every 8 (the costliest frame, the pitch shifter's, ~500 cycles); o may be in */
static void dl_block(const int32_t *in, int32_t *o, uint32_t n)
{
    while (n) {
        uint32_t m = n < 8 ? n : 8;
        n -= m;
        do {
            dl_run(in[0], in[1], &o[0], &o[1]);
            in += 2;
            o += 2;
        } while (--m);
        dl_io();
    }
}
