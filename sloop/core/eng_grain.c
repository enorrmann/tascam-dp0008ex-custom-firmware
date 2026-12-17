/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* GRAIN: a granular engine over the SAMPLE material. Felucca's own design.
 *
 * Source: the SAMPLE sets (built in, IMA ADPCM in flash) and the user slots USR1..3 (XIP), the
 * same zones across the keyboard as SAMPLE: a note picks its zone, its pitch sets the grain
 * playback rate against the zone's root. Needs eng_sample.c (zones, ADPCM tables, pow2_q16).
 *
 * Decoding: no RAM copy of the source. Grains decode the ADPCM on demand from a seek index: the
 * decoder state (predictor, step index) every GR_SEG = 256 source samples of every zone of the
 * part's SRC, 3 bytes an entry (GR_NIDX entries a part: PERC, the biggest built-in set, needs
 * ~1020; a full user slot ~650; zones past the capacity stay silent). A zone always starts at the
 * state (0, 0), so zones index independently. The index is built in the block hook, one entry
 * (256 decodes) per part and block, the zones of the sounding voices first: a 1 s zone is ready
 * in ~60 ms, PERC (24 zones) in ~0.7 s. A grain starts at its exact sample: the state of the
 * entry below, then up to 255 decodes skipped. A forward grain then decodes as it plays (one
 * decode per source sample); a reverse grain reads a 128-sample window that it refills from the
 * index as it moves down (about two decodes per source sample). A SRC change or a new upload into
 * the slot (smp_user_gen) rebuilds the index.
 *
 * Grains: a pool of GR_NG per part, shared by its voices (each voice may hold its share of the
 * pool: GR_NG / sounding voices, at least 2), at most GR_POLY voices. A grain: position, length
 * (SIZE, 10..390 ms), rate (note, PITCH, a random detune), direction, a Hann window (table, linear
 * interpolation) and a level 1 / sqrt(overlap). A voice starts its grains DENS times a second
 * (1..98 /s; SPRD also jitters the interval); POS (0..100 % of the zone, + the track's SHP
 * modulation: an LFO scans, ENV -> SHP sweeps) is the centre, SPRD the random spread around it
 * (SPRD 0: a frozen position). RAND: the random detune (quadratic, up to +-1 octave) and the
 * share of reversed grains (up to 50 %). TONE: a one-pole low-pass (+ the track's FLT
 * modulation), as SAMPLE's CUT. A grain is fitted into its zone (shortened if the zone is short).
 *
 * Cost bound: a grain's rate is capped at GR_LOAD_MAX source samples per output sample (it was 2: the high
 * keys of a low-rate source all played one pitch); a grain only starts while the part's grains decode at most GR_LOAD_MAX
 * (8) source samples per output sample in all (a reverse grain counts twice); at most one grain
 * start per voice and block (<= 255 skipped decodes), one index entry per block. Host count, one
 * part, worst settings: ~1050 instructions / sample (~1170 while the PERC index builds), against
 * PHASE WIRE 1510, TRIO CHIP CHOIR 1455, WHEEL FULL ORGAN 1413 (8 keys, no sends). State: per part the grain pool, the reverse windows and the index
 * (gr_p, in the pool section); per voice s[0] the zone, s[1] the countdown to the next grain,
 * s[2] the low-pass, voice_t's phases are unused. */
#define GR_POLY 3                /* voices per part */
#define GR_NG 12                 /* grains per part */
#define GR_SEG_LOG2 8
#define GR_SEG (1u << GR_SEG_LOG2)   /* seek index interval, source samples */
#define GR_NIDX 1024             /* seek index entries per part (PERC: 1001) */
#define GR_MAXZ 32               /* zones per set (PERC has 24, a user slot <= 16) */
#define GR_LOAD_MAX ((8u * 44100u / FS) << 16)   /* decodes per output sample of all a part's grains (a reverse grain counts
                                                 * twice); DP-008EX: as many a second as at 44.1 kHz */
