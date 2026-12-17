/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP's send effects (core/fx.c fx_buses, Leo Kuroshita / isod89) as a module of the DP-008EX's effects DSP.
 *
 * The send link carries two mono buses (FXH_SEND_A | FXH_SEND_B): L = the reverb send, already x 13000 / 32768 as
 * fx_buses scales it; R = the delay send, already halved as fx_buses writes its line.  Out: the delay in the middle
 * plus the reverb in stereo, at HALF level (the 16-bit return's headroom; the main CPU halves the dry mix too and
 * doubles the sum after the return, port/mix.c).
 * The chorus (k1.58; it ran on the main CPU before, PORTING.md rule 26): its send is the link's third (FXH_MUX,
 * host->aux), already halved and clamped as fx.c wrote its line; its two taps come back in stereo, in the return.
 *
 *   delay   one line (1.49 s at 22.05 kHz), a one-pole low-pass in the feedback (COLOR), the main CPU computes the
 *           time from the tempo minus the send/return latency
 *   reverb  two input diffusers, then four delay lines mixed by a Hadamard matrix (a feedback delay network), damped
 *           in the loop, line 0 slowly modulated; FREEZE holds it (loop gain exactly 1, no damping)
 *   chorus  two taps 5..15 ms on a 1024-sample line, the LFO half a turn apart, its value each 32 frames (CTL) and
 *           ramped between: fx.c's cho_bus word for word (host/chotest.c)
 * By blocks (FXH_BLOCK): the delay and the reverb a frame at a time (their products in pairs on the EMAC, cfint.h:
 * cf_q15 is mulq15's floor), the link looked at every 4 frames; then the chorus over the block.
 * The lengths are fx_buses' at 44.1 kHz halved (the same times at 22.05 kHz, min_div 2).
 * Parameters: the raw values fx_buses uses (Q15 gains and coefficients), computed on the main CPU.
 * Rules (fxapi.h): no libc, no divide instruction, no 64-bit.
 */
#include "fxlib.h"
#include "cfint.h"
#define SL_S0R
#include "felucca_tables.h"                         /* SINE, LFO_INC: SLOOP's own (build/gen), so the LFO is its */

enum { P_DTIME, P_DFB, P_DCOL, P_DMIX, P_RG, P_RLPK, P_FRZ, P_FGAIN, P_CRATE, P_CDEPTH, NP };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char onoff[] = "off|on";


__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "sloopfx", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_SEND_B | FXH_BLOCK | FXH_MUX, 2,
    {
        { "DlyTime", 16, 32767, 11025, FXU_NONE, 0, 0 },     /* samples at 22.05 kHz */
        { "DlyFb", 0, 32767, 10000, FXU_NONE, 0, 0 },        /* Q15 */
        { "DlyCol", 0, 32767, 20000, FXU_NONE, 0, 0 },       /* one-pole coefficient, Q15 */
        { "DlyMix", 0, 32767, 26000, FXU_NONE, 0, 0 },       /* Q15 */
        { "RevG", 0, 32767, 24000, FXU_NONE, 0, 0 },         /* loop gain, Q15 */
        { "RevDamp", 0, 32767, 26000, FXU_NONE, 0, 0 },      /* loop low-pass coefficient, Q15 */
        { "Freeze", 0, 1, 0, FXU_LIST, 0, onoff },
        { "FrzGain", 0, 32767, 4096, FXU_NONE, 0, 0 },       /* the held reverb's gain, Q10 */
        { "ChoRate", 0, 127, 40, FXU_NONE, 0, 0 },           /* G_CRATE: LFO_INC's index */
        { "ChoDep", 0, 32767, 0, FXU_NONE, 0, 0 },           /* G_CDEPTH x 6 x FS / 44100 */
    },
    init, set_param, process,
};

