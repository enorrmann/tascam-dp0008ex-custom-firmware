/*
 * Samples coming into a project (declared in files.h):
 *
 * Rate: a WAV that is not at 44.1 kHz (the engine's rate) is ALWAYS
 * resampled to 44.1 kHz when it is imported.  Windowed-sinc resampler
 * (bandlimited interpolation, J. O. Smith): kernel rstab.c, 32 zero
 * crossings each side, Kaiser beta 7.86 (~80 dB stopband), cutoff 0.92 of
 * the lower Nyquist, 128 points per crossing with linear interpolation.
 * When the rate goes down the kernel is stretched (anti-alias filter).
 * Integer only (no FPU, no 64-bit math on the unit): samples at 24-bit
 * split in two 12-bit halves, Q15 kernel, exact rational time steps (no
 * drift).  Loop points are scaled to the new rate.
 * (k2.4) The usual rates have few phases (48 kHz: 147): their rows of taps
 * are made once and each frame is two dot products on the EMAC (rsdot.h),
 * bit for bit the frame the kernel's loop makes; that loop is left for a
 * rate with too many phases, a very short file or no memory.
 *
 * Bits / channels: drums.ini import_16bit (system menu "Import 16-bit"):
 *   0 OFF     only the rate changes: 8 / 16-bit stay 16-bit, 24-bit stays
 *             24-bit (32-bit and float become 24-bit)
 *   1 STEREO  24 / 32-bit and float become 16-bit (mono stays mono)
 *   2 MONO    16-bit and stereo becomes mono: (L + R) / 2
 * 16-bit output: TPDF dither (2 LSB peak to peak) + rounding; exact
 * digital silence stays 0.  Values are kept at 24-bit precision up to that
 * point.  At most two channels are used (the engine plays no more).  A file
 * that needs nothing is copied unchanged.
 *
 * File layout written (dm_import_size depends on it):
 *   RIFF hdr 12 + fmt 8+16 + [smpl 8+60 when the file has a loop]
 *   + [clm 8+16 when it is a wavetable and the rate stays] + data 8+n
 */
#include <stdio.h>
#include <string.h>
#include "files.h"
#include "wav.h"
#include "dmio.h"
#include "rstab.h"
#include "rsdot.h"
#include "cfint.h"

int dm_import_16 = 0;
uint32_t dm_conv_ms, dm_conv_io_ms;     /* wall time of the last conversion, of it in card I/O */
static uint32_t io_us;
uint32_t dm_us(void);

#define RS_FO   44100                   /* the engine's rate */
#define RS_W    1024                    /* window: input frames per channel */

/* the inner loops read these: on-chip SRAM1 on the unit (no data cache,
 * SDRAM ~25 cycles a load), shared by all conversions (dm_lock) */
static int16_t kt[RS_N + 1] DM_SRAM1_BSS __attribute__((aligned(16)));    /* the kernel, or the frame's row of taps */
static uint32_t wh[RS_W] DM_SRAM1_BSS, wl[RS_W] DM_SRAM1_BSS;             /* L in the upper half, R in the lower */
#define RS_TAB  (128u * 1024u)          /* the rows' memory at most */

struct plan { int conv, rs, och, obits; uint32_t frames, ls, le; };

/* floor(a * b / c), c < 2^31, result < 2^32 (no 64-bit math) */
static uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t al = a & 0xffff, ah = a >> 16, bl = b & 0xffff, bh = b >> 16;
    uint32_t p0 = al * bl, p1 = al * bh, p2 = ah * bl, p3 = ah * bh;
    uint32_t mid = (p0 >> 16) + (p1 & 0xffff) + (p2 & 0xffff);
    uint32_t lo = (p0 & 0xffff) | (mid << 16);
    uint32_t hi = p3 + (p1 >> 16) + (p2 >> 16) + (mid >> 16);
    uint32_t q = 0, r = 0;
    int i;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((i >= 32 ? hi >> (i - 32) : lo >> i) & 1);
        q <<= 1;
        if (r >= c) { r -= c; q |= 1; }
    }
    return q;
}