#define GR_STEP_MAX GR_LOAD_MAX  /* grain rate cap: as much as the part's load allows (it was 2 source samples an output
                                  * sample: a source went flat 2.5 octaves over its root, LOFI CLOUD above C7) */

/* sin^2(pi i / 256), Q15: the grain window */
static const int16_t GR_HANN[257] = {
    0, 5, 20, 44, 79, 123, 177, 241, 315, 398, 491, 593, 705, 827, 958, 1098,
    1247, 1406, 1573, 1749, 1935, 2128, 2331, 2542, 2761, 2989, 3224, 3468, 3719, 3978, 4244, 4518,
    4799, 5086, 5381, 5682, 5990, 6304, 6624, 6950, 7281, 7618, 7961, 8308, 8660, 9017, 9379, 9744,
    10114, 10487, 10864, 11244, 11628, 12014, 12403, 12794, 13187, 13583, 13980, 14378, 14778, 15178, 15580, 15981,
    16383, 16786, 17187, 17589, 17989, 18389, 18787, 19184, 19580, 19973, 20364, 20753, 21139, 21523, 21903, 22280,
    22653, 23023, 23388, 23750, 24107, 24459, 24806, 25149, 25486, 25817, 26143, 26463, 26777, 27085, 27386, 27681,
    27968, 28249, 28523, 28789, 29048, 29299, 29543, 29778, 30006, 30225, 30436, 30639, 30832, 31018, 31194, 31361,
    31520, 31669, 31809, 31940, 32062, 32174, 32276, 32369, 32452, 32526, 32590, 32644, 32688, 32723, 32747, 32762,
    32767, 32762, 32747, 32723, 32688, 32644, 32590, 32526, 32452, 32369, 32276, 32174, 32062, 31940, 31809, 31669,
    31520, 31361, 31194, 31018, 30832, 30639, 30436, 30225, 30006, 29778, 29543, 29299, 29048, 28789, 28523, 28249,
    27968, 27681, 27386, 27085, 26777, 26463, 26143, 25817, 25486, 25149, 24806, 24459, 24107, 23750, 23388, 23023,
    22653, 22280, 21903, 21523, 21139, 20753, 20364, 19973, 19580, 19184, 18787, 18389, 17989, 17589, 17187, 16786,
    16384, 15981, 15580, 15178, 14778, 14378, 13980, 13583, 13187, 12794, 12403, 12014, 11628, 11244, 10864, 10487,
    10114, 9744, 9379, 9017, 8660, 8308, 7961, 7618, 7281, 6950, 6624, 6304, 5990, 5682, 5381, 5086,
    4799, 4518, 4244, 3978, 3719, 3468, 3224, 2989, 2761, 2542, 2331, 2128, 1935, 1749, 1573, 1406,
    1247, 1098, 958, 827, 705, 593, 491, 398, 315, 241, 177, 123, 79, 44, 20, 5,
    0,
};
/* grain level by overlap (grains sounding at once on average): 1 / sqrt(n), Q15 */
static const int16_t GR_NORM[GR_NG + 1] = {32767, 32767, 23170, 18918, 16384, 14654, 13377,
                                           12385, 11585, 10922, 10362, 9880, 9459};

typedef struct {
    const int16_t *x;            /* (DP-008EX) the zone's samples, decoded (smp_pcm) */
    uint32_t n;                  /* the zone's length */
    uint32_t pos;                /* forward: the next sample to read; reverse: the index of a */
    int32_t frac;                /* Q16 between a and b */
    uint32_t step;               /* Q16 source samples per output sample */
    uint32_t wph, winc;          /* window phase: one turn = the grain */
    uint32_t left;               /* output samples to go */
    int32_t a, b;                /* the two source samples around the read position */
    int32_t gain;                /* Q15 */
    uint8_t owner;               /* voice index + 1, 0 = free */
    uint8_t rev;
    uint8_t zl;                  /* its zone in the set */
} gr_grain_t;

