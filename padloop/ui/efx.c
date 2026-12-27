/* PADLOOP: the SP-404MKII's effects as the UI keeps them (core/mfx.h): what each bus and the input have, how the values
 * are kept and shared (manual p. 33), the FAVORITES (BUS 3 / 4, any project's) and the EFX SETTING screens.
 *
 * Instances: MFX_IN the input's, MFX_B1 .. MFX_B4 the buses'.  CTRL 1-3 (main) and the sub-parameters:
 *   INPUT       main kept in the project                                }
 *   BUS 1, 2    main played with; the project keeps what SHIFT + MARK    } the sub-parameters: one set for the three
 *               saved, a load brings that back                          }
 *   BUS 3, 4    the FAVORITE's; the same effect on both: the same values
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "kfile.h"
#include "sys.h"
#include "uikit.h"
#include "spkeys.h"
#include "appi.h"

#define NFAV 16
#define FAV_MAGIC 0x31564146u             /* "FAV1" */
static struct { uint32_t magic; uint8_t t[NFAV][2]; int16_t v[NFAV][2][MFX_NPAR]; } fav;
static uint8_t fav_dirty, b34_off;        /* b34_off: VALUE + BUS FX, until a FAVORITE is picked */
static uint32_t fav_t;
static int16_t live[2][MFX_N][3];         /* BUS 1 / 2: CTRL 1-3 as they play */

#define S (*app_sess())
#define E pl_ctl()

static int16_t *mainv(int i, int t) { return i == MFX_IN ? S.fxm[0][t] : live[i - MFX_B1][t]; }

int efx_type(int i) { return i <= MFX_B2 ? S.et[i] : S.fav && !b34_off ? fav.t[S.fav - 1][i - MFX_B3] : MFX_BYPASS; }
int efx_on(int i) { return i == MFX_IN || i >= MFX_B3 ? efx_type(i) != MFX_BYPASS : S.eo[i]; }

/* effect t's six values on instance i (also the engine's, from the audio task: a motion turned it on) */
void efx_get(int i, int t, int16_t *v)
{
    if (i >= MFX_B3) { memcpy(v, fav.v[S.fav ? S.fav - 1 : 0][i - MFX_B3], MFX_NPAR * sizeof *v); return; }
    memcpy(v, mainv(i, t), 3 * sizeof *v);
    memcpy(v + 3, S.fxs[t], 3 * sizeof *v);
}

static void put(int i, int t, const int16_t *v)
{
    if (i >= MFX_B3) {
        int k;
        if (!S.fav) return;
        for (k = 0; k < 2; k++)
            if (fav.t[S.fav - 1][k] == t) memcpy(fav.v[S.fav - 1][k], v, MFX_NPAR * sizeof *v);
        return;
    }
    memcpy(mainv(i, t), v, 3 * sizeof *v);
    memcpy(S.fxs[t], v + 3, 3 * sizeof *v);
}

void efx_push(int i)
{
    int16_t v[MFX_NPAR];
    int k, t = efx_type(i);
    efx_get(i, t, v);
    mfx_check(t, v);                      /* (a shared SYNC may have moved this one's range) */
    put(i, t, v);
    E->fx_type[i] = (uint8_t)t;
    for (k = 0; k < MFX_NPAR; k++) E->fx_v[i][k] = v[k];
    E->fx_on[i] = (uint8_t)efx_on(i);
    E->fx_dirty[i] = 1;
    if (i == MFX_B1 || i == MFX_B2) app_motion_note(i - MFX_B1);
}

void efx_push_all(void)
{
    int i;
    E->fx_get = efx_get;
    if (E->fx_bypass < 2) E->fx_bypass = 0;   /* (2: BOUNCE renders, app_offline ends it) */
    E->route_b = S.route_b;
    E->dry_b3 = S.dry_b3;
    E->sc_src = S.sc_src;
    E->sc = S.sc_thr | (uint32_t)S.sc_ratio << 8 | (uint32_t)S.sc_rel << 16 | (uint32_t)S.sc_gain << 24;
    E->sc_tgt = S.sc_tgt;
    for (i = 0; i < MFX_NI; i++) efx_push(i);
}

void efx_bypass(int how)                  /* pl_ctl_t's fx_bypass; efx_push_all ends it */
{
    int i;
    E->fx_bypass = (uint8_t)how;
    for (i = 0; i < MFX_NI; i++) E->fx_dirty[i] = 1;
}

