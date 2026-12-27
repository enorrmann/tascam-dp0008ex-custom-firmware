/* SPDX-License-Identifier: MIT
 * LOOPER: the disk task (disk.h).  Priority 5, as PADLOOP's: above the UI (2), below the audio (6).
 *
 * The blocks: core/store.c picks the most urgent; here they go to the card.  32 KB a block, at multiples of 32 KB in
 * the file (its header takes the first 32 KB), one SD command each (OPTIMIZATIONS.md 6).
 * A take's file, TAKEn.TMP, is made when its track is armed and grows 1 MB a step ahead of what comes in, as long as the
 * card has room (scout, grow, grow_takes); its runs are in a table, so its blocks go straight to their sectors.  When all
 * of it is there: cut to its length, its header, renamed T<track>_<id>.WAV, and SONG.BIN.
 * File work that is no block waits until every stream has a while ahead.  With nothing to do the task sleeps until a
 * kick. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"
#include "kfile.h"
#include "cfint.h"
#include "lp.h"
#include "lpsec.h"
#include "sfile.h"
#include "disk.h"
#include "cpulog.h"

song_t song;
int song_no = 1;

#define SLACK  (int32_t)(LP_SR / 2u)      /* frames ahead before other file work */
#define NEVER  0x7fffffff
static TaskHandle_t task_h;
static uint8_t wbuf[LP_BBYTES] KBSS16;    /* a block on its way out, little-endian; a header */
static struct { sfile_t *f; uint32_t id; int no, t; } rf[LP_PLY];      /* the files being read, one a loop in memory */
/* the takes being written; t: whose, -1 nobody's.  The file grows while it records: x: its runs on the card (`off`, `lba`:
 * sectors), sec: its sectors so far */
#define NRUN   512
static struct wfile { FIL f; int8_t t, open; uint8_t full; uint16_t nx; uint32_t sec; struct { uint32_t off, lba; } x[NRUN]; } wf[2];
#define HSEC   (TAKE_HDR / 512u)
#define BSEC   (LP_BBYTES / 512u)
#define STEP   2048u                      /* sectors a time: 1 MB, 6 s of a take */
#define AHEAD  (2u << 20)                 /* frames of room kept ahead of the take: 47 s */
#define MARGIN 128u                       /* sectors left free on the card: SONG.BIN, a folder */
static disk_stats_t st;
static volatile uint8_t save_rq, err_code, new_take, work, hold;
static volatile struct { uint8_t op; int arg, res; } rq;
enum { RQ_NONE, RQ_OPEN, RQ_DELETE, RQ_FORGET, RQ_ADOPT };
static struct { take_t k, old; int how; } ad;
#define NTRASH 32u
static struct { uint8_t no[NTRASH], t[NTRASH]; uint16_t id[NTRASH]; volatile uint8_t w, r; } trash;

void disk_kick(void) { if (task_h) xTaskNotifyGive(task_h); }
void disk_save(void) { save_rq = 1; disk_kick(); }
void disk_stats(disk_stats_t *s) { *s = st; st.rd_max = st.wr_max = 0; }   /* (rd_max, wr_max: since the last call) */
int  disk_error(void) { int e = err_code; if (e) err_code = 0; return e; }
int  disk_new_take(void) { int e = new_take; if (e) new_take = 0; return e; }

static void dir_path(char *b, int n, int no) { snprintf(b, (size_t)n, "/LOOPER/SONG%02d", no); }
static void file_path(char *b, int n, int no, const char *f) { snprintf(b, (size_t)n, "/LOOPER/SONG%02d/%s", no, f); }
void song_path(char *b, int n, const char *f) { file_path(b, n, song_no, f); }
static void take_path(char *b, int n, int no, int t, uint32_t id)
{
    snprintf(b, (size_t)n, "/LOOPER/SONG%02d/%c%d_%03u.WAV", no, id & ID_S ? 'S' : 'T', t + 1, (unsigned)(id & ID_MAX));
}
void disk_file(char *b, int n, int t, uint32_t id) { take_path(b, n, song_no, t, id); }

void disk_trash(int t, uint32_t id)
{
    uint8_t w = trash.w;
    if (!id || (uint8_t)(w - trash.r) >= NTRASH) return;
    trash.no[w % NTRASH] = (uint8_t)song_no;
    trash.t[w % NTRASH] = (uint8_t)t;
    trash.id[w % NTRASH] = (uint16_t)id;
    __asm volatile("" ::: "memory");
    trash.w = (uint8_t)(w + 1);
    disk_kick();
}