typedef struct {
    gr_grain_t g[GR_NG];
    uint16_t zbase[GR_MAXZ], zcnt[GR_MAXZ], zdone[GR_MAXZ];   /* the seek index's entries of a zone: first, all, built */
    uint32_t stamp;              /* what the index was built for (user slots: smp_user_gen) */
    int32_t rng;
    uint8_t src;                 /* SRC + 1 the index holds, 0 = none */
    uint8_t nz;
} gr_part_t;
/* (its state: the part's engine arena, engines.c eng_arena_of) */

static uint32_t gr_nz(uint32_t src) { return src < SMP_NSETS ? SMP_SETS[src].nz : usr_nz[(src - SMP_NSETS) % SMP_USER_SLOTS]; }
static const smp_zone_t *gr_zone(uint32_t src, uint32_t zl)
{
    return src < SMP_NSETS ? &SMP_ZONES[SMP_SETS[src].z0 + zl] : &usr_zone[(src - SMP_NSETS) % SMP_USER_SLOTS][zl & 15u];
}
static uint32_t gr_stamp(uint32_t src)
{
    return src < SMP_NSETS ? 0u : usr_nz[(src - SMP_NSETS) % SMP_USER_SLOTS] ? smp_user_gen : 0xFFFFFFFFu;
}
static inline uint32_t gr_rnd(gr_part_t *P) { return noise32(&P->rng); }
static inline uint32_t gr_scale(uint32_t n, uint32_t f16) { return (n >> 16) * f16 + (((n & 0xFFFFu) * f16) >> 16); }

/* (DP-008EX) GRAIN reads decoded samples. The sets are IMA ADPCM in the SDRAM (no data cache: ~25 cycles a read), and
 * the FM-1's grains decoded them as they played: up to 16 source samples an output sample at 22.05 kHz, each a byte and
 * the zone's n and off from the SDRAM plus ~45 instructions of decoding, a seek of up to 255 decodes at each grain's
 * start, the reverse grains' windows decoded twice. One PNO FREEZE voice took 110 000 cycles a block on the chip.
 * Now every built-in zone is decoded once, when the samples are read (sl_pcm_build: 1.4 MB of the pool, ~0.3 s), with
 * the same decoder from the zone's start at (0, 0), so the samples are the same words. A grain brings the samples
 * its block reads into SRAM by 16-byte lines (cf_lines, OPTIMIZATIONS.md section 1) and interpolates from there.
 * The seek index is gone; its build is kept as a count (one entry a block, the grains wait for it as they did), so
 * the renders stay identical (host/golden.py). User slots are never scanned on the DP-008EX: no PCM, no grains. */
static const int16_t *smp_pcm;                       /* the built-in zones, decoded, 0 = not yet */
static uint32_t smp_pcm_at[sizeof SMP_ZONES / sizeof SMP_ZONES[0]];   /* each zone's first sample in it (cold: SDRAM) */

/* n IMA ADPCM samples from the start of the zone whose data is zd (the state (0, 0)), into out (boot, not the audio) */
static void gr_decode(const uint8_t *zd, uint32_t n, int16_t *out)
{
    int32_t pred = 0, idx = 0;
    uint32_t q;
    for (q = 0; q < n; q++) {
        uint32_t code = ((uint32_t)zd[q >> 1] >> ((q & 1u) << 2)) & 15u;
        int32_t step = IMA_STEP[idx], vd = step >> 3;
        if (code & 4u)
            vd += step;
        if (code & 2u)
            vd += step >> 1;
        if (code & 1u)
            vd += step >> 2;
        pred = clamp(pred + ((code & 8u) ? -vd : vd), -32768, 32767);
        idx = clamp(idx + IMA_IDX[code & 7u], 0, 88);
        out[q] = (int16_t)pred;
    }
}
static uint32_t smp_pcm_len(void)                    /* bytes */
{
    uint32_t i, t = 0;
    for (i = 0; i < sizeof SMP_ZONES / sizeof SMP_ZONES[0]; i++)
        t += SMP_ZONES[i].n;
    return 2u * t + 16u;
}
static void smp_pcm_build(int16_t *buf)
{
    uint32_t i, at = 0;
    for (i = 0; i < sizeof SMP_ZONES / sizeof SMP_ZONES[0]; i++) {
        smp_pcm_at[i] = at;
        gr_decode(SMP_DATA + SMP_ZONES[i].off, SMP_ZONES[i].n, buf + at);
        at += SMP_ZONES[i].n;
    }
    smp_pcm = buf;
}

