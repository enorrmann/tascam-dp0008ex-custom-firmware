/*
 * Screens of the drum machine: the kit (flat sample list), sample browser
 * with WAV details.
 *
 * Controls: REC1-8 play (and select) the 8 samples of the bank, jog / <<|
 * |>> move (the bank follows the selection), F1-F4 soft keys, fader / PAN n
 * = volume / pan of the bank's sample n, MASTER = master, MENU = system
 * menu, HOME = this main screen.
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "wav.h"
#include "mempool.h"

/* ---------------------------------------------------------------- */
/* home: the kit as one flat list of samples 01..size.  The bank (pads) is
 * the one of the selected sample: bank b = samples b*8+1 .. b*8+8. */
static void home_item(int i, char *b, void *ctx)
{
    const struct kit_slot *s = &A.kit.s[i];
    char d[10] = "";
    (void)ctx;
    if (!s->file[0]) { snprintf(b, TEXT_COLS + 1, "%02d ---", i + 1); return; }
    if (s->smp) fmt_secs(d, sizeof d, s->smp->frames, s->smp->rate);
    /* '~' = streamed from the card (only its head in RAM) */
    snprintf(b, TEXT_COLS + 1, "%02d %-11.11s%c%6s", i + 1, s->smp ? s->smp->name : "!missing",
             s->smp && s->smp->sf ? '~' : ' ', d);
}

static void sel_clamp(void)
{
    if (A.sel >= A.kit.size) A.sel = A.kit.size - 1;
    if (A.sel < 0) A.sel = 0;
    A.bank = A.sel / DM_PADS;
}

void home_draw(void)
{
    struct ui_list l;
    char t[TEXT_COLS + 8];
    sel_clamp();
    {                                     /* "Proj: name" left, "Bank NN" right */
        char right[12], left[TEXT_COLS + 1];
        int rl = snprintf(right, sizeof right, "Bank %02d", A.bank + 1);
        snprintf(left, sizeof left, "Proj: %s%s", A.proj.name, A.kit_dirty ? "*" : "");
        left[TEXT_COLS - rl - 1] = 0;
        snprintf(t, sizeof t, "%-*s %s", TEXT_COLS - rl - 1, left, right);
    }
    ui_title(t);
    ui_list_init(&l, A.kit.size, 6);
    ui_list_set(&l, A.sel);
    ui_list_draw(&l, 1, home_item, 0);
    gfx_softkeys("CLEAR", "EDIT", "PROJ", "SAMPL");
}

static void sample_info(const char *file, int slot);
static int browser_pick2(const char *title, char *out, size_t n);

void home_event(const struct panel_event *e)
{
    int d = ui_nav_delta(e);
    struct kit_slot *s;
    sel_clamp();
    s = &A.kit.s[A.sel];
    if (d) {
        A.sel += d;
        sel_clamp();
        return;
    }
    if (ui_pressed(e, K_PLAY)) engine_trigger(A.sel, 110, 0);
    if (ui_pressed(e, K_F1) && s->file[0]) {
        char l[24];
        snprintf(l, sizeof l, "%02d %.17s", A.sel + 1, s->smp ? s->smp->name : s->file);
        if (ui_confirm("Remove sample", l, "(file is kept)"))
            app_set_slot(A.sel, "");
    }
    if (ui_pressed(e, K_F4)) {             /* put or replace the selected sample */
        char f[DM_PATH_MAX];
        if (browser_pick(s->file[0] ? "Replace sample" : "Add sample", f, sizeof f))
            app_set_slot(A.sel, f);
    }
    if (ui_pressed(e, K_F3)) project_menu();
    if (ui_pressed(e, K_F2) && s->file[0]) sample_settings();
}

/* ---------------------------------------------------------------- */
/* WAV details.  slot = kit sample (F4 switches it between RAM and
 * stream), -1 = a file in the browser. */
