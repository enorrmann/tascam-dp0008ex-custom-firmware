/* PADLOOP: WAV files (wav.h), the drum machine's way (OPTIMIZATIONS.md 6).
 *
 *   import  a WAV that is ours but for its header (16-bit at PL_SR, mono or stereo): its bytes, no sample looked at.
 *           Any other becomes a file of the project's folder, 16-bit at PL_SR, once (a load is then a read):
 *             decode (24 / 32-bit and float: TPDF dither to 16 bits, digital silence kept) -> a rate not PL_SR: the
 *             drum machine's windowed sinc alone (its rstab.c: 32 zero crossings a side, Kaiser 7.86, ~80 dB, cutoff
 *             0.92 of the lower Nyquist, stretched going down: 2 x 32 x fi / PL_SR taps; no half-band before it, the
 *             kernel's lets ~-36 dB through at 14 kHz from 48 kHz), by phases: a table of each phase's taps (Q14)
 *             made once, a row into SRAM by lines, the dot product on the EMAC (dsplib/rsdot.h) over a window of
 *             frames in SRAM; the step an exact rational (no drift)
 *   ours    16-bit at PL_SR, data at byte 44 (a frame multiple): played as it is, a whole one read in clusters
 *           straight into its buffer (sd_read_le16: the bytes swapped by the SD loop, no copy); written in one run
 *           (f_expand), a file in pieces only costs a command more at each seam
 *   out     whole clusters at cluster offsets, the file preallocated, ".part" renamed at the end (sfile.h)
 * The UI task's (the kernel saves each task's EMAC state at a switch: port/portasm.S). */
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "ff.h"
#include "cfint.h"
#include "pl.h"
#include "plsec.h"
#include "rsdot.h"
#include "rstab.h"
#include "sfile.h"
#include "wav.h"

/* the import's loop (decode, the sinc, the output) is the UI task's hot path while a sample comes in: its code in
 * SRAM1's top (PL_HOT1, outside the I-cache the render empties), its buffers in SRAM1 (PL_S1), its state in
 * registers; the file's bytes come in by 32 KB reads (SDRAM), the rows of the phase table by lines */
#define WS1 PL_S1

static uint8_t io[WOUT_BUF + 64] KBSS16;   /* reads (the UI task's; KBSS16: aligned(16) alone is not, OPTIMIZATIONS 2.3) */
static uint8_t obuf[WOUT_BUF] KBSS16;      /* writes (the UI task's) */
/* (the import's own two, from the pool while it runs: it runs in the background task, bgimp.c) */


static inline uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffffu); put16(p + 2, v >> 16); }

/* little-endian int16 in place -> the CPU's order */
static void le16_in(int16_t *x, uint32_t n)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    for (; n; n--, x++) *x = (int16_t)(((uint16_t)*x >> 8) | ((uint16_t)*x << 8));
#else
    (void)x, (void)n;
#endif
}

void wav_header(uint8_t *h, uint32_t frames, int stereo)
{
    uint32_t ch = stereo ? 2u : 1u, n = frames * ch * 2u;
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + n);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);
    put16(h + 22, ch);
    put32(h + 24, PL_SR);
    put32(h + 28, PL_SR * 2u * ch);
    put16(h + 32, 2u * ch);
    put16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put32(h + 40, n);
}

