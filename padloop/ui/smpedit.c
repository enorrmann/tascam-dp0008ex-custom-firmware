/* PADLOOP: SAMPLE EDIT after the SP-404MKII's (SP404.md §6): the marker screen (MARK, AUTO MARK, DELETE ALL
 * MARKERS, ASSIGN TO PAD), SAMPLE MERGE, the zoomed outline, SNAP to Zero-Cross, a position by its digits.
 * The UI task's; its screens run their own event loop.  Keys are the SP's controls (spkeys.h), none of a device.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "kfile.h"
#include "uikit.h"
#include "sys.h"
#include "wav.h"
#include "mempool.h"
#include "smp.h"
#include "spkeys.h"
#include "appi.h"

#define NMARK 15                          /* 16 parts, as the SP's 16 pads */
#define WV_W  128
uint8_t edit_snap;

/* ---------------------------------------------------------------- the sample's data */
uint32_t zero_snap(const pl_smp_t *s, uint32_t p, int dir)
{
    enum { W = PL_SR / 100 };             /* 10 ms each way */
    static int16_t t[2 * (2 * W + 2)];
    uint32_t a, n, r, k, ch = s->stereo ? 2u : 1u;
    const int16_t *x;
    if (p >= s->frames) return s->frames;
    if (!p) return 0;
    a = p > (uint32_t)W ? p - W : 0;
    n = s->frames - a < 2u * W + 1u ? s->frames - a : 2u * W + 1u;
    if (s->pcm) x = s->pcm + a * ch;
    else {
        if (wav_frames(s, a, n, t)) return p;
        x = t;
    }
    r = p - a;
    if (!dir) return a + smp_zero_near(x, s->stereo, r, n, W);
    for (k = r; k > 0 && k < n; k = dir > 0 ? k + 1 : k - 1) {   /* the next one that way */
        uint32_t z = smp_zero_near(x, s->stereo, k, n, 1);
        int32_t x0 = x[(z - 1) * ch], x1 = x[z * ch];
        if (z == k && ((x0 <= 0 && x1 >= 0) || (x0 >= 0 && x1 <= 0))) return a + k;
    }
    return p;
}

void zoom_window(const pl_smp_t *s, uint32_t at, int zoom, uint32_t *a, uint32_t *len)
{
    uint32_t l = s->frames >> zoom, h;
    if (l < WV_W) l = s->frames < WV_W ? s->frames : WV_W;
    h = l / 2u;
    *a = at < h ? 0 : at - h;
    if (*a + l > s->frames) *a = s->frames - l;
    *len = l;
}

void wave_view(const pl_smp_t *s, uint32_t a, uint32_t len, uint8_t out[128])
{
    static const pl_smp_t *ks;            /* the last one kept: the screen draws it again and again */
    static uint32_t ka, kl, kf;
    static uint8_t k[WV_W];
    int c;
    if (ks == s && ka == a && kl == len && kf == s->frames) { memcpy(out, k, WV_W); return; }
    if (len >= s->frames) memcpy(k, s->peaks, WV_W);
    else if (s->pcm) smp_peaks(s->pcm, s->stereo, a, a + len, k, WV_W, 64);
    else {
        int16_t *t = len <= 65536u ? (int16_t *)pool_alloc(len * 4u) : 0;
        if (t && !wav_frames(s, a, len, t)) smp_peaks(t, s->stereo, 0, len, k, WV_W, 64);
        else for (c = 0; c < WV_W; c++)   /* (streamed and wide: the whole one's columns) */
            k[c] = s->peaks[muldiv(a + muldiv(len, (uint32_t)c, WV_W), PL_PEAKS, s->frames)];
        if (t) pool_free(t);
    }
    ks = s, ka = a, kl = len, kf = s->frames;
    memcpy(out, k, WV_W);
}

