/*
 * FX screen (home F3 PROJ -> "FX (DSP)"): the effect on the DSP, fed by
 * each sample's "FX send" (sample settings, AMP page) and mixed back into
 * the output at "Return".
 *
 *   Effect   module on the DSP (reverb, delay, revdly = both at once:
 *            Route parallel / serial, R.* reverb, D.* delay; 22k / 11k
 *            only); changing it loads it at
 *            once (~0.1 s, the return is silent meanwhile) with the values
 *            it had last (each effect keeps its own, saved in the project)
 *   Rate     processing rate: 44.1k (quality) / 22k / 14.7k / 11k (longer
 *            delays and less DSP time, less treble)
 *   Return   level of the effect in the output, 0..127
 *   ...      the module's own parameters (from its header)
 *
 *   jog            choose a row (edit off) / change the value (edit on)
 *   F2 - / F3 +    change the value; <<| |>> = big steps while editing
 *   REC, F4        edit on / off
 *   HOME, REVERB   back (the settings are saved in the project)
 * The REVERB key opens this screen from anywhere.  Sends per sample
 * (sample settings, AMP): "Rev send" (also the REVERB knob of track n =
 * sample n of the bank) feeds reverb, "Dly send" feeds delay; revdly
 * takes both (the link carries L = reverb send, R = delay send, mono).
 * Title: module and DSP load of the last second (DOWN = no effect DSP).
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "dspfx.h"

enum { R_FX, R_RATE, R_RET, R_PAR0 };
static const char *const rate_txt[FX_DIV_MAX + 1] = { "", "44.1k", "22.05k", "14.7k", "11.03k" };

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int nrows(void)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    return R_PAR0 + (m ? (int)m->nparams : 0);
}

static void item(int i, char *b, void *ctx)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    char v[16];
    (void)ctx;
    if (i == R_FX) {
        snprintf(b, TEXT_COLS + 1, "%-10s%11.11s", "Effect", m ? m->name : dspfx.up ? "none" : "no DSP");
        return;
    }
    if (i == R_RATE) { snprintf(b, TEXT_COLS + 1, "%-10s%11s", "Rate", rate_txt[dspfx.div]); return; }
    if (i == R_RET)  { snprintf(b, TEXT_COLS + 1, "%-10s%11d", "Return", dspfx.ret); return; }
    if (m && i - R_PAR0 < (int)m->nparams) {
        const struct fx_param *p = &m->p[i - R_PAR0];
        int x = dspfx.par[i - R_PAR0];
        char name[9];
        memcpy(name, p->name, 8);
        name[8] = 0;
        if (p->unit == FXU_LIST && dspfx_value_name(dspfx.cur, i - R_PAR0, x, v, sizeof v)) ;
        else if (p->unit == FXU_ST) { if (x) snprintf(v, sizeof v, "%+dst", x); else snprintf(v, sizeof v, "off"); }
        else if (p->unit == FXU_BITS) { if (x >= p->max) snprintf(v, sizeof v, "off"); else snprintf(v, sizeof v, "%dbit", x); }
        else if (p->unit == FXU_DIV) { if (x <= 1) snprintf(v, sizeof v, "off"); else snprintf(v, sizeof v, "/%d", x); }
        else if (p->unit == FXU_HZ && x >= p->max) snprintf(v, sizeof v, "off");
        else if (p->unit == FXU_HZ && x >= 1000) snprintf(v, sizeof v, "%d.%dkHz", x / 1000, x % 1000 / 100);
        else if (p->unit == FXU_HZ) snprintf(v, sizeof v, "%dHz", x);
        else if (p->unit == FXU_MS && dspfx_synced(dspfx.cur, i - R_PAR0)) snprintf(v, sizeof v, "s%dms", dspfx_synced(dspfx.cur, i - R_PAR0));
        else if (p->unit == FXU_MS) snprintf(v, sizeof v, "%dms", x);
        else if (p->unit == FXU_PCT) snprintf(v, sizeof v, "%d%%", x);
        else snprintf(v, sizeof v, "%d", x);
        snprintf(b, TEXT_COLS + 1, "%-10s%11s", name, v);
        return;
    }
    b[0] = 0;
}

/* the project keeps what is set now */
static void to_project(void)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    int i, k;
    if (!m) return;
    dm_strlcpy(A.proj.fx, m->name, sizeof A.proj.fx);
    A.proj.fx_rate = (uint8_t)dspfx.div;
    A.proj.fx_ret = (uint8_t)dspfx.ret;
    for (k = 0; k < dspfx_count() && k < DSPFX_MAXMOD; k++) {   /* every effect used: its values */
        const struct fx_module *mk = dspfx_info(k);
        struct proj_fx *e;
        if (!dspfx.mvalid[k]) continue;
        e = project_fx(&A.proj, mk->name, 1);
        if (!e) continue;
        e->set = 0;
        for (i = 0; i < (int)mk->nparams && i < PROJ_FX_PAR; i++) {
            e->par[i] = (int16_t)dspfx_get(k, i);
            e->set |= 1ul << i;
        }
    }
}

/* the engine's send bus follows what the loaded effect takes */
static void fx_send_mode(void)
{
    engine_set_send_mode(dspfx_send_mode());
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
        fx_send_mode();
        return;
    }
    if (row == R_RATE) { dspfx_rate(clampi(dspfx.div + (d > 0 ? 1 : -1), 1, FX_DIV_MAX)); return; }
    if (row == R_RET)  { dspfx_return(dspfx.ret + d * (big ? 10 : 1)); return; }
    if (m && row - R_PAR0 < (int)m->nparams) {
        const struct fx_param *p = &m->p[row - R_PAR0];
        int span = p->max - p->min, step = big ? (span >= 1000 ? 100 : 10) : (span >= 1000 ? 5 : 1);
        int x = dspfx.par[row - R_PAR0];
        if (p->unit == FXU_HZ) {             /* ~3 % per step (an octave in ~24), big ~12 % */
            step = x / (big ? 8 : 32);
            if (step < 10) step = 10;
        }
        dspfx_param(row - R_PAR0, x + d * step);
    }
}

