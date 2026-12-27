/* PADLOOP: the pattern sequencer's screens after the SP-404MKII's (SP404.md §7): TR-REC with its Microscope and tap
 * recording, QUANTIZE, the hits deleted from the loop range, PATTERN CHAIN, COPY (extract, another project, BOUNCE).
 * The UI task's; a screen runs its own loop, the app's background work goes on in it (app_event).
 * The device has no SUB PAD and nothing stands for it (SP404.md §0): PLAY / STOP are the transport only, here the
 * pattern's or the open chain's.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "kfile.h"
#include "uikit.h"
#include "sys.h"
#include "wav.h"
#include "mempool.h"
#include "seq.h"
#include "spkeys.h"
#include "appi.h"

#define S (*app_sess())

static void ptn_label(char *b, int n, int p) { snprintf(b, (size_t)n, "%c-%d", 'A' + p / PL_PADS, p % PL_PADS + 1); }
static int bit(const uint32_t *m, int p) { return m[p >> 5] >> (p & 31) & 1; }

/* ---------------------------------------------------------------- TR-REC */
enum { T_BAR, T_SAMPLE, T_SUB, T_PITCH, T_VEL, T_SHUF, T_START, T_PMODE, T_BPM, T_TQ, T_N };
static const char *const T_NAME[T_N] = { "BAR", "SAMPLE", "SUBSTEP", "PITCH", "VELOCITY", "SHUFFLE", "START", "PITCH MODE", "BPM", "TAP QTZ" };
/* SUBSTEP: the notes (bit k: the k-th part) of n (p. 70) */
static const struct { char name[3]; uint8_t n, m; } SUB[24] = {
    { "1", 1, 1 }, { "2", 2, 3 },
    { "3a", 3, 7 }, { "3b", 3, 1 }, { "3c", 3, 2 }, { "3d", 3, 4 }, { "3e", 3, 5 }, { "3f", 3, 3 }, { "3g", 3, 6 },
    { "4a", 4, 15 }, { "4b", 4, 1 }, { "4c", 4, 2 }, { "4d", 4, 4 }, { "4e", 4, 8 }, { "4f", 4, 3 }, { "4g", 4, 6 },
    { "4h", 4, 12 }, { "4i", 4, 7 }, { "4j", 4, 14 }, { "4k", 4, 13 }, { "4l", 4, 11 }, { "4m", 4, 5 }, { "4n", 4, 10 },
    { "4o", 4, 9 },
};
static struct {
    uint8_t row, bar, page, hold, sub, steps, vel, chrom, tq;   /* hold: MODE HOLD STEP, its length steps (33: LAST) */
    int8_t pitch, start;
    uint8_t set;
} tr;

static int tr_steps(const pl_pat_t *p) { return p->beats * 4; }   /* in a bar */
static int tr_lit(const pl_pat_t *p, int pad, int step)
{
    int i;
    for (i = 0; i < p->n; i++) if (p->ev[i].pad == pad && seq_home(p, &p->ev[i]) == step) return 1;
    return 0;
}

static void tr_out(pl_pat_t *p, int pad, int step)   /* (locked) */
{
    int i;
    for (i = p->n - 1; i >= 0; i--) if (p->ev[i].pad == pad && seq_home(p, &p->ev[i]) == step) seq_remove(p, i);
}

static int tr_in(pl_pat_t *p, int pad, int step)     /* (locked) */
{
    int32_t len = (int32_t)PL_PAT_TICKS(p), off = tr.start * SEQ_STEP / 100 + (step & 1 ? SEQ_STEP * S.shuffle / 100 : 0);
    int sub = tr.hold || tr.start ? 0 : tr.sub, k, r = 0;
    for (k = 0; k < SUB[sub].n; k++) {
        pl_ev_t e;
        int32_t o = off + k * SEQ_STEP / SUB[sub].n;
        if (!(SUB[sub].m >> k & 1)) continue;
        memset(&e, 0, sizeof e);
        e.tick = (uint32_t)((step * SEQ_STEP + o + len) % len);
        e.rsv = (uint16_t)(128 + o);
        e.pad = (uint8_t)pad;
        e.vel = tr.vel ? tr.vel : 1;
        e.note = tr.pitch;
        e.pass = 0xff;
        if (tr.hold) e.len = (uint16_t)(tr.steps > 32 ? len - step * SEQ_STEP : tr.steps * SEQ_STEP);
        else e.len = (uint16_t)(SEQ_STEP / SUB[sub].n);
        if (seq_insert(p, &e) < 0) r = -1;
    }
    return r;
}