/* ---------------------------------------------------------------- a position by its digits */
int num_entry(const char *what, uint32_t *v, uint32_t max)
{
    static const uint32_t P10[9] = { 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u, 1u };
    struct panel_event e;
    uint32_t x = *v;
    int at = 4, r = 0, k, d;
    app_pads(1);
    for (;;) {
        gfx_clear();
        ui_title(what);
        gfx_printf(1, 2, "%09u", (unsigned)x);
        gfx_line_inv(0);
        gfx_invert((1 + at) * FONT_W, 16, FONT_W, 8);
        gfx_printf(0, 3, "max %u", (unsigned)max);
        gfx_printf(0, 5, "<< >> digit  jog,pads");
        gfx_printf(0, 6, T_VALUE ": set  " T_EXIT);
        lcd_flush();
        d = -1;
        if ((k = app_pads_hit()) >= 0) d = k + 1;   /* (pads 1-8 type 1-8; the dial has 9 and 0) */
        else {
            if (!app_get(&e, 20)) continue;
            if (e.type == EV_JOG) {
                int o = (int)(x / P10[at] % 10u), q = (o + 10 + (e.value > 0 ? 1 : -1)) % 10;
                x = x + (uint32_t)q * P10[at] - (uint32_t)o * P10[at];
                continue;
            }
            if (e.type != EV_PRESS) continue;
            k = sp_key(e.code);
            if (k == SP_EXIT) break;
            if (k == SP_VALUE) { *v = x > max ? max : x; r = 1; break; }
            if (k == SP_BANK_DN && at > 0) at--;
            if (k == SP_BANK_UP && at < 8) at++;
        }
        if (d >= 0) {
            x = x - x / P10[at] % 10u * P10[at] + (uint32_t)d * P10[at];
            if (at < 8) at++;
        }
    }
    app_pads(0);
    return r;
}

/* ---------------------------------------------------------------- the marker screen */
static struct {
    uint32_t m[NMARK];                    /* sorted, inside the region */
    int n, sel, zoom, page;
    uint32_t cur;
    pl_pad_t keep;                        /* the pad as it was: a preview moves its region */
    int pad, borrowed;
} mk = { .pad = -1 };

void smpedit_restore(void)
{
    pl_pad_t *p;
    if (!mk.borrowed) return;
    p = pl_pad(mk.pad);
    mk.borrowed = 0;
    if (p->smp != mk.keep.smp) return;    /* (another sample came: its own settings) */
    p->loop = mk.keep.loop;
    p->rev = mk.keep.rev;
    p->hold = mk.keep.hold;
    p->gate = mk.keep.gate;
    pad_region(mk.pad, mk.keep.start, mk.keep.end, mk.keep.lpt);
}

static void mk_play(uint32_t from)        /* from there to the region's end */
{
    pl_pad_t *p = pl_pad(mk.pad);
    if (!mk.borrowed) { mk.keep = *p; mk.borrowed = 1; }
    p->loop = PL_LOOP_OFF;
    p->rev = 0;
    p->hold = 100;
    p->gate = 0;
    if (from + 64u > mk.keep.end) from = mk.keep.end - 64u;
    pad_region(mk.pad, from, mk.keep.end, from);
    pl_pad_on(mk.pad, 127, 0);
}

static int mk_add(uint32_t at)
{
    uint32_t a = pl_pad(mk.pad)->start, b;
    int i, j;
    if (mk.borrowed) a = mk.keep.start, b = mk.keep.end;
    else b = pl_pad(mk.pad)->end;
    if (edit_snap) at = zero_snap(pl_pad(mk.pad)->smp, at, 0);
    if (mk.n >= NMARK) { notice("16 parts at most"); return 0; }
    if (at < a + 64u || at + 64u > b) return 0;
    for (i = 0; i < mk.n && mk.m[i] < at; i++) {}
    if ((i < mk.n && mk.m[i] - at < 64u) || (i > 0 && at - mk.m[i - 1] < 64u)) return 0;
    for (j = mk.n; j > i; j--) mk.m[j] = mk.m[j - 1];
    mk.m[i] = at;
    mk.n++;
    mk.sel = i;
    return 1;
}