/* ---------------------------------------------------------------- the header */
struct wavh { uint32_t fmt, ch, rate, bits, align, data, data_len; };
static const char *wav_head(FIL *f, struct wavh *w)
{
    UINT got;
    uint8_t h[24];
    uint32_t pos = 12;
    int have_fmt = 0;
    memset(w, 0, sizeof *w);
    if (f_read(f, h, 12, &got) != FR_OK || got != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return "not a WAV";
    for (;;) {
        uint32_t len;
        if (f_lseek(f, pos) != FR_OK || f_read(f, h, 8, &got) != FR_OK || got != 8) break;
        len = le32(h + 4);
        if (!memcmp(h, "fmt ", 4)) {
            uint8_t b[40];
            UINT n = len < sizeof b ? len : sizeof b;
            if (f_read(f, b, n, &got) != FR_OK || got < 16) break;
            w->fmt = le16(b);
            w->ch = le16(b + 2);
            w->rate = le32(b + 4);
            w->align = le16(b + 12);
            w->bits = le16(b + 14);
            if (w->fmt == 0xfffeu && got >= 26) w->fmt = le16(b + 24);
            have_fmt = 1;
        } else if (!memcmp(h, "data", 4)) {
            w->data = pos + 8;
            w->data_len = len;
            break;
        }
        pos += 8 + len + (len & 1u);
    }
    if (!have_fmt || !w->data) return "no fmt / data";
    if (!((w->fmt == 1 && (w->bits == 8 || w->bits == 16 || w->bits == 24 || w->bits == 32)) || (w->fmt == 3 && w->bits == 32)))
        return "format not read";
    if (!w->ch || w->ch > 8 || w->align != w->ch * w->bits / 8 || w->rate < 4000 || w->rate > 192000) return "bad fmt";
    if (f_size(f) < w->data) return "bad data";
    if (w->data_len > (uint32_t)f_size(f) - w->data) w->data_len = (uint32_t)f_size(f) - w->data;   /* (cut short) */
    return 0;
}

const char *wav_info(const char *path, struct wav_info *i)
{
    FIL f;
    struct wavh w;
    const char *err;
    if (f_open(&f, path, FA_READ) != FR_OK) return "can't open";
    err = wav_head(&f, &w);
    f_close(&f);
    if (err) return err;
    i->rate = w.rate;
    i->bits = w.bits;
    i->ch = w.ch;
    i->frames = w.data_len / w.align;
    i->flt = w.fmt == 3;
    return 0;
}

const char *wav_ours(const char *path, uint32_t *frames, int *stereo, uint32_t *data_off)
{
    FIL f;
    struct wavh w;
    const char *err;
    if (f_open(&f, path, FA_READ) != FR_OK) return "can't open";
    err = wav_head(&f, &w);
    f_close(&f);
    if (err) return err;
    if (w.fmt != 1 || w.bits != 16 || w.rate != PL_SR || w.ch > 2 || w.data % w.align || w.data > 64) return "convert";
    *frames = w.data_len / w.align;
    *stereo = w.ch == 2;
    *data_off = w.data;
    return *frames < 64 ? "too short" : 0;
}

/* ---------------------------------------------------------------- import: decode */
#define CQ 256                            /* frames a block */
static uint32_t pk[CQ] WS1;               /* decoded frames, packed */
static uint32_t ybuf[CQ] WS1;             /* the sinc's frames */
static int16_t obs[2 * CQ] WS1;           /* the output's values, to the file's buffer */
static uint32_t rng = 0x12345678u;

static inline int32_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* a 24-bit value to 16 bits: TPDF dither (2 LSB peak to peak) and rounding; exact values and silence kept */
INL int32_t d16(int32_t v, uint32_t *rg)
{
    int32_t d;
    uint32_t x = *rg;
    if (!(v & 0xff)) return v >> 8;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    *rg = x;
    d = (int32_t)(x & 0xffu) + (int32_t)((x >> 8) & 0xffu) - 255;
    return sat16((v + d + 128) >> 8);
}

INL int32_t f32_to_24(uint32_t b)   /* IEEE single -> 24-bit full scale, clipped (no FPU) */
{
    int32_t e = (int32_t)((b >> 23) & 0xffu) - 127, v;
    uint32_t m = (b & 0x7fffffu) | 0x800000u;
    if (e < -24) return 0;
    if (e >= 0) return (b >> 31) ? -8388608 : 8388607;
    v = (int32_t)(m >> -e);
    if (v > 8388607) v = 8388607;
    return (b >> 31) ? -v : v;
}

INL int32_t s24(const uint8_t *p, const struct wavh *w)
{
    if (w->bits == 24) return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
    return w->fmt == 3 ? f32_to_24(le32(p)) : (int32_t)le32(p) >> 8;
}

/* n frames of the file's format at p into pk[], packed (L << 16) | (R & 0xffff) (the first two channels; mono:
 * the same in both) */
static PL_HOT1 void decode(const uint8_t *p, uint32_t n, const struct wavh *w)
{
    uint32_t i, a = w->align, b2 = w->ch >= 2 ? w->bits / 8u : 0u, rg = rng;
    switch (w->bits) {
    case 16:
        for (i = 0; i < n; i++, p += a)
            pk[i] = (uint32_t)p[1] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[b2 + 1] << 8 | p[b2];
        break;
    case 8:
        for (i = 0; i < n; i++, p += a)
            pk[i] = (uint32_t)(p[0] ^ 0x80u) << 24 | (uint32_t)(p[b2] ^ 0x80u) << 8;
        break;
    default:                              /* 24 / 32-bit, float: dithered to 16 */
        for (i = 0; i < n; i++, p += a) {
            int32_t l = d16(s24(p, w), &rg), r = b2 ? d16(s24(p + b2, w), &rg) : l;
            pk[i] = (uint32_t)l << 16 | ((uint32_t)r & 0xffffu);
        }
        break;
    }
    rng = rg;
}

/* ---------------------------------------------------------------- import: the output */
static struct {
    wout_t w;
    uint32_t n, cap;
    int stereo;
    uint32_t on;
} cv;

/* m frames (at most to the cap) to the output: obs (SRAM), then the file's buffer a block at a time */
static PL_HOT1 void emit(const uint32_t *x, uint32_t m)
{
    uint32_t i, on = cv.on;
    int16_t *o = obs;
    if (m > cv.cap - cv.n) m = cv.cap - cv.n;
    cv.n += m;
    for (i = 0; i < m; i++) {
        uint32_t v = x[i];
        o[on++] = (int16_t)(v >> 16);
        if (cv.stereo) o[on++] = (int16_t)v;
        if (on >= 2 * CQ - 1) { wout_le16(&cv.w, o, on); on = 0; }
    }
    cv.on = on;
}

/* ---------------------------------------------------------------- import: the sinc */
#define RS_W    512                       /* the window's frames (+ a phase's taps) */
#define RS_TMAX ((2u * (RS_NZ * 192000u / PL_SR + 2u) + 15u) / 8u * 8u)   /* taps a phase at most (8s): 568 / 296 */
#define RS_TAB  (256u * 1024u)            /* a phase table larger than this: each row made when it is needed */
static uint32_t rs_win[RS_W + RS_TMAX + 8] WS1;   /* (a row's padding taps read up to 7 frames past: weight 0) */
static int16_t rs_row[RS_TMAX + 8] WS1;
static struct {
    int on;
    uint32_t fi, g, P, T, stride, hs, rho, ph, dq, dr, row;   /* ph: the phase (rem / g); a frame: dq, dr; row: ph in rs_row */
    int32_t L, idx, wb, wn;
    int16_t *tab;
} rs;

static uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)   /* floor(a b / c), < 2^32 */
{
    uint32_t hi, lo;
    cf_umul64(a, b, &hi, &lo);
    return cf_udiv64(hi, lo, c, 0);
}