void fx_screen(void)
{
    static struct ui_list l;
    static int inited;
    struct panel_event e;
    int redraw = 1, edit = 0, d;
    uint32_t last = 0, sig = 0, g;
    if (!inited) { ui_list_init(&l, nrows(), 6); inited = 1; }
    for (;;) {
        l.n = nrows();
        if (l.sel >= l.n) ui_list_set(&l, l.n - 1);
        /* (k2.1, OPTIMIZATIONS.md §0) drawn again when what it shows changed (the module, its values, the DSP's
         * state; the test build's load), not every second */
        {
            uint32_t tk = dspfx.st[FXS_TICKS], pm = tk ? dspfx.st[FXS_BUSY] * 1000 / tk : 0;
            g = ui_sig(ui_sig(ui_sig(ui_sig(ui_sig(UI_SIG0, (uint32_t)dspfx.up), (uint32_t)dspfx.cur), (uint32_t)dspfx.div),
                              (uint32_t)dspfx.ret), (uint32_t)edit);
            g = ui_sig_mem(g, dspfx.par, sizeof dspfx.par);
#ifdef DM_TEST
            g = ui_sig(g, pm / 10);
#endif
            (void)pm;
        }
        if (uptime_ms() - last >= UI_DRAW_MS && (redraw || (g != sig && uptime_ms() - last >= 1000))) {
            char t[TEXT_COLS + 1];
            uint32_t tk = dspfx.st[FXS_TICKS], pm = tk ? dspfx.st[FXS_BUSY] * 1000 / tk : 0;
            sig = g;
            gfx_clear();
#ifdef DM_TEST                          /* DSP load: test build only */
            if (dspfx.up) snprintf(t, sizeof t, "FX DSP %u.%u%%%s", (unsigned)(pm / 10), (unsigned)(pm % 10),
                                   edit ? " *EDIT" : "");
#else
            (void)pm;
            if (dspfx.up) snprintf(t, sizeof t, "FX%s", edit ? " *EDIT" : "");
#endif
            else snprintf(t, sizeof t, "FX DSP DOWN");
            ui_title(t);
            ui_list_draw(&l, 1, item, 0);
            gfx_softkeys("", "-", "+", edit ? "*EDIT" : "EDIT");
            lcd_flush();
            led_set(LED_RECKEY, edit ? LED_ON : LED_OFF);
            last = uptime_ms();
            redraw = 0;
        }
        app_idle();
        if (!sys_get_event(&e, redraw ? 5 : 50))
            continue;
        redraw = 1;
        if (e.code == K_HOME || e.code == K_MENU || e.code == K_TRACK_EDIT || e.code == K_REVERB) {
            if (e.type != EV_PRESS) continue;
            led_set(LED_RECKEY, LED_OFF);
            to_project();
            if (A.proj.name[0]) project_save(&A.proj);
            if (e.code != K_REVERB) app_common_event(&e);
            return;
        }
        if ((e.code >= K_REC1 && e.code <= K_REC8) || e.code == K_STOP || e.code == K_PLAY || e.code == K_ASSIGN) {
            app_common_event(&e);           /* pads still play */
            continue;
        }
        if (!dspfx.up) continue;
        if ((e.code == K_REC && e.type == EV_PRESS) || ui_pressed(&e, K_F4)) { edit = !edit; continue; }
        if (ui_pressed_rep(&e, K_F2)) { change(l.sel, -1, 0); continue; }
        if (ui_pressed_rep(&e, K_F3)) { change(l.sel, 1, 0); continue; }
        if (edit) {
            if (e.type == EV_JOG && e.value) change(l.sel, e.value, 0);
            else if (ui_pressed_rep(&e, K_REW)) change(l.sel, -1, 1);
            else if (ui_pressed_rep(&e, K_FFWD)) change(l.sel, 1, 1);
            continue;
        }
        if (e.type == EV_JOG && (d = e.value)) ui_list_move(&l, d);
    }
}

/* after a project is opened: its effect, rate, return and every effect's
 * parameters */
void app_fx_apply(void)
{
    int i, k, n = dspfx_count(), want = 0;
    if (!dspfx.up) return;
    dspfx_presets_reset();
    for (k = 0; k < n && k < DSPFX_MAXMOD; k++) {
        const struct fx_module *m = dspfx_info(k);
        const struct proj_fx *e = project_fx(&A.proj, m->name, 0);
        if (!strcmp(m->name, A.proj.fx)) want = k;
        if (e)
            for (i = 0; i < PROJ_FX_PAR && i < (int)m->nparams; i++)
                if (e->set & (1ul << i)) dspfx_preset(k, i, e->par[i]);
    }
    if (A.proj.fx_rate && A.proj.fx_rate != dspfx.div) dspfx_rate(A.proj.fx_rate);
    if (want != dspfx.cur) dspfx_load(want);
    else {
        memcpy(dspfx.par, dspfx.mpar[want], sizeof dspfx.par);
        dspfx_resend();
    }
    fx_send_mode();
    dspfx_return(A.proj.fx_ret);
#ifdef DM_TEST
    {
        char st[200];
        size_t len;
        dspfx_stats(st, sizeof st);
        len = strlen(st);
        klog("fx %.8s /%d ret%d", dspfx_info(want)->name, dspfx.div, dspfx.ret);
        for (k = 0; k < (int)len; k += 36)
            klog("fx:%.36s", st + k);
    }
#endif
}