/* the samples a grain's block reads: n from x, brought into SRAM by lines; where they are (d[-2], d[-1] free: the
 * caller's a and b go there). gr_buf: 16 bytes of room before the lines, the lines of up to 514 samples */
#define GR_DN ((GR_STEP_MAX >> 16) * CTL + 2u)       /* samples a block may read: 512 + a and b */
static uint8_t gr_buf[2u * GR_DN + 64u] SL_S1;       /* (written before read: not zeroed) */
static inline int16_t *gr_stage(const int16_t *x, uint32_t n)
{
    uint8_t *buf = (uint8_t *)(((uintptr_t)gr_buf + 15u) & ~(uintptr_t)15u) + 16u;
#if defined(__mcoldfire__)
    const uint8_t *s0 = (const uint8_t *)((uintptr_t)x & ~(uintptr_t)15u);   /* (whole lines: a few bytes either side
                                                         * of the zone's are read, never used) */
    if (n)
        cf_lines(buf, s0, (uint32_t)((const uint8_t *)(x + n) - s0 + 15) >> 4);
    return (int16_t *)(buf + ((const uint8_t *)x - s0));
#else
    memcpy(buf + ((uintptr_t)x & 15u), x, 2u * n);  /* (the PC: the samples alone, at the same offset) */
    return (int16_t *)(buf + ((uintptr_t)x & 15u));
#endif
}

/* the zone of a note (as SAMPLE: the last zone that holds it; a built-in set falls back to its
 * first zone, a user slot stays silent), -1 = none */
static int32_t gr_find(uint32_t src, uint32_t note)
{
    uint32_t i, nz = gr_nz(src);
    int32_t zl = src < SMP_NSETS ? 0 : -1;
    for (i = 0; i < nz && i < GR_MAXZ; i++) {
        const smp_zone_t *z = gr_zone(src, i);
        if (note >= z->lo && note <= z->hi)
            zl = (int32_t)i;
    }
    return zl;
}

static void gr_reset(gr_part_t *P, uint32_t src, uint32_t stamp)
{
    uint32_t i, tot = 0, nz = gr_nz(src);
    P->src = (uint8_t)(src + 1u);
    P->stamp = stamp;
    P->nz = (uint8_t)(nz < GR_MAXZ ? nz : GR_MAXZ);
    for (i = 0; i < GR_NG; i++)
        P->g[i].owner = 0;
    for (i = 0; i < P->nz; i++) {
        uint32_t c = (gr_zone(src, i)->n + GR_SEG - 1u) >> GR_SEG_LOG2;
        if (tot + c > GR_NIDX)
            c = 0;                                  /* past the capacity: silent */
        P->zbase[i] = (uint16_t)tot;
        P->zcnt[i] = (uint16_t)c;
        P->zdone[i] = c ? 1u : 0u;
        tot += c;
    }
}

/* one index entry a block (now a count: the samples are decoded at boot): the zone of a sounding voice first, else the
 * first one not done */
static void gr_build(gr_part_t *P, const track_t *t)
{
    uint32_t i, zl = GR_MAXZ;
    for (i = 0; i < GR_POLY && zl == GR_MAXZ; i++) {
        int32_t vz = t->v[i].s[0];
        if (t->v[i].active && vz >= 0 && vz < P->nz && P->zdone[vz] < P->zcnt[vz])
            zl = (uint32_t)vz;
    }
    for (i = 0; i < P->nz && zl == GR_MAXZ; i++)
        if (P->zdone[i] < P->zcnt[i])
            zl = i;
    if (zl != GR_MAXZ)
        P->zdone[zl]++;
}

