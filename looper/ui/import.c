/* SPDX-License-Identifier: MIT
 * LOOPER: samples into tracks (import.h).  A task below the UI (priority 1): it has the CPU and the card that the loops,
 * the takes and the keys leave.
 *   import   any WAV (4..192 kHz, 8 / 16 / 24 / 32 bits, float; its first two channels) -> EDIT.TMP, the track's take as it is:
 *            repitch is the engine's work, at any tempo.  44.1 or 48 kHz, 16 bits, stereo: its sectors, no sample looked at;
 *            other bits: 16 (TPDF dither); other rates: 44.1 kHz (core/sample.c's sinc).  A sound much shorter than a bar
 *            goes by SRCn.WAV and a render (cut: silence after it)
 *   render   SRCn.WAV, or a take -> EDIT.TMP, the bars asked for (repitch: its range, as it is)
 * The UI makes EDIT.TMP the track's take (disk_adopt).
 *   defrag   a take in pieces -> EDIT.TMP, the same bytes in one run
 *   version  a take -> EDIT.TMP, for another tempo with its pitch (or its speed) kept, and / or through its track's insert
 *            (FREEZE: core/insoff.c).  Always from the take
 * Every file it writes is one run of clusters (out_open), so a loop's block is always one command of the card. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"
#include "kfile.h"
#include "cfint.h"
#include "lp.h"
#include "lpsec.h"
#include "sample.h"
#include "insoff.h"
#include "sfile.h"
#include "disk.h"
#include "import.h"
#include "cpulog.h"

edit_t edits[LP_TR];

#define IOB   32768u
#define CBLK  8192u                       /* frames of a cached block: 32 KB, one command */
#define NCACHE 3u
enum { J_IMPORT, J_RENDER, J_DEFRAG, J_VER };
enum { ST_IDLE, ST_RUN, ST_DONE };
static struct {
    volatile uint8_t st, stop;
    uint8_t kind;
    int t;
    char path[320];
    edit_t e;
    uint32_t bar_fr, bpm10, len, rate;    /* rate: of what it makes */
    take_t k;                             /* J_VER: the take, and the insert (type 0: none) */
    ins_t ins;
    const char *err;
    volatile uint32_t done, total;
} job;
static volatile uint8_t defrag_left;      /* tracks, a bit each */
static TaskHandle_t task_h;
typedef struct {                          /* from the pool while a job runs */
    uint8_t in[IOB + 512], out[IOB];
    uint32_t cache[NCACHE][CBLK];
    uint32_t sm[SM_WORK / 4u];
} mem_t;
static mem_t *M;

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h, l;
    cf_umul64(a, b, &h, &l);
    return cf_udiv64(h, l, c, 0);
}