int efx_val(int i, int k)
{
    int16_t v[MFX_NPAR];
    efx_get(i, efx_type(i), v);
    return v[k];
}

void efx_put(int i, int k, int x)         /* value k of the effect on i; the instances it is shared with follow */
{
    int16_t v[MFX_NPAR];
    int j, t = efx_type(i);
    if (k >= mfx_np(t)) return;
    efx_get(i, t, v);
    mfx_pset(t, k, v, x);
    put(i, t, v);
    for (j = i <= MFX_B2 ? MFX_IN : MFX_B3; j <= (i <= MFX_B2 ? MFX_B2 : MFX_B4); j++)
        if (j == i || (efx_type(j) == t && (k >= 3 || i >= MFX_B3))) efx_push(j);
    if (i >= MFX_B3) { fav_dirty = 1; fav_t = uptime_ms(); }
    else changed();
}

void efx_jog(int i, int k, int d)
{
    int16_t v[MFX_NPAR];
    int t = efx_type(i);
    if (k >= mfx_np(t)) return;
    efx_get(i, t, v);
    efx_put(i, k, mfx_jog(t, k, v, d));
}

void efx_range(int i, int k, int *mn, int *mx)
{
    int16_t v[MFX_NPAR];
    int t = efx_type(i);
    *mn = *mx = 0;
    if (k >= mfx_np(t)) return;
    efx_get(i, t, v);
    mfx_range(t, k, v, mn, mx);
}

void efx_text(int i, int k, char *b, int n)
{
    int16_t v[MFX_NPAR];
    int t = efx_type(i);
    if (k >= mfx_np(t)) { snprintf(b, (size_t)n, "-"); return; }
    efx_get(i, t, v);
    mfx_pval(t, k, v, b, n);
}

/* a value as a fader's 0..127 and back; -1: there is none */
int efx_pos(int i, int k)
{
    int mn, mx;
    efx_range(i, k, &mn, &mx);
    return mx <= mn ? -1 : ((efx_val(i, k) - mn) * 127 + (mx - mn) / 2) / (mx - mn);
}
void efx_knob(int i, int k, int v)
{
    int mn, mx;
    efx_range(i, k, &mn, &mx);
    if (mx > mn) efx_put(i, k, mn + (v * (mx - mn) + 63) / 127);
}

/* the motions played an effect: the UI's values follow (app.c motion_poll) */
void efx_take(int i)
{
    int k, t = E->fx_type[i] < MFX_N ? E->fx_type[i] : 0;
    S.et[i] = (uint8_t)t;
    S.eo[i] = E->fx_on[i];
    for (k = 0; k < 3; k++) mainv(i, t)[k] = E->fx_v[i][k];
}

void efx_swap(void)                       /* BUS 1's and BUS 2's effects trade, their values with them */
{
    int16_t m[MFX_N][3];
    uint8_t t = S.et[1], o = S.eo[1];
    S.et[1] = S.et[2];
    S.eo[1] = S.eo[2];
    S.et[2] = t;
    S.eo[2] = o;
    memcpy(m, live[0], sizeof m);
    memcpy(live[0], live[1], sizeof m);
    memcpy(live[1], m, sizeof m);
    efx_push(MFX_B1);
    efx_push(MFX_B2);
    changed();
}

void efx_save_main(void)                  /* SHIFT + MARK, 3 s: SAVE EFX PARAMETER */
{
    memcpy(S.fxm[1], live, sizeof live);
    changed();
}

void efx_b34_off(void) { b34_off = 1; efx_push(MFX_B3); efx_push(MFX_B4); }

void efx_b34(int on) { b34_off = !on; efx_push(MFX_B3); efx_push(MFX_B4); }

void efx_set_type(int i, int t)
{
    int k;
    if (i == MFX_IN) { S.et[0] = (uint8_t)t; changed(); }
    else {                                /* (the FAVORITE's; the other bus has it: its values, else the defaults) */
        int b = i - MFX_B3, f = S.fav - 1;
        if (i < MFX_B3 || !S.fav || t == fav.t[f][b]) return;
        for (k = 0; k < MFX_NPAR; k++) fav.v[f][b][k] = fav.t[f][!b] == t ? fav.v[f][!b][k] : (int16_t)mfx_def(t, k);
        fav.t[f][b] = (uint8_t)t;
        fav_dirty = 1;
        fav_t = uptime_ms();
    }
    efx_push(i);
}