/* frame p moved d steps of st, not under 0 */
static uint32_t moved(uint32_t p, int d, uint32_t st)
{
    uint32_t by = (uint32_t)(d < 0 ? -d : d) * st;
    return d >= 0 ? p + by : p > by ? p - by : 0u;
}

static void mk_move(int d)                /* the marker selected, between its neighbours */
{
    const pl_smp_t *s = pl_pad(mk.pad)->smp;
    uint32_t a = mk.borrowed ? mk.keep.start : pl_pad(mk.pad)->start, b = mk.borrowed ? mk.keep.end : pl_pad(mk.pad)->end;
    uint32_t lo, hi, w, l, st, v;
    if (!mk.n) return;
    lo = (mk.sel ? mk.m[mk.sel - 1] : a) + 64u;
    hi = (mk.sel + 1 < mk.n ? mk.m[mk.sel + 1] : b) - 64u;
    zoom_window(s, mk.m[mk.sel], mk.zoom, &w, &l);
    st = l / WV_W ? l / WV_W : 1u;
    v = moved(mk.m[mk.sel], d, st);
    v = v < lo ? lo : v > hi ? hi : v;
    if (edit_snap) {
        uint32_t z = zero_snap(s, v, d > 0 ? 1 : -1);
        if (z >= lo && z <= hi) v = z;
    }
    mk.m[mk.sel] = v;
}

/* the region in memory for a search: the sample's own, or read (free it) */
static const int16_t *mk_data(uint32_t a, uint32_t b, int16_t **tmp)
{
    const pl_smp_t *s = pl_pad(mk.pad)->smp;
    uint32_t ch = s->stereo ? 2u : 1u;
    *tmp = 0;
    if (s->pcm) return s->pcm + a * ch;
    if (!(*tmp = (int16_t *)pool_alloc((b - a) * ch * 2u))) { notice("too long"); return 0; }
    ui_progress("AUTO MARK", "reading...", 0, 1);
    if (!wav_frames(s, a, b - a, *tmp)) return *tmp;
    pool_free(*tmp);
    *tmp = 0;
    notice("read error");
    return 0;
}

static void auto_mark(void)
{
    static const char *const TR[3] = { "HARD", "MID", "SOFT" };
    static const uint8_t SENS[3] = { 25, 50, 80 };
    static uint8_t div = 8, lvl = 5, tr = 1, row;
    struct panel_event e;
    uint32_t a, b, at[NMARK + 2];
    int k, i, n = 0;
    smpedit_restore();
    a = pl_pad(mk.pad)->start, b = pl_pad(mk.pad)->end;
    for (;;) {
        gfx_clear();
        ui_title("AUTO MARK");
        gfx_printf(0, 2, "TIME DIVISION  %u", div);
        gfx_printf(0, 3, "LEVEL          %u", lvl);
        gfx_printf(0, 4, "TRANSIENT      %s", TR[tr]);
        gfx_line_inv(2 + row);
        gfx_printf(0, 6, T_VALUE ": mark  " T_EXIT);
        lcd_flush();
        if (!app_get(&e, 50)) continue;
        if (e.type == EV_JOG) {
            int d = e.value > 0 ? 1 : -1;
            if (row == 0) div = (uint8_t)(div + d < 2 ? 2 : div + d > 16 ? 16 : div + d);
            else if (row == 1) lvl = (uint8_t)(lvl + d < 1 ? 1 : lvl + d > 10 ? 10 : lvl + d);
            else tr = (uint8_t)(tr + d < 0 ? 0 : tr + d > 2 ? 2 : tr + d);
            continue;
        }
        if (e.type != EV_PRESS) continue;
        k = sp_key(e.code);
        if (k == SP_EXIT) return;
        if (k == SP_UP && row > 0) row--;
        if (k == SP_DOWN && row < 2) row++;
        if (k == SP_VALUE) break;
    }
    if (!ui_confirm("AUTO MARK", "replace the markers?", "")) return;
    if (row == 0) {
        smp_chop_equal(a, b, div, at);
        n = div;
    } else {
        int16_t *tmp;
        const int16_t *x = mk_data(a, b, &tmp);
        if (!x) return;
        if (row == 2) n = smp_chop_attacks(x, pl_pad(mk.pad)->smp->stereo, 0, b - a, SENS[tr], at, NMARK + 1);
        else n = smp_chop_level(x, pl_pad(mk.pad)->smp->stereo, 0, b - a, lvl * lvl * 164, at, NMARK + 1);
        if (tmp) pool_free(tmp);
        for (i = 0; i < n; i++) at[i] += a;
    }
    mk.n = mk.sel = 0;
    for (i = 1; i < n; i++) (void)mk_add(at[i]);
    mk.sel = 0;
    notice("%d markers", mk.n);
}