static uint32_t gcd(uint32_t a, uint32_t b)
{
    while (b) { uint32_t t = a % b; a = b; b = t; }
    return a;
}

/* the taps of the phase whose point is rem / PL_SR past a frame, frames idx - L + 1 .. idx + L, Q14 (the row's
 * stride: zeros after T) */
static void rs_make(int16_t *row, uint32_t rem)
{
    uint32_t p0 = muldiv(rem, rs.hs, PL_SR), u;
    for (u = 0; u < rs.stride; u++) row[u] = 0;
    for (u = 0; u < (uint32_t)rs.L; u++) {
        uint32_t pp[2] = { p0 + u * rs.hs, rs.hs - p0 + u * rs.hs }, s;
        for (s = 0; s < 2; s++) {
            uint32_t p = pp[s], k = p >> 16;
            int32_t co;
            if (k >= RS_N) continue;
            co = rs_kernel[k] + (((rs_kernel[k + 1] - rs_kernel[k]) * (int32_t)((p >> 1) & 0x7fffu)) >> 15);
            row[s ? (uint32_t)rs.L + u : (uint32_t)rs.L - 1u - u] = (int16_t)((co * (int32_t)rs.rho + 32768) >> 16);
        }
    }
}

static int rs_init(uint32_t fi)
{
    uint32_t q;
    memset(&rs, 0, sizeof rs);
    rs.on = 1;
    rs.fi = fi;
    if (fi > PL_SR) {                     /* down: the kernel stretched, scaled by PL_SR / fi */
        rs.hs = muldiv(PL_SR * RS_NPC, 65536u, fi);
        rs.rho = muldiv(PL_SR, 32768u, fi);
    } else {
        rs.hs = (uint32_t)RS_NPC << 16;
        rs.rho = 32768u;
    }
    rs.L = (int32_t)(((uint32_t)RS_N << 16) / rs.hs) + 2;
    rs.T = 2u * (uint32_t)rs.L;
    if (rs.T > RS_TMAX) return -1;
    rs.stride = (rs.T + 7u) & ~7u;        /* a row in whole lines (and rs_dot's eight taps a turn) */
    rs.g = gcd(fi, PL_SR);
    rs.P = PL_SR / rs.g;
    rs.dq = fi / PL_SR;                   /* a frame: dq input frames and dr phases on */
    rs.dr = (fi % PL_SR) / rs.g;
    rs.row = 0xffffffffu;
    if (rs.P * rs.stride * 2u <= RS_TAB && (rs.tab = (int16_t *)pool_alloc(rs.P * rs.stride * 2u)))
        for (q = 0; q < rs.P; q++) rs_make(rs.tab + q * rs.stride, q * rs.g);   /* (16-aligned rows: by lines) */
    rs.wb = -(rs.L - 1);                  /* zeros before frame 0 */
    rs.wn = rs.L - 1;
    for (q = 0; q < (uint32_t)rs.wn; q++) rs_win[q] = 0;
    return 0;
}