/* ---- the project, the unit ---- */
void efx_defaults(void)                   /* a new project's (sess_defaults: S zeroed) */
{
    static const uint8_t D[5] = { MFX_FILTDRV, MFX_RESO, MFX_SYNCDLY, MFX_ISO, MFX_LOOPER };
    int b, t, k;
    S.fx_ver = 1;
    S.et[1] = S.et[2] = MFX_FILTDRV;
    memcpy(S.dfx5, D, sizeof D);
    S.mfx2[0] = S.mfx2[1] = MFX_SCATTER;
    S.sc_src = 1;
    S.sc_thr = 128;
    S.sc_ratio = 100;
    S.sc_rel = 50;
    for (t = 0; t < MFX_N; t++)
        for (k = 0; k < 3; k++) {
            for (b = 0; b < 3; b++) S.fxm[b][t][k] = (int16_t)mfx_def(t, k);
            S.fxs[t][k] = (int16_t)mfx_def(t, k + 3);
        }
    memcpy(live, S.fxm[1], sizeof live);
}

static int in_list(const uint8_t *l, int n, int t)
{
    int i;
    for (i = 0; i < n; i++) if (l[i] == t) return i;
    return -1;
}

void efx_check(void)                      /* a loaded project's */
{
    const uint8_t *l;
    int n, i, t;
    if (S.fx_ver != 1) efx_defaults();
    l = mfx_list_input(&n);
    if (in_list(l, n, S.et[0]) < 0) S.et[0] = MFX_BYPASS;
    l = mfx_list_direct(&n);
    for (i = 1; i < 3; i++) {
        if (in_list(l, n, S.et[i]) < 0) S.et[i] = MFX_FILTDRV;
        S.eo[i] = S.eo[i] != 0;
        if (in_list(l, n, S.mfx2[i - 1]) < 0) S.mfx2[i - 1] = MFX_SCATTER;
    }
    for (i = 0; i < 5; i++) if (in_list(l, n, S.dfx5[i]) < 0) S.dfx5[i] = l[i];
    if (S.fav > NFAV) S.fav = 0;
    S.dry_b3 = S.dry_b3 != 0;
    S.mute_one = S.mute_one != 0;
    if (S.sc_src < 1 || S.sc_src > 5) S.sc_src = 1;
    if (S.sc_tgt > 5) S.sc_tgt = 0;
    if (S.sc_gain > 60) S.sc_gain = 0;
    for (t = 0; t < MFX_N; t++)
        for (i = 0; i < 3; i++) {
            int16_t v[MFX_NPAR];
            memcpy(v, S.fxm[i][t], 6);
            memcpy(v + 3, S.fxs[t], 6);
            mfx_check(t, v);
            memcpy(S.fxm[i][t], v, 6);
            memcpy(S.fxs[t], v + 3, 6);
        }
    memcpy(live, S.fxm[1], sizeof live);
}

static void fav_path(char *b, int n) { snprintf(b, (size_t)n, "%s/FAVORITE.BIN", app_dir()); }

void efx_init(void)                       /* FAVORITE.BIN */
{
    const uint8_t *l;
    char p[64];
    int n, i, k;
    fav_path(p, sizeof p);
    if (kf_read(p, &fav, sizeof fav) != (int)sizeof fav || fav.magic != FAV_MAGIC) {
        memset(&fav, 0, sizeof fav);
        fav.magic = FAV_MAGIC;
    }
    l = mfx_list_bus(&n);
    for (i = 0; i < NFAV; i++)
        for (k = 0; k < 2; k++) {
            if (in_list(l, n, fav.t[i][k]) < 0) fav.t[i][k] = MFX_BYPASS;
            mfx_check(fav.t[i][k], fav.v[i][k]);
        }
}

void efx_save(int now)                    /* the UI's loop; now: the shutdown */
{
    char p[64];
    if (!fav_dirty || (!now && uptime_ms() - fav_t < 1500) || !sys_storage_ok()) return;
    fav_dirty = 0;
    fav_path(p, sizeof p);
    if (kf_write(p, &fav, sizeof fav) != 0) elog("FAVORITE.BIN not written");
}

/* ---- EFX SETTING ---- */
static int type_menu(const char *t, const uint8_t *l, int n, int cur)   /* the effect picked, -1 none */
{
    const char *names[MFX_N];
    int k, r, at = in_list(l, n, cur);
    for (k = 0; k < n; k++) names[k] = mfx_name(l[k]);
    r = ui_menu(t, names, n, at < 0 ? 0 : at);
    return r < 0 ? -1 : l[r];
}