/* ---------------------------------------------------------------- the blocks */
static uint32_t swst[32] LP_S1H;
/* n lines of 16 bytes, the 16-bit values little-endian: through SRAM by whole lines (cfint.h cf_lines) */
static LP_HOT void le_lines(uint32_t *d, const uint32_t *s, uint32_t n)
{
    while (n) {
        uint32_t k = n > 8u ? 8u : n, i;
        cf_lines(swst, s, k);
        for (i = 0; i < 4u * k; i++) {
            uint32_t w = swst[i];
            swst[i] = ((w & 0x00ff00ffu) << 8) | ((w >> 8) & 0x00ff00ffu);
        }
        cf_lines(d, swst, k);
        s += 4u * k;
        d += 4u * k;
        n -= k;
    }
}

static struct wfile *w_of(int t)
{
    int i;
    for (i = 0; i < 2; i++) if (wf[i].open && wf[i].t == t) return &wf[i];
    return 0;
}
/* the volume is still the one it was made on (the card may have been to the PC meanwhile) */
static int w_valid(const struct wfile *w) { const FATFS *fs = w->f.obj.fs; return fs && fs->fs_type && fs->id == w->f.obj.id; }

/* n sectors of the take's file from its sector s on, whatever runs they are in (one, but for a card in pieces) */
static int w_io(struct wfile *w, uint32_t s, uint32_t n, uint8_t *d, int wr)
{
    uint32_t lo = 0, hi = w->nx;
    if (!w_valid(w) || s + n > w->sec) return -1;
    while (hi - lo > 1u) { uint32_t m = (lo + hi) >> 1; if (w->x[m].off <= s) lo = m; else hi = m; }
    for (; n; lo++) {
        uint32_t end = lo + 1u < w->nx ? w->x[lo + 1u].off : w->sec, k = end - s < n ? end - s : n, a = w->x[lo].lba + (s - w->x[lo].off);
        if (wr ? sd_write(a, k, d) : sd_read_le16(a, k, d)) return -1;
        s += k, n -= k, d += k * 512u;
    }
    return 0;
}

static int d_wr_ok(int t)
{
    const struct wfile *w = w_of(t);
    return w && (w->full || w->sec >= HSEC + (lp_t[t].done + 1u) * BSEC);
}
static int d_wr(int t, uint32_t b, const int16_t *src, uint32_t frames)
{
    struct wfile *w = w_of(t);
    uint32_t n = (frames * 4u + 511u) / 512u, t0, us;
    int r;
    if (!w) { st.err++; return -1; }
    le_lines((uint32_t *)(void *)wbuf, (const uint32_t *)(const void *)src, n * 32u);
    t0 = cpu_us();
    r = w_io(w, HSEC + b * BSEC, n, wbuf, 1);
    us = cpu_us() - t0;
    st.wr_n++;
    st.wr_us += us;
    if (us > st.wr_max) st.wr_max = us;
    if (r) st.err++;
    return r;
}

/* a loop on its way in (its first block is) whose first hit began before bar 1 (its header says): those frames, its last,
 * for PLAY */
static void d_lead(int t, lp_ply_t *p)
{
    uint32_t len = p->len, l, i;
    sfile_t *f = rf[p->no].f;
    p->lead = LP_SEAM;
    if (len < LP_PRE || !f || sf_read(f, 0, wbuf, 64) != 64 || (l = take_lead(wbuf)) <= LP_SEAM) return;
    if (sf_read(f, TAKE_HDR + (len - LP_PRE) * 4u, wbuf, LP_PRE * 4u) != (int)(LP_PRE * 4u)) return;
    for (i = 0; i < 2u * LP_PRE; i++) p->pre[i] = (int16_t)(wbuf[2u * i] | wbuf[2u * i + 1u] << 8);
    p->pre[2u * LP_PRE] = lp_at(p, 0)[0], p->pre[2u * LP_PRE + 1u] = lp_at(p, 0)[1];
    __asm volatile("" ::: "memory");
    p->lead = (uint16_t)l;
}