static void sample_info(const char *file, int slot)
{
    char path[DM_PATH_MAX + 24], b[24];
    struct wav_info wi;
    struct panel_event e;
    dmfile *f;
    int r = -1;
    uint32_t size = 0;
    dm_strlcpy(path, file, sizeof path);    /* absolute */
    f = dmf_open(path, DMF_READ);
    if (f) { r = wav_read_info(f, &wi); size = dmf_size(f); dmf_close(f); }
    for (;;) {
        const struct kit_slot *ks = slot >= 0 ? &A.kit.s[slot] : 0;
        const struct sample *s = ks ? ks->smp : 0;
        gfx_clear();
        {
            const char *n = strrchr(file, '/');
            ui_title(n ? n + 1 : file);
        }
        if (!f) gfx_printf(0, 2, "File not found");
        else if (r) gfx_printf(0, 2, "%s", wav_error(r));
        else {
            uint32_t need = wi.frames * (wi.channels > 1 ? 4 : 2);
            gfx_printf(0, 1, "%s %u bit, %s", wi.is_float ? "Float" : "PCM", wi.bits,
                       wi.channels == 1 ? "mono" : wi.channels == 2 ? "stereo" : "multi");
            fmt_secs(b, sizeof b, wi.frames, wi.rate);
            gfx_printf(0, 2, "%u Hz  %s", (unsigned)wi.rate, b);
            gfx_printf(0, 3, "%u frames", (unsigned)wi.frames);
            gfx_printf(0, 4, "File %uK RAM %uK", (unsigned)(size / 1024), (unsigned)(need / 1024));
            if (wi.has_loop)
                gfx_printf(0, 5, "Loop %u-%u", (unsigned)wi.loop_start, (unsigned)wi.loop_end);
            if (s && s->sf)
                gfx_printf(0, 6, "Stream, head %uK", (unsigned)(smp_mem(s) / 1024));
            else if (s)
                gfx_printf(0, 6, "RAM %uK%s", (unsigned)(smp_mem(s) / 1024),
                           ks->stream ? " (fits head)" : "");
            else
                gfx_printf(0, 6, need > (uint32_t)dm_ram_limit_kb * 1024 ? "Loads: stream (>%uK)"
                                                                         : "Loads: RAM (<=%uK)",
                           (unsigned)dm_ram_limit_kb);
        }
        gfx_softkeys("BACK", "", "", ks && ks->file[0] ? (ks->stream == 1 ? "RAM" : "STRM") : "");
        lcd_flush();
        if (!sys_get_event(&e, 1000) || e.type != EV_PRESS || e.code == K_POWER || e.code >= K_REC1)
            continue;
        if (e.code == K_F4 && ks && ks->file[0]) {           /* RAM <-> stream */
            app_set_stream(slot, ks->stream != 1);
            continue;
        }
        return;
    }
}

/* ---------------------------------------------------------------- */
/* browser: folders and WAV files, sorted, details of the selected one.
 * F3 / PLAY hear the selected WAV before picking it (STOP or moving stops
 * it), F4 picks; PLAY on a folder opens it. */
#define BR_MAX 500
static struct br_ent { char name[128]; uint32_t size; uint8_t dir; } br[BR_MAX];
static int br_n;
static char br_cwd[DM_PATH_MAX] = DM_LIB_ROOT;
static char br_info[TEXT_COLS + 1];
static int br_info_for = -1;

static int is_wav(const char *n)
{
    const char *d = strrchr(n, '.');
    return d && (d[1] | 32) == 'w' && (d[2] | 32) == 'a' && (d[3] | 32) == 'v' && !d[4];
}

static int ci_cmp(const struct br_ent *a, const struct br_ent *b)
{
    const char *x = a->name, *y = b->name;
    if (a->dir != b->dir) return b->dir - a->dir;
    for (; *x && *y; x++, y++) {
        int p = *x | 32, q = *y | 32;
        if (p != q) return p - q;
    }
    return *x - *y;
}

static void br_load(void)
{
    dmdir *d;
    dm_dirent de;
    int i, j;
    br_n = 0;
    br_info_for = -1;
    d = dmd_open(br_cwd);
    if (!d) return;
    while (dmd_read(d, &de)) {
        if (!de.dir && !is_wav(de.name)) continue;
        if (strlen(de.name) >= sizeof br[0].name) { klog("browser: name too long %.30s", de.name); continue; }
        if (br_n == BR_MAX) { klog("browser: over %d entries in %.20s", BR_MAX, br_cwd); break; }
        strcpy(br[br_n].name, de.name);
        br[br_n].size = de.size;
        br[br_n].dir = (uint8_t)de.dir;
        br_n++;
    }
    dmd_close(d);
    for (i = 1; i < br_n; i++) {                       /* insertion sort */
        struct br_ent t = br[i];
        for (j = i; j > 0 && ci_cmp(&br[j - 1], &t) > 0; j--) br[j] = br[j - 1];
        br[j] = t;
    }
}

static void br_path(char *dst, size_t n, const char *name)
{
    snprintf(dst, n, "%s%s%s", br_cwd, strcmp(br_cwd, "/") ? "/" : "", name);
}

static void br_item(int i, char *b, void *ctx)
{
    (void)ctx;
    if (br[i].dir) snprintf(b, TEXT_COLS + 1, "%-16.16s <D>", br[i].name);
    else {
        char n[128];
        dm_basename_noext(n, br[i].name, sizeof n);
        snprintf(b, TEXT_COLS + 1, "%-15.15s%5uK", n, (unsigned)((br[i].size + 1023) / 1024));
    }
}