/* ASSIGN TO PAD: 1 = done (the marker screen ends) */
static int assign_screen(void)
{
    pl_pad_t src;
    int16_t tgt[NMARK + 1];
    int n = mk.n + 1, cur = 0, k, i, first = -1, gate, over = 0, r = 0;
    char l[8], t[TEXT_COLS + 1];
    struct panel_event e;
    sess_t *S = app_sess();
    smpedit_restore();
    src = *pl_pad(mk.pad);
    gate = src.gate;
    for (i = 0; i <= NMARK; i++) tgt[i] = -1;
    for (;;) {
        gfx_clear();
        snprintf(t, sizeof t, "ASSIGN TO PAD  BANK %c", 'A' + S->bank);
        ui_title(t);
        if (tgt[cur] >= 0) pad_label(l, sizeof l, tgt[cur]);
        else snprintf(l, sizeof l, "-");
        gfx_printf(0, 2, "part %d/%d -> %s", cur + 1, n, l);
        for (i = k = 0; i < n; i++) k += tgt[i] >= 0;
        gfx_printf(0, 3, "assigned %d  GATE %s", k, gate ? "ON" : "OFF");
        if (first >= 0) {
            pad_label(l, sizeof l, first);
            gfx_printf(0, 4, "from %s  MARK: OK", l);
        } else gfx_printf(0, 4, "jog: in order");
        if (app_note()[0]) gfx_printf(0, 5, "%.21s", app_note());
        gfx_printf(0, 6, "pads, F2 gate, " T_VALUE);
        lcd_flush();
        for (i = 0; i < PL_PADS; i++) {   /* taken: lit; empty: blinking */
            int p = S->bank * PL_PADS + i, on = 0, j;
            for (j = 0; j < n; j++) on |= tgt[j] == p;
            dev_pad_led(i, on ? LED_ON : pl_pad(p)->smp || pad_lost(p) || bank_protected(p) ? LED_OFF : LED_BLINK);
        }
        if ((k = app_pads_hit()) >= 0) {
            int p = S->bank * PL_PADS + k;
            if (bank_protected(p)) { notice("BANK PROTECTED"); continue; }
            for (i = 0; i < n; i++) if (tgt[i] == p) tgt[i] = -1;
            tgt[cur] = (int16_t)p;
            if (cur < n - 1) cur++;
            first = -1;
            continue;
        }
        if (!app_get(&e, 20)) continue;
        if (e.type == EV_JOG) {
            if (first < 0) first = S->bank * PL_PADS;
            else first += e.value > 0 ? 1 : -1;
            if (first < 0) first = 0;
            if (first >= PL_NPAD) first = PL_NPAD - 1;
            while (S->bank != first / PL_PADS) bank_step(first / PL_PADS > S->bank ? 1 : -1);
            continue;
        }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_UP && cur > 0) cur--;
        else if (k == SP_DOWN && cur < n - 1) cur++;
        else if (k == SP_BANK_DN || k == SP_BANK_UP) {
            bank_step(k == SP_BANK_UP ? 1 : -1);
            if (first >= 0) first = S->bank * PL_PADS + first % PL_PADS;
        } else if (e.type != EV_PRESS) continue;
        else if (k == SP_GATE || k == SP_START_END) gate = !gate;   /* (F2 on either page of the soft keys) */
        else if (k == SP_DEL) tgt[cur] = -1;
        else if (k == SP_MARK && first >= 0) {
            for (i = 0; i < n; i++) tgt[i] = first + i < PL_NPAD && !bank_protected(first + i) ? (int16_t)(first + i) : -1;
            first = -1;
        } else if (k == SP_EXIT) break;
        else if (k == SP_VALUE) {
            for (i = k = 0; i < n; i++)
                if (tgt[i] >= 0) {
                    k++;
                    over |= tgt[i] != mk.pad && (pl_pad(tgt[i])->smp || pad_lost(tgt[i]));
                }
            if (!k) { notice("press pads first"); continue; }
            if (over && !ui_confirm("ASSIGN TO PAD", "pads with samples", "are overwritten: OK?")) { over = 0; continue; }
            for (i = 0; i < n; i++) {
                uint32_t a = i ? mk.m[i - 1] : src.start, b = i < mk.n ? mk.m[i] : src.end;
                pl_pad_t *q;
                if (tgt[i] < 0) continue;
                if (tgt[i] != mk.pad) pad_copy(tgt[i], &src);   /* (the sample shared: no copy of the data) */
                pad_region(tgt[i], a, b, a);
                q = pl_pad(tgt[i]);
                q->gate = (uint8_t)gate;
                snprintf(q->name, sizeof q->name, "%.8s%d", src.name, i + 1);
            }
            pl_pad_changed();
            changed();
            notice("%d parts assigned", k);
            r = 1;
            break;
        }
    }
    return r;
}