static int d_rd(int t, const lp_ply_t *p, uint32_t b, int16_t *dst, uint32_t frames)
{
    uint32_t n = (frames * 4u + 511u) & ~511u, t0 = cpu_us(), us, id = p->id & 0xffffu, k = p->no;
    int r;
    if (!id) {                             /* the take its track has just recorded */
        struct wfile *w = w_of(t);
        r = w ? w_io(w, HSEC + b * BSEC, n / 512u, (uint8_t *)dst, 0) : -1;
    } else {
        if (rf[k].f && (rf[k].id != id || rf[k].t != t || rf[k].no != song_no)) { sf_close(rf[k].f); rf[k].f = 0; }
        if (!rf[k].f) {
            char f[48];
            take_path(f, sizeof f, song_no, t, id);
            rf[k].f = sf_open(f);
            rf[k].id = id;
            rf[k].t = t;
            rf[k].no = song_no;
        }
        r = rf[k].f && sf_read_le16(rf[k].f, TAKE_HDR + b * LP_BBYTES, dst, n) == (int)n ? 0 : -1;
    }
    us = cpu_us() - t0;
    st.rd_n++;
    st.rd_us += us;
    if (us > st.rd_max) st.rd_max = us;
    if (r) st.err++;
    return r;
}
static const lp_io_t IO = { d_rd, d_wr, d_wr_ok, d_lead };

/* ---------------------------------------------------------------- the takes' files */
static void w_drop(struct wfile *w)       /* given up: the next one makes it again */
{
    if (w->open && w_valid(w)) f_close(&w->f);
    w->open = 0;
    w->t = -1;
}

/* Where the card's next free clusters are.  FatFs looks for one a sector of the FAT at a time and does not come back
 * until it has it: on a card nearly full that is seconds, with the loops waiting (0.75 s measured on a small one).  Here
 * 32 KB of the FAT a step, 256 MB of a card with 32 KB clusters, and FatFs starts from there */
static struct { const FATFS *fs; uint32_t id, lo, hi, at, left, seen; } fa;   /* left: free ones in lo .. hi; at: where to look next */
/* This task runs above the keys, and the card's driver polls: file work that is no block lets the UI in, 2 ms every 6
 * (a mute waited 100 ms while a take's file grew). */
static uint32_t held_t;
static void breathe(void)
{
    if (uptime_ms() - held_t < 6u) return;
    vTaskDelay(2);
    held_t = uptime_ms();
}

static int scouted(const FATFS *fs) { return fa.fs == fs && fa.id == fs->id && fa.left; }
static int scout(FATFS *fs)               /* 0; -1: not one on all the card, or it does not read */
{
    uint32_t s, n, c, e, k = 0, first = 0;
    int r;
    if (fa.fs != fs || fa.id != fs->id) {
        memset(&fa, 0, sizeof fa);
        fa.fs = fs;
        fa.id = fs->id;
        fa.at = fs->last_clst;
    }
    if (fs->fs_type != FS_FAT32) { fa.lo = 0, fa.hi = fa.left = 0x7fffffff; return 0; }   /* (FAT16: 256 sectors in all) */
    if (fa.at < 3u || fa.at >= fs->n_fatent) fa.at = 3;
    s = fa.at / 128u;
    n = (fs->n_fatent + 127u) / 128u - s;
    if (n > BSEC) n = BSEC;
    if (!ff_mutex_take(fs->ldrv)) return 0;
    r = sd_read((uint32_t)fs->fatbase + s, n, wbuf);
    if ((uint32_t)(fs->winsect - fs->fatbase) - s < n)   /* (the sector FatFs has in hand may not be on the card yet) */
        memcpy(wbuf + ((uint32_t)(fs->winsect - fs->fatbase) - s) * 512u, fs->win, 512);
    e = (s + n) * 128u;
    if (e > fs->n_fatent) e = fs->n_fatent;
    for (c = fa.at; !r && c < e; c++)
        if (!(((const uint32_t *)(const void *)wbuf)[c - s * 128u] & 0xffffff0fu) && !k++) first = c;
    if (k) {
        fs->last_clst = fa.lo = first - 1u;
        fa.hi = e;
        fa.left = k > 16u ? k - 8u : k;   /* (some for the other files) */
        fa.seen = 0;
    } else fa.seen += e - fa.at;
    ff_mutex_give(fs->ldrv);
    fa.at = e < fs->n_fatent ? e : 3u;
    return r || fa.seen > fs->n_fatent + 128u * BSEC ? -1 : 0;
}

/* FatFs looks from the last cluster it gave on, and that may be one it found free behind (next to a file's last): from there
 * it would go through all that is full in between */
static void steer(FATFS *fs)
{
    if (fs->last_clst >= fa.lo && fs->last_clst < fa.hi) fa.lo = fs->last_clst;
    else fs->last_clst = fa.lo;
}

