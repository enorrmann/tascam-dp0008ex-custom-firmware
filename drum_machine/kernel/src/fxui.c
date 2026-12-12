/* Effects editor screen and snapshot (fxui.h), on the dspfx service. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "dspfx.h"
#include "fxui.h"

enum { R_FX, R_RATE, R_RET, R_PAR0 };
static const char *const rate_txt[FX_DIV_MAX + 1] = { "", "44.1k", "22.05k", "14.7k", "11.03k" };

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int nrows(void)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    return R_PAR0 + (m ? (int)m->nparams : 0);
}

void fxui_value(int id, char *b, int n)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    const struct fx_param *p;
    char v[16], name[9];
    int x;
    if (!m || id < 0 || id >= (int)m->nparams) { b[0] = 0; return; }
    p = &m->p[id];
    x = dspfx.par[id];
    memcpy(name, p->name, 8);
    name[8] = 0;
    if (p->unit == FXU_LIST && dspfx_value_name(dspfx.cur, id, x, v, sizeof v)) ;
    else if (p->unit == FXU_ST) { if (x) snprintf(v, sizeof v, "%+dst", x); else snprintf(v, sizeof v, "off"); }
    else if (p->unit == FXU_BITS) { if (x >= p->max) snprintf(v, sizeof v, "off"); else snprintf(v, sizeof v, "%dbit", x); }
    else if (p->unit == FXU_DIV) { if (x <= 1) snprintf(v, sizeof v, "off"); else snprintf(v, sizeof v, "/%d", x); }
    else if (p->unit == FXU_HZ && x >= p->max) snprintf(v, sizeof v, "off");
    else if (p->unit == FXU_HZ && x >= 1000) snprintf(v, sizeof v, "%d.%dkHz", x / 1000, x % 1000 / 100);
    else if (p->unit == FXU_HZ) snprintf(v, sizeof v, "%dHz", x);
    else if (p->unit == FXU_MS && dspfx_synced(dspfx.cur, id)) snprintf(v, sizeof v, "s%dms", dspfx_synced(dspfx.cur, id));
    else if (p->unit == FXU_MS) snprintf(v, sizeof v, "%dms", x);
    else if (p->unit == FXU_PCT) snprintf(v, sizeof v, "%d%%", x);
    else snprintf(v, sizeof v, "%d", x);
    snprintf(b, n, "%-10s%11s", name, v);
}

static void item(int i, char *b, void *ctx)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    (void)ctx;
    if (i == R_FX) snprintf(b, TEXT_COLS + 1, "%-10s%11.11s", "Effect", m ? m->name : dspfx.up ? "none" : "no DSP");
    else if (i == R_RATE) snprintf(b, TEXT_COLS + 1, "%-10s%11s", "Rate", rate_txt[dspfx.div]);
    else if (i == R_RET) snprintf(b, TEXT_COLS + 1, "%-10s%11d", "Return", dspfx.ret);
    else fxui_value(i - R_PAR0, b, TEXT_COLS + 1);
}

static void change(int row, int d, int big)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    if (row == R_FX) {
        int n = dspfx_count(), i = dspfx.cur < 0 ? 0 : (dspfx.cur + (d > 0 ? 1 : n - 1)) % n;
        gfx_clear();
        ui_title("FX");
        gfx_printf(0, 3, " loading %s...", dspfx_info(i)->name);
        lcd_flush();
        dspfx_load(i);
        return;
    }
    if (row == R_RATE) { dspfx_rate(clampi(dspfx.div + (d > 0 ? 1 : -1), 1, FX_DIV_MAX)); return; }
    if (row == R_RET)  { dspfx_return(dspfx.ret + d * (big ? 10 : 1)); return; }
    if (m && row - R_PAR0 < (int)m->nparams) {
        const struct fx_param *p = &m->p[row - R_PAR0];
        int span = p->max - p->min, step = big ? (span >= 1000 ? 100 : 10) : (span >= 1000 ? 5 : 1);
        int x = dspfx.par[row - R_PAR0];
        if (p->unit == FXU_HZ) {
            step = x / (big ? 8 : 32);
            if (step < 10) step = 10;
        }
        dspfx_param(row - R_PAR0, x + d * step);
    }
}

int fxui_screen(void (*idle)(void), void (*pass)(const struct panel_event *e))
{
    static struct ui_list l;
    static int inited;
    struct panel_event e;
    int redraw = 1, edit = 0, d;
    uint32_t last = 0;
    if (!inited) { ui_list_init(&l, nrows(), 6); inited = 1; }
    for (;;) {
        l.n = nrows();
        if (l.sel >= l.n) ui_list_set(&l, l.n - 1);
        if ((redraw && uptime_ms() - last >= 40) || uptime_ms() - last > 1000) {
            char t[TEXT_COLS + 1];
            if (dspfx.up) snprintf(t, sizeof t, "FX%s", edit ? " *EDIT" : "");
            else snprintf(t, sizeof t, "FX DSP DOWN");
            gfx_clear();
            ui_title(t);
            ui_list_draw(&l, 1, item, 0);
            gfx_softkeys("", "-", "+", edit ? "*EDIT" : "EDIT");
            lcd_flush();
            led_set(LED_RECKEY, edit ? LED_ON : LED_OFF);
            last = uptime_ms();
            redraw = 0;
        }
        if (idle) idle();
        if (!sys_get_event(&e, redraw ? 5 : 20))
            continue;
        redraw = 1;
        if (e.code == K_HOME || e.code == K_MENU || e.code == K_TRACK_EDIT || e.code == K_REVERB) {
            if (e.type != EV_PRESS) continue;
            led_set(LED_RECKEY, LED_OFF);
            return e.code;
        }
        if (e.type != EV_JOG && ((e.code >= K_REC1 && e.code <= K_REC8) || e.code == K_STOP || e.code == K_PLAY)) {
            if (pass) pass(&e);
            continue;
        }
        if (!dspfx.up) continue;
        if ((e.type == EV_PRESS && e.code == K_REC) || ui_pressed(&e, K_F4)) { edit = !edit; continue; }
        if (ui_pressed_rep(&e, K_F2)) { change(l.sel, -1, 0); continue; }
        if (ui_pressed_rep(&e, K_F3)) { change(l.sel, 1, 0); continue; }
        if (edit) {
            if (e.type == EV_JOG && e.value) change(l.sel, e.value, 0);
            else if (ui_pressed_rep(&e, K_REW)) change(l.sel, -1, 1);
            else if (ui_pressed_rep(&e, K_FFWD)) change(l.sel, 1, 1);
            continue;
        }
        if (e.type == EV_JOG && (d = e.value)) ui_list_move(&l, d);
        else if (e.type != EV_JOG && pass) pass(&e);
    }
}

/* snapshot: "FXS1" cur rate ret nmod, then per module: name[12] np par[np] (int16 BE) */
int fxui_save(uint8_t *b, int max)
{
    int n = 0, k, i, nm = dspfx_count();
    if (!dspfx.up || max < 8) return 0;
    memcpy(b, "FXS1", 4);
    b[4] = (uint8_t)dspfx.cur;
    b[5] = (uint8_t)dspfx.div;
    b[6] = (uint8_t)dspfx.ret;
    b[7] = 0;
    n = 8;
    for (k = 0; k < nm && k < DSPFX_MAXMOD; k++) {
        const struct fx_module *m = dspfx_info(k);
        int np = (int)m->nparams;
        if (n + 13 + 2 * np > max) return 0;
        memcpy(b + n, m->name, 12);
        b[n + 12] = (uint8_t)np;
        n += 13;
        for (i = 0; i < np; i++) {
            int v = dspfx_get(k, i);
            b[n++] = (uint8_t)(v >> 8);
            b[n++] = (uint8_t)v;
        }
        b[7]++;
    }
    return n;
}