/* (DP-008EX) the part's load allowed (Q16 source samples an output sample, as GR_LOAD_MAX): the CPU guard lowers it
 * when the worst block runs over even after the voices (ui/app.c cpu_guard, sl_grain_cap: a single GRAIN voice is
 * never given up); the PC never changes it */
static uint32_t gr_lcap = GR_LOAD_MAX;

/* (after 2.8.3) a held note's grain refused for the part's load: the released notes start none until one of the
 * held notes' grains starts (their grains end on their own): a note played in the release of the note before was
 * starved of grains (PNO FREEZE 88 -> 90: -35 dB) while the fading one kept the load */
static uint8_t gr_wait[NPART];

/* start a grain of voice vi (zone zl) */
static void gr_spawn(gr_part_t *P, const track_t *t, uint32_t vi, uint32_t zl, uint32_t iv, const vmod_t *m)
{
    const int16_t *p = t->p;
    const smp_zone_t *z = gr_zone(P->src - 1u, zl);
    gr_grain_t *g = 0;
    uint32_t i, n = z->n, len, step, span, c, sp, r1 = gr_rnd(P), r2 = gr_rnd(P), ov, rev;
    int32_t d16, amt, posq, pos;
    for (i = 0; i < GR_NG && !g; i++)
        if (!P->g[i].owner)
            g = &P->g[i];
    if (!g || n < 8u || !P->zcnt[zl])
        return;
    /* length: 441 * 2^(SIZE / 24) output samples (10 ms .. 390 ms) */
    len = ((FS / 100u) * pow2_q16(p[P_E2] * 8)) >> 16;
    /* rate: the note against the zone's root, PITCH, the random detune (RAND^2, up to +-1 oct) */
    amt = p[P_E6] * p[P_E6] * 192 / (127 * 127);
    d16 = m->pitch16 - z->root16 + p[P_E4] * 16 + (((int32_t)(r1 & 0xFFFFu) - 32768) * amt >> 15);
    step = (pow2_q16(clamp(d16, -1536, 1536)) >> 8) * (z->rate >> 8);
    step = step > GR_STEP_MAX ? GR_STEP_MAX : step < 256u ? 256u : step;
    rev = ((r1 >> 16) & 255u) < (uint32_t)p[P_E6];  /* RAND 127: half of them */
    span = cf_umulsh(len, step, 16);                /* source samples the grain reads */
    if (span + 3u > n) {                            /* a short zone: shorter grain */
        span = n - 3u;
        len = (span << 8) / (step >> 8);
    }
    if (len < 16u)
        return;
    /* position: POS (+ the SHP modulation) is the centre, SPRD the random spread */
    posq = clamp((p[P_E1] << 8) + m->shape - (64 << 8), 0, 127 << 8);
    c = gr_scale(n - 1u, (uint32_t)posq * 65535u / (127u << 8));
    sp = gr_scale(n, (uint32_t)p[P_E5] * 516u);
    pos = (int32_t)c + (int32_t)gr_scale(sp, r2 & 0xFFFFu) - (int32_t)(sp >> 1);
    if (rev)
        pos = clamp(pos, (int32_t)span, (int32_t)n - 2);
    else
        pos = clamp(pos, 0, (int32_t)(n - 3u - span));
    if ((uint32_t)pos >> GR_SEG_LOG2 >= P->zdone[zl])
        return;                                     /* not indexed yet */
    for (i = 0, c = step << rev; i < GR_NG; i++)    /* the part's load: a cap on the cost (a reverse grain counted
                                                     * twice, as when it decoded its windows) */
        if (P->g[i].owner)
            c += P->g[i].step << P->g[i].rev;
    if (c > gr_lcap) {
        if (t->v[vi].gate)
            gr_wait[(uint32_t)(t - trk) % NPART] = 1;
        return;
    }
    if (t->v[vi].gate)
        gr_wait[(uint32_t)(t - trk) % NPART] = 0;
    if (!smp_pcm || P->src > SMP_NSETS)
        return;                                     /* (no samples decoded; a user slot) */
    g->x = smp_pcm + smp_pcm_at[SMP_SETS[P->src - 1u].z0 + zl];
    g->n = n;
    g->step = step;
    g->frac = 0;
    g->wph = 0;
    g->winc = 0xFFFFFFFFu / len;
    g->left = len;
    g->rev = (uint8_t)rev;
    g->zl = (uint8_t)zl;
    ov = len / (iv ? iv : 1u);
    g->gain = GR_NORM[ov < 1u ? 1u : ov > GR_NG ? GR_NG : ov];
    g->owner = (uint8_t)(vi + 1u);
    g->a = g->x[pos];
    g->b = g->x[pos + 1];
    g->pos = rev ? (uint32_t)pos : (uint32_t)pos + 2u;
}