#define DLY_LEN 32768u                    /* power of two: 1.49 s at 22.05 kHz */
#define REV_MOD 6                         /* samples the modulated line moves (+-) */
static const uint16_t REV_LINE[4] = {787, 967, 1193, 1399};   /* 36..63 ms at 22.05 kHz, primes */
static const uint16_t REV_AP[2] = {277, 223};
#define L0 (787u + REV_MOD + 2u)
#define B1 L0
#define B2 (B1 + 967u)
#define B3 (B2 + 1193u)
#define RLEN (B3 + 1399u)

static int16_t *dly, *rline, *rap;
static int32_t par[NP];
static uint32_t dly_w, rev_ph;
static int32_t dly_lp, line_lp[4], fb_s, frz;
static uint16_t line_i[4], ap_i[2];
static void (*link_io)(void);             /* the runtime's: to call within FX_IO_CYCLES (fxapi.h) */
static const int32_t *aux;                /* the runtime's: the chorus send of the block */
#define CHO_LEN 1024u                     /* 46 ms at 22.05 kHz */
#define CHO_BASE ((uint32_t)400u * FS / 44100u)
static int16_t *cho;
static uint32_t cho_w, cho_ph, cho_k;     /* cho_k: the frame in the control period (CTL) */
static int32_t ca0, cb0, dca, dcb;

static int init(const struct fx_host *h)
{
    uint32_t i;
    rline = (int16_t *)h->alloc(RLEN * 2);          /* the small ones first: pool B */
    rap = (int16_t *)h->alloc((277u + 223u) * 2);
    dly = (int16_t *)h->alloc(DLY_LEN * 2);         /* then the line: pool A */
    cho = (int16_t *)h->alloc(CHO_LEN * 2);
    if (!rline || !rap || !dly || !cho) return -1;
    link_io = h->io;
    aux = h->aux;
    cho_w = cho_ph = cho_k = 0;
    for (i = 0; i < NP; i++) par[i] = fx_module.p[i].def;
    dly_w = rev_ph = 0;
    dly_lp = 0;
    for (i = 0; i < 4; i++) { line_lp[i] = 0; line_i[i] = 0; }
    ap_i[0] = ap_i[1] = 0;
    fb_s = par[P_DFB] << 8;
    frz = 0;
    return 0;
}

#define HALF0(v) ((v) >= 0 ? (v) >> 1 : -(-(v) >> 1))

static void set_param(uint32_t id, int32_t v)
{
    uint32_t i;
    if (id >= NP) return;
    par[id] = v;
    if (id == P_FRZ && v && !frz) {                 /* held from now on: the lines at half (room for the loop's peaks) */
        for (i = 0; i < RLEN; i++) {                /* (88 000 cycles in all: the link would lose 26 frames) */
            rline[i] = (int16_t)HALF0(rline[i]);
            if (!(i & 127) && link_io) link_io();
        }
        for (i = 0; i < 4; i++) line_lp[i] = HALF0(line_lp[i]);
    }
    if (id == P_FRZ) frz = v;
}

static inline int32_t clamp16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
/* (a b) >> 15, |a| < 2^16, 0 <= b < 2^15: cf_q15 on the EMAC gives the same floor; two at a time when independent */
#define mulq15(a, b) cf_q15((a), (b))
#define mulq15p(a, b, c, d, y0, y1) cf_q31p((a), (b) << 16, (c), (d) << 16, (y0), (y1))

/* sine of a 32-bit phase, Q15, a parabola (the reverb's slow wobble) */
static inline int32_t psin(uint32_t ph)
{
    int32_t x = (int32_t)(ph >> 17) - 16384;       /* -16384..16383 over a turn: x = 2 ph - 1 at Q14 */
    int32_t ax = x < 0 ? -x : x;
    return -(((x * (16384 - ax)) >> 12) << 1);      /* 4 x (1 - |x|), Q15 */
}

/* sine, linearly interpolated between SLOOP's 1024 table points (its dsp.c sine_i) */
static inline int32_t sine_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}