static void tr_value(int r, char *b, int n)
{
    switch (r) {
    case T_BAR: snprintf(b, (size_t)n, "%d/%d", tr.bar + 1, pl_pat(S.pat)->bars); break;
    case T_SAMPLE: pad_label(b, n, S.sel); break;
    case T_SUB:
        if (tr.hold) snprintf(b, (size_t)n, tr.steps > 32 ? "LAST" : "%d", tr.steps);
        else snprintf(b, (size_t)n, "%s", tr.start ? "-" : SUB[tr.sub].name);
        break;
    case T_PITCH: snprintf(b, (size_t)n, "%+d", tr.pitch); break;
    case T_VEL: snprintf(b, (size_t)n, "%d", tr.vel); break;
    case T_SHUF: snprintf(b, (size_t)n, "%+d", S.shuffle); break;
    case T_START: snprintf(b, (size_t)n, "%d %%", tr.start); break;
    case T_PMODE: snprintf(b, (size_t)n, "%s", tr.chrom ? app_scale_name() : "PAD"); break;
    case T_BPM: snprintf(b, (size_t)n, "%d.%d", app_tempo() / 10, app_tempo() % 10); break;
    default: snprintf(b, (size_t)n, "%s", QZ_NAME[tr.tq % QZ_N]); break;
    }
}