static PL_HOT1 void rs_run(void)
{
    uint32_t ph = rs.ph, P = rs.P, dq = rs.dq, dr = rs.dr, st = rs.stride, row = rs.row, k = 0, left = cv.cap - cv.n;
    int32_t idx = rs.idx, L = rs.L, top = rs.wb + rs.wn - L, base = rs.wb + L - 1;
    uint32_t *y = ybuf;
    if (rs.tab) {                         /* a run of frames a call, their rows where they are (rsdot.h) */
        static rs_walk_t w WS1;
        w.x = rs_win, w.tab = rs.tab, w.st = st, w.ph = ph, w.dq = dq, w.dr = dr, w.P = P, w.sh = 0;
        w.idx = (uint32_t)(idx - base), w.top = (uint32_t)(top - 1 - base);
        while (left && idx < top) {
            k = rs_frames(&w, y, left < CQ ? left : CQ);
            emit(y, k);
            left -= k;
            idx = base + (int32_t)w.idx;
        }
        rs.ph = w.ph;
        rs.idx = idx;
        return;
    }
    while (left && idx < top) {
        int32_t l, r;
        if (ph != row) {                  /* (one phase: the row stays) */
            rs_make(rs_row, ph * rs.g);
            row = ph;
        }
        rs_dot(rs_win + (idx - base), rs_row, st, &l, &r);
        y[k++] = (uint32_t)sat16((l + 8192) >> 14) << 16 | ((uint32_t)sat16((r + 8192) >> 14) & 0xffffu);
        left--;
        idx += (int32_t)dq;
        ph += dr;
        if (ph >= P) { ph -= P; idx++; }
        if (k == CQ) { emit(y, k); k = 0; }
    }
    rs.ph = ph;
    rs.idx = idx;
    rs.row = row;
    emit(y, k);
}

static PL_HOT1 void rs_push(const uint32_t *x, uint32_t m)
{
    while (m) {
        uint32_t room = RS_W + RS_TMAX - (uint32_t)rs.wn, k = m < room ? m : room, i;
        int32_t drop;
        for (i = 0; i < k; i++) rs_win[rs.wn + i] = x[i];
        rs.wn += (int32_t)k;
        x += k;
        m -= k;
        rs_run();
        drop = rs.idx - rs.L + 1 - rs.wb;  /* the frames no point needs any more */
        if (drop > rs.wn) drop = rs.wn;
        if (drop > 0) {
            for (i = 0; i < (uint32_t)(rs.wn - drop); i++) rs_win[i] = rs_win[i + (uint32_t)drop];
            rs.wb += drop;
            rs.wn -= drop;
        }
        if (cv.n >= cv.cap) return;
    }
}

static void last(const uint32_t *x, uint32_t m)
{
    if (rs.on) rs_push(x, m);
    else emit(x, m);
}

static void conv_flush(void)
{
    static const uint32_t z[RS_TMAX];
    if (rs.on) rs_push(z, (uint32_t)rs.L + 2u);   /* (the last points' right half: zeros) */
}

static uint32_t frames_at(uint32_t n, uint32_t r) { return n / r * PL_SR + n % r * PL_SR / r; }