#define NB 24                                       /* frames a block at most (FX_BLOCK / min_div) */
static inline void io(void) { if (link_io) link_io(); }

/* the delay and the reverb, n frames: out unclamped, at half level */
static void frames(const int32_t *in, int32_t *out, uint32_t n)
{
    int32_t fb_t = par[P_DFB], col = par[P_DCOL], dmix = par[P_DMIX], g = par[P_RG], lpk = par[P_RLPK];
    int32_t fgain = par[P_FGAIN];
    uint32_t dl = (uint32_t)par[P_DTIME], i;
    for (i = 0; i < n; i++) {
        int32_t x, a, yl, yr, o0, o1, o2, o3, s0, s1, d0, d1, fb, t0, t1;
        if ((i & 3) == 3) io();
        /* delay, a low-passed feedback, in the middle */
        fb_s += ((fb_t << 8) - fb_s) >> 7;          /* (ECHO THROW's feedback glides in) */
        fb = fb_s >> 8;
        x = dly[(dly_w - dl) & (DLY_LEN - 1u)];
        dly_lp += mulq15(x - dly_lp, col);
        mulq15p(dly_lp, fb, x << 1, dmix, &t0, &t1);
        dly[dly_w & (DLY_LEN - 1u)] = (int16_t)clamp16(in[1] + t0);
        dly_w++;
        x = frz ? 0 : t1;
        /* reverb: two diffusers, then the four lines */
        a = in[0];
        {
            int16_t *c = rap;
            uint32_t k;
            for (k = 0; k < 2u; k++) {
                int32_t b = c[ap_i[k]], v = a + (b >> 1);
                c[ap_i[k]] = (int16_t)clamp16(v);
                a = b - (v >> 1);
                if (++ap_i[k] >= REV_AP[k]) ap_i[k] = 0;
                c += REV_AP[k];
            }
        }
        {
            int16_t *c = rline;
            int32_t r, frnd = frz ? 128 : 0;
            rev_ph += 132000u;                      /* line 0's extra length (Q8 samples), ~0.68 Hz */
            r = (REV_MOD << 8) + ((psin(rev_ph) * REV_MOD) >> 7);
            uint32_t ri = line_i[0] + ((uint32_t)r >> 8), rj;
            if (ri >= L0) ri -= L0;
            rj = ri + 1u >= L0 ? 0u : ri + 1u;
            o0 = c[ri] + (((c[rj] - c[ri]) * (r & 255) + frnd) >> 8);
            o1 = c[B1 + line_i[1]];
            o2 = c[B2 + line_i[2]];
            o3 = c[B3 + line_i[3]];
            s0 = o0 + o1, d0 = o0 - o1, s1 = o2 + o3, d1 = o2 - o3;
            if (!frz) {
                int32_t e0, e1, e2, e3;
                mulq15p(((s0 + s1) >> 1) - line_lp[0], lpk, ((d0 + d1) >> 1) - line_lp[1], lpk, &e0, &e1);
                mulq15p(((s0 - s1) >> 1) - line_lp[2], lpk, ((d0 - d1) >> 1) - line_lp[3], lpk, &e2, &e3);
                line_lp[0] += e0, line_lp[1] += e1, line_lp[2] += e2, line_lp[3] += e3;
                mulq15p(line_lp[0], g, line_lp[1], g, &e0, &e1);
                mulq15p(line_lp[2], g, line_lp[3], g, &e2, &e3);
                c[line_i[0]] = (int16_t)clamp16(e0 + a);
                c[B1 + line_i[1]] = (int16_t)clamp16(e1 - a);
                c[B2 + line_i[2]] = (int16_t)clamp16(e2 + a);
                c[B3 + line_i[3]] = (int16_t)clamp16(e3 - a);
            } else {                                /* a loop gain of exactly 1, halves towards zero: no DC grows */
                line_lp[0] = HALF0(s0 + s1), line_lp[1] = HALF0(d0 + d1);
                line_lp[2] = HALF0(s0 - s1), line_lp[3] = HALF0(d0 - d1);
                c[line_i[0]] = (int16_t)clamp16(line_lp[0] + a);
                c[B1 + line_i[1]] = (int16_t)clamp16(line_lp[1] - a);
                c[B2 + line_i[2]] = (int16_t)clamp16(line_lp[2] + a);
                c[B3 + line_i[3]] = (int16_t)clamp16(line_lp[3] - a);
            }
            if (++line_i[0] >= L0) line_i[0] = 0;
            if (++line_i[1] >= REV_LINE[1]) line_i[1] = 0;
            if (++line_i[2] >= REV_LINE[2]) line_i[2] = 0;
            if (++line_i[3] >= REV_LINE[3]) line_i[3] = 0;
        }
        yl = o0 + o2;
        yr = o1 - o3;
        if (frz) {                                  /* the held reverb, at its gain (Q10) */
            yl = (yl * fgain) >> 10;
            yr = (yr * fgain) >> 10;
        }
        out[2 * i] = (x + yl) >> 1;
        out[2 * i + 1] = (x + yr) >> 1;
        in += 2;
    }
}