static inline int32_t gr_win(uint32_t wph)         /* the Hann window, Q15 */
{
    uint32_t wi = wph >> 24;
    return GR_HANN[wi] + (((GR_HANN[wi + 1u] - GR_HANN[wi]) * (int32_t)((wph >> 9) & 0x7FFFu)) >> 15);
}

/* one grain into acc; returns 0 when it ended. The window (times the grain's level) is a
 * linear ramp over the block between its exact values at the block's ends. (DP-008EX: the block's source samples
 * first, into SRAM by lines (gr_stage), then the loop from SRAM; its own function, copied to SRAM past the part's
 * GRAIN state: GR_RUN, engines.c eng_code) */
static __attribute__((noinline)) int gr_run(gr_grain_t *g, int32_t *acc, uint32_t n)
{
    uint32_t i, m = n < g->left ? n : g->left, step = g->step, pos = g->pos, fr = (uint32_t)g->frac;
    int32_t a = g->a, b = g->b, w0, w1, wq, dq;
    w0 = mulq15(gr_win(g->wph), g->gain);
    g->wph += g->winc * m;
    g->left -= m;
    w1 = g->left ? mulq15(gr_win(g->wph), g->gain) : 0;
    wq = w0 * 1024;
    dq = m == CTL ? ((w1 - w0) * 1024) >> CTL_LOG2 : m ? (w1 - w0) * 1024 / (int32_t)m : 0;
    if (!g->rev) {                                  /* d[k]: the k-th sample from a (past the zone's end: the last held) */
        uint32_t k = (fr + step * m) >> 16, zn = g->n, r = pos < zn ? zn - pos : 0u, j;
        int16_t *d;
        if (r > k)
            r = k;
        d = gr_stage(g->x + pos, r) - 2;
        d[0] = (int16_t)a, d[1] = (int16_t)b;
        for (j = r; j < k; j++)
            d[j + 2u] = d[j + 1u];
        for (i = 0; i < m; i++) {
            const int16_t *x = d + (fr >> 16);
            int32_t s = x[0] + (((x[1] - x[0]) * (int32_t)((fr & 0xFFFFu) >> 1)) >> 15);
            acc[i] += (s * (wq >> 10)) >> 15;
            wq += dq;
            fr += step;
        }
        a = d[k], b = d[k + 1u], pos += r;
        fr &= 0xFFFFu;
    } else {                                        /* the samples the block steps down to: x[lo .. pos - 1], k the
                                                     * steps down (at least x[0], where it stays) */
        int32_t f = (int32_t)fr;
        uint32_t k = ((65535u - fr) + step * m) >> 16, lo = pos > k ? pos - k : 0u;
        const int16_t *d = gr_stage(g->x + lo, pos > lo ? pos - lo : 1u);   /* (d[q - lo]: x[q]) */
        for (i = 0; i < m; i++) {
            int32_t s = a + (((b - a) * (f >> 1)) >> 15);
            acc[i] += (s * (wq >> 10)) >> 15;
            wq += dq;
            f -= (int32_t)step;
            while (f < 0) {
                f += 65536;
                b = a;
                if (pos)                            /* (fitted: always) */
                    pos--;
                a = d[pos - lo];
            }
        }
        fr = (uint32_t)f;
    }
    g->pos = pos;
    g->a = a;
    g->b = b;
    g->frac = (int32_t)fr;
    if (!g->left)
        g->owner = 0;
    return g->left != 0;
}