static void mk_draw(void)
{
    const pl_smp_t *s = pl_pad(mk.pad)->smp;
    uint8_t w[WV_W];
    uint32_t a, len, at = mk.cur;
    char l[8], t[TEXT_COLS + 1], c1[12], c2[12];
    int c, i;
    int32_t pos = pl_pad_pos(mk.pad);
    zoom_window(s, at, mk.zoom, &a, &len);
    wave_view(s, a, len, w);
    gfx_clear();
    pad_label(l, sizeof l, mk.pad);
    snprintf(t, sizeof t, "MARK %s %d%s x%d", l, mk.n, edit_snap ? " SNAP" : "", 1 << mk.zoom);
    ui_title(t);
    for (c = 0; c < WV_W; c++) {
        int h = w[c] * 15 >> 8;
        if (h) gfx_vline(c, 24 - h, 2 * h);
        else gfx_pixel(c, 24, 1);
    }
#define MX(p) ((int)muldiv((p) - a, WV_W - 1, len))
    for (i = 0; i < mk.n; i++)
        if (mk.m[i] >= a && mk.m[i] <= a + len) {
            gfx_invert(MX(mk.m[i]), 9, 1, 31);
            if (i == mk.sel) gfx_fill(MX(mk.m[i]) > 1 ? MX(mk.m[i]) - 1 : 0, 9, 3, 3, 1);
        }
    if (at >= a && at <= a + len)         /* the cursor: a dotted line */
        for (c = 9; c < 40; c += 3) gfx_pixel(MX(at), c, 1);
    if (pos >= (int32_t)a && pos <= (int32_t)(a + len)) gfx_vline(MX((uint32_t)pos), 9, 31);
#undef MX
    secs3(c1, sizeof c1, at);
    if (mk.n) secs3(c2, sizeof c2, mk.m[mk.sel]);
    else snprintf(c2, sizeof c2, "-");
    gfx_printf(0, 5, "at %s  M%d %s", c1, mk.n ? mk.sel + 1 : 0, c2);
    if (app_note()[0]) gfx_printf(0, 6, "%.21s", app_note());
    else gfx_printf(0, 6, "pads %d-%d  " T_VALUE ": menu", 1 + 8 * mk.page, 8 + 8 * mk.page);
    lcd_flush();
}

