/* PADLOOP: the samples, the pads' memory and the project on the card (app.h), the drum machine's way
 * (OPTIMIZATIONS.md 6):
 *
 * /PADLOOP/Pnn/PROJECT.BIN  (/PADLOOP22: the SR=22050 build's, apart: its samples are at its rate)
 * /PADLOOP/Pnn/PROJECT.BIN  the settings, the pads' parameters and each pad's sample file, the patterns' events, the
 *                           DSP effect's values: this build's structs as they are; fields are added at their ends,
 *                           a shorter file is read as far as it goes.  Versions 1.x's ("PLP2") are read too (old_sess),
 *                           a copy left beside: PROJECT.V1
 * /PADLOOP/Pnn/S0001.WAV..  the samples, 16-bit at PL_SR, each written once when it came in (import, a take, a
 *                           skip-back, the looper, an edit: a new file); pads share them.  A save removes the S*.WAV
 *                           no pad plays (and any .part left by a power cut)
 *
 * A sample up to SMP_WHOLE bytes is read whole into the pool (if the pool keeps SMP_KEEP free); a longer one is
 * streamed: each pad that plays it keeps a head (its region's first PL_HEAD frames in play order), made again when
 * the region or REVERSE changes (pads_poll, once the edits stop), the old one freed once no voice reads it. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "kfile.h"
#include "fxui.h"
#include "seq.h"
#include "sfile.h"
#include "wav.h"
#include "disk.h"
#include "bgimp.h"
#include "app.h"
#include "mfx.h"

#define MAGIC     0x504C5033u             /* "PLP3" */
#define MAGIC_V1  0x504C5032u             /* "PLP2": versions 1.x */
#define SMP_WHOLE (1024u * 1024u)         /* bytes: up to ~6 s of stereo in memory (44.1 kHz; 12 s at 22.05), longer
                                           * ones streamed */
#define SMP_KEEP  (1536u * 1024u)         /* the pool kept free when one is read whole (rings, heads, takes) */
#define NRET      24
/* what a shorter (older) file must have at least: the first PLP3's session (all of it: new fields go after sc_gain's
 * arrays), the 1.x pad (up to name12) */
#define SESS_MIN sizeof(sess_t)
#define PAD_MIN  offsetof(pl_pad_t, fixvel)

typedef struct {
    uint32_t magic, size, sess_size, pad_size;
    char file[PL_NPAD][16];               /* each pad's sample, "" none */
    struct { uint16_t n; uint8_t bars, beats; uint16_t bpm10, rsv; } pat[PL_NPAT];
    uint32_t fx_len;
} hdr_t;

static pl_smp_t smp[PL_NPAD];             /* (at most one a pad) */
static void *smp_mem[PL_NPAD];            /* a whole one's pool block */
static void *rings;                       /* the stream slots' rings (the first streamed sample) */
static int16_t *retired[NRET];            /* heads a voice may still read */
static int nret;                          /* (how many: the UI loop looks only when there are some) */
static uint32_t name_next = 1;
/* each pad's sample file the load could not take (a read error, no memory): still the pad's, so saved with it and
 * never cleaned (a save would else remove the file) until the pad gets other content */
static char lost[PL_NPAD][16];

const char *app_dir(void) { return DIR; }

void proj_path(char *b, int n, int proj, const char *file)
{
    snprintf(b, (size_t)n, DIR "/P%02d%s%s", proj, file ? "/" : "", file ? file : "");
}

/* ---------------------------------------------------------------- samples */
static int is_ours_name(const char *f)    /* S0001.WAV (and its .part / .TMP): a file this app wrote */
{
    int k;
    if (f[0] != 'S') return 0;
    for (k = 1; k < 5; k++) if (f[k] < '0' || f[k] > '9') return 0;
    return f[5] == '.' && (f[6] | 32) == 'w' && (f[7] | 32) == 'a' && (f[8] | 32) == 'v';
}

static int file_used(const char *f)
{
    int i;
    for (i = 0; i < PL_NPAD; i++)
        if ((smp[i].users && !strcmp(smp[i].file, f)) || (lost[i][0] && !strcmp(lost[i], f))) return 1;
    return 0;
}

const char *pad_lost(int i) { return i >= 0 && i < PL_NPAD && lost[i][0] ? lost[i] : 0; }