static int lim(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

static void tr_turn(int d)
{
    pl_pat_t *p = pl_pat(S.pat);
    int i, o, step, roll = sp_down(SP_ROLL);
    switch (tr.row) {
    case T_BAR: tr.bar = (uint8_t)lim(tr.bar + d, 0, p->bars - 1); return;
    case T_SAMPLE:                        /* the next pad with a sample, that way (silent) */
        for (i = S.sel + (d > 0 ? 1 : -1); i >= 0 && i < PL_NPAD; i += d > 0 ? 1 : -1)
            if (pl_pad(i)->smp) {
                S.sel = (uint8_t)i;
                if (pl_ctl()->solo) pl_ctl()->solo = (uint8_t)(i + 1);
                break;
            }
        return;
    case T_SUB:
        if (tr.hold) tr.steps = (uint8_t)lim(tr.steps + d, 1, 33);
        else tr.sub = (uint8_t)lim(tr.sub + d, 0, 23);
        break;
    case T_PITCH:
        o = tr.pitch;
        do o += d > 0 ? 1 : -1; while (tr.chrom && o > -12 && o < 12 && !app_in_scale(o));   /* CHROMATIC: the scale's */
        tr.pitch = (int8_t)lim(o, -12, 12);
        if (tr.chrom || roll) break;
        pl_seq_lock();                    /* PAD: every step of the sample at it */
        for (i = 0; i < p->n; i++) if (p->ev[i].pad == S.sel) p->ev[i].note = tr.pitch;
        pl_seq_unlock();
        changed();
        return;
    case T_VEL: tr.vel = (uint8_t)lim(tr.vel + d, 0, 127); break;
    case T_SHUF:
        o = S.shuffle;
        S.shuffle = (int8_t)lim(o + d, -50, 50);
        pl_seq_lock();
        seq_reshuffle(p, o, S.shuffle);
        pl_seq_unlock();
        changed();
        return;
    case T_START: tr.start = (int8_t)lim(tr.start + d, -50, 99); return;
    case T_PMODE: tr.chrom = d > 0; return;
    case T_BPM: app_tempo_step(d); return;
    default: tr.tq = (uint8_t)lim(tr.tq + d, 0, QZ_N - 1); return;
    }
    if (!roll || tr.hold || pl_seq_playing() != S.pat) return;
    step = (int)(pl_seq_tick() / SEQ_STEP);   /* ROLL held: the turn recorded in the steps that pass */
    if (!tr_lit(p, S.sel, step)) return;
    pl_seq_lock();
    if (tr.row == T_SUB) {
        tr_out(p, S.sel, step);
        (void)tr_in(p, S.sel, step);
    } else
        for (i = 0; i < p->n; i++)
            if (p->ev[i].pad == S.sel && seq_home(p, &p->ev[i]) == step) {
                if (tr.row == T_PITCH) p->ev[i].note = tr.pitch;
                else p->ev[i].vel = tr.vel ? tr.vel : 1;
            }
    pl_seq_unlock();
    changed();
}

/* the note edited (Microscope): a step's, one by one */
static void microscope(int step)
{
    pl_pat_t *p = pl_pat(S.pat);
    struct panel_event e;
    int item = 0, row = 0, i, k, n, at[16];
    char l[8];
    for (;;) {
        pl_ev_t *v;
        for (i = n = 0; i < p->n && n < 16; i++) if (p->ev[i].pad == S.sel && seq_home(p, &p->ev[i]) == step) at[n++] = i;
        if (!n) return;
        if (item >= n) item = n - 1;
        v = &p->ev[at[item]];
        gfx_clear();
        ui_title("MICROSCOPE");
        pad_label(l, sizeof l, S.sel);
        gfx_printf(0, 1, "%s STEP:%d BAR:%d", l, step % tr_steps(p) + 1, step / tr_steps(p) + 1);
        gfx_printf(0, 2, " ITEM     %d/%d", item + 1, n);
        gfx_printf(0, 3, " PITCH    %+d", v->note);
        gfx_printf(0, 4, " VELOCITY %d", v->vel);
        gfx_printf(0, 5, " TIMING   %+d", (int)v->tick - step * (int)SEQ_STEP);
        gfx_line_inv(2 + row);
        gfx_printf(0, 6, T_DEL ": delete  " T_EXIT);
        lcd_flush();
        if (!app_event(&e, 20)) continue;
        if (e.type == EV_JOG) {
            int d = e.value;
            pl_seq_lock();
            v = &p->ev[at[item]];
            if (row == 0) item = lim(item + (d > 0 ? 1 : -1), 0, n - 1);
            else if (row == 1) v->note = (int8_t)lim(v->note + d, -12, 12);
            else if (row == 2) v->vel = (uint8_t)lim(v->vel + d, 1, 127);
            else {                        /* (its step stays its own: rsv goes along) */
                pl_ev_t t = *v;
                int32_t len = (int32_t)PL_PAT_TICKS(p), o;
                if (!t.rsv) t.rsv = (uint16_t)(128 + (int32_t)t.tick - step * (int32_t)SEQ_STEP);
                o = lim(t.rsv + d, 128 - (int)SEQ_STEP, 128 + 2 * (int)SEQ_STEP) - t.rsv;
                t.rsv = (uint16_t)(t.rsv + o);
                t.tick = (uint32_t)(((int32_t)t.tick + o + len) % len);
                seq_remove(p, at[item]);
                k = seq_insert(p, &t);
                for (i = n = 0; i < p->n && i < k; i++) n += p->ev[i].pad == S.sel && seq_home(p, &p->ev[i]) == step;
                item = n;
            }
            pl_seq_unlock();
            if (row) changed();
            continue;
        }
        if (e.type != EV_PRESS) continue;
        k = sp_key(e.code);
        if (k == SP_EXIT) return;
        if (k == SP_UP && row > 0) row--;
        if (k == SP_DOWN && row < 3) row++;
        if (k == SP_DEL) {
            pl_seq_lock();
            seq_remove(p, at[item]);
            pl_seq_unlock();
            changed();
        }
    }
}

static void tr_draw(void)
{
    const pl_pat_t *p = pl_pat(S.pat);
    char t[TEXT_COLS + 1], l[8], v[12];
    int st = tr_steps(p), base = tr.bar * st, blk = tr.page / 2 * 16, i, now, top;
    uint32_t lit = 0;
    gfx_clear();
    ptn_label(l, sizeof l, S.pat);
    snprintf(t, sizeof t, "TR-REC %s BAR:%d/%d", l, tr.bar + 1, p->bars);
    ui_title(t);
    pad_label(l, sizeof l, S.sel);
    gfx_printf(0, 1, "%-3s %-8.8s %s%s", l, pl_pad(S.sel)->name, tr.hold ? "HOLD" : "TRIG", pl_ctl()->solo ? " SOLO" : "");
    for (i = 0; i < p->n; i++) {
        int h;
        if (p->ev[i].pad != S.sel) continue;
        h = seq_home(p, &p->ev[i]) - base - blk;
        if (h >= 0 && h < 16) lit |= 1u << h;
    }
    now = pl_seq_playing() == S.pat ? (int)(pl_seq_tick() / SEQ_STEP) - base - blk : -1;
    for (i = 0; i < 16 && blk + i < st; i++) {
        int x = i * 8, on = (int)(lit >> i & 1), h = i % 4 ? 6 : 8;
        if (on) gfx_fill(x, 27 - h, 7, h, 1);
        else gfx_rect(x, 27 - h, 7, h);
        if (i == now) gfx_hline(x, 29, 7);
    }
    gfx_hline((tr.page & 1) * 64, 17, 63);   /* the 8 steps the pads have */
    top = lim(tr.row - 1, 0, T_N - 3);
    for (i = 0; i < 3; i++) {
        if (i == 2 && app_note()[0]) { gfx_printf(0, 6, "%.21s", app_note()); break; }
        tr_value(top + i, v, sizeof v);
        gfx_printf(0, 4 + i, " %-10s %s", top + i == T_SUB && tr.hold ? "HOLD STEP" : T_NAME[top + i], v);
        if (top + i == tr.row) gfx_line_inv(4 + i);
    }
    lcd_flush();
}

void trrec_screen(void)
{
    struct panel_event e;
    pl_pat_t *p = pl_pat(S.pat);
    int k, i, used = 0;                   /* used: DEL held did something */
    if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
    if (!tr.set) { tr.set = 1; tr.vel = 100; tr.steps = 1; tr.tq = QZ_16; }
    tr.bar = tr.page = 0;
    app_pat_snapshot(S.pat);
    if (pl_seq_playing() != S.pat) pl_seq_play_now(S.pat);
    pl_seq_rec(PL_REC_OFF, 0);
    app_pads(1);
    elog("TR-REC pattern %d", S.pat);
    for (;;) {
        int st = tr_steps(p), np = (st + 7) / 8, base;
        if (tr.bar >= p->bars) tr.bar = (uint8_t)(p->bars - 1);
        if (tr.page >= np) tr.page = (uint8_t)(np - 1);
        base = tr.bar * st + tr.page * 8;
        for (i = 0; i < PL_PADS; i++)
            dev_pad_led(i, tr.page * 8 + i < st && tr_lit(p, S.sel, base + i) ? LED_ON : LED_OFF);
        tr_draw();
        if ((k = app_pads_hit()) >= 0) {
            if (tr.page * 8 + k >= st) continue;
            if (sp_down(SP_PTN_EDIT)) { microscope(base + k); continue; }
            pl_seq_lock();
            if (tr_lit(p, S.sel, base + k)) tr_out(p, S.sel, base + k);
            else if (tr_in(p, S.sel, base + k)) notice("no memory");
            pl_seq_unlock();
            if (tr.hold && !pl_pad(S.sel)->gate) { pl_pad(S.sel)->gate = 1; pl_pad_changed(); }
            changed();
            continue;
        }
        if (!app_event(&e, 20)) continue;
        if (e.type == EV_JOG) { tr_turn(e.value); continue; }
        if (e.type != EV_PRESS && e.type != EV_RELEASE && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (e.type == EV_RELEASE) continue;
        if (k == SP_UP) { if (tr.row > 0) tr.row--; continue; }
        if (k == SP_DOWN) { if (tr.row < T_N - 1) tr.row++; continue; }
        if (e.type != EV_PRESS) continue;
        if ((k == SP_BANK_DN || k == SP_BANK_UP) && sp_down(SP_DEL)) {   /* the bar's notes: the sample's / every one's */
            uint32_t m[(PL_NPAD + 31) / 32] = { 0 };
            m[S.sel >> 5] = 1u << (S.sel & 31);
            pl_seq_lock();
            for (i = p->n - 1; i >= 0; i--) {
                int h = seq_home(p, &p->ev[i]);
                if (p->ev[i].pad < PL_NPAD && h / st == tr.bar && (k == SP_BANK_UP || bit(m, p->ev[i].pad))) seq_remove(p, i);
            }
            pl_seq_unlock();
            notice(k == SP_BANK_UP ? "bar: all deleted" : "bar: pad deleted");
            changed();
            used = 1;
        } else if (k == SP_BANK_DN || k == SP_BANK_UP) {
            int d = k == SP_BANK_UP ? 1 : -1, g;
            g = lim(tr.bar * np + tr.page + d, 0, p->bars * np - 1);
            tr.bar = (uint8_t)(g / np);
            tr.page = (uint8_t)(g % np);
        } else if (k == SP_REMAIN) { tr.hold ^= 1; notice(tr.hold ? "HOLD STEP" : "TRIG"); }
        else if (k == SP_HOLD) { pl_ctl()->solo = pl_ctl()->solo ? 0 : (uint8_t)(S.sel + 1); }
        else if (k == SP_PITCH) tr.chrom ^= 1;
        else if (k == SP_VALUE && tr.chrom) { app_scale_next(); notice("%s", app_scale_name()); }
        else if (k == SP_REC_SET) tr.row = T_TQ;
        else if (k == SP_REC) {           /* tap recording: a note now */
            uint32_t now = pl_seq_tick(), len = PL_PAT_TICKS(p);
            pl_ev_t v;
            if (pl_seq_playing() != S.pat) continue;
            memset(&v, 0, sizeof v);
            v.tick = seq_quantize(now, tr.tq, S.shuffle, 100, len);
            v.pad = S.sel;
            v.vel = tr.vel ? tr.vel : 1;
            v.note = tr.pitch;
            v.pass = 0xff;
            pl_seq_lock();
            if (seq_insert(p, &v) < 0) notice("no memory");
            pl_seq_unlock();
            if (v.tick <= now) pl_pad_on(S.sel, v.vel, v.note);   /* (ahead: it plays there) */
            changed();
        } else if (k == SP_PLAY) { if (pl_seq_playing() < 0) pl_seq_play_now(S.pat); }
        else if (k == SP_STOP) pl_seq_stop();
        else if (k == SP_EXIT) break;
    }
    (void)used;
    pl_ctl()->solo = 0;
    app_pads(0);
}

/* ---------------------------------------------------------------- QUANTIZE, DEL in the loop range: samples picked */
static void pick_draw(const uint32_t *m, const uint32_t *in)   /* the pads: lit picked, blinking in the pattern */
{
    int i;
    for (i = 0; i < PL_PADS; i++) {
        int p = S.bank * PL_PADS + i;
        dev_pad_led(i, bit(m, p) ? LED_ON : bit(in, p) ? LED_BLINK : LED_OFF);
    }
}

static void pads_in(const pl_pat_t *p, uint32_t a, uint32_t b, uint32_t *in)
{
    int i;
    memset(in, 0, (PL_NPAD + 31) / 32 * 4);
    for (i = 0; i < p->n; i++)
        if (p->ev[i].pad < PL_NPAD && p->ev[i].tick >= a && p->ev[i].tick < b) in[p->ev[i].pad >> 5] |= 1u << (p->ev[i].pad & 31);
}

static int picked(const uint32_t *m)
{
    int i, n = 0;
    for (i = 0; i < PL_NPAD; i++) n += bit(m, i);
    return n;
}

void quantize_screen(void)
{
    static uint8_t qz = QZ_16, str = 100;
    pl_pat_t *p = pl_pat(S.pat);
    uint32_t m[(PL_NPAD + 31) / 32] = { 0 }, in[(PL_NPAD + 31) / 32], bar = p->beats * PL_PPQN;
    int row = 0, k, qs = 1, qe = p->bars;
    struct panel_event e;
    char t[TEXT_COLS + 1], l[8];
    if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
    if (qz == QZ_OFF) qz = QZ_16;
    app_pads(1);
    for (;;) {
        ptn_label(l, sizeof l, S.pat);
        snprintf(t, sizeof t, "QUANTIZE %s BANK %c", l, 'A' + S.bank);
        gfx_clear();
        ui_title(t);
        gfx_printf(0, 1, " QTZ       %s", QZ_NAME[qz]);
        gfx_printf(0, 2, " STR       %d %%", str);
        gfx_printf(0, 3, " QTZ.START %d", qs);
        gfx_printf(0, 4, " QTZ.END   %d", qe);
        gfx_line_inv(1 + row);
        k = picked(m);
        if (k) gfx_printf(0, 5, "%d samples", k);
        else gfx_printf(0, 5, "all samples (pads)");
        gfx_printf(0, 6, "%.21s", app_note()[0] ? app_note() : T_VALUE ": quantize");
        lcd_flush();
        pads_in(p, 0, 0xffffffffu, in);
        pick_draw(m, in);
        if ((k = app_pads_hit()) >= 0) { k += S.bank * PL_PADS; m[k >> 5] ^= 1u << (k & 31); continue; }
        if (!app_event(&e, 20)) continue;
        if (e.type == EV_JOG) {
            int d = e.value > 0 ? 1 : -1;
            if (row == 0) qz = (uint8_t)lim(qz + d, QZ_32, QZ_N - 1);
            else if (row == 1) str = (uint8_t)lim(str + e.value, 0, 100);
            else if (row == 2) qs = lim(qs + d, 1, qe);
            else qe = lim(qe + d, qs, p->bars);
            continue;
        }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_UP && row > 0) row--;
        else if (k == SP_DOWN && row < 3) row++;
        else if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (e.type != EV_PRESS) continue;
        else if (k == SP_EXIT || k == SP_REC_SET) break;
        else if (k == SP_VALUE && ui_confirm("Quantize Pattern", QZ_NAME[qz], "OK?")) {
            app_pat_snapshot(S.pat);      /* (an extra: the SP's can't be undone) */
            pl_seq_lock();                /* SHUFFLE: STR 50 % even, more: later */
            seq_requantize(p, qz, qz >= QZ_S16 ? str - 50 : 0, str, picked(m) ? m : 0, (uint32_t)(qs - 1) * bar, (uint32_t)qe * bar);
            pl_seq_unlock();
            changed();
            notice("quantized");
        }
    }
    app_pads(0);
}

void range_del_screen(void)
{
    pl_pat_t *p = pl_pat(S.pat);
    uint32_t m[(PL_NPAD + 31) / 32] = { 0 }, in[(PL_NPAD + 31) / 32], bar = p->beats * PL_PPQN;
    uint32_t a = p->ls * bar, b = a + (p->ll ? p->ll : p->bars - p->ls) * bar, n;
    struct panel_event e;
    int k;
    if (bank_protected(S.pat)) { notice("BANK PROTECTED"); return; }
    app_pads(1);
    for (;;) {
        gfx_clear();
        ui_title("DELETE IN RANGE");
        gfx_printf(0, 2, "bars %u-%u  BANK %c", (unsigned)(a / bar + 1), (unsigned)(b / bar), 'A' + S.bank);
        gfx_printf(0, 3, "%d samples", picked(m));
        gfx_printf(0, 5, "pads: the samples");
        gfx_printf(0, 6, T_VALUE ": delete  " T_EXIT);
        lcd_flush();
        pads_in(p, a, b, in);
        pick_draw(m, in);
        if ((k = app_pads_hit()) >= 0) { k += S.bank * PL_PADS; m[k >> 5] ^= 1u << (k & 31); continue; }
        if (!app_event(&e, 20) || e.type != EV_PRESS) continue;
        k = sp_key(e.code);
        if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        if (k == SP_EXIT) break;
        if (k == SP_VALUE && picked(m)) {
            app_pat_snapshot(S.pat);
            pl_seq_lock();
            n = seq_cut(p, m, a, b);
            pl_seq_unlock();
            changed();
            notice("%u hits deleted", (unsigned)n);
            break;
        }
    }
    app_pads(0);
}

/* ---------------------------------------------------------------- PATTERN CHAIN */
enum { CR_OFF, CR_ALL, CR_CUR };
static const char *const CR_NAME[3] = { "REPEAT Off", "REPEAT All", "REPEAT Current" };
static int ch_on = -1, ch_at;             /* the chain that plays, its pattern now */

static int chain_len(int c)
{
    int n = 0;
    while (n < 16 && S.chain[c][n]) n++;
    return n;
}

static int chain_after(int at)            /* the next one to queue: an index, -1 the end */
{
    if (S.chain_rep[ch_on] == CR_CUR) return at;
    if (at + 1 < chain_len(ch_on)) return at + 1;
    return S.chain_rep[ch_on] == CR_ALL ? 0 : -1;
}

static void chain_queue(void)
{
    int k = chain_after(ch_at);
    pl_seq_play(k < 0 ? PL_SEQ_END : S.chain[ch_on][k] - 1);
}

int chain_playing(void) { return ch_on; }
void chain_stop(void) { ch_on = -1; }

void chain_play(int c)
{
    if (!chain_len(c)) { notice("the chain is empty"); return; }
    ch_on = c;
    ch_at = 0;
    pl_seq_play_now(S.chain[c][0] - 1);
    chain_queue();
}

void chain_poll(void)                     /* (the app's loop) the one queued has started: the next one queued */
{
    int k;
    if (ch_on < 0) return;
    if (pl_seq_playing() < 0) {
        if (pl_cmds()) return;
        ch_on = -1;
        app_chain_end();
        return;
    }
    if (pl_seq_queued() >= 0 || pl_cmds()) return;
    if ((k = chain_after(ch_at)) >= 0) ch_at = k;
    chain_queue();
}

void chain_screen(int c)
{
    uint8_t keep[16];
    struct panel_event e;
    int cur = chain_len(c), k, i, n;
    char t[TEXT_COLS + 1];
    memcpy(keep, S.chain[c], 16);
    app_pads(1);
    for (;;) {
        n = chain_len(c);
        if (cur > n) cur = n;
        snprintf(t, sizeof t, "PTN CHAIN %d BANK %c%s", c + 1, 'A' + S.bank, memcmp(keep, S.chain[c], 16) ? " *" : "");
        gfx_clear();
        ui_title(t);
        for (i = 0; i <= n && i < 16; i++) {   /* 5 a line */
            int x = i % 5 * 4, y = 1 + i / 5, v = S.chain[c][i];
            if (i < n) gfx_printf(x, y, "%c%d", 'A' + (v - 1) / PL_PADS, (v - 1) % PL_PADS + 1);
            else gfx_printf(x, y, "_");
            if (i == cur) gfx_invert(x * FONT_W, y * 8, 2 * FONT_W, 8);
            if (ch_on == c && ch_at == i && i < n) gfx_printf(x + 2, y, "<");
        }
        gfx_printf(0, 5, "%s%s", CR_NAME[S.chain_rep[c] % 3], ch_on == c ? "  PLAY" : "");
        gfx_printf(0, 6, "%.21s", app_note()[0] ? app_note() : "pads: add  PLAY");
        lcd_flush();
        for (i = 0; i < PL_PADS; i++) {
            int p = S.bank * PL_PADS + i;
            dev_pad_led(i, pl_seq_playing() == p ? LED_FAST : pl_pat(p)->n ? LED_ON : LED_OFF);
        }
        if ((k = app_pads_hit()) >= 0) {
            k += S.bank * PL_PADS;
            if (n >= 16) { notice("16 patterns at most"); continue; }
            memmove(&S.chain[c][cur + 1], &S.chain[c][cur], (size_t)(15 - cur));
            S.chain[c][cur++] = (uint8_t)(k + 1);
            changed();
            continue;
        }
        if (!app_event(&e, 20)) continue;
        if (e.type == EV_JOG) { cur = lim(cur + (e.value > 0 ? 1 : -1), 0, n < 16 ? n : 15); continue; }
        if (e.type != EV_PRESS) continue;
        k = sp_key(e.code);
        if (k == SP_EXIT) break;
        if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (k == SP_PLAY) {
            if (ch_on != c) chain_play(c);
        } else if (k == SP_STOP) { chain_stop(); pl_seq_stop(); }
        else if (k == SP_REMAIN) { S.chain_rep[c] = S.chain_rep[c] ? CR_OFF : CR_ALL; changed(); }
        else if (k == SP_START_END || k == SP_GATE) { S.chain_rep[c] = (uint8_t)((S.chain_rep[c] + 1) % 3); changed(); }
        else if (k == SP_DEL && sp_down(SP_SHIFT)) { memcpy(S.chain[c], keep, 16); changed(); notice("reverted"); }
        else if (k == SP_DEL && cur < n) {
            memmove(&S.chain[c][cur], &S.chain[c][cur + 1], (size_t)(15 - cur));
            S.chain[c][15] = 0;
            changed();
        }
    }
    app_pads(0);
}

/* ---------------------------------------------------------------- BOUNCE: a pattern, or a chain, into a file */
static uint32_t pat_frames(const pl_pat_t *p)
{
    uint32_t bars = p->ls < p->bars ? p->bars - p->ls : p->bars;
    if (p->ll && p->ll < bars) bars = p->ll;
    return muldiv(bars * p->beats, PER_MIN10, (uint32_t)app_tempo());
}

#define BN_RING 8192u                     /* the take's ring here, frames: emptied into the file every block */
/* rendered here, as fast as it goes: the audio callbacks give silence meanwhile (app_offline).  No effects */
static int bounce(int pat, int chain, const char *path)
{
    static int32_t lr[2 * PL_BLK], send[2 * PL_BLK];
    static uint32_t out[2 * PL_BLK];
    int16_t *ring;
    uint32_t total = 0, done, put = 0, k = 0, a, n, len;
    int i, r;
    if (chain >= 0) for (i = 0; i < chain_len(chain); i++) total += pat_frames(pl_pat(S.chain[chain][i] - 1));
    else total = pat_frames(pl_pat(pat));
    if (!total || total > PL_SR * 600u) { notice("BOUNCE: too long"); return -1; }
    if (!(ring = (int16_t *)pool_alloc(BN_RING * 4u))) { notice("BOUNCE: no memory"); return -1; }
    if (wav_out_begin(path, total)) { pool_free(ring); notice("BOUNCE: card error"); return -1; }
    app_quiet();                          /* (all stopped, the block after it too) */
    pl_rec_start(ring, BN_RING, total, PL_SRC_MIX, 1, 0, PL_RS_PAD, 0, 0);
    (void)pl_sb_hold(0, &a, &n, &len);    /* (skip-back keeps what it has) */
    app_offline(1);
    if (chain >= 0) {
        int rep = S.chain_rep[chain];
        S.chain_rep[chain] = CR_OFF;
        chain_play(chain);
        S.chain_rep[chain] = (uint8_t)rep;
    } else pl_seq_play_now(pat);
    while (pl_rec_on()) {
        if (pl_strm_active()) delay_ms(1);   /* (streamed samples: the card's pace) */
        r = pl_render(lr, send, PL_BLK);
        (void)pl_post(lr, out, PL_BLK, r);
        for (done = pl_rec_frames(); put < done; put += n) {
            a = put & (BN_RING - 1u);
            n = done - put < BN_RING - a ? done - put : BN_RING - a;
            wav_out_put(ring + 2u * a, n);
        }
        pl_rec_done(put);
        if (chain >= 0) { uint8_t rep = S.chain_rep[chain]; S.chain_rep[chain] = CR_OFF; chain_poll(); S.chain_rep[chain] = rep; }
        if (!(++k & 255u)) {
            ui_progress("BOUNCE", "rendering", put, total);
            delay_ms(1);
        }
        if (k > total / PL_BLK * 4u + 4000u) break;   /* (nothing comes: never for ever) */
    }
    chain_stop();
    app_offline(0);
    app_quiet();
    done = pl_rec_stop();
    pl_sb_release();
    app_restore();
    pool_free(ring);
    r = wav_out_end(put, 1);
    if (put != done) r = -1;
    elog("bounce %s %d: %u of %u frames, %d", chain >= 0 ? "chain" : "pattern", chain >= 0 ? chain : pat,
         (unsigned)done, (unsigned)total, r);
    if (r || done < total) { notice("BOUNCE: failed"); return -1; }
    return 0;
}

/* ---------------------------------------------------------------- COPY (PATTERN SELECT) */
void ptn_copy_screen(void)
{
    uint32_t m[(PL_NPAD + 31) / 32] = { 0 }, in[(PL_NPAD + 31) / 32];
    int src = -1, chain = -1, dst = -1, bnc = 0, ext = 0, proj = app_proj(), k, i, r;
    struct panel_event e;
    char l[8], b[TEXT_COLS + 1], name[16], path[48];
    app_pads(1);
    for (;;) {
        snprintf(b, sizeof b, "%s  BANK %c", ext ? "EXTRACT" : bnc ? "BOUNCE" : "COPY PTN", 'A' + S.bank);
        gfx_clear();
        ui_title(b);
        if (chain >= 0) gfx_printf(0, 1, "from CHAIN %d", chain + 1);
        else if (src >= 0) { ptn_label(l, sizeof l, src); gfx_printf(0, 1, "from %s", l); }
        else gfx_printf(0, 1, "Press Pad: source");
        if (dst >= 0) { if (bnc) pad_label(l, sizeof l, dst); else ptn_label(l, sizeof l, dst); }
        else snprintf(l, sizeof l, "-");
        if (src >= 0 || chain >= 0) gfx_printf(0, 2, "to %s %s", bnc ? "sample" : "pattern", l);
        gfx_printf(0, 3, "project P%02d%s", proj, proj == app_proj() ? "" : " *");
        if (picked(m)) gfx_printf(0, 4, "only %d samples", picked(m));
        gfx_printf(0, 5, T_REMAIN ":pads " T_PTNSEL ":wav");
        gfx_printf(0, 6, "%.21s", app_note()[0] ? app_note() : dst >= 0 ? T_VALUE ": OK  " T_EXIT : T_EXIT ": cancel");
        lcd_flush();
        if (ext) {
            pads_in(pl_pat(src), 0, 0xffffffffu, in);
            pick_draw(m, in);
        } else for (i = 0; i < PL_PADS; i++) {
            int p = S.bank * PL_PADS + i;
            dev_pad_led(i, p == dst || (p == src && !bnc) ? LED_ON :
                        proj != app_proj() ? LED_BLINK : (bnc ? pl_pad(p)->smp != 0 : pl_pat(p)->n != 0) ? LED_OFF : LED_BLINK);
        }
        if ((k = app_pads_hit()) >= 0) {
            int p = S.bank * PL_PADS + k;
            if (ext) { m[p >> 5] ^= 1u << (p & 31); continue; }
            if (src < 0 && chain < 0) {
                if (sp_down(SP_HOLD)) {   /* a chain: into a sample only */
                    chain = k + (sp_down(SP_PADS_HI) ? 8 : 0);
                    if (!chain_len(chain)) { notice("the chain is empty"); chain = -1; }
                    else bnc = 1;
                } else if (bank_protected(p)) notice("BANK PROTECTED");
                else if (!pl_pat(p)->n) notice("empty");
                else src = p;
            } else dst = p;
            continue;
        }
        if (!app_event(&e, 20)) continue;
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_BANK_DN || k == SP_BANK_UP) bank_step(k == SP_BANK_UP ? 1 : -1);
        else if (k == SP_UP || k == SP_DOWN) proj = lim(proj + (k == SP_DOWN ? 1 : -1), 0, NPROJ - 1);
        else if (e.type != EV_PRESS) continue;
        else if (k == SP_EXIT) { app_pads(0); return; }
        else if (k == SP_REMAIN && src >= 0) ext = !ext;
        else if (k == SP_PTN_SELECT && src >= 0) { bnc = !bnc; dst = -1; }
        else if ((k == SP_VALUE || k == SP_COPY) && dst >= 0 && !ext) break;
    }
    app_pads(0);
    {
        pl_pat_t t = { 0, 0, 0, 0, 0, 0, 0, 0 };
        int here = proj == app_proj(), from = src;
        if (here && bank_protected(dst)) { notice("BANK PROTECTED"); return; }
        if (!here && !ui_confirm("COPY", "to another project", "overwrite there?")) return;
        if (here && !bnc && src == dst && !picked(m)) return;
        if (here && !bnc && pl_pat(dst)->n && !ui_confirm("COPY PATTERN", "overwrite?", "")) return;
        if (here && bnc && !pad_ok_to_fill(dst, "BOUNCE")) return;
        if (src >= 0) {                   /* (what goes: a copy, the samples picked only) */
            pl_seq_lock();
            r = seq_copy(&t, pl_pat(src));
            pl_seq_unlock();
            if (r) { notice("no memory"); return; }
            if (picked(m)) seq_keep(&t, m);
        }
        if (!bnc) {
            if (here) {
                app_pat_snapshot(dst);
                pl_seq_lock();
                seq_free(pl_pat(dst));
                *pl_pat(dst) = t;
                pl_seq_unlock();
                changed();
                notice("copied");
            } else {
                r = proj_put_pat(proj, dst, &t, &S);
                notice(r == -9 ? "BANK PROTECTED" : r == -4 ? "open P%02d once first" : r ? "COPY: card error" : "copied to P%02d", proj);
                seq_free(&t);
            }
            return;
        }
        if (!sys_storage_ok() || smp_new_name(proj, name, sizeof name)) { seq_free(&t); notice("BOUNCE: card error"); return; }
        proj_path(path, sizeof path, proj, name);
        if (src >= 0 && picked(m)) {      /* (the pattern itself, the picked samples only, while it renders) */
            pl_pat_t w;
            pl_seq_lock();
            w = *pl_pat(from);
            *pl_pat(from) = t;
            pl_seq_unlock();
            r = bounce(from, -1, path);
            pl_seq_lock();
            *pl_pat(from) = w;
            pl_seq_unlock();
        } else r = bounce(from, chain, path);
        seq_free(&t);
        if (r) return;
        snprintf(b, sizeof b, "BN%s", chain >= 0 ? "CHAIN" : "");
        if (src >= 0) { ptn_label(l, sizeof l, src); snprintf(b, sizeof b, "BN%s", l); }
        if (here) file_to_pad(dst, name, "BOUNCE", b);
        else {
            pl_pad_t q;
            pad_defaults(&q);
            q.start = q.lpt = 0;
            q.end = wav_out_frames();
            q.bpm10 = (uint16_t)app_tempo();
            snprintf(q.name, sizeof q.name, "%s", b);
            r = proj_put_pad(proj, dst, &q, name, &S);
            notice(r == -9 ? "BANK PROTECTED" : r == -4 ? "open P%02d once first" : r ? "BOUNCE: card error" : "bounced to P%02d", proj);
        }
        if (here && pl_pad(dst)->smp) { pl_pad(dst)->bpm10 = (uint16_t)app_tempo(); pl_pad_changed(); }
    }
}