static int resamplable(uint32_t rate) { return rate >= 4000 && rate <= 192000; }

static void make_plan(const struct wav_info *wi, struct plan *p)
{
    int m = dm_import_16;
    memset(p, 0, sizeof *p);
    p->rs = wi->rate != RS_FO && resamplable(wi->rate);
    p->och = m == 2 ? 1 : (wi->channels > 1 ? 2 : 1);
    p->obits = m == 0 && (wi->bits > 16 || wi->is_float) ? 24 : 16;
    if (m == 0) p->conv = p->rs;
    else p->conv = p->rs || wi->is_float || wi->bits != 16 || (m == 2 && wi->channels > 1);
    p->frames = wi->frames;
    p->ls = wi->loop_start;
    p->le = wi->loop_end;
    if (p->rs) {
        p->frames = muldiv(wi->frames, RS_FO, wi->rate);
        if (muldiv(p->frames, wi->rate, RS_FO) < wi->frames) p->frames++;   /* ceil */
        p->ls = muldiv(wi->loop_start, RS_FO, wi->rate);
        p->le = muldiv(wi->loop_end, RS_FO, wi->rate);
        if (p->le > p->frames) p->le = p->frames;
        if (p->le <= p->ls + 1) p->le = p->ls + 2 <= p->frames ? p->ls + 2 : p->frames;
    }
}

static int info(const char *path, struct wav_info *wi)
{
    dmfile *f = dmf_open(path, DMF_READ);
    int r;
    if (!f) return -1;
    r = wav_read_info(f, wi);
    dmf_close(f);
    return r;
}

static uint32_t conv_size(const struct wav_info *wi, const struct plan *p)
{
    return 12 + 24 + (wi->has_loop ? 68 : 0) + (wi->clm && !p->rs ? 24 : 0) + 8 +
           p->frames * p->och * (p->obits / 8);
}

uint32_t dm_import_size(const char *src)
{
    struct wav_info wi;
    struct plan p;
    uint32_t sz = 0, st;
    if (!info(src, &wi)) {
        make_plan(&wi, &p);
        if (p.conv) return conv_size(&wi, &p);
    }
    if (dm_stat(src, &sz, &st)) return 0;
    return sz;
}