/* the chorus over n frames (fx.c cho_bus: its LFO each CTL frames, ramped), added; then the return clamped */
static void chorus(const int32_t *c, int32_t *out, uint32_t n)
{
    int16_t *b = cho;
    uint32_t i, w = cho_w, k = cho_k;
    for (i = 0; i < n; i++) {
        int32_t r0, r1, c0, c1, d0, d1;
        uint32_t i0, i1;
        if (!k) {                                   /* a control period: the LFO's two ends, half a turn apart */
            int32_t cdepth = par[P_CDEPTH], s0 = sine_i(cho_ph), s1, ca1, cb1;
            cho_ph += LFO_INC[par[P_CRATE] & 127];
            s1 = sine_i(cho_ph);
            ca0 = (CHO_BASE << 8) + ((s0 + 32768) * cdepth >> 8), ca1 = (CHO_BASE << 8) + ((s1 + 32768) * cdepth >> 8);
            cb0 = (CHO_BASE << 8) + ((32767 - s0) * cdepth >> 8), cb1 = (CHO_BASE << 8) + ((32767 - s1) * cdepth >> 8);
            dca = (ca1 - ca0) >> 5, dcb = (cb1 - cb0) >> 5;   /* (CTL_LOG2) */
        }
        b[w & (CHO_LEN - 1u)] = (int16_t)(c ? c[i] : 0);
        r0 = ca0 + dca * (int32_t)k, r1 = cb0 + dcb * (int32_t)k;
        i0 = (uint32_t)r0 >> 8, i1 = (uint32_t)r1 >> 8;
        c0 = b[(w - i0) & (CHO_LEN - 1u)], c1 = b[(w - i0 - 1u) & (CHO_LEN - 1u)];
        d0 = b[(w - i1) & (CHO_LEN - 1u)], d1 = b[(w - i1 - 1u) & (CHO_LEN - 1u)];
        out[2 * i] = clamp16(out[2 * i] + c0 + (((c1 - c0) * (r0 & 255)) >> 8));
        out[2 * i + 1] = clamp16(out[2 * i + 1] + d0 + (((d1 - d0) * (r1 & 255)) >> 8));
        w++;
        k = (k + 1) & (CTL - 1u);
    }
    cho_w = w;
    cho_k = k;
}

static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    const int32_t *c = aux;
    uint32_t m = cf_emac_frac();
    while (n) {
        uint32_t k = n > NB ? NB : n;
        frames(in, out, k);
        io();
        chorus(c, out, k);
        in += 2 * k;
        out += 2 * k;
        if (c) c += k;
        n -= k;
    }
    cf_emac_restore(m);
}