/* (DP-008EX) gr_run's copy in SRAM, in what the GRAIN state leaves of the part's arena (engines.c eng_code;
 * declared there, below; PORTING.md rule 24) */
static __attribute__((noinline)) const void *eng_code(const track_t *t, uint32_t eng, const void *fn, uint32_t size, uint32_t used);
extern const char ovl_sz_gr_run[] __attribute__((weak));
#define GR_RUN(t)                                                                                                   \
    ((__typeof__(&gr_run))eng_code((t), ENGI_GRAIN, (const void *)&gr_run, (uint32_t)(uintptr_t)ovl_sz_gr_run,        \
                                   (uint32_t)sizeof(gr_part_t)))
static void grain_note_on(track_t *t, voice_t *v)
{
    gr_part_t *P = (gr_part_t *)eng_arena_of(t, ENGI_GRAIN);
    uint32_t vi = (uint32_t)(v - t->v) % NVOICE, i;
    v->s[0] = gr_find((uint32_t)t->p[P_E0] % SMP_NALL, v->note);
    v->s[1] = 0;                                    /* the first grain at once */
    if (!v->env) {                                  /* a fresh voice: no grains left from before */
        for (i = 0; i < GR_NG; i++)
            if (P->g[i].owner == vi + 1u)
                P->g[i].owner = 0;
        v->s[2] = 0;
    }
}

/* per part and block: the index follows SRC (and a new upload), grains of ended voices go,
 * one index entry is built */
static void grain_block(track_t *t)
{
    gr_part_t *P = (gr_part_t *)eng_arena_of(t, ENGI_GRAIN);
    uint32_t src = (uint32_t)t->p[P_E0] % SMP_NALL, st = gr_stamp(src), i, held = 0;
    if (!P->rng)
        P->rng = 0x2545F491;
    if (P->src != src + 1u || P->stamp != st) {
        gr_reset(P, src, st);
        for (i = 0; i < NVOICE; i++)
            if (t->v[i].active)
                t->v[i].s[0] = gr_find(src, t->v[i].note);
    }
    for (i = 0; i < GR_NG; i++)
        if (P->g[i].owner && !t->v[(P->g[i].owner - 1u) % NVOICE].active)
            P->g[i].owner = 0;
    for (i = 0; i < NVOICE; i++)
        held |= t->v[i].active && t->v[i].gate;
    if (!held && (uint32_t)(t - trk) < NPART)
        gr_wait[t - trk] = 0;                       /* (no note held: none waits) */
    gr_build(P, t);
}

static void grain_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    gr_part_t *P = (gr_part_t *)eng_arena_of(t, ENGI_GRAIN);
    const int16_t *p = t->p;
    uint32_t vi = (uint32_t)(v - t->v) % NVOICE, i, mine = 0, nact = 0, iv;
    int32_t zl = v->s[0], acc[CTL], lp, y = v->s[2];
    if (n > CTL)
        n = CTL;
    if (zl < 0 || zl >= P->nz || P->src != (uint32_t)p[P_E0] % SMP_NALL + 1u) {
        if (zl < 0)
            v->active = 0;                          /* a user slot key with no zone: silent */
        return;
    }
    for (i = 0; i < n; i++)
        acc[i] = 0;
    for (i = 0; i < GR_POLY; i++)
        nact += t->v[i].active;
    {
        __typeof__(&gr_run) run = GR_RUN(t);
        for (i = 0; i < GR_NG; i++)
            if (P->g[i].owner == vi + 1u)
                mine += run(&P->g[i], acc, n);
    }
    /* the next grain: DENS a second, 1..98 /s (SPRD jitters the interval) */
    iv = ((uint32_t)FS * pow2_q16(-p[P_E3] * 10)) >> 16;
    v->s[1] -= (int32_t)n;
    if (v->s[1] <= 0) {
        uint32_t r = gr_rnd(P);
        int32_t j = (((int32_t)(r & 0xFFFFu) - 32768) * p[P_E5]) / 254;   /* +-SPRD / 2, Q15 */
        v->s[1] += (int32_t)iv + mulq15((int32_t)iv, j);
        if (v->s[1] < 0)
            v->s[1] = 0;
        if (mine < (nact > 1u ? (GR_NG / nact > 2u ? GR_NG / nact : 2u) : GR_NG) &&
            (v->gate || !gr_wait[(uint32_t)(t - trk) % NPART]))
            gr_spawn(P, t, vi, (uint32_t)zl, iv, m);
    }
    lp = 4000 + ((clamp((p[P_E7] << 8) + m->cutoff, 0, 127 << 8) * 28767) >> 15);
    amp_ramp_t vamp;                                    /* (DP-008EX) the level ramp, a running sum (dsp.c) */
    amp_ramp_init(&vamp, m);
    for (i = 0; i < n; i++) {
        y += mulq15(clamp(clamp(acc[i], -65535, 65535) - y, -65535, 65535), lp);
        out[i] += mulq15(mulq15(y, amp_ramp_next(&vamp)), VOICE_FS) << 1;
    }
    v->s[2] = y;
}