int smp_new_name(int proj, char *name, int n)
{
    char path[48];
    uint32_t k;
    for (k = 0; k < 9999; k++, name_next = name_next % 9999u + 1u) {
        snprintf(name, (size_t)n, "S%04u.WAV", (unsigned)name_next);
        proj_path(path, sizeof path, proj, name);
        if (file_used(name) || imp_pending(name) || kf_exists(path)) continue;
        strcat(path, ".part");            /* (a take being written) */
        if (!kf_exists(path)) { name_next = name_next % 9999u + 1u; return 0; }
    }
    return -1;
}

static int rings_on(void)
{
    if (rings) return 0;
    if (!(rings = pool_alloc(PL_STRM_MEM))) return -1;
    pl_strm_setup(rings, sf_read_le16, cpu_us);
    return 0;
}

pl_smp_t *smp_load(int proj, const char *file, const char **err)
{
    char path[48];
    uint32_t frames, off, bytes;
    int st, i;
    pl_smp_t *s = 0;
    void *fh;
    for (i = 0; i < PL_NPAD; i++)         /* another pad's already */
        if (smp[i].users && !strcmp(smp[i].file, file)) return &smp[i];
    for (i = 0; i < PL_NPAD && !s; i++)
        if (!smp[i].users && !smp[i].pcm && !smp[i].fh) s = &smp[i];
    if (!s) { *err = "too many samples"; return 0; }
    proj_path(path, sizeof path, proj, file);
    if ((*err = wav_ours(path, &frames, &st, &off))) return 0;
    if (!(fh = sf_open(path))) { *err = "can't open"; return 0; }
    memset(s, 0, sizeof *s);
    s->frames = frames;
    s->stereo = (uint8_t)st;
    s->data_off = off;
    snprintf(s->file, sizeof s->file, "%s", file);
    bytes = frames * (st ? 4u : 2u);
    if (bytes <= SMP_WHOLE && pool_free_bytes() > bytes + SMP_KEEP &&
        (s->pcm = wav_read_whole(fh, off, frames, st, &smp_mem[s - smp]))) {
        sf_close((sfile_t *)fh);          /* (whole: the file no longer needed) */
    } else {
        if (rings_on()) { sf_close((sfile_t *)fh); memset(s, 0, sizeof *s); *err = "no memory"; return 0; }
        s->fh = fh;
    }
    wav_peaks(s);
    *err = 0;
    return s;
}

/* a pad let go of s: at no users its memory and file go (the voices of its pads killed first) */
static void smp_put(pl_smp_t *s)
{
    uint32_t k;
    if (!s || !s->users || --s->users) return;
    if (s->fh) {
        for (k = 0; pl_strm_uses(s) && k < 500; k++) delay_ms(2);
        sf_close((sfile_t *)s->fh);
    }
    if (smp_mem[s - smp]) pool_free(smp_mem[s - smp]);
    smp_mem[s - smp] = 0;
    memset(s, 0, sizeof *s);
}

int smp_streamed(const pl_smp_t *s) { return s && !s->pcm && s->fh; }

void smp_unused(pl_smp_t *s)              /* loaded, no pad took it: let go */
{
    if (s && !s->users) { s->users = 1; smp_put(s); }
}

/* ---------------------------------------------------------------- heads */
static void retired_free(void)
{
    int k;
    for (k = 0; k < NRET; k++)
        if (retired[k] && !pl_head_users(retired[k])) { pool_free(retired[k]); retired[k] = 0; nret--; }
}

static void head_retire(int16_t *h)
{
    int k;
    if (!h) return;
    if (!pl_head_users(h)) { pool_free(h); return; }
    for (;;) {
        for (k = 0; k < NRET; k++)
            if (!retired[k]) { retired[k] = h; nret++; return; }
        delay_ms(5);                      /* (full: the oldest are read to their end soon) */
        retired_free();
    }
}

static void head_drop(pl_pad_t *p)
{
    int16_t *h = p->head;
    p->head = 0;                          /* (first: a press no longer takes it) */
    head_retire(h);
}