void marker_screen(void)
{
    static const char *const it[] = { "AUTO MARK", "ASSIGN TO PAD", "DELETE ALL MARKERS", "CANCEL" };
    struct panel_event e;
    sess_t *S = app_sess();
    int k, i;
    if (!P()->smp) { notice("the pad is empty"); return; }
    if (bank_protected(S->sel)) { notice("BANK PROTECTED"); return; }
    mk.pad = S->sel;
    mk.n = mk.sel = mk.zoom = mk.page = 0;
    mk.cur = P()->start;
    app_pads(1);
    for (;;) {
        const pl_smp_t *s = pl_pad(mk.pad)->smp;
        uint32_t a, len;
        if (!s) break;
        for (i = 0; i < PL_PADS; i++) {
            int q = 8 * mk.page + i;
            dev_pad_led(i, q <= mk.n ? LED_ON : q <= NMARK ? LED_BLINK : LED_OFF);
        }
        mk_draw();
        if ((k = app_pads_hit()) >= 0) {  /* a marker's: played from it; a free one, playing: a marker here */
            int q = 8 * mk.page + k;
            int32_t pos = pl_pad_pos(mk.pad);
            if (q <= mk.n) {
                mk_play(q ? mk.m[q - 1] : mk.borrowed ? mk.keep.start : pl_pad(mk.pad)->start);
                if (q) mk.sel = q - 1;
            } else if (pos >= 0) {
                if (mk_add((uint32_t)pos)) mk.cur = mk.m[mk.sel];
            } else notice("pad 1 plays it");
            continue;
        }
        if (!app_get(&e, 20)) continue;
        zoom_window(s, mk.cur, mk.zoom, &a, &len);
        if (e.type == EV_JOG) {
            if (sp_down(SP_SHIFT)) {
                int z = mk.zoom + (e.value > 0 ? 1 : -1);
                mk.zoom = z < 0 ? 0 : z > 12 ? 12 : z;
            } else {
                uint32_t v = moved(mk.cur, e.value, len / WV_W ? len / WV_W : 1u);
                mk.cur = v > s->frames ? s->frames : v;
                if (edit_snap) mk.cur = zero_snap(s, mk.cur, e.value > 0 ? 1 : -1);
            }
            continue;
        }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_REW || k == SP_FF) { mk_move(k == SP_FF ? 1 : -1); if (mk.n) mk.cur = mk.m[mk.sel]; continue; }
        if (e.type != EV_PRESS) continue;
        if (k == SP_EXIT) break;
        if (k == SP_UP && mk.sel > 0) { mk.sel--; mk.cur = mk.m[mk.sel]; }
        else if (k == SP_DOWN && mk.sel < mk.n - 1) { mk.sel++; mk.cur = mk.m[mk.sel]; }
        else if (k == SP_BANK_DN) mk.page = 0;
        else if (k == SP_BANK_UP) mk.page = 1;
        else if (k == SP_STOP) pl_pad_stop(mk.pad);
        else if (k == SP_RESAMPLE) { edit_snap ^= 1; notice("SNAP Zero-Cross %s", edit_snap ? "ON" : "OFF"); }
        else if (k == SP_MARK) {
            if (!mk_add(mk.cur)) notice("no marker there");
        } else if (k == SP_DEL && mk.n) {
            for (i = mk.sel; i < mk.n - 1; i++) mk.m[i] = mk.m[i + 1];
            mk.n--;
            if (mk.sel >= mk.n) mk.sel = mk.n ? mk.n - 1 : 0;
        } else if (k == SP_VALUE) {
            i = ui_menu("MARK", it, 4, 0);
            if (i == 0) auto_mark();
            else if (i == 1) {
                if (!mk.n) notice("no markers yet");
                else if (assign_screen()) break;
            } else if (i == 2) mk.n = mk.sel = 0;
        }
    }
    smpedit_restore();
    app_pads(0);
}