int dm_import_needed(const char *path, uint32_t *rate)
{
    struct wav_info wi;
    struct plan p;
    if (info(path, &wi)) return 0;
    make_plan(&wi, &p);
    if (rate) *rate = wi.rate;
    return p.conv;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* IEEE single -> value scaled to 2^23 (24-bit full scale), clipped */
static int32_t f32_to_s24(uint32_t b)
{
    int32_t e = (int32_t)((b >> 23) & 0xff) - 127;
    uint32_t m = (b & 0x7fffff) | 0x800000;
    int32_t v;
    if (e < -24) return 0;
    if (e >= 0) return (b >> 31) ? -8388608 : 8388607;
    v = (int32_t)(m >> -e);                       /* x * 2^23 = m * 2^e */
    if (v > 8388607) v = 8388607;
    return (b >> 31) ? -v : v;
}

/* one value at 24-bit precision */
static int32_t s24(const uint8_t *p, const struct wav_info *wi)
{
    switch (wi->bits) {
    case 8:  return (int32_t)(p[0] - 128) * 65536;
    case 16: return (int32_t)(int16_t)(p[0] | p[1] << 8) * 256;
    case 24: return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
    default: {
        uint32_t v = p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        return wi->is_float ? f32_to_s24(v) : (int32_t)v >> 8;
    }
    }
}

/* frame value of output channel c (MONO: (L + R) / 2) */
static int32_t frame_val(const uint8_t *p, const struct wav_info *wi, int och, int c)
{
    uint32_t bps = wi->bits / 8;
    int32_t x = s24(p + c * bps, wi);
    if (och == 1 && wi->channels > 1)
        x = (x + s24(p + bps, wi)) >> 1;
    return x;
}

static uint32_t rng = 0x12345678;
static uint32_t xs(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

/* 24-bit value -> 16-bit: TPDF dither (units of 1/256 LSB) + rounding */
int16_t dm_dither16(int32_t v)
{
    int32_t d, y;
    uint32_t r;
    if (!v) return 0;                              /* digital silence stays silent */
    if (!(v & 0xff)) return (int16_t)(v >> 8);     /* already 16-bit exact */
    r = xs();
    d = (int32_t)(r & 0xff) + (int32_t)((r >> 8) & 0xff) - 255;   /* -255..255, triangular */
    y = (v + d + 128) >> 8;
    if (y > 32767) y = 32767;
    if (y < -32768) y = -32768;
    return (int16_t)y;
}

/* ---------------------------------------------------------------- */
/* output: 16-bit (dithered) or 24-bit */
/* writes of exactly OUT_W bytes at file offsets that are multiples of
 * OUT_W (the header goes through the buffer too): one cluster, whole
 * sectors, straight to the card */
#define OUT_W 32768
struct out { dmfile *f; uint8_t *buf; uint32_t n, cap; int bits, err; };

static void out_write(struct out *o, uint32_t n)
{
    uint32_t t0 = dm_us();
    if (dmf_write(o->f, o->buf, n) != (int)n) o->err = 1;
    io_us += dm_us() - t0;
}

static void out_val(struct out *o, int32_t v)
{
    if (o->n >= OUT_W) {
        out_write(o, OUT_W);
        memmove(o->buf, o->buf + OUT_W, o->n - OUT_W);
        o->n -= OUT_W;
    }
    if (o->bits == 16) {
        int16_t s = dm_dither16(v);
        o->buf[o->n++] = (uint8_t)s;
        o->buf[o->n++] = (uint8_t)((uint16_t)s >> 8);
    } else {
        o->buf[o->n++] = (uint8_t)v;
        o->buf[o->n++] = (uint8_t)(v >> 8);
        o->buf[o->n++] = (uint8_t)(v >> 16);
    }
}

static void out_flush(struct out *o)
{
    if (o->n) out_write(o, o->n);
    o->n = 0;
}

static int timed_read(dmfile *f, void *b, uint32_t n)
{
    uint32_t t0 = dm_us();
    int r = dmf_read(f, b, n);
    io_us += dm_us() - t0;
    return r;
}

/* ---------------------------------------------------------------- */
/* resampler state: input window [wb, wb + wn) of frames (negative and past
 * the end = silence), values split in 12-bit halves */
struct rs {
    dmfile *f;
    const struct wav_info *wi;
    uint8_t *in;
    uint32_t in_cap;                    /* bytes */
    int32_t wb, wn, next;               /* window start, frames in it, next frame to load */
    int och;
};

static void rs_load(struct rs *r, int32_t upto)    /* window covers frames .. upto */
{
    while (r->wb + r->wn <= upto) {
        int32_t room = RS_W - r->wn, n = 0, i;
        if (room <= 0) return;
        if (r->next < 0 || r->next >= (int32_t)r->wi->frames) {
            n = r->next < 0 ? -r->next : room;     /* silence */
            if (n > room) n = room;
            for (i = 0; i < n; i++) wh[r->wn + i] = wl[r->wn + i] = 0;
        } else {
            int32_t want = (int32_t)r->wi->frames - r->next, got;
            if (want > room) want = room;
            if (want > (int32_t)(r->in_cap / r->wi->block)) want = (int32_t)(r->in_cap / r->wi->block);
            got = timed_read(r->f, r->in, (uint32_t)want * r->wi->block);
            n = got > 0 ? got / (int32_t)r->wi->block : 0;
            if (!n) {                               /* short file: silence from here */
                r->next = (int32_t)r->wi->frames;
                continue;
            }
            for (i = 0; i < n; i++) {
                const uint8_t *p = r->in + i * r->wi->block;
                int32_t x = frame_val(p, r->wi, r->och, 0), y = r->och == 2 ? frame_val(p, r->wi, 2, 1) : 0;
                wh[r->wn + i] = (uint32_t)(x >> 12) << 16 | ((uint32_t)(y >> 12) & 0xffff);
                wl[r->wn + i] = ((uint32_t)x & 0xfff) << 16 | ((uint32_t)y & 0xfff);
            }
        }
        r->wn += n;
        r->next += n;
    }
}

/* window must hold [lo, hi]: drop what is before lo, load up to hi */
static void rs_need(struct rs *r, int32_t lo, int32_t hi)
{
    if (hi < r->wb + r->wn) return;
    if (lo > r->wb) {
        int32_t drop = lo - r->wb;
        if (drop > r->wn) drop = r->wn;
        memmove(wh, wh + drop, (size_t)(r->wn - drop) * 4);
        memmove(wl, wl + drop, (size_t)(r->wn - drop) * 4);
        r->wb += drop;
        r->wn -= drop;
    }
    rs_load(r, hi);
}

/* the coefficient at kernel position p, Q16 */
static inline int32_t rs_co(const int16_t *t, uint32_t p)
{
    uint32_t k = p >> 16;
    return t[k] + (((t[k + 1] - t[k]) * (int32_t)((p >> 1) & 0x7fff)) >> 15);
}

/* one output frame: taps left of the point (j = j0, j0-1, ...) at kernel
 * positions p0, p0+hs, ... and right (j = j0+1, ...) at hs-p0, ...; Q16 */
/* (1.49: out of SRAM: import only, the loop runs from the I-cache) */
__attribute__((noinline)) static void rs_taps(int och, int32_t j0, uint32_t p0, uint32_t hs, int32_t *acc_h, int32_t *acc_l)
{
    uint32_t p;
    int32_t j, h0 = 0, l0 = 0, h1 = 0, l1 = 0;
    for (p = p0, j = j0; (p >> 16) < RS_N; p += hs, j--) {
        int32_t co = rs_co(kt, p);
        h0 += ((int32_t)wh[j] >> 16) * co; l0 += ((int32_t)wl[j] >> 16) * co;
        if (och == 2) { h1 += (int16_t)wh[j] * co; l1 += (int16_t)wl[j] * co; }
    }
    for (p = hs - p0, j = j0 + 1; (p >> 16) < RS_N; p += hs, j++) {
        int32_t co = rs_co(kt, p);
        h0 += ((int32_t)wh[j] >> 16) * co; l0 += ((int32_t)wl[j] >> 16) * co;
        if (och == 2) { h1 += (int16_t)wh[j] * co; l1 += (int16_t)wl[j] * co; }
    }
    acc_h[0] = h0; acc_l[0] = l0; acc_h[1] = h1; acc_l[1] = l1;
}

/* the same frames' taps as rows, one a phase: st taps, the point between nl - 1 and nl.  mem: what to free */
static int16_t *rs_rows(uint32_t P, uint32_t g, uint32_t hs, uint32_t nl, uint32_t st, void **mem)
{
    int16_t *t, *row;
    uint32_t k, p, i;
    *mem = 0;
    if (P > RS_TAB / 2 / st || !(*mem = dm_alloc(P * st * 2 + 16))) return 0;
    t = (int16_t *)(((uintptr_t)*mem + 15) & ~(uintptr_t)15);
    memset(t, 0, P * st * 2);
    for (k = 0, row = t; k < P; k++, row += st) {
        uint32_t p0 = muldiv(k * g, hs, RS_FO);
        for (p = p0, i = nl; (p >> 16) < RS_N; p += hs) row[--i] = (int16_t)rs_co(rs_kernel, p);
        for (p = hs - p0, i = nl; (p >> 16) < RS_N; p += hs) row[i++] = (int16_t)rs_co(rs_kernel, p);
    }
    return t;
}

static int resample(dmfile *a, const struct wav_info *wi, const struct plan *pl, struct out *o,
                    uint8_t *in, uint32_t in_cap, int show, const char *what, volatile uint32_t *done_out)
{
    struct rs r;
    uint32_t fi = wi->rate, fo = RS_FO, hs, rho = 32768, rem = 0, n;
    int32_t idx = 0, L;
    uint32_t g = fi, b = fo, ph = 0, last = ~0u, nl, st;
    int16_t *tab = 0;
    void *mem = 0;
    int c;
    while (b) { uint32_t t = g % b; g = b; b = t; }          /* phases: fo / gcd */
    if (fi > fo) {                          /* down: stretch the kernel, scale by fo / fi */
        hs = muldiv((uint32_t)fo * RS_NPC, 65536, fi);
        rho = muldiv(fo, 32768, fi);
    } else {
        hs = (uint32_t)RS_NPC << 16;
    }
    nl = (((uint32_t)RS_N << 16) + hs - 1) / hs;         /* taps each side at most */
    st = (2 * nl + 7) & ~7u;
    if (pl->frames > 4 * (fo / g)) tab = rs_rows(fo / g, g, hs, nl, st, &mem);
    if (!tab) memcpy(kt, rs_kernel, sizeof kt);
    L = (int32_t)nl + 9;                                 /* (a row's zeros past its last tap: inside the window) */
    memset(&r, 0, sizeof r);
    r.f = a;
    r.wi = wi;
    r.in = in;
    r.in_cap = in_cap;
    r.och = pl->och;
    r.wb = r.next = -L;
    for (n = 0; n < pl->frames && !o->err; n++) {
        int32_t ah[2], al[2];
        rs_need(&r, idx - L, idx + 1 + L);
        if (tab) {
            const uint32_t at = (uint32_t)(idx - r.wb) - (nl - 1);
            if (ph != last) cf_lines(kt, tab + ph * st, st >> 3), last = ph;
            rs_dot(wh + at, kt, st, &ah[0], &ah[1]);
            rs_dot(wl + at, kt, st, &al[0], &al[1]);
        } else
            rs_taps(pl->och, idx - r.wb, muldiv(rem, hs, fo), hs, ah, al);
        for (c = 0; c < pl->och; c++) {
            int32_t v = (ah[c] >> 3) + ((al[c] + ((ah[c] & 7) << 12)) >> 15);
            if (rho != 32768) v = (v >> 15) * (int32_t)rho + (((v & 0x7fff) * (int32_t)rho) >> 15);
            if (v > 8388607) v = 8388607;
            if (v < -8388608) v = -8388608;
            out_val(o, v);
        }
        rem += fi;
        while (rem >= fo) { rem -= fo; idx++; }
        if (tab) {                          /* rem / g, a phase */
            ph += fi / g;
            while (ph >= fo / g) ph -= fo / g;
        }
        if ((n & 4095) == 0) {
            if (done_out) *done_out = wi->data_off + (uint32_t)(idx > 0 ? idx : 0) * wi->block;
            if (show) dm_progress(what, n, pl->frames);
        }
    }
    if (mem) dm_free(mem);
    return o->err ? -1 : 0;
}

static int convert(const char *from, const char *to, int show, volatile uint32_t *done_out)
{
    static uint8_t in_ui[24576], in_bg[24576], out_ui[OUT_W + 8], out_bg[OUT_W + 8];
    uint8_t *in = show ? in_ui : in_bg, h[12 + 24 + 68 + 24 + 8];
    struct wav_info wi;
    struct plan pl;
    struct out o;
    dmfile *a, *b;
    uint32_t hl, data, frames, done = 0, per, rate;
    int r = 0;
    const char *name = strrchr(from, '/');
    char what[48];

    uint32_t t0 = dm_us();
    io_us = 0;
    a = dmf_open(from, DMF_READ);
    if (!a) return -1;
    if (wav_read_info(a, &wi)) { dmf_close(a); return -1; }
    make_plan(&wi, &pl);
    b = dmf_open(to, DMF_WRITE);
    if (!b) { dmf_close(a); return -1; }
    dmf_expand(b, conv_size(&wi, &pl));           /* one contiguous run on the card */
    rate = pl.rs ? RS_FO : wi.rate;
    data = pl.frames * (uint32_t)pl.och * (uint32_t)(pl.obits / 8);
    memset(h, 0, sizeof h);
    memcpy(h, "RIFF", 4); put32(h + 4, conv_size(&wi, &pl) - 8); memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, "fmt ", 4); put32(h + 16, 16);
    put16(h + 20, 1); put16(h + 22, (uint32_t)pl.och); put32(h + 24, rate);
    put32(h + 28, rate * (uint32_t)pl.och * (uint32_t)(pl.obits / 8));
    put16(h + 32, (uint32_t)(pl.och * pl.obits / 8)); put16(h + 34, (uint32_t)pl.obits);
    hl = 36;
    if (wi.has_loop) {                             /* smpl with one forward loop */
        uint8_t *s = h + hl;
        memcpy(s, "smpl", 4); put32(s + 4, 60);
        put32(s + 8 + 8, 1000000000u / rate);      /* sample period, ns */
        put32(s + 8 + 12, 60);                     /* unity note */
        put32(s + 8 + 28, 1);                      /* loops */
        put32(s + 8 + 36 + 8, pl.ls);
        put32(s + 8 + 36 + 12, pl.le - 1);         /* smpl end is inclusive */
        hl += 68;
    }
    if (wi.clm && !pl.rs) {                        /* wavetable frame size (resampled: lost) */
        char c[20];
        memcpy(h + hl, "clm ", 4); put32(h + hl + 4, 16);
        snprintf(c, sizeof c, "<!>%-4u 00000000", (unsigned)wi.clm);
        memcpy(h + hl + 8, c, 16);
        hl += 24;
    }
    memcpy(h + hl, "data", 4); put32(h + hl + 4, data);
    hl += 8;
    name = name ? name + 1 : from;
    snprintf(what, sizeof what, "%s %s", pl.rs ? "44.1k" : "16-bit", name);
    memset(&o, 0, sizeof o);
    o.f = b;
    o.buf = show ? out_ui : out_bg;
    o.cap = sizeof out_ui;
    o.bits = pl.obits;
    memcpy(o.buf, h, hl);                         /* header first, in the same writes */
    o.n = hl;
    if (!r && dmf_seek(a, wi.data_off)) r = -1;
    if (!r && pl.rs) {
        dm_lock(1);
        r = resample(a, &wi, &pl, &o, in, sizeof in_ui, show, what, done_out);
        dm_lock(0);
    } else if (!r) {
        frames = wi.frames;
        per = sizeof in_ui / wi.block;
        while (!r && done < frames) {
            uint32_t n = frames - done < per ? frames - done : per, i;
            int got = timed_read(a, in, n * wi.block), c;
            if (got <= 0) { r = -1; break; }
            n = (uint32_t)got / wi.block;
            if (!n) { r = -1; break; }
            for (i = 0; i < n; i++)
                for (c = 0; c < pl.och; c++)
                    out_val(&o, frame_val(in + i * wi.block, &wi, pl.och, c));
            done += n;
            if (done_out) *done_out = wi.data_off + done * wi.block;
            if (show) dm_progress(what, done, frames);
        }
    }
    out_flush(&o);
    if (o.err) r = -1;
    dmf_close(a);
    dmf_close(b);
    dm_conv_ms = (dm_us() - t0) / 1000;
    dm_conv_io_ms = io_us / 1000;
    return r;
}

int dm_import_into(const char *from, const char *to, int show, volatile uint32_t *done)
{
    char part[DM_PATH_MAX + 8];
    if (!dm_import_needed(from, 0))
        return dm_copy_into(from, to, show, done);
    snprintf(part, sizeof part, "%s.part", to);
    dm_remove(part);
    if (convert(from, part, show, done) || dm_rename(part, to)) {
        dm_remove(part);
        return -1;
    }
    return 0;
}

int dm_reimport(const char *path, int show)
{
    char part[DM_PATH_MAX + 8];
    int conv = dm_import_needed(path, 0);
    dm_conv_ms = dm_conv_io_ms = 0;
    if (!conv && dm_fragments(path) <= 1) return 0;
    snprintf(part, sizeof part, "%s.part", path);
    dm_remove(part);
    if (conv ? convert(path, part, show, 0) : dm_copy_into(path, part, show, 0)) {
        dm_remove(part);                         /* the copy is contiguous (dmf_expand) */
        return -1;
    }
    if (dm_remove(path) || dm_rename(part, path)) return -1;
    return conv ? 1 : 2;
}