static int ci, ck;                        /* the instance on the screen, the value */
static int par_get(void) { return efx_val(ci, ck); }
static void par_set(int v) { efx_put(ci, ck, v); }
static void par_show(int v, char *b, int n) { (void)v; efx_text(ci, ck, b, n); }

static void bus_label(int i, char *b, int n)
{
    char v[16];
    int t = efx_type(ci);
    if (!i) { snprintf(b, (size_t)n, "EFX: %s", mfx_name(t)); return; }
    efx_text(ci, i - 1, v, sizeof v);
    snprintf(b, (size_t)n, "%-10.10s %s", mfx_pname(t, i - 1), v);
}
static void bus_pick(int i)
{
    const uint8_t *l;
    int n, t, mn, mx;
    if (i) {
        ck = i - 1;
        efx_range(ci, ck, &mn, &mx);
        if (mx > mn) value_screen(mfx_pname(efx_type(ci), ck), par_get, par_set, mn, mx, 0, par_show);
        return;
    }
    l = ci == MFX_IN ? mfx_list_input(&n) : mfx_list_bus(&n);
    if ((t = type_menu("EFX Type", l, n, efx_type(ci))) < 0) return;
    efx_set_type(ci, t);
}
static int bus_rows(void) { return 1 + mfx_np(efx_type(ci)); }
static void bus_screen(int i)
{
    static const char *const T[MFX_NI] = { "INPUT FX", "", "", "BUS 3", "BUS 4" };
    if (i >= MFX_B3 && (!S.fav || b34_off)) { notice("pick a FAVORITE first"); return; }
    ci = i;
    list_rows(T[i], bus_rows, bus_label, bus_pick);
}
void efx_input_screen(void) { bus_screen(MFX_IN); }

static int fav_get(void) { return S.fav; }
static void fav_set(int v)
{
    S.fav = (uint8_t)v;
    b34_off = 0;
    efx_push(MFX_B3);
    efx_push(MFX_B4);
    changed();
}
static void fav_show(int v, char *b, int n) { if (v) snprintf(b, (size_t)n, "%d", v); else snprintf(b, (size_t)n, "Bypass"); }
static void fav_label(int i, char *b, int n)
{
    char v[12];
    if (!i) { snprintf(b, (size_t)n, "Routing: %s", S.route_b ? "TYPE B" : "TYPE A"); return; }
    fav_show(S.fav, v, sizeof v);
    snprintf(b, (size_t)n, "FAVORITE: %s%s", v, S.fav && b34_off ? " off" : "");
}
static void fav_pick(int i)
{
    if (!i) { S.route_b ^= 1; E->route_b = S.route_b; changed(); return; }
    fav_set(S.fav);                       /* (off by VALUE + BUS FX: on again) */
    value_screen("FAVORITE", fav_get, fav_set, 0, NFAV, 0, fav_show);
}

static const char *const SCB[6] = { "OFF", "DRY", "BUS 1", "BUS 2", "BUS 3", "BUS 4" };
static const char *const SCN[6] = { "SOURCE", "TARGET", "THRESHOLD", "RATIO", "RELEASE", "GAIN" };
static uint8_t *sc_at(int i)
{
    uint8_t *const p[6] = { &S.sc_src, &S.sc_tgt, &S.sc_thr, &S.sc_ratio, &S.sc_rel, &S.sc_gain };
    return p[i];
}
static int sc_get(void) { return *sc_at(ck); }
static void sc_set(int v) { *sc_at(ck) = (uint8_t)v; efx_push_all(); changed(); }
static void sc_show(int v, char *b, int n)
{
    if (ck == 5) snprintf(b, (size_t)n, "%d.%ddB", v / 10, v % 10);
    else snprintf(b, (size_t)n, "%d", v);
}
static void sc_label(int i, char *b, int n)
{
    int v = *sc_at(i);
    ck = i;
    if (i < 2) snprintf(b, (size_t)n, v == 1 && S.dry_b3 ? "%-10s(%s)" : "%-10s %s", SCN[i], SCB[v]);
    else {
        char t[12];
        sc_show(v, t, sizeof t);
        snprintf(b, (size_t)n, "%-10s %s", SCN[i], t);
    }
}
static void sc_pick(int i)
{
    ck = i;
    if (i >= 2) { value_screen(SCN[i], sc_get, sc_set, 0, i == 5 ? 60 : 255, 0, sc_show); return; }
    {
        int v = *sc_at(i) + 1;
        if (v > 5) v = i ? 0 : 1;
        if (v == 1 && S.dry_b3) v = 2;    /* (DRY Routing BUS3: no DRY to pick) */
        sc_set(v);
    }
}