const char *wav_import(const char *src, const char *dst, wav_res_t *res, void (*progress)(uint32_t, uint32_t))
{
    FIL f;
    UINT got;
    struct wavh w;
    const char *err = 0;
    uint8_t h[44], *imp_io, *imp_ob;
    uint32_t frames, done = 0, fpos, left, carry = 0, t0 = uptime_ms();
    if (f_open(&f, src, FA_READ) != FR_OK) return "can't open";
    if ((err = wav_head(&f, &w))) { f_close(&f); return err; }
    if (!(imp_io = (uint8_t *)pool_alloc(2u * WOUT_BUF + 64u))) { f_close(&f); return "no memory"; }
    imp_ob = imp_io + WOUT_BUF + 64;      /* (16-aligned, as the pool's block) */
    frames = w.data_len / w.align;
    memset(&cv, 0, sizeof cv);
    memset(&rs, 0, sizeof rs);
    cv.stereo = w.ch >= 2;
    if (w.rate != PL_SR && rs_init(w.rate)) { f_close(&f); pool_free(imp_io); return "rate not read"; }
    cv.cap = frames_at(frames, w.rate);
    if (cv.cap < 64) err = "too short";
    else if (wout_open(&cv.w, dst, 44 + cv.cap * (cv.stereo ? 4u : 2u), imp_ob)) err = "can't write";
    if (err) {
        f_close(&f);
        if (rs.tab) pool_free(rs.tab);
        pool_free(imp_io);
        return err;
    }
    wav_header(h, cv.cap, cv.stereo);
    wout_put(&cv.w, h, 44);               /* (the header in the first write) */
    f_lseek(&f, w.data);
    fpos = w.data;
    left = frames * w.align;
    if (w.fmt == 1 && w.bits == 16 && w.ch <= 2 && w.rate == PL_SR) {
        while (left && !cv.w.err && (got = wout_from(&cv.w, &f, left))) {
            left -= got;
            if (progress && ((frames * w.align - left) & 0x3ffffu) < got) progress((frames * w.align - left) / w.align, frames);
        }
        cv.n = frames - (left + w.align - 1u) / w.align;
        left = 0;
    }
    while (left && cv.n < cv.cap && !cv.w.err) {   /* reads that end on a cluster: whole sectors, one command */
        uint32_t want = WOUT_BUF - carry, n, i, end;
        if (want > left) want = left;
        end = (fpos + want) & ~(WOUT_BUF - 1u);
        if (end > fpos && want < left) want = end - fpos;
        if (f_read(&f, imp_io + carry, want, &got) != FR_OK || !got) break;
        fpos += got;
        left -= got;
        got += carry;
        n = got / w.align;
        for (i = 0; i < n; i += CQ) {
            uint32_t m = n - i < CQ ? n - i : CQ;
            decode(imp_io + i * w.align, m, &w);
            last(pk, m);
        }
        carry = got - n * w.align;        /* a frame cut by the cluster: to the front */
        for (i = 0; i < carry; i++) imp_io[i] = imp_io[n * w.align + i];
        done += n;
        if (progress && (done & 0xffffu) < n) progress(done, frames);
    }
    f_close(&f);
    conv_flush();
    if (cv.on) wout_le16(&cv.w, obs, cv.on);
    if (rs.tab) pool_free(rs.tab);
    wav_header(h, cv.n, cv.stereo);
    if (cv.n < 64) err = "too short";
    if (wout_close(&cv.w, h, 44, !err)) err = err ? err : "write error";
    pool_free(imp_io);
    res->frames = cv.n;
    res->stereo = (uint8_t)cv.stereo;
    res->ms = uptime_ms() - t0;
    res->rate = w.rate;
    res->sinc = (uint8_t)rs.on;
    res->phases = rs.on ? rs.P : 0;
    return err;
}

/* ---------------------------------------------------------------- the browser's preview */
/* 1200 log2(rate / PL_SR): the pitch that plays a sample of that rate at its own speed (integer: no FPU, no 64-bit) */
int32_t wav_rate_cents(uint32_t rate)
{
    uint32_t num = rate, den = PL_SR, x;
    int32_t oct = 0, frac = 0, i;
    if (!rate) return 0;
    while (num >= 2u * den) { den <<= 1; oct++; }
    while (num < den) { num <<= 1; oct--; }
    x = (num << 12) / den;                /* [1, 2) in Q14 (num < 2^19: num << 12 fits) */
    x = x << 2 | (((num << 12) % den) << 2) / den;
    for (i = 0; i < 14; i++) {            /* the fraction's bits: square (rounded, < 2^30), a bit when past 2 */
        x = (x * x + 8192u) >> 14;
        frac <<= 1;
        if (x >= 32768u) { x = (x + 1u) >> 1; frac |= 1; }
    }
    return oct * 1200 + (frac * 1200 + 8192) / 16384;
}

