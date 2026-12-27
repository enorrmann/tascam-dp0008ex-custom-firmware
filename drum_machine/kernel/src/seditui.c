/* SPDX-License-Identifier: MIT
 * The sample editor's screen (seditui.h) on dsplib/sedit.c.  The UI task's: it runs its own event loop, reads the sample a
 * little at a time between two events (the levels first, then what the preview plays), and draws only what changed. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "ctl.h"
#include "mempool.h"
#include "cfint.h"
#include "seditui.h"

#define WV_Y   8                          /* the outline: rows 8 .. 36, its middle 22; the beats under it, 37 and 38 */
#define WV_H   29
#define WV_M   22
#define WV_A   14
#define CH     1024u                      /* a piece of the ring */
#define NCH    32u                        /* pieces, at most */
#define PIECE  128u
#define AHEAD  2048u                      /* what is about to sound is left as it is when something moves */
#define XF     128u
#define HOLD   500u                       /* ms a marker stays on the sample's end it came to, turned on or not */

enum { P_A, P_B, P_BARS, P_BPM, P_GAIN, P_JOIN, PARS };
static const char *const PNAME[PARS] = { "START", "END", "BARS", "TEMPO", "VOLUME", "SEAM ms" };
static const uint8_t JOIN[] = { 0, 1, 2, 3, 5, 7, 10, 15, 20, 30, 40, 50, 70, SE_JOIN };
#define NJOIN ((int)sizeof JOIN)

typedef struct {
    const sedit_host_t *h;
    se_par_t *p, was, first;              /* was: what the ring was written with; first: what the editor was opened with */
    int32_t free_b;                       /* the end before the tempo set it */
    int held;                             /* a marker just came to the sample's end: +-(1 + which), by the way it was going; */
    uint32_t held_t;                      /* when */
    se_t e;
    se_ring_t ring;
    uint32_t nch, step;                   /* step: source frames a frame of the ring, Q16 */
    uint32_t v, f, cv[NCH];               /* the place the next piece starts at (place(), below), its fraction; each piece's */
    uint8_t on, live, seam, was_seam, sel, shift, side;   /* side: the marker the outline stays on, P_A or P_B */
    int z, sz;                            /* zoom, of the outline; of the seam */
    int32_t from;                         /* what is on the screen */
    uint32_t len;
    int32_t pk_a, pk_b;                   /* the loop pk is the peak of, */
    uint32_t pk_n, pk;                    /* the levels there were then */
    uint32_t vsig;                        /* what lo, hi were made from */
    int16_t lo[LCD_W], hi[LCD_W];
    char note[TEXT_COLS + 1];
    uint32_t note_t;
    uint8_t pan[8];
    struct ctl_state ctl;
    uint32_t t[PIECE * 5u + 2u];
} ui_t;
static ui_t *U;
sedit_stats_t sedit_stats;

static uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h, l;
    cf_umul64(a, b, &h, &l);
    return h >= c ? 0xffffffffu : cf_udiv64(h, l, c, 0);
}
static int32_t lim(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t loop_len(void) { return (uint32_t)(U->p->b - U->p->a); }
static uint32_t tempo(void) { return se_bpm10(U->e.s.rate, U->h->beats, U->p->bars, loop_len()); }
static int32_t gain(void)                 /* (auto: the peak of all the loop, looked for when the loop is another: 2 ms) */
{
    if (U->p->gain != SE_AUTO) return se_gain_q12(U->p, 0);
    if (U->pk_a != U->p->a || U->pk_b != U->p->b || U->pk_n != U->e.done) {
        U->pk_a = U->p->a, U->pk_b = U->p->b, U->pk_n = U->e.done;
        U->pk = se_peak(&U->e, U->p->a, U->p->b);
    }
    return se_gain_q12(U->p, U->pk);
}
static void note(const char *s)
{
    snprintf(U->note, sizeof U->note, "%s", s);
    U->note_t = uptime_ms();
}

/* ---------------------------------------------------------------- the values */
static void set_a(int32_t v)
{
    se_par_t *p = U->p;
    int32_t n = p->b - p->a, F = (int32_t)U->e.s.frames;
    if (p->lock) {
        p->a = lim(v, SE_MINLEN - n, F - SE_MINLEN);
        p->b = p->a + n;
    } else p->a = lim(v, -F / 2, lim(p->b, 0, F) - SE_MINLEN);
}
static void set_b(int32_t v)
{
    se_par_t *p = U->p;
    p->lock = 0;
    p->b = lim(v, lim(p->a, 0, 0x7fffffff) + SE_MINLEN, 2 * (int32_t)U->e.s.frames + (int32_t)U->e.s.rate);
}
static void set_len(uint32_t n) { U->p->b = U->p->a + (int32_t)n; }
static void set_bars(int d, int same)     /* same: the piece stays, it is so many bars; or its tempo does */
{
    se_par_t *p = U->p;
    for (; d > 0 && p->bars < SE_MAXBARS; d--) {
        if (p->lock && !same) {
            if (loop_len() > U->e.s.frames) break;    /* (more would be silence) */
            set_len(loop_len() * 2u);
        }
        p->bars <<= 1;
    }
    for (; d < 0 && p->bars > 1u; d++) {
        if (p->lock && !same) {
            if (loop_len() < 2u * SE_MINLEN) break;
            set_len(loop_len() / 2u);
        }
        p->bars >>= 1;
    }
}
static void set_bpm(int32_t x)
{
    if (!U->p->lock) U->free_b = U->p->b;
    U->p->lock = 1;
    set_len(se_len(U->e.s.rate, (uint32_t)lim(x, SE_BPM_MIN, SE_BPM_MAX), U->h->beats, U->p->bars));
}
static int gain_at(void) { return U->p->gain == SE_AUTO ? SE_GAIN + 1 : U->p->gain; }
static void set_gain(int x) { U->p->gain = (int8_t)(x > SE_GAIN ? SE_AUTO : lim(x, -SE_GAIN, SE_GAIN)); }
static int join_at(void)
{
    int i;
    for (i = 0; i < NJOIN - 1 && JOIN[i] < U->p->join; i++) ;
    return i;
}
static void set_join(int i) { U->p->join = JOIN[lim(i, 0, NJOIN - 1)]; }

/* a marker moved: the start stops at the sample's first frame, the end at its last, and goes past it when it is turned on */
static void move(int id, int32_t d)
{
    int32_t at = id == P_A ? U->p->a : U->p->b, z = id == P_A ? 0 : (int32_t)U->e.s.frames, to = at + d;
    int way = d < 0 ? -1 - id : 1 + id;
    if (!d || (U->held == way && at == z && uptime_ms() - U->held_t < HOLD)) return;
    U->held = 0;
    if ((at < z && to >= z) || (at > z && to <= z)) to = z, U->held = way, U->held_t = uptime_ms();
    if (id == P_A) set_a(to);
    else set_b(to);
}
static void reset(void)                   /* the selected value as it is at first */
{
    se_par_t *p = U->p;
    char b[TEXT_COLS + 1];
    int k = 0;
    switch (U->sel) {
    case P_A:    set_a(0); break;
    case P_B:    set_b((int32_t)U->e.s.frames); break;
    case P_BARS:
        while (p->bars << k < U->first.bars) k++;
        while (p->bars >> -k > U->first.bars) k--;
        set_bars(k, 0);
        break;
    case P_BPM:  if (p->lock) set_b(U->free_b); break;        /* (what the end gave before) */
    case P_GAIN: p->gain = 0; break;
    default:     p->join = 5; break;
    }
    snprintf(b, sizeof b, "%s reset", U->sel == P_JOIN ? "SEAM" : PNAME[U->sel]);
    note(b);
}

static int32_t pixel(void) { return U->len > LCD_W ? (int32_t)(U->len / LCD_W) : 1; }
static void turn(int d)                   /* the selected value, by the jog */
{
    int32_t px = pixel(), s = U->shift ? (px + 8) / 16 : px, x;
    if (!s) s = 1;
    switch (U->sel) {
    case P_A:
    case P_B:    move(U->sel, d * s); break;
    case P_BARS: set_bars(d, U->shift); break;
    case P_BPM:
        x = (int32_t)tempo();
        if (!U->shift) x = d > 0 ? x / 10 * 10 + 10 * d : (x + 9) / 10 * 10 + 10 * d;   /* (to whole ones) */
        else x += d;
        set_bpm(x);
        break;
    case P_GAIN: set_gain(gain_at() + d); break;
    default:     set_join(join_at() + d); break;
    }
}
static void select(int k)
{
    U->sel = (uint8_t)lim(k, 0, PARS - 1);
    if (U->sel <= P_B) U->side = U->sel;
}

/* ---------------------------------------------------------------- the zoom, what is on the screen */
static int zmax(void)
{
    int32_t a = lim(U->p->a, -0x7fffffff, 0), b = lim(U->p->b, (int32_t)U->e.s.frames, 0x7fffffff);
    uint32_t n = (uint32_t)(b - a);
    int z = 0;
    if (U->seam) for (n = loop_len(); (uint32_t)LCD_W << (z + 1) <= n && z < 18; z++) ;
    else while (n >> z > LCD_W) z++;
    return z;
}
static void window(void)
{
    if (U->seam) {
        U->sz = lim(U->sz, 0, zmax());
        U->len = LCD_W << U->sz;
        U->from = -(int32_t)(U->len / 2u);
    } else {
        int32_t a = lim(U->p->a, -0x7fffffff, 0), b = lim(U->p->b, (int32_t)U->e.s.frames, 0x7fffffff);
        U->z = lim(U->z, 0, zmax());
        U->len = (uint32_t)(b - a) >> U->z;
        if (U->len < LCD_W) U->len = LCD_W;
        U->from = lim((U->side == P_A ? U->p->a : U->p->b) - (int32_t)(U->len / 2u), a, b - (int32_t)U->len);
        if (U->from < a) U->from = a;     /* (a sample shorter than the screen) */
    }
}
static void zoom(int d)                   /* d > 0: closer */
{
    int m = zmax();
    if (U->seam) U->sz = U->sz - d < 0 ? (d > 1 && U->sz ? 0 : m) : lim(U->sz - d, 0, m);
    else U->z = U->z + d > m ? (U->z < m ? m : 0) : lim(U->z + d, 0, m);
}

/* ---------------------------------------------------------------- the preview */
/* The places v of what is played: the loop's frames, 0 .. its length; the seam: the last 1.5 s, the first 1.5 s, 0.25 s
 * of nothing */
static uint32_t side_len(void) { return cf_min((int32_t)(U->e.s.rate * 3u / 2u), (int32_t)(loop_len() / 2u)); }
static uint32_t all_len(int seam) { return seam ? 2u * side_len() + U->e.s.rate / 4u : loop_len(); }
static int place(uint32_t v, uint32_t n, uint32_t *d)
{
    uint32_t all = all_len(U->seam), w = side_len();
    int32_t g = gain();
    while (n) {
        uint32_t k, i;
        while (v >= all) v -= all;
        k = (uint32_t)cf_min((int32_t)n, (int32_t)(all - v));
        if (U->seam && v >= 2u * w) memset(d, 0, k * 4u);
        else {
            if (U->seam) k = (uint32_t)cf_min((int32_t)k, (int32_t)((v < w ? w : 2u * w) - v));
            if (se_read(&U->e.s, U->p, U->seam ? v < w ? loop_len() - w + v : v - w : v, k, d)) return U->e.err = -1;
            se_gain(d, k, g);
            if (U->seam && (v < 64u || v + k > 2u * w - 64u))          /* (not a click of its own at its two ends) */
                for (i = 0; i < k; i++) {
                    uint32_t q = v + i < 2u * w - 1u - v - i ? v + i : 2u * w - 1u - v - i;
                    if (q < 64u) d[i] = (uint32_t)((((int32_t)d[i] >> 16) * (int32_t)q) >> 6) << 16 | ((uint32_t)(((int16_t)d[i] * (int32_t)q) >> 6) & 0xffffu);
                }
        }
        v += k, d += k, n -= k;
    }
    return 0;
}

static void write_ch(int fade)            /* one piece more; fade: what is there goes into it */
{
    uint32_t c = U->ring.w / CH, i, j, f = U->f, st = U->step, all = all_len(U->seam);
    uint32_t *d = (uint32_t *)(void *)U->ring.x + (U->ring.w & (U->ring.n - 1u));
    U->cv[c % U->nch] = U->v;
    for (i = 0; i < CH; i += PIECE, d += PIECE) {
        uint32_t m = (f + PIECE * st) >> 16, *x = U->t;
        if (place(U->v, m + 2u, x)) return;
        for (j = 0; j < PIECE; j++, f += st) {
            uint32_t a = x[f >> 16], b = x[(f >> 16) + 1u];
            int32_t q = (int32_t)(f & 0xffffu) >> 1, l = (int32_t)a >> 16, r = (int16_t)a;
            if (q) l += (((int32_t)b >> 16) - l) * q >> 15, r += ((int16_t)b - r) * q >> 15;
            if (fade && i + j < XF) {
                int32_t g = (int32_t)(i + j);
                l = (l * g + ((int32_t)d[j] >> 16) * (int32_t)(XF - (uint32_t)g)) / (int32_t)XF;
                r = (r * g + (int16_t)d[j] * (int32_t)(XF - (uint32_t)g)) / (int32_t)XF;
            }
            d[j] = (uint32_t)l << 16 | ((uint32_t)r & 0xffffu);
        }
        f &= 0xffffu;
        for (U->v += m; U->v >= all;) U->v -= all;
    }
    U->f = f;
    __asm volatile("" ::: "memory");
    U->ring.w += CH;
}

static void again(void)                   /* something moved: what is written and not about to sound, written again */
{
    uint32_t c = (U->ring.r + AHEAD + CH - 1u) / CH, v;
    int had = c * CH < U->ring.w;
    if (had) {
        U->ring.w = c * CH;               /* (the audio task never goes past it) */
        U->v = U->cv[c % U->nch];
        U->f = 0;
    }
    v = U->v;
    if (U->seam != U->was_seam || U->seam) {   /* another thing altogether: from its start.  The seam moved: just before it */
        uint32_t w = side_len(), q = U->e.s.rate / 2u;
        v = U->seam && U->was_seam && w > q ? w - q : 0;
    } else {                              /* the loop: from the same place in the sample, if it is in it */
        int32_t at = U->was.a + (int32_t)v - U->p->a;
        v = at >= 0 && at < (int32_t)loop_len() ? (uint32_t)at : 0;
    }
    U->v = v;
    U->was = *U->p;
    U->was_seam = U->seam;
    write_ch(had);
}
static void fill(uint32_t most)
{
    uint32_t left = U->ring.w - U->ring.r;
    if (!U->on) return;
    if (U->live) {
        if (left < sedit_stats.low) sedit_stats.low = left;
        sedit_stats.dry += !left;
    }
    if (memcmp(&U->was, U->p, sizeof U->was) || U->seam != U->was_seam) again();
    while (most-- && U->ring.w - U->ring.r <= U->ring.n - CH && !U->e.err) write_ch(0);
}
static void stop(void)
{
    if (!U->on) return;
    U->on = U->live = 0;
    U->h->play(0);
}
static void play(void)
{
    stop();
    U->ring.w = U->ring.r = 0;
    U->v = U->f = 0;
    U->was = *U->p;
    U->was_seam = U->seam;
    U->on = 1;
    fill(3);
    U->h->play(&U->ring);
    U->live = 1;
}
/* the place that sounds: a frame of the loop, -1 none */
static int32_t playing(void)
{
    uint32_t r = U->ring.r, v, w = side_len(), all = all_len(U->was_seam);
    if (!U->on || r >= U->ring.w) return -1;
    v = U->cv[r / CH % U->nch] + (uint32_t)cf_umulsh(r % CH, U->step, 16);
    while (v >= all) v -= all;
    if (!U->was_seam) return (int32_t)v;
    return v < w ? (int32_t)(loop_len() - w + v) : v < 2u * w ? (int32_t)(v - w) : -1;
}

/* ---------------------------------------------------------------- the picture */
static int column(int32_t pos)            /* of a frame: of the sample, or of the loop round its end; -1: not on the screen */
{
    int32_t n = (int32_t)loop_len();
    if (U->seam && pos >= n / 2) pos -= n;
    if (pos < U->from || pos - U->from >= (int32_t)U->len) return -1;
    return (int)muldiv((uint32_t)(pos - U->from), LCD_W, U->len);
}
static void secs4(char *b, size_t n, int32_t fr)
{
    uint32_t v = (uint32_t)(fr < 0 ? -fr : fr), r = U->e.s.rate, d = muldiv(v % r, 10000u, r);
    snprintf(b, n, "%s%u.%04u", fr < 0 ? "-" : "", (unsigned)(v / r), (unsigned)d);
}
static void flag(int x, int right, int on)      /* a marker: a line across the outline, its flag on the loop's side */
{
    if (x < 0) return;
    gfx_fill(x - 1, WV_Y, 3, WV_H, 0);
    gfx_vline(x, WV_Y, WV_H);
    gfx_fill(right ? x : x - 3, WV_Y, 4, on ? 4 : 2, 1);
}
static void beats(void)                   /* the loop's bars and beats, under it, when there is room for them */
{
    uint32_t n = U->p->bars * U->h->beats, len = loop_len(), i, st = 1, from;
    if (muldiv(len, LCD_W, U->len) < 3u * n) st = U->h->beats;
    if (muldiv(len, LCD_W, U->len) * st < 3u * n) return;
    from = U->seam || U->from <= U->p->a ? 0 : muldiv((uint32_t)(U->from - U->p->a), n, len) / st * st;
    for (i = from; i < n; i += st) {
        int32_t at = (int32_t)muldiv(i, len, n) + (U->seam ? 0 : U->p->a);
        int x = column(at);
        if (x >= 0) gfx_vline(x, i % U->h->beats ? 38 : 37, i % U->h->beats ? 1 : 2);
        else if (!U->seam && at > U->from) break;
    }
}
static void item(int col, int row, int w, int id, const char *s)
{
    gfx_printf(col, row, "%*s", w, s);
    if (U->sel == id) gfx_invert(col * FONT_W, row * FONT_H, w * FONT_W, FONT_H);
}
static uint32_t view_sig(void)
{
    uint32_t h = ui_sig(ui_sig(UI_SIG0, (uint32_t)U->from), U->len);
    if (U->len / LCD_W >= 1u << U->e.sh) h = ui_sig(h, U->e.done);     /* (the levels, as they come) */
    return U->seam ? ui_sig_mem(ui_sig(h, 1), U->p, sizeof *U->p) : h;
}
static void draw(void)
{
    const se_par_t *p = U->p;
    char b[TEXT_COLS + 1], n[12];
    int32_t g = gain();
    uint32_t t = tempo(), sig = view_sig();
    int c, x0, x1;
    if (sig != U->vsig) {
        if (se_view(&U->e, U->seam ? p : 0, U->from, U->len, U->lo, U->hi, LCD_W)) U->e.err = -1;
        U->vsig = sig;
    }
    gfx_clear();
    if (U->e.done < U->e.n) snprintf(n, sizeof n, "%u%%", (unsigned)muldiv(U->e.done, 100u, U->e.n));
    else snprintf(n, sizeof n, "%s", PNAME[U->sel]);
    snprintf(b, sizeof b, "%-13.13s%8s", U->h->name, n);
    ui_title(b);
    for (c = 0; c < LCD_W; c++) {
        int32_t l = lim((U->lo[c] * g) >> 12, -32768, 32767), h = lim((U->hi[c] * g) >> 12, -32768, 32767);
        int y0 = WV_M - (int)((h * WV_A + 16384) >> 15), y1 = WV_M - (int)((l * WV_A + 16384) >> 15);
        gfx_vline(c, y0, y1 - y0 + 1);
    }
    if (U->seam) for (c = WV_Y; c < WV_Y + WV_H; c += 2) gfx_pixel(LCD_W / 2, c, 1), gfx_pixel(LCD_W / 2, c + 1, 0);
    else {
        x0 = p->a <= U->from ? 0 : p->a - U->from >= (int32_t)U->len ? LCD_W : column(p->a);
        x1 = p->b <= U->from ? -1 : p->b - U->from >= (int32_t)U->len ? LCD_W - 1 : column(p->b);
        for (c = 0; c < LCD_W; c++) {     /* outside the loop: half of its pixels */
            int k;
            if (c >= x0 && c <= x1) { c = x1; continue; }
            for (k = WV_Y / 8; k <= (WV_Y + WV_H - 1) / 8; k++) lcd_fb[k][c] &= c & 1 ? 0x55 : 0xaa;
        }
        flag(p->a >= U->from ? column(p->a) : -1, 1, U->side == P_A);
        flag(p->b == U->from + (int32_t)U->len ? LCD_W - 1 : column(p->b), 0, U->side == P_B);
    }
    beats();
    if ((c = (int)playing()) >= 0 && (c = column(U->seam ? c : c + U->was.a)) >= 0) gfx_invert(c, WV_Y, 1, WV_H);
    gfx_printf(0, 5, "S         E");
    secs4(n, sizeof n, p->a);
    item(1, 5, 8, P_A, n);
    secs4(n, sizeof n, p->b);
    item(11, 5, 8, P_B, n);
    if (p->b > (int32_t)U->e.s.frames || p->a < 0) gfx_printf(19, 5, "+0");    /* (silence added) */
    snprintf(n, sizeof n, p->bars < 100 ? "%ubar" : "%ub", p->bars);
    item(0, 6, 5, P_BARS, n);
    if (t > 9999u) snprintf(n, sizeof n, " ---");
    else snprintf(n, sizeof n, "%u.%u", (unsigned)(t / 10u), (unsigned)(t % 10u));
    gfx_printf(5, 6, p->lock ? "=" : " ");
    item(6, 6, 5, P_BPM, n);
    if (p->gain == SE_AUTO) snprintf(n, sizeof n, "auto");
    else snprintf(n, sizeof n, p->gain > -10 && p->gain < 10 ? "%+ddB" : "%+d", p->gain);
    item(12, 6, 4, P_GAIN, n);
    snprintf(n, sizeof n, "%ums", p->join);
    item(17, 6, 4, P_JOIN, n);
    if (U->note[0]) { gfx_printf(0, 7, "%.21s", U->note); gfx_line_inv(7); }
    else gfx_softkeys("AUTO", U->seam ? "WAVE" : "SEAM", "ZOOM", U->h->done);
    lcd_flush();
}
static uint32_t live_sig(void)
{
    uint32_t h = ui_sig(view_sig(), (uint32_t)(U->e.done < U->e.n ? muldiv(U->e.done, 100u, U->e.n) : 100u));
    int32_t c = playing();
    h = ui_sig_mem(h, U->p, sizeof *U->p);
    if (c >= 0) c = column(U->seam ? c : c + U->was.a);
    return ui_sig(ui_sig(h, (uint32_t)c), (uint32_t)U->sel | (uint32_t)U->side << 4 | (uint32_t)(U->note[0] != 0) << 8);
}

/* ---------------------------------------------------------------- */
static void auto_find(void)
{
    char b[TEXT_COLS + 1];
    void *w;
    uint32_t t, last = 0;
    int r;
    while (se_scan(&U->e, 16384u) > 0) {  /* (what is left of it) */
        fill(4);
        if (uptime_ms() - last > 100) draw(), last = uptime_ms();
        if (U->h->idle && U->h->idle()) return;
    }
    if (U->e.err) return;
    if (!(w = pool_alloc(SE_WORK))) { note("no memory"); return; }
    fill(NCH);
    if (!U->p->lock) U->free_b = U->p->b;
    t = uptime_ms();
    r = se_auto(&U->e, U->p, U->h->bpm10, U->h->name10, U->h->beats, w);
    sedit_stats.auto_ms = uptime_ms() - t;
    sedit_stats.found = r;
    sedit_stats.conf = U->e.conf;
    pool_free(w);
    t = tempo();
    if (r) snprintf(b, sizeof b, "%u.%u BPM, %u bars", (unsigned)(t / 10u), (unsigned)(t % 10u), U->p->bars);
    else snprintf(b, sizeof b, "no beat: set the tempo");
    note(b);
}

static void knobs(void)
{
    uint32_t m = ctl_poll(&U->ctl);
    int i;
    if (!m) return;
    for (i = 0; i < 8; i++) {
        int v, d;
        if (!(m >> CTL_PAN(i) & 1u)) continue;
        v = ctl_value(CTL_PAN(i));
        d = v - U->pan[i];
        U->pan[i] = (uint8_t)v;
        if (i < PARS) select(i);
        switch (i) {
        case P_A:
        case P_B:    window(); move(i, d * pixel()); break;    /* (from where it is: a knob touched does not lose it) */
        case P_BARS: {
            int k = 0, w = v * 11 / 128;
            while (U->p->bars >> (k + 1)) k++;
            if (w != k) set_bars(w - k, U->shift);
            break;
        }
        case P_BPM:  set_bpm((int32_t)tempo() / 10 * 10 + 10 * d); break;
        case P_GAIN: set_gain(v * (2 * SE_GAIN + 2) / 128 - SE_GAIN); break;
        case P_JOIN: set_join(v * NJOIN / 128); break;
        case 6:
            if (U->seam) U->sz = zmax() - v * (zmax() + 1) / 128;
            else U->z = v * (zmax() + 1) / 128;
            break;
        }
    }
}

static int run(void)
{
    struct panel_event e;
    uint32_t sig = 0, last = 0, g, t0 = uptime_ms();
    for (;;) {
        if (U->h->idle && U->h->idle()) return SEDIT_GONE;
        knobs();
        window();
        fill(2);
        if (U->e.done < U->e.n && !se_scan(&U->e, 8192u)) sedit_stats.scan_ms = uptime_ms() - t0;
        if (U->e.err) return SEDIT_GONE;
        if (U->note[0] && uptime_ms() - U->note_t > 1500) U->note[0] = 0;
        g = live_sig();
        if (g != sig && uptime_ms() - last >= 30) {
            draw();
            sig = g;
            last = uptime_ms();
        }
        if (!sys_get_event(&e, U->e.done < U->e.n ? 0 : g != sig ? 3 : 10)) continue;
        if (e.type == EV_JOG) { if (e.value) turn(e.value); continue; }
        if (e.code == K_ASSIGN) U->shift = e.type != EV_RELEASE;
        if (ui_pressed_rep(&e, K_REW)) { select(U->sel - 1); continue; }
        if (ui_pressed_rep(&e, K_FFWD)) { select(U->sel + 1); continue; }
        if (e.type == EV_PRESS)
            switch (e.code) {
            case K_HOME: case K_MENU: case K_TRACK_EDIT: case K_F4: return e.code;
            case K_F1:
                if (U->shift) { se_defaults(U->p, U->e.s.frames, U->p->bars); note("all of it"); }
                else auto_find();
                continue;
            case K_F2:
                U->seam ^= 1;
                if (U->sel > P_B) select(U->side);
                continue;
            case K_F3: zoom(U->shift ? -2 : 2); continue;
            case K_UNREDO:
                if (U->shift) { *U->p = U->first; U->free_b = U->first.b; note("as it was"); }
                else reset();
                continue;
            case K_PLAY: play(); continue;
            case K_STOP: if (U->on) { stop(); continue; } break;
            }
        if (U->h->key) U->h->key(&e);
    }
}

int sedit_screen(const sedit_host_t *h, se_par_t *p)
{
    se_blk_t *k = 0;
    uint32_t n, i;
    int r = SEDIT_NOMEM;
    if (!(U = (ui_t *)pool_alloc(sizeof *U))) return r;
    memset(U, 0, sizeof *U);
    memset(&sedit_stats, 0, sizeof sedit_stats);
    sedit_stats.low = 0xffffffffu;
    U->h = h;
    U->p = p;
    U->first = *p;
    U->free_b = p->b;
    for (U->nch = NCH; U->nch >= NCH / 4u && !(U->ring.x = (int16_t *)pool_alloc(U->nch * CH * 4u + 16u)); U->nch >>= 1) ;
    for (n = SE_BLKS; n >= SE_BLKS / 4u && !(k = (se_blk_t *)pool_alloc(n * sizeof *k)); n >>= 1) ;
    if (U->ring.x && k && h->src.frames >= SE_MINLEN) {
        memset(U->ring.x, 0, U->nch * CH * 4u + 16u);
        memset(k, 0, n * sizeof *k);
        U->ring.n = U->nch * CH;
        U->step = muldiv(h->src.rate, 65536u, h->out_rate);
        if (U->step > 5u << 16) U->step = 5u << 16;
        se_open(&U->e, &h->src, k, n);
        for (U->sz = 0; (uint32_t)LCD_W << U->sz < h->src.rate / 25u; U->sz++) ;     /* (the seam: 40 ms of it to begin with) */
        ctl_sync(&U->ctl);
        for (i = 0; i < 8u; i++) U->pan[i] = ctl_value(CTL_PAN(i));
        r = run();
        stop();
    }
    if (k) pool_free(k);
    if (U->ring.x) pool_free(U->ring.x);
    pool_free(U);
    U = 0;
    return r;
}