/* DIRECT: UP / DOWN (or an effect button) the row, VALUE (or the button) its effect */
static void direct_item(int i, char *b, void *c)
{
    (void)c;
    snprintf(b, TEXT_COLS + 1, " FX%d %s", i + 1, mfx_name(S.dfx5[i]));
}
static void direct_screen(void)
{
    struct panel_event e;
    struct ui_list l;
    ui_list_init(&l, 5, 5);
    for (;;) {
        int k, pick = 0;
        gfx_clear();
        ui_title("DIRECT FX");
        ui_list_draw(&l, 1, direct_item, 0);
        gfx_printf(0, 7, T_VALUE ": change");
        lcd_flush();
        if (!app_event(&e, 50)) continue;
        if (e.type == EV_JOG) { ui_list_move(&l, e.value); continue; }
        if (e.type != EV_PRESS && e.type != EV_REPEAT) continue;
        k = sp_key(e.code);
        if (k == SP_EXIT) break;
        if (k == SP_UP || k == SP_DOWN) ui_list_move(&l, k == SP_UP ? -1 : 1);
        else if (e.type != EV_PRESS) continue;
        else if (k >= SP_FX1 && k <= SP_FX5) { ui_list_set(&l, k - SP_FX1); pick = 1; }
        else if (k == SP_VALUE) pick = 1;
        if (pick) {
            const uint8_t *d;
            int n, t;
            d = mfx_list_direct(&n);
            if ((t = type_menu("Direct FX", d, n, S.dfx5[l.sel])) >= 0) { S.dfx5[l.sel] = (uint8_t)t; changed(); }
        }
    }
}

static void oth_label(int i, char *b, int n)
{
    static const char *const IB[3] = { "BUS1", "BUS2", "DRY" };
    switch (i) {
    case 0: snprintf(b, (size_t)n, "Mute Bus: %s", S.mute_one ? "BUS" : "ALL"); break;
    case 1: snprintf(b, (size_t)n, "InputFX:%s", mfx_name(S.et[0])); break;
    case 2: snprintf(b, (size_t)n, "Input Bus: %s", IB[S.ext_bus % 3]); break;
    case 3: snprintf(b, (size_t)n, "DRY Routing: %s", S.dry_b3 ? "BUS3" : "DRY"); break;
    default: snprintf(b, (size_t)n, "MFX TOP:%s", mfx_name(*app_mfx_top())); break;
    }
}
static void oth_pick(int i)
{
    const uint8_t *l;
    int n, t;
    switch (i) {
    case 0: S.mute_one ^= 1; changed(); break;
    case 1: bus_screen(MFX_IN); break;
    case 2:                               /* DRY, BUS1, BUS2 */
        S.ext_bus = (uint8_t)(S.ext_bus == PL_DRY ? PL_BUS1 : S.ext_bus == PL_BUS1 ? PL_BUS2 : PL_DRY);
        E->ext_bus = S.ext_bus;
        changed();
        break;
    case 3:
        S.dry_b3 ^= 1;
        if (S.dry_b3 && S.sc_tgt == 1) S.sc_tgt = 0;
        if (S.dry_b3 && S.sc_src == 1) S.sc_src = 2;
        efx_push_all();
        changed();
        break;
    default:
        l = mfx_list_direct(&n);
        if ((t = type_menu("MFX TOP", l + 5, n - 5, *app_mfx_top())) >= 0) { *app_mfx_top() = (uint8_t)t; app_sys_changed(); }
    }
}

static int six(void) { return 6; }
static int two(void) { return 2; }
static int five(void) { return 5; }
void efx_setting(void)                    /* UTILITY > EFX SET, SHIFT + pad 16 */
{
    static const char *const it[] = { "FAVORITE", "BUS 3", "BUS 4", "SIDE CHAIN", "DIRECT", "OTHER", "DSP effect (extra)" };
    int i = 0;
    while ((i = ui_menu("EFX SETTING", it, 7, i)) >= 0) {
        switch (i) {
        case 0: list_rows("FAVORITE", two, fav_label, fav_pick); break;
        case 1: case 2: bus_screen(MFX_B3 + i - 1); break;
        case 3: list_rows("SIDE CHAIN", six, sc_label, sc_pick); break;
        case 4: direct_screen(); break;
        case 5: list_rows("EFX OTHER", five, oth_label, oth_pick); break;
        default: app_dsp_page(); return;
        }
    }
}