/* n sectors more, a cluster at a time (the next free one: a run, on a card with room), at most STEP and what scout saw */
static int grow(struct wfile *w, uint32_t n)
{
    FATFS *fs = w->f.obj.fs;
    uint32_t cs = fs->csize, got = 0;
    if (n > STEP) n = STEP;
    if ((n + cs - 1u) / cs > fa.left) n = fa.left * cs;
    fa.left -= (n + cs - 1u) / cs;
    steer(fs);
    if (w->sec && f_lseek(&w->f, (FSIZE_t)w->sec * 512u) != FR_OK) return -1;
    for (; got < n; got += cs) {
        uint32_t lba;
        FSIZE_t to = (FSIZE_t)(w->sec + cs) * 512u;
        if (f_lseek(&w->f, to) != FR_OK || f_tell(&w->f) != to) return -1;
        lba = (uint32_t)(fs->database + (LBA_t)(w->f.clust - 2u) * cs);
        if (!w->nx || w->x[w->nx - 1u].lba + (w->sec - w->x[w->nx - 1u].off) != lba) {
            if (w->nx >= NRUN) return -1;
            w->x[w->nx].off = w->sec;
            w->x[w->nx++].lba = lba;
        }
        w->sec += cs;
        steer(fs);
        breathe();
    }
    return f_sync(&w->f) == FR_OK ? 0 : -1;   /* (a power cut: the next f_unlink finds all of it) */
}

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t secs(uint32_t frames) { return HSEC + ((frames + LP_BFR - 1u) >> LP_BSH) * BSEC; }
static int wanted(const struct wfile *w)  /* an armed track's, or a take's on its way */
{
    int k = w->open && w->t >= 0 ? lp_t[(int)w->t].tk : TK_NONE;
    return w->open && w->t >= 0 && w_valid(w) && (k == TK_REC || k == TK_TAIL || (k == TK_NONE && lp_e.armed == w->t));
}

/* what a take coming in cannot do without: its length, or the bars it goes on to from here (a bar early: maxb below) */
static uint32_t must(const lp_trk_t *t)
{
    uint32_t bar = t->tb;                  /* (its own: the tempo may have moved since) */
    return t->tlen ? t->tlen : lp_pow2_bars(t->n + bar, bar, 0, lp_fit_bars(LP_MAXFR, bar)) * bar;
}

/* the bars each take has room for on the card, the one coming in first.  -1: not one for an armed track */
static int refit(void)
{
    int i, r = 0;
    for (i = 0; i < 2; i++) {
        struct wfile *w = &wf[i], *o = &wf[i ^ 1];
        const FATFS *fs = w->f.obj.fs;
        uint32_t room, free, b, bar;
        lp_trk_t *t;
        if (!wanted(w)) continue;
        t = &lp_t[(int)w->t];
        bar = t->tk == TK_NONE ? lp_e.bar_fr : t->tb;
        free = fs->free_clst <= fs->n_fatent ? fs->free_clst : 0;
        free = free > 0x7fffffffu / fs->csize ? 0x7fffffffu : free * fs->csize;
        free = free > MARGIN ? free - MARGIN : 0;
        if (wanted(o) && lp_t[(int)o->t].tk != TK_NONE) {
            uint32_t need = secs(must(&lp_t[(int)o->t]));
            need = need > o->sec ? need - o->sec : 0;
            free = free > need ? free - need : 0;
        }
        room = w->sec + (w->full ? 0 : least(free, LP_MAXFR / 128u));
        room = room > HSEC ? least((room - HSEC) / BSEC * BSEC, LP_MAXFR / 128u) : 0;
        b = lp_fit_bars(room * 128u, bar);
        if (t->tk == TK_NONE) {
            if (!b) r = -1;
        } else if (!t->tlen) {            /* (never under what it has already) */
            uint32_t k = lp_pow2_bars(t->n, bar, 0, lp_fit_bars(LP_MAXFR, bar));
            if (b < k) b = k;
        }
        t->maxb = (uint16_t)(b ? b : 1u);
    }
    return r;
}

static void no_room(int t)
{
    err_code = DE_FULL;
    if (lp_t[t].tk == TK_REC) lp_cmd(OP_ABORT, 0);
    else if (lp_t[t].tk == TK_NONE) lp_cmd(OP_DISARM, 0);
    delay_ms(5);                          /* (the audio task takes it) */
}