/* the UI task's and reentrant (the import task decodes meanwhile: no static buffer of the import here) */
const char *wav_preview(const char *path, uint32_t max_bytes, pl_smp_t *s, uint32_t *rate, int *cut, void **mem,
                        void (*ready)(void *ctx), void *ctx)
{
    FIL f;
    UINT got;
    struct wavh w;
    const char *err;
    uint8_t *rd;
    int16_t *o;
    uint32_t k, ch, frames, have, left, carry = 0, done = 0, at = 0, i, n, rg = 0x9e3779b9u;
    int fired = 0;
    *mem = 0;
    if (f_open(&f, path, FA_READ) != FR_OK) return "can't open";
    if ((err = wav_head(&f, &w))) { f_close(&f); return err; }
    k = w.rate > 8u * PL_SR ? 2u : 1u;    /* (192 kHz: one frame in two, the voice's step stays under 8x) */
    ch = w.ch >= 2 ? 2u : 1u;
    have = w.data_len / w.align;
    frames = have;
    if (frames > max_bytes / w.align) frames = max_bytes / w.align;   /* (the read's time) */
    if (frames / k > max_bytes / (2u * ch)) frames = max_bytes / (2u * ch) * k;   /* (the memory) */
    frames -= frames % k;
    *cut = frames < have;
    if (frames / k < 64) { f_close(&f); return "too short"; }
    if (!(o = (int16_t *)pool_alloc((frames / k + PL_PADF) * ch * 2u))) { f_close(&f); return "no memory"; }
    if (!(rd = (uint8_t *)pool_alloc(WOUT_BUF + 64u))) { pool_free(o); f_close(&f); return "no memory"; }
    memset(s, 0, sizeof *s);
    s->pcm = o;
    s->frames = frames / k;
    s->stereo = (uint8_t)(ch == 2);
    *rate = w.rate / k;
    f_lseek(&f, w.data);
    left = frames * w.align;
    while (left) {
        uint32_t want = WOUT_BUF - carry;
        const uint8_t *p;
        if (want > left) want = left;
        if (f_read(&f, rd + carry, want, &got) != FR_OK || !got) break;
        left -= got;
        got += carry;
        n = got / w.align;
        for (i = 0, p = rd; i < n; i++, p += w.align, at++) {
            const uint8_t *q = p + (ch == 2 ? w.bits / 8u : 0u);
            int32_t l, r;
            if (at % k) continue;
            switch (w.bits) {
            case 16: l = (int16_t)le16(p); r = (int16_t)le16(q); break;
            case 8: l = (int32_t)((uint32_t)(p[0] ^ 0x80u) << 24) >> 16; r = (int32_t)((uint32_t)(q[0] ^ 0x80u) << 24) >> 16; break;
            default: l = d16(s24(p, &w), &rg); r = d16(s24(q, &w), &rg); break;
            }
            o[done * ch] = (int16_t)l;
            if (ch == 2) o[done * ch + 1] = (int16_t)r;
            done++;
        }
        carry = got - n * w.align;        /* a frame cut by the read: to the front */
        for (i = 0; i < carry; i++) rd[i] = rd[n * w.align + i];
        if (!fired && ready && done >= 64) { fired = 1; ready(ctx); }   /* it sounds now: the reads stay ahead */
    }
    f_close(&f);
    pool_free(rd);
    if (!fired && done < 64) { pool_free(o); return "read error"; }
    memset(o + done * ch, 0, (frames / k - done + PL_PADF) * ch * 2u);   /* (what a read left out: silence; the
                                          * voice is far behind, it gets there after this) */
    *mem = o;
    if (!fired && ready) ready(ctx);
    return 0;
}

/* ---------------------------------------------------------------- our files */
int16_t *wav_read_whole(void *fh, uint32_t data_off, uint32_t frames, int stereo, void **mem)
{
    uint32_t fb = stereo ? 4u : 2u, bytes = data_off + frames * fb, rl = (bytes + 511u) & ~511u, off, sz;
    uint8_t *blk, *base;
    int16_t *pcm;
    if (data_off > 64 || (data_off & 3u)) return 0;
    sz = 64u + (frames + PL_PADF) * fb;
    if (sz < 64u - data_off + rl) sz = 64u - data_off + rl;
    if (!(blk = (uint8_t *)pool_alloc(sz + 16u))) return 0;
    pcm = (int16_t *)(void *)(blk + 64);  /* 16-aligned; the file's byte 0 at pcm - data_off (4-aligned) */
    base = blk + 64 - data_off;
    for (off = 0; off < rl; off += WOUT_BUF) {   /* whole clusters, straight into place */
        uint32_t n = rl - off < WOUT_BUF ? rl - off : WOUT_BUF;
        if (sf_read_le16(fh, off, base + off, n) != (int)n) { pool_free(blk); return 0; }
    }
    memset((uint8_t *)pcm + frames * fb, 0, PL_PADF * fb);
    *mem = blk;
    return pcm;
}

int wav_frames(const pl_smp_t *s, uint32_t first, uint32_t n, int16_t *dst)
{
    uint32_t ch = s->stereo ? 2u : 1u;
    if (first > s->frames) return -1;
    if (n > s->frames - first) {          /* (past the end: zeros) */
        memset(dst + (s->frames - first) * ch, 0, (n - (s->frames - first)) * ch * 2u);
        n = s->frames - first;
    }
    if (s->pcm) {
        memcpy(dst, s->pcm + first * ch, n * ch * 2u);
        return 0;
    }
    if (sf_read((sfile_t *)s->fh, s->data_off + first * ch * 2u, dst, n * ch * 2u) != (int)(n * ch * 2u)) return -1;
    le16_in(dst, n * ch);
    return 0;
}