static const preset_t GRAIN_PRESETS[] = {
    /* name, {SRC, POS, SIZE, DENS, PTCH, SPRD, RAND, TONE}, {A D S R}, fenv, mono.
     * SRC: the SAMPLE sets (0 PIANO, 2 VIBES, 5 FLUTE...: tools/gen_samples.py CC0_SETS) */
    {"LOFI CLOUD", {0, 45, 95, 85, 0, 35, 12, 80}, {70, 90, 120, 90}, 0, 0, FX(0, 45, 20, 70)},
    {"VIBE HAZE", {2, 30, 100, 90, 0, 25, 10, 90}, {50, 100, 120, 95}, 0, 0, FX(0, 40, 25, 75)},
    {"FLUTE DUST", {5, 50, 108, 72, 0, 10, 10, 85}, {50, 100, 127, 100}, 0, 0, FX(0, 30, 20, 70)},
    /* SLOOP 2.5: strings as a cloud, a piano shimmer an octave up, a dark horn drone */
    {"STR CLOUD", {4, 40, 100, 90, 0, 30, 12, 80}, {70, 100, 120, 95}, 0, 0, FX(0, 50, 20, 75)},
    {"SHIMMER", {0, 30, 90, 95, 12, 40, 15, 110}, {60, 100, 120, 100}, 0, 0, FX(0, 40, 35, 85)},
    {"DRONE", {3, 50, 115, 80, -12, 20, 20, 50}, {90, 100, 127, 100}, 0, 0, FX(0, 30, 15, 70)},
    {"PNO FREEZE", {0, 40, 127, 127, 0, 5, 0, 100}, {80, 100, 127, 100}, 0, 0, FX(0, 30, 20, 75)},
    {"HORN CLOUD", {3, 30, 100, 90, 0, 30, 15, 90}, {70, 100, 120, 95}, 0, 0, FX(0, 40, 20, 70)},
};

static const engine_t ENG_GRAIN = {
    "GRAIN", {"GRAN", "SPRY"},
    {
        {"SRC", F_ENUM, 0, SMP_NALL - 1, 0, SMP_ALL_NAMES, 0},
        {"POS", F_PCT, 0, 127, 32, 0, 0},
        {"SIZE", F_PCT, 0, 127, 80, 0, 0},
        {"DENS", F_PCT, 0, 127, 80, 0, 0},
        {"PTCH", F_SEMI, -24, 24, 0, 0, 0},
        {"SPRD", F_PCT, 0, 127, 30, 0, 0},
        {"RAND", F_PCT, 0, 127, 10, 0, 0},
        {"TONE", F_PCT, 0, 127, 127, 0, 0},
    },
    GRAIN_PRESETS, sizeof(GRAIN_PRESETS) / sizeof(GRAIN_PRESETS[0]), 1, grain_note_on, grain_render,
    0x87F0, {P_E1, P_E2, P_E3, P_E5}, GR_POLY, 0, 0, grain_block,
};