/* a file for track t's take, still empty: grow_takes gives it room.  1 = there was something to do */
static int prepare(int t)
{
    struct wfile *w = 0;
    uint32_t t0 = uptime_ms();
    FATFS *fs;
    DWORD n;
    char p[48], name[16];
    int i;
    if (w_of(t)) return 0;
    for (i = 0; i < 4 && !w; i++) {       /* one that nobody uses, one already there first */
        struct wfile *c = &wf[i & 1];
        if (!wanted(c) && !(c->open && c->t >= 0 && lp_t[(int)c->t].tk != TK_NONE) && (i > 1 || (c->open && w_valid(c)))) w = c;
    }
    if (!w) return 0;                     /* (both takes before it still being written) */
    snprintf(name, sizeof name, "TAKE%d.TMP", (int)(w - wf));
    song_path(p, sizeof p, name);
    if (!w->open || !w_valid(w)) {
        w_drop(w);
        if (f_getfree("", &n, &fs) != FR_OK || f_open(&w->f, p, FA_WRITE | FA_READ | FA_CREATE_ALWAYS) != FR_OK) { no_room(t); return 1; }
        w->sec = w->nx = w->full = 0;
        w->open = 1;
    }
    w->t = (int8_t)t;
    if (refit()) {
        no_room(t);
        w_drop(w);
        f_unlink(p);
        return 1;
    }
    /* (it started before the file was there, for more bars than there is room for) */
    if (lp_t[t].tk != TK_NONE && lp_t[t].tlen > lp_t[t].maxb * lp_t[t].tb) no_room(t);
    st.prep_ms = uptime_ms() - t0;
    klog("take file: room for %u bars, %ums", (unsigned)lp_t[t].maxb, (unsigned)st.prep_ms);
    return 1;
}

/* the takes' files, longer: AHEAD of what has come in, or all of it when its length is known.  1 = one grew */
static int grow_takes(int *wait)
{
    int i, did = 0;
    for (i = 0; i < 2; i++) {
        struct wfile *w = &wf[i];
        uint32_t fr, in, all, now, t0, bar;
        lp_trk_t *t;
        if (!wanted(w) || w->full) continue;
        t = &lp_t[(int)w->t];
        in = t->tk != TK_NONE ? t->n : 0;
        bar = t->tk != TK_NONE ? t->tb : lp_e.bar_fr;
        all = t->tk != TK_NONE && t->tlen ? t->tlen : least(t->maxb, lp_fit_bars(LP_MAXFR, bar)) * bar;
        if (t->tk == TK_NONE && song.rec_bars) all = least(all, least(song.rec_bars, lp_e.max_bars) * lp_e.bar_fr);
        fr = in + AHEAD;
        now = fr < all ? secs(fr) : secs(all);
        if (w->sec >= now || (fr < all && w->sec + STEP > now && w->sec >= secs(in + AHEAD / 2u))) continue;   /* (whole steps) */
        if (lp_disk_slack() <= SLACK && w->sec >= secs(in + 2u * LP_BFR)) { *wait = 1; continue; }
        held_t = t0 = uptime_ms();
        if (scouted(w->f.obj.fs) ? grow(w, now - w->sec) : scout(w->f.obj.fs)) {
            klog("take %d: the card gives no more at %uK, %u runs", w->t + 1, (unsigned)(w->sec >> 1), w->nx);
            w->full = 1;
            if (w->sec < secs(all)) no_room(w->t);
        }
        held_t = 0;
        breathe();
        t0 = uptime_ms() - t0;
        if (t0 > st.grow_ms) st.grow_ms = t0;
        st.runs = w->nx;
        did = 1;
    }
    return did;
}

static int save(void)
{
    static uint8_t b[SONG_MAX];
    char p[48];
    uint32_t t0 = uptime_ms();
    int n, r;
    save_rq = 0;
    n = song_pack(&song, b);
    song_path(p, sizeof p, "SONG.BIN");
    r = kf_write(p, b, (uint32_t)n);
    st.save_ms = uptime_ms() - t0;
    return r;
}

/* a number for a new file of track t: none has it (a file no song knows, SONG.BIN lost: never written over) */
static uint32_t new_id(int t, uint32_t s)
{
    uint32_t id = song.next_id;
    char p[48];
    for (;; id = id < ID_MAX ? id + 1u : 1u) {
        take_path(p, sizeof p, song_no, t, id | s);
        if (!kf_exists(p)) break;
    }
    song.next_id = (uint16_t)(id < ID_MAX ? id + 1u : 1u);
    return id | s;
}