/* frames [a, b) of s by pieces into io (CPU order), each piece to fn */
static int pieces(const pl_smp_t *s, uint32_t a, uint32_t b, void (*fn)(const int16_t *, uint32_t, void *), void *ctx,
                  void (*progress)(uint32_t, uint32_t))
{
    uint32_t ch = s->stereo ? 2u : 1u, per = WOUT_BUF / (2u * ch), p = a;
    while (p < b) {
        uint32_t n = b - p < per ? b - p : per;
        if (s->fh && !s->pcm) {           /* a piece ends on a cluster of the file */
            uint32_t off = s->data_off + p * ch * 2u, end = (off + n * ch * 2u) & ~(WOUT_BUF - 1u);
            if (end > off && p + n < b) n = (end - off) / (ch * 2u);
        }
        if (s->pcm) fn(s->pcm + p * ch, n, ctx);
        else {
            if (wav_frames(s, p, n, (int16_t *)(void *)io)) return -1;
            fn((const int16_t *)(const void *)io, n, ctx);
        }
        p += n;
        if (progress) progress(p - a, b - a);
    }
    return 0;
}

static void peak_fn(const int16_t *x, uint32_t n, void *ctx)
{
    uint32_t *pk = (uint32_t *)ctx, i, ch = pk[1];
    for (i = 0; i < n * ch; i++) {
        uint32_t v = (uint32_t)(x[i] < 0 ? -x[i] : x[i]);
        if (v > pk[0]) pk[0] = v;
    }
}

uint32_t wav_peak(const pl_smp_t *s, uint32_t a, uint32_t b, void (*progress)(uint32_t, uint32_t))
{
    uint32_t pk[2] = { 0, s->stereo ? 2u : 1u };
    pieces(s, a, b, peak_fn, pk, progress);
    return pk[0];
}

struct copy_ctx { wout_t w; uint32_t ch, gain; int emph; int32_t lp[2]; int16_t t[512]; };
#define EMPH_K (PL_SR_HZ == 22050 ? 18840 : 11400)   /* 1 - e^(-2 pi 3000 / PL_SR), Q15 */
static void copy_fn(const int16_t *x, uint32_t n, void *ctx)
{
    struct copy_ctx *c = (struct copy_ctx *)ctx;
    uint32_t m = n * c->ch;
    if (c->emph) {                        /* x + (x - its lows): the lows one pole at ~3 kHz, Q8 */
        while (m) {
            uint32_t k = m < 512u ? m : 512u, i;
            for (i = 0; i < k; i++) {
                int32_t *l = &c->lp[c->ch == 2 ? i & 1u : 0], v = (int32_t)x[i] * 256;
                *l += cf_mulq15(v - *l, EMPH_K);
                c->t[i] = (int16_t)sat16(2 * (int32_t)x[i] - (*l >> 8));
            }
            wout_le16(&c->w, c->t, k);
            x += k;
            m -= k;
        }
        return;
    }
    if (c->gain == 4096u) { wout_le16(&c->w, x, m); return; }
    while (m) {                           /* (the normalize's gain, Q12) */
        uint32_t k = m < 512u ? m : 512u, i;
        for (i = 0; i < k; i++) c->t[i] = (int16_t)sat16(((int32_t)x[i] * (int32_t)c->gain) >> 12);
        wout_le16(&c->w, c->t, k);
        x += k;
        m -= k;
    }
}

static int copy_x(const pl_smp_t *s, uint32_t a, uint32_t b, const char *dst, uint32_t gain_q12, int emph,
                  void (*progress)(uint32_t, uint32_t))
{
    static struct copy_ctx c;
    uint8_t h[44];
    int bad;
    if (b > s->frames) b = s->frames;
    if (a >= b) return -1;
    c.ch = s->stereo ? 2u : 1u;
    c.gain = gain_q12;
    c.emph = emph;
    c.lp[0] = c.lp[1] = 0;
    if (wout_open(&c.w, dst, 44 + (b - a) * c.ch * 2u, obuf)) return -1;
    wav_header(h, b - a, s->stereo);
    wout_put(&c.w, h, 44);
    bad = pieces(s, a, b, copy_fn, &c, progress);
    return wout_close(&c.w, h, 44, !bad) || bad ? -1 : 0;
}

int wav_copy(const pl_smp_t *s, uint32_t a, uint32_t b, const char *dst, uint32_t gain_q12,
             void (*progress)(uint32_t, uint32_t))
{
    return copy_x(s, a, b, dst, gain_q12, 0, progress);
}

int wav_emphasis(const pl_smp_t *s, uint32_t a, uint32_t b, const char *dst, void (*progress)(uint32_t, uint32_t))
{
    return copy_x(s, a, b, dst, 4096u, 1, progress);
}