/* ---------------------------------------------------------------- any WAV */
struct wavh { uint32_t fmt, ch, rate, bits, align, data, frames; };
static const char *wav_head(FIL *f, struct wavh *w)
{
    UINT got;
    uint8_t h[40];
    uint32_t pos = 12, len, n = 0;
    memset(w, 0, sizeof *w);
    if (f_read(f, h, 12, &got) != FR_OK || got != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return "not a WAV";
    while (!w->data && f_lseek(f, pos) == FR_OK && f_read(f, h, 8, &got) == FR_OK && got == 8) {
        len = le32(h + 4);
        if (!memcmp(h, "fmt ", 4)) {
            if (f_read(f, h, len < sizeof h ? len : sizeof h, &got) != FR_OK || got < 16) break;
            w->fmt = le16(h);
            w->ch = le16(h + 2);
            w->rate = le32(h + 4);
            w->align = le16(h + 12);
            w->bits = le16(h + 14);
            if (w->fmt == 0xfffeu && got >= 26) w->fmt = le16(h + 24);
        } else if (!memcmp(h, "data", 4)) w->data = pos + 8u, n = len;
        if (len > 0xfffffff0u - pos - 8u) break;
        pos += 8u + len + (len & 1u);
    }
    if (!w->align || !w->data) return "no fmt / data";
    if (!((w->fmt == 1 && (w->bits == 8 || w->bits == 16 || w->bits == 24 || w->bits == 32)) || (w->fmt == 3 && w->bits == 32)))
        return "format not read";
    if (!w->ch || w->ch > 8 || w->align != w->ch * w->bits / 8u || w->rate < 4000 || w->rate > 192000) return "format not read";
    if (f_size(f) < w->data) return "cut short";
    if (n > (uint32_t)f_size(f) - w->data) n = (uint32_t)f_size(f) - w->data;
    w->frames = n / w->align;
    return w->frames < 64u ? "too short" : 0;
}

const char *wav_info(const char *path, wav_info_t *i)
{
    FIL f;
    struct wavh w;
    const char *e;
    if (f_open(&f, path, FA_READ) != FR_OK) return "can't open";
    e = wav_head(&f, &w);
    f_close(&f);
    i->rate = w.rate, i->bits = w.bits, i->ch = w.ch, i->frames = w.frames, i->flt = w.fmt == 3;
    return e;
}

/* 24 bits to 16: TPDF dither, digital silence and exact values kept */
INL int32_t d16(int32_t v, uint32_t *s)
{
    uint32_t x = *s;
    if (!(v & 0xff)) return v >> 8;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    *s = x;
    return cf_sat16((v + (int32_t)(x & 0xffu) + (int32_t)((x >> 8) & 0xffu) - 255 + 128) >> 8);
}
static int32_t f24(uint32_t b)            /* IEEE single, full scale 1.0 (no FPU) */
{
    int32_t e = (int32_t)((b >> 23) & 0xffu) - 127, v;
    if (e < -24) return 0;
    v = e >= 0 ? 8388607 : (int32_t)(((b & 0x7fffffu) | 0x800000u) >> -e);
    return b >> 31 ? -v : v;
}
INL int32_t s16(const uint8_t *p, uint32_t bits, uint32_t flt, uint32_t *x)
{
    switch (bits) {
    case 16: return (int16_t)le16(p);
    case 8:  return (int32_t)(p[0] - 128) * 256;
    case 24: return d16((int32_t)((uint32_t)p[2] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 8) >> 8, x);
    default: return d16(flt ? f24(le32(p)) : (int32_t)le32(p) >> 8, x);
    }
}
/* one loop a format (bits, flt: constants).  The bytes by lines into SRAM first: one alone from the SDRAM costs 24 cycles */
#define LB 256u
static uint8_t lb[LB + 16u] LP_S1H;
static uint32_t dith = 0x12345678u;
INL void frames(const uint8_t *p, uint32_t n, uint32_t a, uint32_t b, uint32_t bits, uint32_t flt, uint32_t *d)
{
    uint32_t x = dith, m = LB / a - 1u;    /* (a <= 32; the first line begins before p) */
    while (n) {
        uint32_t k = n < m ? n : m, o = (uint32_t)((uintptr_t)p & 15u), i;
        const uint8_t *q = lb + o;
        cf_lines(lb, p - o, (o + k * a + 15u) >> 4);
        for (i = k; i; i--, q += a) {
            int32_t l = s16(q, bits, flt, &x), r = b ? s16(q + b, bits, flt, &x) : l;
            *d++ = cf_pack16(l, r);
        }
        p += k * a;
        n -= k;
    }
    dith = x;
}
static LP_COOL void decode(const uint8_t *p, uint32_t n, const struct wavh *w, uint32_t *d)
{
    uint32_t a = w->align, b = w->ch > 1 ? w->bits / 8u : 0;
    if (w->bits == 16) frames(p, n, a, b, 16, 0, d);
    else if (w->bits == 24) frames(p, n, a, b, 24, 0, d);
    else if (w->bits == 8) frames(p, n, a, b, 8, 0, d);
    else if (w->fmt == 3) frames(p, n, a, b, 32, 1, d);
    else frames(p, n, a, b, 32, 0, d);
}

/* the file as sm_convert reads it: in order, through 32 KB at whole sectors */
static struct { FIL f; struct wavh w; uint32_t off, n; } rd;   /* off, n: the bytes in M->in */
static int wav_get(void *ctx, uint32_t pos, uint32_t n, uint32_t *d)
{
    (void)ctx;
    if (job.stop) return -1;
    while (n) {
        uint32_t at = rd.w.data + pos * rd.w.align, k;
        if (at < rd.off || at + rd.w.align > rd.off + rd.n) {
            UINT got;
            rd.off = at & ~511u;
            if (f_lseek(&rd.f, rd.off) != FR_OK || f_read(&rd.f, M->in, IOB, &got) != FR_OK) return -1;
            rd.n = got;
            if (at + rd.w.align > rd.off + rd.n) return -1;
        }
        k = (rd.off + rd.n - at) / rd.w.align;
        if (k > n) k = n;
        decode(M->in + (at - rd.off), k, &rd.w, d);
        pos += k;
        d += k;
        n -= k;
    }
    return 0;
}

/* ---------------------------------------------------------------- one of ours, read anywhere */
static take_rd_t tk;                      /* the job's */
int take_get(void *ctx, uint32_t pos, uint32_t n, uint32_t *d)
{
    take_rd_t *r = (take_rd_t *)ctx;
    if (r->stop && *r->stop) return -1;
    while (n) {
        uint32_t b = pos / r->blk, o = pos % r->blk, k = r->blk - o < n ? r->blk - o : n, i, s = 0;
        for (i = 0; i < r->n && r->no[i] != b; i++) if (r->use[i] < r->use[s]) s = i;
        if (i == r->n) {
            uint32_t off = TAKE_HDR + b * r->blk * 4u, m = (r->size - off + 511u) & ~511u;
            i = s;
            r->no[i] = 0xffffffffu;
            if (sf_read_le16(r->f, off, r->mem + i * r->blk, m < r->blk * 4u ? m : r->blk * 4u) < 0) return -1;
            r->no[i] = b;
        }
        r->use[i] = ++r->tick;
        memcpy(d, r->mem + i * r->blk + o, k * 4u);
        pos += k;
        d += k;
        n -= k;
    }
    return 0;
}

/* ---------------------------------------------------------------- the file that is written: one run */
static struct { FIL f; uint32_t n, runs; int bad; } out;

/* need free clusters in a row, looked for from the card's middle on (the takes grow from FatFs's own place): the first of
 * them, or 0.  64 sectors of the FAT at a time: the takes and the loops have the card in between */
static uint32_t free_run(FATFS *fs, uint32_t need)
{
    uint32_t c = fs->n_fatent / 2u, left = fs->n_fatent, first = 0, run = 0;
    if (fs->fs_type != FS_FAT32) return 0;
    while (left && !job.stop) {
        uint32_t s = c / 128u, n = (fs->n_fatent + 127u) / 128u - s, e, r;
        const uint32_t *fat = (const uint32_t *)(const void *)M->in;
        if (n > IOB / 512u) n = IOB / 512u;
        if (!ff_mutex_take(fs->ldrv)) return 0;
        r = (uint32_t)sd_read((uint32_t)fs->fatbase + s, n, M->in);
        if ((uint32_t)(fs->winsect - fs->fatbase) - s < n) memcpy(M->in + ((uint32_t)(fs->winsect - fs->fatbase) - s) * 512u, fs->win, 512);
        ff_mutex_give(fs->ldrv);
        if (r) return 0;
        for (e = (s + n) * 128u; c < e && c < fs->n_fatent && left; c++, left--) {
            if (c < 3u || (fat[c - s * 128u] & 0xffffff0fu)) { run = 0; continue; }
            if (!run++) first = c;
            if (run >= need) return first;
        }
        if (c >= fs->n_fatent) c = 0, run = 0;
    }
    return 0;
}

static const char *out_open(const char *path, uint32_t bytes)
{
    FATFS *fs;
    DWORD nfree;
    uint32_t cb, at, c, prev = 0;
    memset(&out, 0, sizeof out);
    f_unlink(path);
    if (f_getfree("", &nfree, &fs) != FR_OK) return "card error";
    cb = fs->csize * 512u;
    if (nfree < bytes / cb + 8u) return "card full";
    if (f_open(&out.f, path, FA_WRITE | FA_READ | FA_CREATE_ALWAYS) != FR_OK) return "can't write";
    if ((c = free_run(fs, bytes / cb + 1u)) && ff_mutex_take(fs->ldrv)) {
        fs->last_clst = c - 1u;
        ff_mutex_give(fs->ldrv);
    }
    for (at = 0; at < bytes && !job.stop;) {   /* (a little at a time: the disk task's file work waits for it) */
        at = bytes - at > cb ? at + cb : bytes;
        if (f_lseek(&out.f, at) != FR_OK || f_tell(&out.f) != at) { f_close(&out.f); f_unlink(path); return "card full"; }
        if (out.f.clust != prev + 1u) out.runs++;
        prev = out.f.clust;
    }
    if (f_lseek(&out.f, TAKE_HDR) != FR_OK) out.bad = 1;
    return 0;
}
static void out_flush(void)
{
    UINT put = 0;
    if (out.n && (f_write(&out.f, M->out, out.n, &put) != FR_OK || put != out.n)) out.bad = 1;
    out.n = 0;
}
static int out_put(void *ctx, const uint32_t *x, uint32_t n)
{
    (void)ctx;
    while (n) {
        uint32_t k = (IOB - out.n) / 4u, i;
        uint32_t *d = (uint32_t *)(void *)(M->out + out.n);
        if (k > n) k = n;
        for (i = 0; i < k; i++) { uint32_t v = x[i]; d[i] = (v & 0x00ff00ffu) << 8 | (v >> 8 & 0x00ff00ffu); }
        out.n += k * 4u;
        x += k;
        n -= k;
        if (out.n == IOB) out_flush();
    }
    return out.bad || job.stop ? -1 : 0;
}
static const char *out_close(const char *path, uint32_t frames, uint32_t lead, int ok)   /* frames 0: the header is written already */
{
    UINT put = 0;
    out_flush();
    if (ok && !out.bad && frames) {
        memset(M->out, 0, TAKE_HDR);
        take_header(M->out, frames, lead, job.rate);
        if (f_lseek(&out.f, 0) != FR_OK || f_write(&out.f, M->out, TAKE_HDR, &put) != FR_OK || put != TAKE_HDR) out.bad = 1;
    }
    if (f_close(&out.f) != FR_OK) out.bad = 1;
    if (!ok || out.bad) { f_unlink(path); return "card error"; }
    return 0;
}
static void progress(uint32_t d, uint32_t t) { job.done = d; job.total = t; }

/* ---------------------------------------------------------------- the jobs */
static void src_path(char *b, int n, int t)
{
    char f[12];
    snprintf(f, sizeof f, "SRC%d.WAV", t + 1);
    song_path(b, n, f);
}

/* The WAV's own bytes: a 16-bit stereo file is what a take is but for where its samples start.  Its sectors go in as they
 * are, 32 KB a command, and out again from the first sample's byte on, no sample touched; the sector that ends each piece
 * is the next one's first */
static int raw_copy(uint32_t frames)
{
    uint8_t *b = M->in;
    uint32_t o = rd.w.data & 511u, off = rd.w.data - o, left = frames * 4u, need = (o + left + 511u) & ~511u, at = 0, k = IOB + 512u, m;
    UINT put;
    for (;;) {
        if (k > need) k = need;
        if (k && sf_read_raw(tk.f, off, b + at, k) < 0) return -1;
        off += k, need -= k;
        m = left < IOB ? left : IOB;
        if (job.stop || f_write(&out.f, b + o, m, &put) != FR_OK || put != m) return -1;
        if (!(left -= m)) return 0;
        progress(frames - left / 4u, frames);
        memcpy(b, b + IOB, 512);
        at = 512, k = IOB;
    }
}
/* frames of a source's range that a loop of these bars plays, as a tape; 0: it has to be made (sm_render) */
static uint32_t tape_len(uint32_t n, uint32_t bars)
{
    n -= n % bars;                         /* (whole bars: that many frames less, at most) */
    return n >= 256u && take_ok(n, bars, song.beats) ? n : 0;
}

static void defaults(edit_t *e, uint32_t bars);
static const char *do_import(void)        /* 0: EDIT.TMP (e.from: FROM_TAKE), or SRCn.WAV (FROM_FILE) */
{
    char p[48];
    const char *err;
    sm_src_t s = { wav_get, 0, 0 };
    sm_dst_t d = { out_put, progress, 0 };
    uint32_t n, len = 0;
    int r;
    if (f_open(&rd.f, job.path, FA_READ) != FR_OK) return "can't open";
    rd.off = rd.n = 0;
    tk.f = 0;
    err = wav_head(&rd.f, &rd.w);
    s.frames = n = rd.w.frames;
    if (!err && rd.w.frames / rd.w.rate >= LP_MAXFR / LP_SR) err = "too long";
    job.rate = rd.w.rate == 48000u && n <= LP_MAXFR ? 48000u : LP_SR;
    if (!err && rd.w.rate != job.rate) n = muldiv(n, LP_SR, rd.w.rate);
    if (!err && n < 64u) err = "too short";
    if (!err) {
        job.e.from = FROM_FILE;
        job.e.frames = n;
        job.e.rate = job.rate;
        defaults(&job.e, 0);
        if (job.e.fit == FIT_REPITCH && (len = tape_len(n, job.e.bars))) n = job.len = job.e.frames = len, job.e.b = (int32_t)len;
        if (len) job.e.from = FROM_TAKE, song_path(p, sizeof p, "EDIT.TMP");
        else src_path(p, sizeof p, job.t);
        err = out_open(p, TAKE_HDR + n * 4u);
    }
    if (!err) {
        if (rd.w.fmt == 1 && rd.w.bits == 16 && rd.w.ch == 2 && !(rd.w.data & 3u) && rd.w.rate == job.rate && (tk.f = sf_open(job.path)))
            r = raw_copy(n);
        else r = sm_convert(&s, rd.w.rate == job.rate ? LP_SR : rd.w.rate, LP_SR, n, &d, M->sm);
        err = out_close(p, n, LP_SEAM, !r);
        if (r) err = "card error";
        sf_close(tk.f);
    }
    f_close(&rd.f);
    return err;
}

const char *take_open(take_rd_t *r, const char *p, uint32_t *mem, uint32_t blk, uint32_t n)
{
    uint32_t i;
    memset(r, 0, sizeof *r);
    if (!(r->f = sf_open(p))) return "can't open";
    r->size = sf_size(r->f);
    r->mem = mem;
    r->blk = blk;
    r->n = n;
    for (i = 0; i < n; i++) r->no[i] = 0xffffffffu;
    return 0;
}
static const char *open_take(const char *p)
{
    const char *e = take_open(&tk, p, M->cache[0], CBLK, NCACHE);
    tk.stop = &job.stop;
    return e;
}

void edit_path(char *b, int n, int t, const edit_t *e)
{
    if (e->from == FROM_FILE) src_path(b, n, t);
    else disk_file(b, n, t, e->id);
}
static const char *open_src(void)
{
    char p[48];
    edit_path(p, sizeof p, job.t, &job.e);
    return open_take(p);
}

/* the piece that is the loop, its end put on its start (dsplib/sedit.h) */
static struct { se_src_t s; se_par_t p; } cut;
static int cut_get(void *ctx, uint32_t pos, uint32_t n, uint32_t *d) { (void)ctx; return se_read(&cut.s, &cut.p, pos, n, d); }

static const char *do_render(void)
{
    char p[48];
    const char *err;
    sm_src_t s = { take_get, &tk, job.e.frames };
    sm_dst_t d = { out_put, progress, 0 };
    sm_par_t q = { SM_STRETCH, job.e.rev, job.e.pitch, job.e.gain, 0, 0, job.len, job.e.rate, 0 };
    int32_t a = job.e.a, b = job.e.b;
    uint32_t len;
    int r;
    job.rate = LP_SR;
    q.fit = job.e.fit == FIT_SONG || job.e.fit == FIT_REPITCH ? SM_REPITCH : job.e.fit == FIT_CUT ? SM_CUT : SM_STRETCH;
    if ((err = open_src())) return err;
    if (a > 0 && !q.rev && !job.e.exact) a = (int32_t)sm_attack(&s, (uint32_t)a, M->sm);   /* (an attack next to the start: all of it) */
    if (b < a + 64) b = a + 64 <= (int32_t)s.frames ? a + 64 : (int32_t)s.frames;
    if (job.e.fit == FIT_REPITCH && (len = tape_len((uint32_t)(b - a), job.e.bars))) {   /* the range as it is: its speed is the engine's */
        job.len = q.out = len;
        job.rate = job.e.rate;
        if (q.rev) a = b - (int32_t)len;
        else b = a + (int32_t)len;
    }
    cut.s.get = take_get, cut.s.ctx = &tk, cut.s.frames = job.e.frames, cut.s.rate = job.e.rate;
    memset(&cut.p, 0, sizeof cut.p);
    cut.p.a = a, cut.p.b = b, cut.p.join = job.e.join;
    q.joined = (uint8_t)se_joined(&cut.s, &cut.p);
    s.get = cut_get;
    s.frames = q.b = (uint32_t)(b - a);
    song_path(p, sizeof p, "EDIT.TMP");
    if (!(err = out_open(p, TAKE_HDR + job.len * 4u))) {
        r = sm_render(&s, &q, &d, M->sm);
        err = out_close(p, job.len, LP_SEAM, !r);
        if (r) err = r == -2 ? "4 times as fast at most" : "card error";
    }
    sf_close(tk.f);
    return err;
}

static const char *do_defrag(void)
{
    char p[48];
    const char *err;
    uint32_t off;
    UINT put;
    if ((err = open_src())) return err;
    song_path(p, sizeof p, "EDIT.TMP");
    if (!(err = out_open(p, tk.size))) {
        f_lseek(&out.f, 0);
        for (off = 0; off < tk.size && !out.bad && !job.stop; off += IOB) {
            uint32_t n = tk.size - off < IOB ? tk.size - off : IOB;
            if (sf_read(tk.f, off, M->in, n) != (int)n || f_write(&out.f, M->in, n, &put) != FR_OK || put != n) out.bad = 1;
            progress(off, tk.size);
        }
        err = out_close(p, 0, 0, !job.stop);
    }
    sf_close(tk.f);
    return err;
}

static const char *do_version(void)
{
    const take_t *k = &job.k;
    char p[48], h[48];
    const char *err;
    sm_src_t s = { take_get, &tk, k->len };
    sm_dst_t d = { out_put, progress, 0 };
    int r, cut = k->fit == FIT_CUT, other = job.len != k->len || k->rate != LP_SR, fx = job.ins.type;
    uint32_t lead = LP_SEAM, n;
    void *mem = 0;
    job.rate = LP_SR;
    song_path(p, sizeof p, "EDIT.TMP");
    song_path(h, sizeof h, "HALF.TMP");
    if ((err = open_src())) return err;
    if (!(cut && other) && sf_read(tk.f, 0, M->in, 64) == 64) lead = take_lead(M->in);   /* (a first hit ahead of bar 1) */
    if (other) {
        sm_par_t q = { cut ? SM_CUT : k->fit == FIT_REPITCH ? SM_REPITCH : SM_STRETCH, 0, 0, 0, 0, k->len, job.len, k->rate, 0 };
        const char *to = fx ? h : p;
        if (lead > LP_SEAM) lead = muldiv(lead, job.len, k->len);
        lead = lead < LP_SEAM ? LP_SEAM : lead > LP_PRE ? LP_PRE : lead;
        if (!(err = out_open(to, TAKE_HDR + job.len * 4u))) {
            r = sm_render(&s, &q, &d, M->sm);
            err = out_close(to, job.len, lead, !r);
            if (r) err = r == -2 ? "4 times as fast at most" : "card error";
        }
        sf_close(tk.f);
        if (err || !fx || (err = open_take(h))) return err;
        s.frames = job.len;
    }
    n = io_need(fx, job.ins.v);
    if (n && !(mem = pool_alloc(n))) err = "freeze: no memory";
    if (!err && !(err = out_open(p, TAKE_HDR + job.len * 4u))) {
        r = io_render(&s, &d, fx, job.ins.v, k->bars, k->beats, mem);
        err = out_close(p, job.len, lead, !r);
        if (r) err = "card error";
    }
    if (mem) pool_free(mem);
    sf_close(tk.f);
    if (other) f_unlink(h);
    return err;
}

/* a power of two of bars, the nearest to its length at the song's tempo; much shorter than a bar: a sound, as it is */
static void defaults(edit_t *e, uint32_t bars)
{
    uint32_t x = e->rate == LP_SR ? e->frames : muldiv(e->frames, LP_SR, e->rate), b = 1, bar = lp_e.bar_fr;
    e->a = 0;
    e->b = (int32_t)e->frames;
    e->join = e->exact = 0;
    e->pitch = 0;
    e->rev = 0;
    e->fit = FIT_REPITCH;
    e->gain = 0;
    if (bars) { e->bars = (uint16_t)bars; return; }
    while (b < 1024u && x / b > bar + bar * 2u / 5u) b <<= 1;
    e->bars = (uint16_t)b;
    if (x < bar / 5u * 3u) e->fit = FIT_CUT;
}
void edit_defaults(int t)
{
    defaults(&edits[t], edits[t].from == FROM_TAKE ? song.t[t].cur.bars : 0);
    if (edits[t].from == FROM_TAKE) edits[t].fit = song.t[t].cur.fit;
}

void edit_of(int t)
{
    edit_t *e = &edits[t];
    const take_t *k = &song.t[t].cur;
    if (job.st != ST_IDLE && job.t == t && job.kind < J_DEFRAG) return;
    if (e->from && e->made && e->made == k->id) return;
    if (e->from == FROM_TAKE && e->id == k->id) return;
    memset(e, 0, sizeof *e);
    if (!k->id) return;
    e->from = FROM_TAKE;
    e->id = k->id;
    e->frames = k->len;
    e->rate = k->rate;
    snprintf(e->name, sizeof e->name, "take %u", (unsigned)k->id);
    edit_defaults(t);
}

uint32_t imp_song_bpm(int t)
{
    const edit_t *e = &edits[t];
    return muldiv(e->rate * 600u, song.beats * (uint32_t)e->bars, (uint32_t)(e->b - e->a));
}

static void task(void *arg)
{
    static const char *const KIND[] = { "import", "render", "defrag", "version" };
    (void)arg;
    for (;;) {
        const char *err = 0;
        uint32_t t0 = uptime_ms();
        if (job.st != ST_RUN) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        M = (mem_t *)pool_alloc(sizeof *M);
        if (!M) err = "no memory";
        else if (job.kind == J_DEFRAG) err = do_defrag();
        else if (job.kind == J_VER) err = do_version();
        else {
            if (job.kind == J_IMPORT && !(err = do_import())) {
                klog("import T%d: %u Hz %u bits, %u frames, %u runs, %ums", job.t + 1, (unsigned)rd.w.rate, (unsigned)rd.w.bits,
                     (unsigned)job.e.frames, (unsigned)out.runs, (unsigned)(uptime_ms() - t0));
                t0 = uptime_ms();
                if (job.e.from == FROM_FILE) job.len = job.e.bars * job.bar_fr;
            }
            if (!err && (job.kind == J_RENDER || job.e.from == FROM_FILE)) err = do_render();
        }
        if (M) pool_free(M);
        M = 0;
        klog("%s T%d: %s, %u bars, fit %d pitch %d, %u runs, %ums", KIND[job.kind], job.t + 1, job.stop ? "given up" : err ? err : "ok",
             (unsigned)job.e.bars, job.e.fit, job.e.pitch, (unsigned)out.runs, (unsigned)(uptime_ms() - t0));
        cpulog_event("%s T%d %s %ums, %u frames, insert %u", KIND[job.kind], job.t + 1, job.stop ? "given up" : err ? err : "ok",
                     (unsigned)(uptime_ms() - t0), (unsigned)job.len, job.kind == J_VER ? job.ins.type : 0);
        job.err = err;
        __asm volatile("" ::: "memory");
        job.st = ST_DONE;
    }
}

void imp_start(void) { if (!task_h) xTaskCreate(task, "import", 1024, NULL, 1, &task_h); }

static int start(int kind, int t)
{
    job.kind = (uint8_t)kind;
    job.t = t;
    job.stop = 0;
    job.err = 0;
    job.done = 0;
    job.total = 1;
    job.bpm10 = 0;
    job.bar_fr = lp_e.bar_fr;
    __asm volatile("" ::: "memory");
    job.st = ST_RUN;
    xTaskNotifyGive(task_h);
    return 0;
}
/* a version under way: given up for what the user asks, or for good; returns when the card is free of it */
static void ver_off(void)
{
    char p[48];
    if (job.kind != J_VER || job.st == ST_IDLE) return;
    job.stop = 1;
    while (job.st == ST_RUN) delay_ms(3);
    if (!job.err) {
        song_path(p, sizeof p, "EDIT.TMP");
        f_unlink(p);
    }
    job.st = ST_IDLE;
}
int imp_ver(int t, const take_t *k, uint32_t len, const ins_t *i)
{
    if (job.st != ST_IDLE || defrag_left) return -1;
    memset(&job.e, 0, sizeof job.e);
    job.e.from = FROM_TAKE;
    job.e.id = k->id;
    job.e.bars = k->bars;
    job.e.fit = k->fit;
    job.k = *k;
    memset(&job.ins, 0, sizeof job.ins);
    if (i) job.ins = *i;
    job.len = len;
    return start(J_VER, t);
}
/* by fives: each one shown is the page drawn again */
static int percent(void) { return (int)muldiv(job.done, 20u, job.total ? job.total : 1u) * 5; }
int imp_ver_at(uint32_t *len, uint16_t *sfx, int *pct)
{
    if (job.kind != J_VER || job.st == ST_IDLE || job.stop) return 0;
    if (len) *len = job.len;
    if (sfx) *sfx = ins_key(&job.ins);
    if (pct) *pct = percent();
    return job.t + 1;
}
void imp_ver_stop(void) { if (job.kind == J_VER && job.st != ST_IDLE) job.stop = 1; }

int imp_file(int t, const char *path)
{
    const char *n = strrchr(path, '/');
    ver_off();
    if (job.st != ST_IDLE || strlen(path) >= sizeof job.path) return -1;
    strcpy(job.path, path);
    memset(&job.e, 0, sizeof job.e);
    snprintf(job.e.name, sizeof job.e.name, "%s", n ? n + 1 : path);
    job.e.name10 = (uint16_t)se_name_bpm10(n ? n + 1 : path);
    return start(J_IMPORT, t);
}
int imp_render(int t, uint32_t bpm10)
{
    ver_off();
    if (job.st != ST_IDLE) return -1;
    job.e = edits[t];
    job.len = edits[t].bars * (bpm10 ? lp_bar_frames(bpm10, song.beats) : lp_e.bar_fr);
    start(J_RENDER, t);
    job.bpm10 = bpm10;
    return 0;
}

static int defrag_next(void)
{
    int t;
    for (t = 0; t < LP_TR && !(defrag_left >> t & 1u); t++) ;
    if (t == LP_TR) return 0;
    defrag_left &= (uint8_t)~(1u << t);
    memset(&job.e, 0, sizeof job.e);
    job.e.from = FROM_TAKE;
    job.e.id = song.t[t].cur.id;
    job.e.bars = song.t[t].cur.bars;
    job.len = song.t[t].cur.len;
    start(J_DEFRAG, t);
    return 1;
}
int imp_defrag(void)
{
    int t, n = 0;
    ver_off();
    if (job.st != ST_IDLE) return -1;
    defrag_left = 0;
    for (t = 0; t < LP_TR; t++) {
        char p[48];
        sfile_t *f;
        if (!song.t[t].cur.id || lp_t[t].tk != TK_NONE) continue;
        disk_file(p, sizeof p, t, song.t[t].cur.id);
        if (!(f = sf_open(p))) continue;
        if (sf_runs(f) > 1u) defrag_left |= (uint8_t)(1u << t), n++;
        sf_close(f);
    }
    defrag_next();
    return n;
}

int imp_busy(int *t, int *pct)
{
    if (job.st == ST_IDLE || job.kind == J_VER) return 0;
    if (t) *t = job.kind == J_DEFRAG ? -1 : job.t;
    if (pct) *pct = percent();
    return 1;
}
void imp_cancel(void)
{
    char p[48];
    defrag_left = 0;
    job.stop = 1;
    while (job.st == ST_RUN) delay_ms(3);
    if (job.st == ST_DONE && !job.err) {
        song_path(p, sizeof p, "EDIT.TMP");
        f_unlink(p);
    }
    job.st = ST_IDLE;
}
int imp_done(imp_done_t *d)
{
    int t = job.t;
    if (job.st == ST_IDLE && defrag_left) defrag_next();
    if (job.st != ST_DONE) return 0;
    if (job.kind == J_VER && job.stop) { ver_off(); return 0; }
    if (!job.err && (lp_t[t].tk != TK_NONE || lp_e.rec == t)) return 0;   /* (its take first) */
    d->t = t;
    d->err = job.err;
    d->bpm10 = job.bpm10;
    d->e = job.kind == J_IMPORT ? &job.e : 0;
    d->how = job.kind == J_DEFRAG ? AD_SAME : job.kind == J_VER ? AD_VER : job.kind == J_RENDER && job.e.made && job.e.made == song.t[t].cur.id ? AD_REPLACE : AD_NEW;
    memset(&d->k, 0, sizeof d->k);
    d->k.id = job.e.id;                    /* (AD_SAME, AD_VER: the take it was made from) */
    d->k.bars = job.e.bars;
    d->k.beats = song.beats;
    d->k.fit = job.e.fit == FIT_SONG ? FIT_REPITCH : job.e.fit;
    d->k.len = job.len;
    d->k.rate = (uint16_t)job.rate;
    d->k.slen = job.len;
    d->k.sfx = job.kind == J_VER ? ins_key(&job.ins) : 0;
    if (job.kind >= J_DEFRAG && !job.err && song.t[t].cur.id != job.e.id) d->err = "changed meanwhile";
    job.st = ST_IDLE;
    return 1;
}

/* ---------------------------------------------------------------- the browser's preview: three seconds, in memory */
static int16_t *pv_mem;
void pv_stop(void)
{
    if (!pv_mem) return;
    lp_preview(0, 0);
    while (lp_previewing()) delay_ms(2);
    pool_free(pv_mem);
    pv_mem = 0;
}
int pv_play(const char *path, char *line, size_t n)
{
    static FIL f;
    static uint8_t b[4096 + 32] KBSS16;
    static uint32_t x[1025];
    struct wavh w;
    const char *err;
    uint32_t want = 3u * LP_SR, room, k = 0, ph = 0, step, in = 0;
    UINT got;
    pv_stop();
    if (f_open(&f, path, FA_READ) != FR_OK) { snprintf(line, n, "can't open"); return 0; }
    if ((err = wav_head(&f, &w))) { f_close(&f); snprintf(line, n, "%s", err); return 0; }
    room = pool_largest() / 4u;
    if (room < 16384u || !(pv_mem = (int16_t *)pool_alloc((want < room - 8192u ? want : (want = room - 8192u)) * 4u + LP_GUARD))) {
        f_close(&f);
        snprintf(line, n, "busy");
        return 0;
    }
    step = muldiv(w.rate, 65536u, LP_SR);  /* (lines between two frames: enough to hear what it is) */
    x[0] = 0;
    f_lseek(&f, w.data);
    while (k < want && in < w.frames) {
        uint32_t m = 4096u / w.align, j;
        if (m > 1024u) m = 1024u;
        if (m > w.frames - in) m = w.frames - in;
        if (f_read(&f, b, m * w.align, &got) != FR_OK || got < w.align) break;
        m = got / w.align;
        decode(b, m, &w, x + 1);
        in += m;
        for (; (j = ph >> 16) < m && k < want; k++, ph += step) {
            int32_t fr = (int32_t)(ph & 0xffffu) >> 1, l = (int32_t)x[j] >> 16, r = (int16_t)x[j];
            pv_mem[2u * k] = (int16_t)(l + ((((int32_t)x[j + 1u] >> 16) - l) * fr >> 15));
            pv_mem[2u * k + 1u] = (int16_t)(r + (((int16_t)x[j + 1u] - r) * fr >> 15));
        }
        ph -= m << 16;
        x[0] = x[m];
    }
    f_close(&f);
    if (k < 64u) { pool_free(pv_mem); pv_mem = 0; snprintf(line, n, "can't read"); return 0; }
    lp_preview(pv_mem, k);
    snprintf(line, n, "%s", in < w.frames ? "its first 3 s" : "all of it");
    return 1;
}