/* ---------------------------------------------------------------- SAMPLE MERGE */
void merge_screen(void)
{
    struct panel_event e;
    sess_t *S = app_sess();
    int16_t pad[WAV_MERGE_N];
    uint8_t vol[WAV_MERGE_N];
    int n = 0, mul = 0, row = 0, k, i, t;
    char l[8], name[16], path[80], b[TEXT_COLS + 1], nm[12];
    struct wav_src src[WAV_MERGE_N];
    app_pads(1);
    for (;;) {
        gfx_clear();
        snprintf(b, sizeof b, "SAMPLE MERGE  BANK %c", 'A' + S->bank);
        ui_title(b);
        gfx_printf(0, 1, "%s", mul ? "MUL" : "SUM");
        for (i = 0; i < n; i++) {
            pad_label(l, sizeof l, pad[i]);
            gfx_printf(0, 2 + i, "%-3s %-8.8s vol %u", l, pl_pad(pad[i])->name, vol[i]);
        }
        gfx_line_inv(1 + row);
        gfx_printf(0, 6, "%.21s", app_note()[0] ? app_note() : n < 2 ? "press 2-4 pads" : T_VALUE ": merge  " T_EXIT);
        lcd_flush();
        for (i = 0; i < PL_PADS; i++) {
            int p = S->bank * PL_PADS + i, on = 0;
            for (k = 0; k < n; k++) on |= pad[k] == p;
            dev_pad_led(i, on ? LED_ON : pl_pad(p)->smp ? LED_BLINK : LED_OFF);
        }
        if ((k = app_pads_hit()) >= 0) {
            int p = S->bank * PL_PADS + k;
            for (i = 0; i < n && pad[i] != p; i++) {}
            if (i < n) {                  /* again: out */
                for (; i < n - 1; i++) pad[i] = pad[i + 1], vol[i] = vol[i + 1];
                n--;
                if (row > n) row = n;
            } else if (!pl_pad(p)->smp) notice("the pad is empty");
            else if (n >= WAV_MERGE_N) notice("4 samples at most");
            else {
                pad[n] = (int16_t)p;
                vol[n++] = 127;
                row = n;
            }
            continue;
        }
        if (!app_get(&e, 20)) continue;
        if (e.type == EV_JOG) {
            if (!row) mul = e.value > 0;
            else {
                int v = vol[row - 1] + e.value;
                vol[row - 1] = (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v);
            }
            continue;
        }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_UP && row > 0) row--;
        else if (k == SP_DOWN && row < n) row++;
        else if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (e.type != EV_PRESS) continue;
        else if (k == SP_EXIT) { app_pads(0); return; }
        else if (k == SP_VALUE) {
            if (n >= 2) break;
            notice("press 2-4 pads");
        }
    }
    app_pads(0);
    if ((t = ask_pad("SAMPLE MERGE", "save to")) < 0 || !pad_ok_to_fill(t, "SAMPLE MERGE")) return;
    if (!sys_storage_ok() || new_file(name, sizeof name, path, sizeof path)) { notice("MERGE: card error"); return; }
    for (i = 0; i < n; i++) {
        const pl_pad_t *p = pl_pad(pad[i]);
        src[i].s = p->smp;
        src[i].a = p->start;
        src[i].n = p->end - p->start;
        src[i].gain = (int32_t)((uint32_t)vol[i] * vol[i] * 32767u / (127u * 127u));
    }
    i = wav_merge(path, src, n, mul, write_progress);
    elog("merge %d %s -> %s: %d", n, mul ? "MUL" : "SUM", name, i);
    if (i) { notice("MERGE: card error"); return; }
    pad_label(l, sizeof l, t);
    snprintf(nm, sizeof nm, "MG%s", l);
    file_to_pad(t, name, "MERGE", nm);
    S->sel = (uint8_t)t;
}