/* the head of pad i's region now; 0 ok */
static int head_make(int i)
{
    pl_pad_t *p = pl_pad(i);
    pl_smp_t *s = p->smp;
    uint32_t a = p->start, b = p->end, n = b - a, ch = s->stereo ? 2u : 1u, k;
    uint8_t rev = p->rev;
    int16_t *h;
    if (n > PL_HEAD) n = PL_HEAD;
    if (!(h = (int16_t *)pool_alloc((n + PL_PADF) * ch * 2u))) return -1;
    if (wav_frames(s, rev ? b - n : a, n, h)) { pool_free(h); return -1; }
    if (rev)                              /* in play order: end - 1 down */
        for (k = 0; k < n / 2u; k++) {
            uint32_t c;
            for (c = 0; c < ch; c++) {
                int16_t t = h[k * ch + c];
                h[k * ch + c] = h[(n - 1u - k) * ch + c];
                h[(n - 1u - k) * ch + c] = t;
            }
        }
    memset(h + n * ch, 0, PL_PADF * ch * 2u);
    head_drop(p);
    p->head_n = n;
    p->head_a = a;
    p->head_b = b;
    p->head_rev = rev;
    __asm volatile("" ::: "memory");      /* (its region before the pointer) */
    p->head = h;
    return 0;
}

static int head_ok(const pl_pad_t *p)
{
    return p->head && p->head_a == p->start && p->head_b == p->end && p->head_rev == p->rev;
}