int fxui_load(const uint8_t *b, int n)
{
    int p = 8, j, k, i, want = -1, nm = dspfx_count();
    char curname[12] = { 0 };
    if (!dspfx.up || n < 8 || memcmp(b, "FXS1", 4)) return -1;
    dspfx_presets_reset();
    for (j = 0; j < b[7]; j++) {
        int np;
        if (p + 13 > n) return -1;
        np = b[p + 12];
        if (p + 13 + 2 * np > n) return -1;
        if (j == b[4]) memcpy(curname, b + p, 12);
        for (k = 0; k < nm && k < DSPFX_MAXMOD; k++)
            if (!memcmp(dspfx_info(k)->name, b + p, 12)) break;
        if (k < nm && k < DSPFX_MAXMOD)
            for (i = 0; i < np && i < (int)dspfx_info(k)->nparams; i++)
                dspfx_preset(k, i, (int16_t)(b[p + 13 + 2 * i] << 8 | b[p + 14 + 2 * i]));
        p += 13 + 2 * np;
    }
    for (k = 0; k < nm && k < DSPFX_MAXMOD; k++)
        if (!memcmp(dspfx_info(k)->name, curname, 12)) want = k;
    if (want < 0) want = dspfx.cur < 0 ? 0 : dspfx.cur;
    if (b[5] >= 1 && b[5] <= FX_DIV_MAX && b[5] != dspfx.div) dspfx_rate(b[5]);
    if (want != dspfx.cur) dspfx_load(want);
    else {
        memcpy(dspfx.par, dspfx.mpar[want], sizeof dspfx.par);
        dspfx_resend();
    }
    dspfx_return(b[6]);
    return 0;
}