/* track t's take is whole on the card: its header, its length, its name; the one before it stays for UN/REDO */
static void commit(int t)
{
    struct wfile *w = w_of(t);
    strk_t *s = &song.t[t];
    lp_ply_t *p = lp_t[t].p;
    uint32_t len = lp_t[t].tlen, id, t0 = uptime_ms();
    UINT put = 0;
    char a[48], b[48], name[16];
    int bad;
    if (!w) return;
    snprintf(name, sizeof name, "TAKE%d.TMP", (int)(w - wf));
    song_path(a, sizeof a, name);
    id = new_id(t, 0);
    take_path(b, sizeof b, song_no, t, id);
    memset(wbuf, 0, sizeof wbuf);
    take_header(wbuf, len, p->lead, LP_SR);
    bad = !w_valid(w) || f_lseek(&w->f, TAKE_HDR + len * 4u) != FR_OK || f_truncate(&w->f) != FR_OK ||
          f_lseek(&w->f, 0) != FR_OK || f_write(&w->f, wbuf, TAKE_HDR, &put) != FR_OK || put != TAKE_HDR;
    if (w_valid(w) && f_close(&w->f) != FR_OK) bad = 1;
    w->open = 0;
    w->t = -1;
    if (!bad) bad = f_rename(a, b) != FR_OK;
    if (bad) {
        klog("take %d: not saved", t + 1);
        err_code = DE_CARD;
        lp_take_saved(t);
        lp_cmd(OP_CLEAR, t);
        if (s->cur.id) { disk_trash(t, s->prev.id); disk_trash(t, s->prev.sid); s->prev = s->cur; memset(&s->cur, 0, sizeof s->cur); }
        save();
        return;
    }
    disk_trash(t, s->prev.id);
    disk_trash(t, s->prev.sid);
    s->prev = s->cur;
    memset(&s->cur, 0, sizeof s->cur);     /* (FIT_REPITCH) */
    s->cur.id = (uint16_t)id;
    s->cur.bars = (uint16_t)lp_t[t].tbars;
    s->cur.len = len;
    s->cur.beats = song.beats;
    s->cur.rate = LP_SR;
    if (!p->id && p->len == len) p->id = id;   /* (it plays: from its file from here on) */
    s->mute = 0;
    lp_t[t].maxb = (uint16_t)LP_MAXBARS;
    save();                               /* the song first: a take in no song is only a file left over */
    lp_take_saved(t);
    new_take = (uint8_t)(t + 1);
    klog("take %d: %u bars, %ums", t + 1, (unsigned)s->cur.bars, (unsigned)(uptime_ms() - t0));
}

/* ---------------------------------------------------------------- the song */
static void files_close(int valid)
{
    int i;
    for (i = 0; i < LP_PLY; i++) {
        if (rf[i].f) sf_close(rf[i].f);   /* (FatFs refuses a file of a volume mounted again: only its memory goes) */
        rf[i].f = 0;
    }
    for (i = 0; i < 2; i++) {
        char p[48], name[16];
        int o = wf[i].open;
        w_drop(&wf[i]);
        if (!o || !valid) continue;
        snprintf(name, sizeof name, "TAKE%d.TMP", i);
        song_path(p, sizeof p, name);
        f_unlink(p);
    }
}

static int empty_trash(void)
{
    char p[48];
    int i;
    uint8_t r = trash.r;
    if (r == trash.w) return 0;
    r %= NTRASH;
    take_path(p, sizeof p, trash.no[r], trash.t[r], trash.id[r]);
    for (i = 0; i < LP_PLY; i++)
        if (rf[i].f && rf[i].id == trash.id[r] && rf[i].t == trash.t[r] && rf[i].no == trash.no[r]) {
            sf_close(rf[i].f);
            rf[i].f = 0;
        }
    f_unlink(p);
    trash.r++;
    return 1;
}

/* the frames of a file of the song, 0: not there, or not one; and its rate */
static uint32_t frames_in(int no, int t, uint32_t id, uint16_t *rate)
{
    char p[48];
    uint32_t have = 0;
    sfile_t *f;
    take_path(p, sizeof p, no, t, id);
    if (!(f = sf_open(p))) return 0;
    if (sf_read(f, 0, wbuf, 64) == 64) have = take_frames(wbuf, sf_size(f)), *rate = (uint16_t)take_rate(wbuf);
    sf_close(f);
    return have;
}
/* the other versions that no take has (made and not saved in time): only copies, always made from a take */
static void loose(int no)
{
    static char names[32][16];
    char d[32], p[48];
    int i, k, t, id, gone;
    dir_path(d, sizeof d, no);
    do {
        k = kf_list(d, "", names[0], 32, 16);
        for (gone = i = 0; i < k; i++) {
            const char *f = names[i];
            if (f[0] != 'S' || f[1] < '1' || f[1] > '8' || f[2] != '_') continue;
            for (t = f[1] - '1', id = 0, f += 3; *f >= '0' && *f <= '9'; f++) id = id * 10 + *f - '0';
            if ((song.t[t].cur.sid & ID_MAX) == (uint32_t)id || (song.t[t].prev.sid & ID_MAX) == (uint32_t)id) continue;
            file_path(p, sizeof p, no, names[i]);
            if (f_unlink(p) == FR_OK) gone++;
        }
    } while (gone && k == 32);
}