/* the UI loop: old heads freed; heads: a head for a pad whose region moved (one a call).  1 = more to make */
int pads_poll(int heads)
{
    int i;
    if (nret) retired_free();
    if (!heads) return 0;
    for (i = 0; i < PL_NPAD; i++) {
        pl_pad_t *p = pl_pad(i);
        if (smp_streamed(p->smp) && !head_ok(p) && p->end > p->start + 2u && p->end <= p->smp->frames) {
            head_make(i);
            return 1;                     /* (one a call: the UI stays quick) */
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- pads */
void pad_defaults(pl_pad_t *p)
{
    p->vol = 100;
    p->pan = 0;
    p->pitch = 0;
    p->fine = 0;
    p->speed = 100;
    p->gate = 0;
    p->loop = 0;
    p->rev = 0;
    p->oneshot = 0;
    p->sync = 0;
    p->bus = PL_BUS1;
    p->mgrp = 0;
    p->att = 0;
    p->rel = 0;
    p->hold = 100;
    p->fixvel = 0;
    p->vari = p->hum = p->grate = p->groove = 0;
}

void pad_clear(int i)
{
    pl_pad_t *p = pl_pad(i);
    pl_smp_t *s = p->smp;
    lost[i][0] = 0;                       /* (other content, or emptied: the file it could not load is let go) */
    if (!s) { head_drop(p); return; }
    p->smp = 0;                           /* (first: the render ignores the pad from now) */
    pl_kill(i);                           /* its voices off (waits for the render): their slots let go */
    head_drop(p);
    smp_put(s);
}

void pad_set(int i, pl_smp_t *s)
{
    pl_pad_t *p = pl_pad(i);
    if (s) s->users++;                    /* (before: the same sample again stays) */
    pad_clear(i);
    if (!s) return;
    p->start = 0;
    p->end = s->frames;
    p->lpt = 0;
    p->smp = s;                           /* (last: the render sees a whole pad) */
    if (smp_streamed(s)) head_make(i);
    pl_pad_changed();
}

/* pad i takes another pad's whole state (its own head made again) */
void pad_copy(int i, const pl_pad_t *src)
{
    pl_pad_t *p = pl_pad(i), t = *src;
    if (t.smp) t.smp->users++;
    pad_clear(i);
    t.head = 0;
    t.smp = 0;
    *p = t;
    p->smp = src->smp;
    if (smp_streamed(p->smp)) head_make(i);
    pl_pad_changed();
}

/* pads i and j trade everything */
void pads_swap(int i, int j)
{
    pl_pad_t a = *pl_pad(i), b = *pl_pad(j);
    char la[16], lb[16];
    memcpy(la, lost[i], sizeof la);
    memcpy(lb, lost[j], sizeof lb);
    if (a.smp) a.smp->users++;           /* (held through the trade) */
    if (b.smp) b.smp->users++;
    pad_copy(i, &b);
    pad_copy(j, &a);
    memcpy(lost[i], lb, sizeof lb);       /* (a file not loaded goes along) */
    memcpy(lost[j], la, sizeof la);
    smp_put(a.smp);
    smp_put(b.smp);
}

/* pad i's region (a chop): set with the pad off for the render, its head made again */
void pad_region(int i, uint32_t a, uint32_t b, uint32_t l)
{
    pl_pad_t *p = pl_pad(i);
    pl_smp_t *s = p->smp;
    if (!s) return;
    p->smp = 0;
    pl_kill(i);
    p->start = a;
    p->end = b;
    p->lpt = l;
    p->smp = s;
    if (smp_streamed(s)) head_make(i);
}

/* every pad that plays s plays n instead (a new file of it: normalized, ...); 0 ok */
void pads_replace(pl_smp_t *s, pl_smp_t *n)
{
    int i;
    for (i = 0; i < PL_NPAD; i++) {
        pl_pad_t *p = pl_pad(i);
        uint32_t a, b, l;
        if (p->smp != s) continue;
        a = p->start, b = p->end, l = p->lpt;
        n->users++;
        pad_clear(i);
        p->end = b <= n->frames ? b : n->frames;
        p->start = a < p->end ? a : 0;
        p->lpt = l >= p->start && l < p->end ? l : p->start;
        p->smp = n;
        if (smp_streamed(n)) head_make(i);
    }
    pl_pad_changed();
}

void proj_clear(void)
{
    int i;
    pl_seq_stop();
    pl_stop_all();
    for (i = 0; i < PL_NPAD; i++) {
        pad_clear(i);
        pad_defaults(pl_pad(i));
        pl_pad(i)->name[0] = 0;
        pl_pad(i)->bpm10 = 0;
    }
    for (i = 0; i < NRET; i++)            /* (no voice now) */
        if (retired[i]) { pool_free(retired[i]); retired[i] = 0; }
    nret = 0;
    if (rings) {                          /* every sample let go: the rings back, the reader out of them */
        pl_strm_hold(1);
        while (pl_strm_busy()) delay_ms(1);
        pl_strm_setup(0, sf_read_le16, cpu_us);
        pool_free(rings);
        rings = 0;
        pl_strm_hold(0);
    }
    pl_seq_lock();
    for (i = 0; i < PL_NPAT; i++) {
        pl_pat_t *p = pl_pat(i);
        seq_free(p);
        p->bars = 1;
        p->beats = 4;
        p->bpm10 = 0;
    }
    pl_seq_unlock();
}

/* ---------------------------------------------------------------- the project */
/* the folder's S*.WAV no pad plays (all: every one), and the .part / .TMP a power cut left: removed (not while a take
 * or an import writes one, nor a file an import is making) */
static int clean(int n, int all)          /* the WAVs it listed (96: there may be more) */
{
    static char names[96][16];
    static const char *const LEFT[2] = { ".part", ".TMP" };
    char dir[40], path[64];
    int k, m, x, w;
    proj_path(dir, sizeof dir, n, 0);
    w = m = kf_list(dir, ".WAV", &names[0][0], 96, 16);
    for (k = 0; k < m; k++)
        if (is_ours_name(names[k]) && !names[k][9] && (all || (!file_used(names[k]) && !imp_pending(names[k])))) {
            snprintf(path, sizeof path, "%s/%s", dir, names[k]);
            kf_remove(path);
        }
    if (take_on() || imp_busy()) return w;
    for (x = 0; x < 2; x++) {
        m = kf_list(dir, LEFT[x], &names[0][0], 96, 16);
        for (k = 0; k < m; k++) {
            if (!is_ours_name(names[k])) continue;
            snprintf(path, sizeof path, "%s/%s", dir, names[k]);
            kf_remove(path);
        }
    }
    return w;
}

int proj_save(int n, const sess_t *S)
{
    char path[48];
    hdr_t *h;
    uint8_t *b, *q;
    uint32_t size, ev = 0, i;
    int r = 0;
    static uint8_t fx[FXUI_SNAP_MAX];
    int fx_len = fxui_save(fx, sizeof fx);
    if (fx_len < 0) fx_len = 0;
    for (i = 0; i < PL_NPAT; i++) ev += pl_pat((int)i)->n;
    size = sizeof(hdr_t) + sizeof(sess_t) + PL_NPAD * sizeof(pl_pad_t) + ev * sizeof(pl_ev_t) + (uint32_t)fx_len;
    if (!(b = (uint8_t *)pool_alloc(size))) return -3;
    h = (hdr_t *)b;
    memset(h, 0, sizeof *h);
    h->magic = MAGIC;
    h->size = size;
    h->sess_size = sizeof(sess_t);
    h->pad_size = sizeof(pl_pad_t);
    h->fx_len = (uint32_t)fx_len;
    q = b + sizeof *h;
    memcpy(q, S, sizeof *S);
    q += sizeof *S;
    for (i = 0; i < PL_NPAD; i++) {
        pl_pad_t p = *pl_pad((int)i);
        if (p.smp) snprintf(h->file[i], sizeof h->file[i], "%s", p.smp->file);
        else if (lost[i][0]) memcpy(h->file[i], lost[i], sizeof h->file[i]);   /* (kept: the next load tries it again) */
        p.smp = 0;
        p.head = 0;
        p.head_n = p.head_a = p.head_b = 0;
        snprintf(p.name12, sizeof p.name12, "%.11s", p.name);
        memcpy(q, &p, sizeof p);
        q += sizeof p;
    }
    pl_seq_lock();                        /* (the events as they are: none comes in while copied) */
    for (i = 0; i < PL_NPAT; i++) {
        pl_pat_t *p = pl_pat((int)i);
        h->pat[i].n = p->n;
        h->pat[i].bars = p->bars;
        h->pat[i].beats = p->beats;
        h->pat[i].bpm10 = p->bpm10;
        h->pat[i].rsv = (uint16_t)(p->ls | p->ll << 8);
        if (p->n) memcpy(q, p->ev, p->n * sizeof(pl_ev_t));
        q += p->n * sizeof(pl_ev_t);
    }
    pl_seq_unlock();
    memcpy(q, fx, (uint32_t)fx_len);
    proj_path(path, sizeof path, n, 0);
    if (kf_mkdirs(path) < 0) r = -1;
    proj_path(path, sizeof path, n, "PROJECT.BIN");
    if (!r && kf_write(path, b, size) < 0) r = -2;
    pool_free(b);
    if (!r) clean(n, 0);
    return r;
}

/* another project's PROJECT.BIN with pad `pad` (p, file) or pattern `pat` (q) replaced: read, made again, written (one of
 * versions 1.x: -4, opened once first) */
static int put(int n, int pad, const pl_pad_t *p, const char *file, int pat, const pl_pat_t *q, const sess_t *def)
{
    char path[48];
    uint8_t *b = 0, *o, *x;
    hdr_t *h;
    uint32_t size, nsize, i, at, old, k;
    sess_t *s;
    int r;
    proj_path(path, sizeof path, n, 0);
    if (kf_mkdirs(path) < 0) return -1;
    proj_path(path, sizeof path, n, "PROJECT.BIN");
    if (file_stat(path, &size) == 1) {
        if (size < sizeof(hdr_t)) return -2;
        if (!(b = (uint8_t *)pool_alloc(size))) return -3;
        h = (hdr_t *)(void *)b;
        if (kf_read(path, b, size) != (int)size) { pool_free(b); return -2; }
        at = sizeof *h + h->sess_size + PL_NPAD * h->pad_size;
        for (i = 0; i < PL_NPAT; i++) at += h->pat[i].n * sizeof(pl_ev_t);
        if (h->magic != MAGIC || h->sess_size > sizeof(sess_t) || h->sess_size < SESS_MIN || h->pad_size > sizeof(pl_pad_t) ||
            h->pad_size < PAD_MIN || at + h->fx_len != size) { pool_free(b); return -4; }
    } else {                              /* none: an empty one */
        size = sizeof *h + sizeof(sess_t) + PL_NPAD * sizeof(pl_pad_t);
        if (!(b = (uint8_t *)pool_alloc(size))) return -3;
        memset(b, 0, size);
        h = (hdr_t *)(void *)b;
        h->magic = MAGIC;
        h->sess_size = sizeof(sess_t);
        h->pad_size = sizeof(pl_pad_t);
        s = (sess_t *)(void *)(b + sizeof *h);
        *s = *def;
        s->protect = 0;
        memset(s->plink, 0, sizeof s->plink);
        memset(s->chain, 0, sizeof s->chain);
        for (i = 0; i < PL_NPAD; i++) pad_defaults((pl_pad_t *)(void *)(b + sizeof *h + sizeof *s + i * sizeof(pl_pad_t)));
        for (i = 0; i < PL_NPAT; i++) { h->pat[i].bars = 1; h->pat[i].beats = 4; h->pat[i].bpm10 = 1200; }
    }
    {
        uint16_t pr;
        memcpy(&pr, b + sizeof *h + offsetof(sess_t, protect), 2);
        if (pr >> ((pad >= 0 ? pad : pat) / PL_PADS) & 1) { pool_free(b); return -9; }
    }
    if (pad >= 0) {
        pl_pad_t t = *p;
        t.smp = 0;
        t.head = 0;
        t.head_n = t.head_a = t.head_b = 0;
        snprintf(t.name12, sizeof t.name12, "%.11s", t.name);
        memcpy(b + sizeof *h + h->sess_size + (uint32_t)pad * h->pad_size, &t, h->pad_size);
        snprintf(h->file[pad], sizeof h->file[pad], "%s", file);
        h->size = size;
        r = kf_write(path, b, size) < 0 ? -1 : 0;
        pool_free(b);
        return r;
    }
    at = sizeof *h + h->sess_size + PL_NPAD * h->pad_size;   /* the events before it, its own, those after */
    for (i = 0; i < (uint32_t)pat; i++) at += h->pat[i].n * sizeof(pl_ev_t);
    old = h->pat[pat].n * sizeof(pl_ev_t);
    k = q->n * sizeof(pl_ev_t);
    nsize = size - old + k;
    if (!(o = (uint8_t *)pool_alloc(nsize))) { pool_free(b); return -3; }
    h->pat[pat].n = q->n;
    h->pat[pat].bars = q->bars;
    h->pat[pat].beats = q->beats;
    h->pat[pat].bpm10 = q->bpm10;
    h->pat[pat].rsv = (uint16_t)(q->ls | q->ll << 8);
    h->size = nsize;
    x = o;
    memcpy(x, b, at);
    x += at;
    if (k) memcpy(x, q->ev, k);
    memcpy(x + k, b + at + old, size - at - old);
    r = kf_write(path, o, nsize) < 0 ? -1 : 0;
    pool_free(o);
    pool_free(b);
    return r;
}
int proj_put_pad(int n, int to, const pl_pad_t *p, const char *file, const sess_t *def) { return put(n, to, p, file, -1, 0, def); }
int proj_put_pat(int n, int to, const pl_pat_t *p, const sess_t *def) { return put(n, -1, 0, 0, to, p, def); }

/* a pad's sample from the folder: ours as it is, else imported into a new S*.WAV first */
static pl_smp_t *load_or_import(int n, const char *file, const char **err)
{
    char src[48], name[16], dst[48];
    wav_res_t res;
    pl_smp_t *s = smp_load(n, file, err);
    if (s || strcmp(*err, "convert")) return s;
    proj_path(src, sizeof src, n, file);
    if (smp_new_name(n, name, sizeof name)) { *err = "no name"; return 0; }
    proj_path(dst, sizeof dst, n, name);
    if ((*err = wav_import(src, dst, &res, 0))) return 0;
    return smp_load(n, name, err);
}

/* a folder with no PROJECT.BIN: the WAVs in it named as pads (A1.WAV .. J8.WAV) become those pads (a kit made on
 * the PC: copy WAVs in, any rate / depth; ours are played as they are, others converted once).  Returns how many */
int proj_load_wavs(int n, void (*progress)(uint32_t, uint32_t))
{
    char f[8], path[48];
    uint8_t have[PL_NPAD];
    int i, k = 0, all = 0;
    for (i = 0; i < PL_NPAD; i++) {       /* (first which: the progress over those) */
        snprintf(f, sizeof f, "%c%d.WAV", 'A' + i / PL_PADS, i % PL_PADS + 1);
        proj_path(path, sizeof path, n, f);
        have[i] = file_stat(path, 0) == 1;
        all += have[i];
    }
    for (i = 0; i < PL_NPAD; i++) {
        const char *err;
        pl_smp_t *s;
        if (!have[i]) continue;
        snprintf(f, sizeof f, "%c%d.WAV", 'A' + i / PL_PADS, i % PL_PADS + 1);
        if (progress) progress((uint32_t)k, (uint32_t)all);
        if (!(s = load_or_import(n, f, &err))) continue;
        pad_defaults(pl_pad(i));
        pad_set(i, s);
        snprintf(pl_pad(i)->name, sizeof pl_pad(i)->name, "%s", f);
        k++;
    }
    return k;
}

/* a project of versions 1.x: its settings into S (the defaults, set before), what has a place here */
typedef struct {
    uint8_t bank, sel, pat, padmode, scale, root;
    int8_t octave;
    uint8_t rec_ch, in_mode, rec_gate, trig, rec_secs, sb_secs;
    uint8_t lp_bars, lp_gate, lp_src, lp_dub, lp_play, lp_rec, lp_fb, lp_secs;
    uint8_t qz, shuffle, metro, count_in, metro_vol;
    uint8_t fxbus, route_b, fx_type[2], fx_on[2], fxp[2][8][4];
    uint8_t send, ret, ext_on, ext_bus, ext_ch, ext_lvl, max_voices, roll_div;
    uint16_t bpm10;
} sess_v1_t;

static void old_sess(sess_t *S, const uint8_t *b)
{
    /* the bus effects' numbers of 1.x -> the SP's (their values were of others: the defaults) */
    static const uint8_t FX[8] = { MFX_FILTDRV, MFX_ISO, MFX_LOFI, MFX_SLICER, MFX_TREM, MFX_RING, MFX_OD, MFX_COMP };
    sess_v1_t o;
    int k;
    memcpy(&o, b, sizeof o);
    S->bank = o.bank, S->sel = o.sel, S->pat = o.pat, S->padmode = o.padmode;
    S->scale = o.scale, S->root = o.root, S->octave = o.octave;
    S->rec_ch = o.rec_ch, S->in_mode = o.in_mode, S->rec_secs = o.rec_secs;
    S->lp_bars = o.lp_bars, S->lp_gate = o.lp_gate, S->lp_src = o.lp_src, S->lp_dub = o.lp_dub;
    S->lp_rec = (uint8_t)(o.lp_rec * 127u / 100u), S->lp_fb = o.lp_fb, S->lp_secs = o.lp_secs;
    S->qz = o.qz, S->shuffle = (int8_t)(o.shuffle > 50 ? 50 : o.shuffle);
    S->fxbus = o.fxbus, S->route_b = o.route_b;
    for (k = 0; k < 2; k++) S->et[1 + k] = FX[o.fx_type[k] & 7], S->eo[1 + k] = o.fx_on[k];
    S->send = o.send, S->ret = o.ret;
    S->ext_on = o.ext_on, S->ext_bus = o.ext_bus, S->ext_lvl = o.ext_lvl;
    S->max_voices = o.max_voices, S->roll_div = o.roll_div;
    S->bpm10 = o.bpm10;
    for (k = 0; k < PL_BANKS; k++) S->bank_bpm10[k] = o.bpm10;
}

int proj_load(int n, sess_t *S, void (*progress)(uint32_t, uint32_t))
{
    char path[48];
    uint32_t size, i, need;
    uint8_t *b, *q;
    hdr_t *h;
    int r = 0, v1;
    proj_path(path, sizeof path, n, "PROJECT.BIN");
    if (file_stat(path, &size) != 1) return 1;
    if (size < sizeof(hdr_t) || !(b = (uint8_t *)pool_alloc(size))) return -3;
    if (kf_read(path, b, size) != (int)size) { pool_free(b); return -2; }
    h = (hdr_t *)b;
    v1 = h->magic == MAGIC_V1 && h->sess_size == sizeof(sess_v1_t) && h->pad_size == PAD_MIN;
    if (h->size != size || (!v1 && (h->magic != MAGIC || h->sess_size > sizeof(sess_t) || h->pad_size > sizeof(pl_pad_t) ||
                                    h->sess_size < SESS_MIN || h->pad_size < PAD_MIN))) {
        pool_free(b);
        return -4;                        /* another build's: not read */
    }
    need = sizeof *h + h->sess_size + PL_NPAD * h->pad_size + h->fx_len;
    for (i = 0; i < PL_NPAT; i++) need += h->pat[i].n * sizeof(pl_ev_t);
    if (need != size) { pool_free(b); return -4; }
    if (v1) {                             /* (the next save writes this version's: the old one kept beside) */
        proj_path(path, sizeof path, n, "PROJECT.V1");
        if (file_stat(path, 0) != 1 && kf_write(path, b, size) < 0) { pool_free(b); return -2; }
    }
    proj_clear();
    q = b + sizeof *h;
    if (v1) old_sess(S, q);
    else memcpy(S, q, h->sess_size);
    q += h->sess_size;
    for (i = 0; i < PL_NPAD; i++) {      /* the parameters (no sample yet) */
        pl_pad_t *p = pl_pad((int)i), t;
        memset(&t, 0, sizeof t);          /* (an older file's pad is shorter) */
        memcpy(&t, q, h->pad_size);
        q += h->pad_size;
        t.smp = 0;
        t.head = 0;
        t.name12[sizeof t.name12 - 1] = 0;
        t.name[sizeof t.name - 1] = 0;
        if (!t.name[0]) snprintf(t.name, sizeof t.name, "%s", t.name12);
        *p = t;
    }
    pl_seq_lock();
    for (i = 0; i < PL_NPAT; i++) {
        pl_pat_t *p = pl_pat((int)i);
        p->bars = h->pat[i].bars ? h->pat[i].bars : 1;
        p->beats = h->pat[i].beats ? h->pat[i].beats : 4;
        p->bpm10 = h->pat[i].bpm10;
        p->ls = (uint8_t)(h->pat[i].rsv < 0x4100u ? h->pat[i].rsv & 63u : 0);
        p->ll = (uint8_t)(h->pat[i].rsv < 0x4100u ? h->pat[i].rsv >> 8 : 0);
        if (h->pat[i].n) {
            pl_pat_t t = { 0, 0, 0, 0, 0, 0, 0, 0 };
            uint32_t k;
            for (k = 0; k < h->pat[i].n; k++) {   /* (the copy through seq_insert: its own memory) */
                pl_ev_t e;
                memcpy(&e, q + k * sizeof e, sizeof e);
                e.pass = 0xff;
                if (seq_insert(&t, &e) < 0) { r = -6; break; }   /* (read: -3 is "not read") */
            }
            p->ev = t.ev;
            p->n = t.n;
            p->cap = t.cap;
        }
        q += h->pat[i].n * sizeof(pl_ev_t);
    }
    pl_seq_unlock();
    if (h->fx_len) fxui_load(q, (int)h->fx_len);
    for (i = 0; i < PL_NPAD; i++) {      /* the samples (pads with the same file share it) */
        pl_pad_t *p = pl_pad((int)i);
        uint32_t st = p->start, e = p->end, l = p->lpt;
        const char *err;
        pl_smp_t *s;
        h->file[i][15] = 0;
        if (!h->file[i][0]) continue;
        if (progress) progress(i, PL_NPAD);
        if (!(s = load_or_import(n, h->file[i], &err))) {
            memcpy(lost[i], h->file[i], sizeof lost[i]);   /* (still the pad's: saved, not cleaned) */
            r = r ? r : -5;
            continue;
        }
        s->users++;
        p->end = e <= s->frames && e > st + 2u ? e : s->frames;   /* the region as saved, inside the sample */
        p->start = st < p->end ? st : 0;
        p->lpt = l >= p->start && l < p->end ? l : p->start;
        p->smp = s;
        if (smp_streamed(s)) head_make((int)i);
    }
    pool_free(b);
    pl_pad_changed();
    return r;
}

/* the project's samples copied into folder `to` (save as); 0 ok */
int proj_copy_files(int to, void (*progress)(uint32_t, uint32_t))
{
    char path[48];
    int i, bad = 0;
    proj_path(path, sizeof path, to, 0);
    if (kf_mkdirs(path) < 0) return -1;
    for (i = 0; i < PL_NPAD; i++) {
        if (!smp[i].users) continue;
        if (progress) progress((uint32_t)i, PL_NPAD);
        proj_path(path, sizeof path, to, smp[i].file);
        if (wav_copy(&smp[i], 0, smp[i].frames, path, 4096u, 0)) bad = -2;
    }
    if (!bad) memset(lost, 0, sizeof lost);   /* (not copied: the new project's pads hold none; this one's PROJECT.BIN
                                               * keeps them) */
    return bad;
}

/* project n emptied on the card: its PROJECT.BIN and every S*.WAV this app wrote (not the folder's other files) */
void proj_wipe(int n)
{
    char path[48];
    int i;
    proj_path(path, sizeof path, n, "PROJECT.BIN");
    kf_remove(path);
    for (i = 0; i < 80 && clean(n, 1) == 96; i++) ;   /* (a list at a time) */
}

uint32_t proj_mem(uint32_t *streamed, uint32_t *rings_b)
{
    uint32_t whole = 0, st = 0;
    int i;
    for (i = 0; i < PL_NPAD; i++) {
        if (!smp[i].users) continue;
        if (smp[i].pcm) whole += smp[i].frames * (smp[i].stereo ? 4u : 2u);
        else st++;
    }
    *streamed = st;
    *rings_b = rings ? PL_STRM_MEM : 0;
    return whole;
}