int wav_merge(const char *dst, const struct wav_src *src, int n, int mul, void (*progress)(uint32_t, uint32_t))
{
    enum { CH = 4096 };
    static wout_t w;
    uint8_t h[44];
    uint32_t len = 0, at, i;
    int st = 0, k, bad = 0;
    int16_t *x;
    int32_t *y;
    for (k = 0; k < n; k++) {
        st |= src[k].s->stereo;
        if (!k || (mul ? src[k].n < len : src[k].n > len)) len = src[k].n;
    }
    x = (int16_t *)pool_alloc(CH * 4u);
    y = (int32_t *)pool_alloc(CH * 8u);
    if (!x || !y || !len || wout_open(&w, dst, 44 + len * (st ? 4u : 2u), obuf)) {
        if (x) pool_free(x);
        if (y) pool_free(y);
        return -1;
    }
    wav_header(h, len, st);
    wout_put(&w, h, 44);
    for (at = 0; at < len && !bad; at += CH) {
        uint32_t m = len - at < CH ? len - at : CH, ch = st ? 2u : 1u;
        for (k = 0; k < n; k++) {
            uint32_t q = at >= src[k].n ? 0 : src[k].n - at < m ? src[k].n - at : m, ss = src[k].s->stereo;
            if (q && wav_frames(src[k].s, src[k].a + at, q, x)) { bad = 1; break; }
            for (i = 0; i < m * ch; i++) {
                uint32_t f = i / ch;
                int32_t v = f < q ? ((int32_t)x[ss ? (ch == 2 ? i : 2 * f) : f] * src[k].gain) >> 15 : 0;
                y[i] = !k ? v : mul ? (sat16(y[i]) * v) >> 15 : y[i] + v;
            }
        }
        for (i = 0; i < m * ch; i++) x[i] = (int16_t)sat16(y[i]);
        wout_le16(&w, x, m * ch);
        if (progress) progress(at + m, len);
    }
    pool_free(x);
    pool_free(y);
    return wout_close(&w, h, 44, !bad) || bad ? -1 : 0;
}

static wout_t ow;
static uint8_t oh[44];
static uint32_t ofr;
int wav_out_begin(const char *path, uint32_t max)
{
    if (wout_open(&ow, path, 44 + max * 4u, obuf)) return -1;
    wav_header(oh, 0, 1);
    wout_put(&ow, oh, 44);
    return 0;
}
void wav_out_put(const int16_t *x, uint32_t frames) { wout_le16(&ow, x, frames * 2u); }
int wav_out_end(uint32_t frames, int ok)
{
    ofr = frames;
    wav_header(oh, frames, 1);
    return wout_close(&ow, oh, 44, ok);
}
uint32_t wav_out_frames(void) { return ofr; }

int wav_write(const char *path, const int16_t *a, uint32_t na, const int16_t *b, uint32_t nb, int stereo)
{
    static wout_t w;
    uint8_t h[44];
    uint32_t ch = stereo ? 2u : 1u;
    if (wout_open(&w, path, 44 + (na + nb) * ch * 2u, obuf)) return -1;
    wav_header(h, na + nb, stereo);
    wout_put(&w, h, 44);
    if (na) wout_le16(&w, a, na * ch);
    if (nb) wout_le16(&w, b, nb * ch);
    return wout_close(&w, h, 44, 1);
}

void wav_peaks(pl_smp_t *s)
{
    uint32_t len = s->frames, ch = s->stereo ? 2u : 1u, c;
    int16_t *t = (int16_t *)(void *)io;
    for (c = 0; c < PL_PEAKS; c++) {
        uint32_t a = len / PL_PEAKS * c + len % PL_PEAKS * c / PL_PEAKS;
        uint32_t e = len / PL_PEAKS * (c + 1u) + len % PL_PEAKS * (c + 1u) / PL_PEAKS, n = e - a, st = 1, i, pk = 0;
        if (s->pcm) {                     /* in memory: 64 frames a column */
            st = n / 64u + 1u;
            t = s->pcm + a * ch;
        } else {                          /* streamed: 512 frames at the column's start (one small read) */
            if (n > 512u) n = 512u;
            t = (int16_t *)(void *)io;
            if (wav_frames(s, a, n, t)) n = 0;
        }
        for (i = 0; i < n; i += st) {
            uint32_t v = (uint32_t)(t[i * ch] < 0 ? -t[i * ch] : t[i * ch]);
            if (ch == 2) {
                uint32_t r = (uint32_t)(t[i * 2 + 1] < 0 ? -t[i * 2 + 1] : t[i * 2 + 1]);
                if (r > v) v = r;
            }
            if (v > pk) pk = v;
        }
        s->peaks[c] = (uint8_t)(pk > 32767u ? 255u : pk >> 7);
    }
}

int file_stat(const char *path, uint32_t *size)
{
    FILINFO fi;
    if (f_stat(path, &fi) != FR_OK) return 0;
    if (size) *size = (uint32_t)fi.fsize;
    return fi.fattrib & AM_DIR ? 2 : 1;
}