static int open_song(int n)
{
    static uint8_t b[SONG_MAX];
    char p[48];
    FATFS *fs;
    DWORD nfree;
    int i, k, r;
    if (!fs_mounted()) return -1;
    f_getfree("", &nfree, &fs);          /* (a card that does not say: counted now, not under a take) */
    if (save_rq) save();
    while (empty_trash()) ;
    files_close(1);
    song_no = n;
    dir_path(p, sizeof p, n);
    kf_mkdirs(p);
    for (i = 0; i < 2; i++) {             /* (left by a power cut) */
        char name[16];
        snprintf(name, sizeof name, "TAKE%d.TMP", i);
        song_path(p, sizeof p, name);
        f_unlink(p);
    }
    for (i = 0; i <= LP_TR + 1; i++) {    /* (what the loops were made from: for the session) */
        char name[16];
        snprintf(name, sizeof name, !i ? "EDIT.TMP" : i > LP_TR ? "HALF.TMP" : "SRC%d.WAV", i);
        song_path(p, sizeof p, name);
        f_unlink(p);
    }
    song_path(p, sizeof p, "SONG.BIN");
    r = kf_read(p, b, sizeof b);
    r = r > 0 && !song_unpack(&song, b, r) ? 0 : 1;
    if (r) song_new(&song);
    for (i = 0; i < LP_TR; i++)           /* the takes that are really there, whole */
        for (k = 0; k < 2; k++) {
            take_t *t = k ? &song.t[i].prev : &song.t[i].cur;
            uint16_t sr;
            if (!t->id) continue;
            if (frames_in(n, i, t->id, &t->rate) != t->len) {
                klog("song %d: T%d_%03u is not its take", n, i + 1, t->id);
                memset(t, 0, sizeof *t);
            } else if (t->sid && frames_in(n, i, t->sid, &sr) != t->slen) t->sid = t->sfx = 0, t->slen = 0;   /* (made again) */
        }
    if (!r) loose(n);
    return r;
}

static int delete_song(int n)
{
    static char names[64][16];
    char d[32], p[48];
    int i, k, gone;
    if (n == song_no || !fs_mounted()) return -1;
    dir_path(d, sizeof d, n);
    do {                                  /* the looper's own files; any other stays, and the folder with it */
        k = kf_list(d, "", names[0], 64, 16);
        for (gone = i = 0; i < k; i++) {
            const char *f = names[i];
            int own = !strncmp(f, "SONG.BIN", 8) || !strncmp(f, "TAKE", 4) || !strncmp(f, "SRC", 3) || !strncmp(f, "EDIT", 4) || !strncmp(f, "HALF", 4) || ((f[0] == 'T' || f[0] == 'S') && f[1] >= '1' && f[1] <= '8' && f[2] == '_');
            file_path(p, sizeof p, n, f);
            if (own && f_unlink(p) == FR_OK) gone++;
        }
    } while (gone);
    return f_unlink(d) == FR_OK ? 0 : -1;
}