static void br_make_info(int i)
{
    char p[DM_PATH_MAX + 48], d[10];
    struct wav_info wi;
    dmfile *f;
    br_info_for = i;
    br_info[0] = 0;
    if (i < 0 || i >= br_n || br[i].dir) return;
    br_path(p, sizeof p, br[i].name);
    f = dmf_open(p, DMF_READ);
    if (!f) { strcpy(br_info, "cannot open"); return; }
    int r = wav_read_info(f, &wi);
    if (r) snprintf(br_info, sizeof br_info, "%.21s", wav_error(r));
    else {
        fmt_secs(d, sizeof d, wi.frames, wi.rate);
        snprintf(br_info, sizeof br_info, "%uk %u%s %s %s", (unsigned)(wi.rate / 1000), wi.bits,
                 wi.is_float ? "f" : "b", wi.channels == 1 ? "mono" : "st", d);
    }
    dmf_close(f);
}

/* Preview: the selected WAV plays as it is (own rate, default settings)
 * before it is picked.  Its own engine slot (ENG_PREVIEW, not in the kit);
 * the file is opened as head + stream, so a long one takes little RAM. */
static struct kit_slot pv;

static void pv_stop(void)
{
    if (!pv.smp) return;
    engine_preview(0);                    /* its voice is gone after this */
    smp_put(pv.smp, 1);
    pv.smp = 0;
}

static void pv_play(const char *path)
{
    const char *err = "";
    if (pv.smp && strcmp(pv.smp->path, path)) pv_stop();
    if (!pv.smp) {
        memset(&pv, 0, sizeof pv);
        sound_defaults(&pv.p);
        pv.p.release = 0;
        pv.stream = 1;
        pv.smp = smp_get(path, 1, &err);
        if (!pv.smp) { snprintf(br_info, sizeof br_info, "%.21s", err); return; }
    }
    engine_preview(&pv);                  /* stops what it was playing */
    engine_trigger(ENG_PREVIEW, 110, 0);
}

int browser_pick(const char *title, char *out, size_t n)
{
    int r = browser_pick2(title, out, n);
    pv_stop();
    return r;
}

static int browser_pick2(const char *title, char *out, size_t n)
{
    struct ui_list l;
    struct panel_event e;
    int d;
    /* where it was left last time ("/" has no f_stat entry: always there) */
    if (strcmp(br_cwd, "/") && dm_exists(br_cwd) != 2)
        strcpy(br_cwd, dm_exists(DM_LIB_ROOT) == 2 ? DM_LIB_ROOT : "/");
    br_load();
    ui_list_init(&l, br_n, 5);
    for (;;) {
        if (br_info_for != l.sel) br_make_info(l.sel);
        gfx_clear();
        ui_title(br_cwd);
        if (!br_n) gfx_printf(0, 2, "(no WAVs or folders)");
        ui_list_draw(&l, 1, br_item, 0);
        gfx_printf(0, 6, "%s", br_info);
        gfx_softkeys("UP", "INFO", "PLAY", "PICK");
        lcd_flush();
        while (!sys_get_event(&e, 1000))
            ;
        if ((d = ui_nav_delta(&e))) { pv_stop(); ui_list_move(&l, d); continue; }
        if (ui_pressed(&e, K_STOP)) {      /* stops the preview; again: leave */
            if (pv.smp) { pv_stop(); continue; }
            return 0;
        }
        if (ui_pressed(&e, K_HOME)) return 0;
        if (ui_pressed(&e, K_MENU)) { pv_stop(); app_sys_menu(); return 0; }   /* the card may have changed */
        if (ui_pressed(&e, K_F1)) {                        /* parent folder, or leave */
            char *p = strrchr(br_cwd, '/');
            pv_stop();
            if (!strcmp(br_cwd, "/") || !p) return 0;
            if (p == br_cwd) p[1] = 0; else *p = 0;
            br_load();
            ui_list_init(&l, br_n, 5);
            continue;
        }
        if (!br_n) continue;
        if (ui_pressed(&e, K_F2) && !br[l.sel].dir) {
            char p[DM_PATH_MAX + 48];
            br_path(p, sizeof p, br[l.sel].name);
            sample_info(p, -1);
        }
        if ((ui_pressed(&e, K_F3) || ui_pressed(&e, K_PLAY)) && !br[l.sel].dir) {   /* preview */
            char p[DM_PATH_MAX + 48];
            br_path(p, sizeof p, br[l.sel].name);
            if (strlen(p) < DM_PATH_MAX) pv_play(p);
            continue;
        }
        if (ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY)) {
            char p[DM_PATH_MAX + 48];
            br_path(p, sizeof p, br[l.sel].name);
            pv_stop();
            if (br[l.sel].dir) {
                if (strlen(p) < sizeof br_cwd) { strcpy(br_cwd, p); br_load(); ui_list_init(&l, br_n, 5); }
                else { klog("browser: path too long %s", br[l.sel].name); ui_message("Path too long", br[l.sel].name, 0); }
                continue;
            }
            if (strlen(p) >= DM_PATH_MAX) { klog("browser: path too long %s", br[l.sel].name); ui_message("Path too long", br[l.sel].name, 0); continue; }
            dm_strlcpy(out, p, n);                         /* absolute; app_set_slot copies it */
            return 1;
        }
    }
}