/* MULTIPAD EXPORT: a pattern, each of its pads alone, as WAVs of EXPORT (no effects, as BOUNCE) */
int multipad_export(void)
{
    uint32_t in[(PL_NPAD + 31) / 32];
    char path[96], l[8], a[8];
    int pat, i, n = 0, r = 0;
    if (!sys_storage_ok()) { notice("no card"); return -1; }
    if ((pat = ask_pad("MULTIPAD", "the pattern")) < 0) return -1;
    if (!pl_pat(pat)->n) { notice("empty"); return -1; }
    pads_in(pl_pat(pat), 0, 0xffffffffu, in);
    snprintf(path, sizeof path, "%s/EXPORT", app_dir());
    kf_mkdirs(path);
    ptn_label(l, sizeof l, pat);
    for (i = 0; i < PL_NPAD && !r; i++) {
        if (!bit(in, i) || !pl_pad(i)->smp) continue;
        pad_label(a, sizeof a, i);
        snprintf(path, sizeof path, "%s/EXPORT/PTN_%s_%s.WAV", app_dir(), l, a);
        pl_ctl()->solo = (uint8_t)(i + 1);
        r = bounce(pat, -1, path);
        n += !r;
    }
    pl_ctl()->solo = 0;
    if (!r) notice("%d WAVs in EXPORT", n);
    return r;
}