static int adopt(int t)
{
    strk_t *s = &song.t[t];
    uint32_t id, was = s->cur.id;
    char a[48], b[48];
    int i;
    if (!fs_mounted() || lp_t[t].tk != TK_NONE || ((ad.how == AD_SAME || ad.how == AD_VER) && was != ad.k.id)) return -1;
    song_path(a, sizeof a, "EDIT.TMP");
    id = new_id(t, ad.how == AD_VER ? ID_S : 0);
    take_path(b, sizeof b, song_no, t, id);
    if (f_rename(a, b) != FR_OK) return -1;
    switch (ad.how) {
    case AD_NEW:
        ad.old = s->prev;
        s->prev = s->cur;
        s->cur = ad.k;
        break;
    case AD_REPLACE:
        ad.old = s->cur;
        s->cur = ad.k;
        break;
    case AD_SAME:                          /* (whoever plays the old file goes on with the new one) */
        ad.old.id = s->cur.id;
        for (i = 0; i <= LP_TR; i++) {
            int k = i;
            lp_ply_t *p = i < LP_TR ? lp_t[i].p : lp_shadow(&k);
            if (p && k == t && p->id == was) p->id = id;
        }
        break;
    case AD_VER:
        ad.old.sid = s->cur.sid;
        s->cur.sid = (uint16_t)id;
        s->cur.slen = ad.k.slen;
        s->cur.sfx = ad.k.sfx;
        break;
    }
    if (ad.how != AD_VER) s->cur.id = (uint16_t)id;
    save();
    return (int)id;
}
static void request(void)
{
    int r = 0;
    switch (rq.op) {
    case RQ_OPEN:   r = open_song(rq.arg); break;
    case RQ_DELETE: r = delete_song(rq.arg); break;
    case RQ_FORGET: files_close(0); break;
    case RQ_ADOPT:  r = adopt(rq.arg); break;
    }
    rq.res = r;
    __asm volatile("" ::: "memory");
    rq.op = RQ_NONE;
}
static int ask(int op, int arg)
{
    rq.arg = arg;
    __asm volatile("" ::: "memory");
    rq.op = (uint8_t)op;
    disk_kick();
    while (rq.op != RQ_NONE) delay_ms(2);
    return rq.res;
}
int  disk_open(int n)   { return ask(RQ_OPEN, n); }
int  disk_delete(int n) { return ask(RQ_DELETE, n); }
void disk_forget(void)  { ask(RQ_FORGET, 0); }
int  disk_adopt(int t, int how, const take_t *k, take_t *old)
{
    int r;
    ad.k = *k, ad.how = how;
    memset(&ad.old, 0, sizeof ad.old);
    r = ask(RQ_ADOPT, t);
    *old = ad.old;
    if (r < 0) memset(old, 0, sizeof *old);
    return r;
}

int disk_busy(void)
{
    int i;
    for (i = 0; i < LP_TR; i++) if (lp_t[i].tk != TK_NONE) return 1;
    return save_rq || work;
}
void disk_hold(int on)
{
    hold = (uint8_t)on;
    disk_kick();
    while (on && work) delay_ms(2);
}
void disk_flush(void)
{
    uint32_t t0 = uptime_ms();
    disk_kick();
    while (fs_mounted() && !hold && disk_busy() && uptime_ms() - t0 < 5000u) delay_ms(5);
}

/* ---------------------------------------------------------------- the task */
static void task(void *arg)
{
    (void)arg;
    for (;;) {
        int did = 0, later = 0, wait = 0, i, ar = lp_e.armed, rc = lp_e.rec;
        work = 1;
        __asm volatile("" ::: "memory");
        if (rq.op) { request(); did = 1; }
        if (fs_mounted() && !hold) {
            if (rc >= 0 && !w_of(rc)) did |= prepare(rc);
            if (ar >= 0 && lp_t[ar].tk == TK_NONE && !w_of(ar)) {
                if (lp_disk_slack() > SLACK) did |= prepare(ar);
                else wait = 1;
            }
            if (refit() && ar >= 0) no_room(ar);   /* (the bars asked for, the tempo, the room: any may have changed) */
            did |= grow_takes(&wait);
            if (lp_disk_step(&IO)) {
                did = 1;
                if (lp_disk_slack() > SLACK) breathe();   /* (a loop going into memory: the keys come first) */
            }
            for (i = 0; i < LP_TR; i++) later |= lp_t[i].tk == TK_DONE;
            later |= save_rq || trash.r != trash.w;
            if (later && lp_disk_slack() > SLACK) {
                for (i = 0; i < LP_TR && lp_t[i].tk != TK_DONE; i++) ;
                if (i < LP_TR) commit(i);
                else if (save_rq) save();
                else empty_trash();
                did = 1;
            }
            for (i = 0; i < LP_TR; i++)   /* a take waiting for its file */
                wait |= (lp_t[i].tk == TK_TAIL || lp_t[i].tk == TK_REC) && !w_of(i);
        }
        work = 0;
        if (!did) ulTaskNotifyTake(pdTRUE, later || wait ? 10 : portMAX_DELAY);
    }
}

void disk_start(void)
{
    if (task_h) return;
    wf[0].t = wf[1].t = -1;
    memset(swst, 0, sizeof swst);
    xTaskCreate(task, "disk", 1536, NULL, 5, &task_h);
    lp_kick(disk_kick);
    lp_locks(irq_disable, irq_restore);
}
