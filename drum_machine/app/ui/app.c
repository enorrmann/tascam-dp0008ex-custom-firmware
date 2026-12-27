/*
 * Drum machine application, device side: start-up, the main loop, the
 * controls shared by every screen (REC1-8 pads, faders, MASTER, LEDs,
 * MENU / HOME) and the glue between the UI and the core.
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "audio.h"
#include "mempool.h"
#include "patfile.h"
#include "bgcopy.h"
#include "wavetable.h"
#include "freeze.h"
#include "dspfx.h"

const char app_name[] = "DrumMachine " APP_VERSION;
struct app A;
volatile uint32_t app_events, app_draws;   /* counters for the CPU log */
volatile uint32_t app_draw_us, app_ctl_us, app_save_us;   /* time: redraws (incl. LCD), controls, autosave */
volatile uint8_t app_where;                /* 0 home, 1 tracker, 2 sample settings */

static uint8_t pot_last[DM_TRACKS][3], master_last;   /* VOL, PAN, REVERB (= FX send) */
static int rev_last = -1;                  /* kit sample of the last REVERB knob moved (ASSIGN) */

/* brief notice over any screen (drawn by lcd_flush through the overlay hook) */
#define NOTICE_MS 1200
static char notice_txt[TEXT_COLS + 1];
static uint32_t notice_until;

static void notice_draw(void)
{
    int w;
    if (!notice_until) return;
    if ((int32_t)(uptime_ms() - notice_until) >= 0) { notice_until = 0; return; }
    w = (int)strlen(notice_txt) * FONT_W;
    gfx_fill(0, 20, LCD_W, 20, 0);
    gfx_rect(0, 20, LCD_W, 20);
    gfx_text((LCD_W - w) / 2, 26, notice_txt);
}

void app_notice(const char *s)
{
    dm_strlcpy(notice_txt, s, sizeof notice_txt);
    notice_until = uptime_ms() + NOTICE_MS;
    if (!notice_until) notice_until = 1;
    A.dirty = 1;
}

/* ASSIGN: the last REVERB knob moved now drives the next target of its
 * sample: Rev send -> Dly send -> both -> filter cutoff -> Rev send */
static void rev_knob_assign(void)
{
    char t[TEXT_COLS + 1];
    struct sound_params *p;
    if (rev_last < 0 || rev_last >= A.kit.size) {
        app_notice("Move a REVERB knob");
        return;
    }
    p = &A.kit.s[rev_last].p;
    static const char *const nm[RK_COUNT] = { "Rev send", "Dly send", "Rev+Dly", "Cutoff" };
    p->rev_knob = (uint8_t)((p->rev_knob + 1) % RK_COUNT);
    app_mark_kit();
    snprintf(t, sizeof t, "REV %d -> %s%s", rev_last % DM_PADS + 1, nm[p->rev_knob],
             p->rev_knob != RK_CUT ? "" : p->freeze ? " (frz)" : p->filter == FT_OFF ? " (off)" : "");
    app_notice(t);
    klog("sample %02d: REVERB knob -> %s", rev_last + 1, nm[p->rev_knob]);
}
static uint32_t led_until[DM_TRACKS];

static int render_cb(int32_t *lr, int32_t *send, uint32_t frames, void *ctx)
{
    (void)ctx;
    return engine_render_send(lr, send, frames);   /* (k2.1) 0: silence (audio.h) */
}

void fmt_secs(char *b, size_t n, uint32_t frames, uint32_t rate)
{
    uint32_t cs = rate ? frames / (rate / 100) : 0;
    snprintf(b, n, "%u.%02us", (unsigned)(cs / 100), (unsigned)(cs % 100));
}

void app_kit_path(char *dst, size_t n, const char *kitname)
{
    char sub[DM_NAME_MAX + 16];
    snprintf(sub, sizeof sub, "KITS/%s" KIT_EXT, kitname);
    project_dir(dst, n, A.proj.name, sub);
}

/* absolute path of a project-relative sample file */
void app_sample_path(char *dst, size_t n, const char *rel)
{
    project_dir(dst, n, A.proj.name, rel);
}

/* Put a sample into a slot (or clear it), replacing what was there.  src =
 * absolute path of the WAV picked in the browser.  The kit names its place
 * in the project's SAMPLES folder at once (same name + size there = that
 * file); the sample is loaded from where it is now and, if it is not in
 * the project yet, copied there by the background task (bgcopy.c).  The
 * engine lets go of the old sample first.  When memory is short the old
 * sample is dropped before loading the new one (and comes back if that
 * fails). */
void app_set_slot(int i, const char *src)
{
    struct kit_slot *ks = &A.kit.s[i];
    struct sample *old = ks->smp, *nw = 0;
    const char *err = "";
    char rel[DM_PATH_MAX] = "", file[DM_PATH_MAX];
    int copy = 0, ostream = ks->stream, stream = 0;
    if (src[0]) {
        if (bg_pending_src(src, rel, sizeof rel)) {
            dm_strlcpy(file, src, sizeof file);            /* already on its way */
        } else if (project_plan_sample(A.proj.name, src, rel, sizeof rel, &copy, bg_taken)) {
            ui_message("Cannot add", src, "to the project");
            return;
        } else if (copy) {
            dm_strlcpy(file, src, sizeof file);            /* load the original now */
        } else {
            app_sample_path(file, sizeof file, rel);
        }
        stream = PM_RAM_ONLY(ks->p.mode) ? 0 : stream_by_size(file);   /* the size decides, the user may change it */
        nw = smp_get(file, stream, &err);
        if (!nw && old) {
            engine_kill_sample(old);
            ks->smp = 0;
            smp_put(old, ostream);
            old = 0;
            nw = smp_get(file, stream, &err);
            if (!nw) {
                const char *e2;
                char op[DM_PATH_MAX];
                app_sample_path(op, sizeof op, ks->file);
                ks->smp = ks->file[0] ? smp_get(op, ostream, &e2) : 0;
                ui_message("Could not load", file, err);
                return;
            }
        } else if (!nw) {
            ui_message("Could not load", file, err);
            return;
        }
    }
    if (old) {
        engine_kill_sample(old);
        ks->smp = 0;
        smp_put(old, ostream);
    }
    if (copy) {
        char dst[DM_PATH_MAX];
        app_sample_path(dst, sizeof dst, rel);
        if (bg_copy(src, dst, rel)) {                     /* queue full: copy now */
            bg_wait();
            int conv = dm_import_needed(src, 0);
            if (dm_import_into(src, dst, 1, 0)) ui_message("Copy failed", rel, "assign it again");
            else {
                smp_rename(src, dst);
                if (conv) { ks->smp = nw; app_sample_converted(dst); }
            }
        }
    }
    dm_strlcpy(ks->file, rel, sizeof ks->file);
    ks->start = ks->end = ks->loop_start = ks->loop_end = 0;
    ks->stream = (uint8_t)(src[0] ? stream : 2);
    ks->smp = nw;
    if (nw && nw->wt_frame) {             /* wavetable file (clm chunk): wave mode, whole in RAM */
        ks->p.mode = PM_WAVE;
        if (ks->stream == 1) app_set_stream(i, 0);
    }
    app_mark_kit();
}

/* RAM / stream of kit sample i (the user's choice); 0 = ok */
int app_set_stream(int i, int on)
{
    struct kit_slot *ks = &A.kit.s[i];
    struct sample *s = ks->smp, *nw;
    const char *err = "";
    on = on != 0;
    if (ks->stream == on) return 0;
    if (!s) { ks->stream = (uint8_t)on; return 0; }   /* file missing: only the setting */
    if (!on) {                            /* whole: load it before letting go of the head */
        nw = smp_get(s->path, 0, &err);
        if (!nw) { ui_message("Cannot load whole", s->name, err); return -1; }
        ks->stream = 0;
        smp_put(s, 1);
    } else {
        nw = smp_get(s->path, 1, &err);   /* same sample, one more reference */
        if (!nw) { ui_message("Cannot stream", s->name, err); return -1; }
        ks->stream = 1;
        smp_put(s, 0);                    /* last RAM user gone: back to the head */
    }
    ks->smp = nw;
    app_mark_kit();
    klog("smp %02d %s: %s %uK", i + 1, s->name, on ? "stream" : "RAM", (unsigned)(smp_mem(nw) / 1024));
    return 0;
}

/* ---------------------------------------------------------------- */
/* project: kit + patterns on the card, saved by themselves */
static uint32_t kit_saved, pat_saved;     /* hashes of what is on the card */
/* Edits mark the kit / pattern as changed when they happen; the autosave
 * writes AUTOSAVE_MS after the first unsaved change (1.20: hashing the
 * 37 KB kit every 400 ms cost ~2-3 % CPU).  Saves on request, before the
 * system menu, power off and project / pattern operations still compare
 * hashes, so a change no mark caught is saved there too. */
static uint8_t kit_mark, pat_mark;
static uint32_t dirty_at;

void app_mark_kit(void)
{
    engine_params_changed();              /* voices follow volume / pan */
    if (!kit_mark && !pat_mark) dirty_at = uptime_ms();
    kit_mark = 1;
    A.kit_dirty = 1;
}

void app_mark_pattern(void)
{
    if (!kit_mark && !pat_mark) dirty_at = uptime_ms();
    pat_mark = 1;
    A.kit_dirty = 1;
}

/* size + stamp of the files as we last wrote / read them: after USB mode a
 * file that still has them was not touched by the PC */
struct fsig { uint32_t size, stamp; int ok; };
static struct fsig kit_sig, pat_sig;

static void sig_take(struct fsig *g, const char *path)
{
    g->ok = dm_stat(path, &g->size, &g->stamp) == 0;
}

static int sig_same(const struct fsig *g, const char *path, int *exists)
{
    struct fsig now;
    sig_take(&now, path);
    *exists = now.ok;
    return g->ok && now.ok && now.size == g->size && now.stamp == g->stamp;
}

static uint32_t fnv(const void *p, uint32_t n)
{
    const uint8_t *b = p;
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

static uint32_t kit_hash(void) { return fnv(&A.kit, sizeof A.kit); }
static uint32_t pat_hash(void) { return fnv(tracker_song(), sizeof(struct trk_song)); }

static void mark_saved(void)
{
    kit_saved = kit_hash();
    pat_saved = pat_hash();
    kit_mark = pat_mark = 0;
    A.kit_dirty = 0;
}

void app_pattern_path(char *dst, size_t n, const char *name)
{
    char sub[DM_NAME_MAX + 16];
    snprintf(sub, sizeof sub, "PATTERNS/%s" PAT_EXT, name);
    project_dir(dst, n, A.proj.name, sub);
}

/* write whatever changed since the last save */
void app_save_now(void)
{
    char path[DM_PATH_MAX];
    uint32_t k, p;
    if (!sys_storage_ok() || !A.proj.name[0]) return;
    k = kit_hash();
    p = pat_hash();
    if (k != kit_saved) {
        app_kit_path(path, sizeof path, A.proj.kit);
        dm_strlcpy(A.kit.name, A.proj.kit, sizeof A.kit.name);
        if (kit_save(path, &A.kit) == 0) {
            kit_saved = kit_hash();
            sig_take(&kit_sig, path);
            klog("kit saved %uB", (unsigned)kit_sig.size);
        } else klog("kit: SAVE ERROR");
    }
    if (p != pat_saved) {
        app_pattern_path(path, sizeof path, A.proj.pattern);
        if (trkpat_save(path, tracker_song()) == 0) {
            pat_saved = p;
            sig_take(&pat_sig, path);
            klog("pattern saved %uB", (unsigned)pat_sig.size);
        } else klog("pattern: SAVE ERROR");
    }
    kit_mark = kit_saved != kit_hash();   /* a failed write stays marked */
    pat_mark = pat_saved != pat_hash();
    if (kit_mark || pat_mark) dirty_at = uptime_ms();
    A.kit_dirty = kit_mark || pat_mark;
}

/* write everything now, changed or not; 0 = ok */
int app_save_all(void)
{
    int err = 0;
    if (!sys_storage_ok() || !A.proj.name[0]) return -1;
    kit_saved = ~kit_hash();
    pat_saved = ~pat_hash();
    app_save_now();
    if (kit_saved != kit_hash()) err |= 1;
    if (pat_saved != pat_hash()) err |= 2;
    if (project_save(&A.proj)) err |= 4;
    set_last_project(A.proj.name);
    klog("save all: %s (%d)", err ? "ERROR" : "ok", err);
    return err;
}

/* main loop: save AUTOSAVE_MS after the first unsaved change */
static void autosave_poll(void)
{
    if ((kit_mark || pat_mark) && sys_storage_ok() && uptime_ms() - dirty_at >= AUTOSAVE_MS) {
        klog("autosave");
        app_save_now();
    }
}

/* the pattern in memory is not to be saved (its file was deleted) */
void app_pattern_discard(void)
{
    pat_saved = pat_hash();
    pat_mark = 0;
    A.kit_dirty = kit_mark;
}

/* before power off: copies finished, project saved */
static void app_power_off(void)
{
    bg_wait();
    app_save_now();
    cpulog_flush();
    fs_log_append("/KERNEL.LOG");
    sstream_hold(1);
}

/* the system menu may take the card away (USB): copies done, saved first */
void app_sys_menu(void)
{
    bg_wait();
    app_save_now();
    klog("menu: proj %s kit %s", A.proj.name, A.proj.kit);
    klog("menu: pattern %s", A.proj.pattern);
    app_log_streams();
    cpulog_flush();                       /* the card may go to the PC */
    fs_log_append("/KERNEL.LOG");         /* boot results (prefetch, SDRAM, ...) too */
    sstream_hold(1);                      /* no stream reads while the card may go to the PC */
    sys_menu();
    sstream_hold(0);
}

/* MENU key: Project / System.  BACK (or MENU again) closes it; without the
 * card only the system menu makes sense. */
void app_main_menu(void)
{
    static const char *const items[] = { "Project", "System" };
    int sel = 0;
    if (!sys_storage_ok()) { app_sys_menu(); return; }
    for (;;) {
        sel = ui_menu_k("Menu", items, 2, sel, K_MENU);
        if (sel < 0) return;
        if (sel == 0) project_menu();
        else app_sys_menu();
        if (!sys_storage_ok()) return;   /* the card went to the PC */
    }
}

void app_log_streams(void)
{
    klog("strm n%d pk%u r%u %uK", smp_streamed(), ss_stats.peak, (unsigned)ss_stats.reads,
         (unsigned)ss_stats.kbytes);
    klog("strm und%u busy%u err%u max%uus", (unsigned)ss_stats.underruns, (unsigned)ss_stats.busy,
         (unsigned)ss_stats.errors, (unsigned)ss_stats.max_us);
}

/* current pattern <- file (empty if there is none; the file is made) */
void app_open_pattern(const char *name)
{
    static struct trk_song tmp;
    char path[DM_PATH_MAX];
    app_save_now();
    dm_strlcpy(A.proj.pattern, name, sizeof A.proj.pattern);
    app_pattern_path(path, sizeof path, name);
    if (trkpat_load(path, &tmp)) {
        trk_song_init(&tmp);
        if (dm_exists(path)) klog("pattern %s: unreadable", name);   /* never written over */
        else trkpat_save(path, &tmp);
    }
    *tracker_song() = tmp;
    sig_take(&pat_sig, path);
    pat_saved = pat_hash();
    pat_mark = 0;
    A.kit_dirty = kit_mark;
    project_save(&A.proj);
}

void app_open_project(const char *name)
{
    char path[DM_PATH_MAX], miss[DM_PATH_MAX], pdir[DM_PATH_MAX];
    int r;
    if (!sys_storage_ok())
        return;
    if (project_create(name)) {
        ui_message("Project", "could not create", name);
        if (strcmp(name, "DEFAULT")) { app_open_project("DEFAULT"); }
        return;
    }
    project_load(name, &A.proj);
    set_last_project(name);
    project_dir(pdir, sizeof pdir, name, 0);
    klog("project %s", name);
    engine_set_master(A.proj.master);
    engine_set_env(A.proj.env);
    app_fx_apply();
    app_kit_path(path, sizeof path, A.proj.kit);
    if (kit_load(path, &A.kit) == 0) {
        r = kit_resolve(&A.kit, pdir, miss, sizeof miss);
        klog("kit %s: %d missing", A.kit.name, r);
        if (r) {
            char l[24];
            snprintf(l, sizeof l, "%d sample(s) missing:", r);
            ui_message("Kit loaded", l, miss);
        }
    } else {
        kit_defaults(&A.kit, A.proj.kit);
        if (dm_exists(path)) klog("kit %s: unreadable", A.proj.kit);  /* never written over */
        else kit_save(path, &A.kit);
    }
    sig_take(&kit_sig, path);
    mark_saved();                         /* nothing to save from before */
    app_open_pattern(A.proj.pattern);
    mark_saved();
    A.sel = A.bank = 0;
}

/* saves, then drops the samples (the project stays named in A.proj) */
void app_close_project(void)
{
    bg_wait();
    app_save_now();
    tracker_stop();
    engine_kill_all();
    kit_release(&A.kit);
    kit_defaults(&A.kit, "Kit 1");
    mark_saved();
}

/* back from USB mode: the kit and pattern in memory stay, unless the PC
 * changed their files (then those are read); the samples are loaded again
 * (the PC may have replaced them).  Logged to /KERNEL.LOG. */
static void storage_back(void)
{
    static struct kit tmpk;
    static struct trk_song tmps;
    char path[DM_PATH_MAX], miss[DM_PATH_MAX], pdir[DM_PATH_MAX];
    int ex, r, kit_rw = kit_hash() != kit_saved, pat_rw = 0;
    struct fsig now;

    project_dir(pdir, sizeof pdir, A.proj.name, 0);
    app_kit_path(path, sizeof path, A.proj.kit);
    sig_take(&now, path);
    klog("kit SD %d %uB %x", now.ok, (unsigned)now.size, (unsigned)now.stamp);
    klog("kit ant %d %uB %x", kit_sig.ok, (unsigned)kit_sig.size, (unsigned)kit_sig.stamp);
    if (sig_same(&kit_sig, path, &ex)) {
        klog("USB back: kit unchanged");
        kit_release(&A.kit);
    } else if (ex && kit_load(path, &tmpk) == 0) {
        klog("USB back: kit changed on PC, read");
        kit_release(&A.kit);
        A.kit = tmpk;
    } else {
        klog("USB back: kit %s on SD, memory kept", ex ? "unreadable" : "missing");
        kit_release(&A.kit);
        kit_rw = 1;                       /* write it again */
    }
    r = kit_resolve(&A.kit, pdir, miss, sizeof miss);
    klog("kit: %d sample(s) missing", r);
    app_pattern_path(path, sizeof path, A.proj.pattern);
    sig_take(&now, path);
    klog("pat SD %d %uB %x", now.ok, (unsigned)now.size, (unsigned)now.stamp);
    klog("pat ant %d %uB %x", pat_sig.ok, (unsigned)pat_sig.size, (unsigned)pat_sig.stamp);
    if (sig_same(&pat_sig, path, &ex)) {
        klog("USB back: pattern unchanged");
    } else if (ex && trkpat_load(path, &tmps) == 0) {
        klog("USB back: pattern changed on PC, read");
        *tracker_song() = tmps;
        pat_saved = pat_hash();
        sig_take(&pat_sig, path);
    } else {
        klog("USB back: pattern %s on SD, memory kept", ex ? "unreadable" : "missing");
        pat_rw = 1;
    }
    kit_saved = kit_hash();               /* new sample pointers are not a change */
    kit_mark = pat_mark = 0;
    if (kit_rw) kit_saved = ~kit_saved;
    if (pat_rw) pat_saved = ~pat_hash();
    if (kit_rw || pat_rw) app_save_now();
    app_kit_path(path, sizeof path, A.proj.kit);
    sig_take(&kit_sig, path);
    A.kit_dirty = 0;
    fs_log_append("/KERNEL.LOG");
    if (r) {
        char l[24];
        snprintf(l, sizeof l, "%d sample(s) missing:", r);
        ui_message("Kit", l, miss);
    }
}

static void open_project(void)
{
    char name[DM_NAME_MAX];
    char path[DM_PATH_MAX];
    if (!sys_storage_ok())
        return;
    if (last_project(name, sizeof name)) strcpy(name, "DEFAULT");
    engine_set_poly(dm_poly);                  /* drums.ini, read by last_project */
    project_dir(path, sizeof path, name, 0);
    if (dm_exists(path) != 2) strcpy(name, "DEFAULT");
    app_open_project(name);
}

/* ---------------------------------------------------------------- */
static void controls_poll(void)
{
    int t;
    uint8_t m = panel_master();
    struct engine_meters me;
    if (m != master_last) {
        master_last = m;
        engine_set_master(m);
    }
    for (t = 0; t < DM_PADS; t++) {             /* fader / PAN / REVERB n = sample of pad n in the bank */
        uint8_t v = panel_pot(t, POT_VOL), p = panel_pot(t, POT_PAN), r = panel_pot(t, POT_REV);
        int i = A.bank * DM_PADS + t;
        struct sound_params *tp = &A.kit.s[i < DM_KIT_CAP ? i : 0].p;
        if (v != pot_last[t][0]) {               /* the kernel already filters noise */
            pot_last[t][0] = v;
            tp->vol = v;
            A.dirty = 1;
            app_mark_kit();
        }
        if (p != pot_last[t][1]) {
            pot_last[t][1] = p;
            tp->pan = p;
            A.dirty = 1;
            app_mark_kit();
        }
        if (r != pot_last[t][2]) {               /* REVERB knob: the sample's reverb or delay send (ASSIGN) */
            pot_last[t][2] = r;
            switch (tp->rev_knob) {
            case RK_DLY:  tp->send2 = r; break;
            case RK_BOTH: tp->send = tp->send2 = r; break;
            case RK_CUT:  if (!tp->freeze) tp->cutoff = r; break;   /* frozen: the knob does nothing */
            default:      tp->send = r; break;
            }
            rev_last = i < DM_KIT_CAP ? i : 0;
            A.dirty = 1;
            app_mark_kit();
        }
    }
    /* LEDs: the selected sample's pad on (if it is in the bank), a trigger
     * flashes its pad position off briefly */
    engine_meters(&me);
    if (me.shed) {
        app_notice("CPU full: voice cut");
        klog("cpu guard: %u voice(s) cut", (unsigned)me.shed);
    }
    for (t = 0; t < DM_PADS; t++) {
        int on = A.sel == A.bank * DM_PADS + t;
        if (me.trig & (1 << t))
            led_until[t] = uptime_ms() + 70;
        if (led_until[t] && (int32_t)(uptime_ms() - led_until[t]) < 0)
            led_set(LED_REC1 + t, on ? LED_OFF : LED_ON);
        else {
            led_until[t] = 0;
            led_set(LED_REC1 + t, on ? LED_ON : LED_OFF);
        }
    }
}

/* system menu: "Import 16-bit" on / off (drums.ini import_16bit) */
static const char *const imp_name[3] = { "OFF", "STEREO", "MONO" };

static void import16_label(char *b, int n)
{
    snprintf(b, (size_t)n, "Import 16-bit: %s", imp_name[dm_import_16 % 3]);
}

/* pick OFF / STEREO / MONO */
static void import16_toggle(void)
{
    static const char *const opt[3] = {
        "OFF: copy as is", "STEREO: 16-bit", "MONO: 16-bit mono",
    };
    int i = ui_menu("Import 16-bit", opt, 3, dm_import_16 % 3);
    if (i < 0) return;
    set_import_16(i);
    klog("import 16-bit %s", imp_name[i]);
}

/* system menu: "Polyphony: N" (drums.ini polyphony) */
static void poly_label(char *b, int n)
{
    snprintf(b, (size_t)n, "Polyphony: %d", dm_poly);
}

static void poly_pick(void)
{
    static const char *const opt[] = { "1", "2", "4", "6", "8", "10", "12", "14", "16", "18", "20" };
    static const uint8_t val[] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20 };
    int i, sel = 0, n = (int)(sizeof val / sizeof val[0]);
    for (i = 0; i < n; i++)
        if (val[i] <= dm_poly) sel = i;
    i = ui_menu("Polyphony (voices)", opt, n, sel);
    if (i < 0) return;
    set_poly(val[i]);
    engine_set_poly(dm_poly);
    klog("polyphony %d", dm_poly);
}

/* system menu: "Env: ON/OFF" (test: the cost of the envelopes) */
static void env_label(char *b, int n)
{
    snprintf(b, (size_t)n, "Env: %s", engine_env_on() ? "ON" : "OFF");
}

/* saved with the project (project.ini env); for new notes */
static void env_toggle(void)
{
    A.proj.env = (uint8_t)!engine_env_on();
    engine_set_env(A.proj.env);
    if (A.proj.name[0]) project_save(&A.proj);
    klog("env %s", engine_env_on() ? "on" : "off");
}

/* system menu: "Resample imported": the project's samples through the same
 * conversion as new ones (44.1 kHz always, bits / channels as Import
 * 16-bit says), in place.  Positions in the kit (region, loop) follow a
 * rate change.  Playback stops; the samples are loaded again after. */
static void resample_label(char *b, int n)
{
    snprintf(b, (size_t)n, "Resample imported");
}

static int same_ci(const char *x, const char *y)
{
    for (; *x && *y; x++, y++)
        if ((*x | 32) != (*y | 32)) return 0;
    return *x == *y;
}

static uint32_t scale_pos(uint32_t v, uint32_t from)
{
    uint32_t q = v / from, r = v % from;           /* v * 44100 / from, no overflow */
    return q * 44100 + r * 44100 / from;
}

/* a sample in use was converted on import (bgcopy): load the new file;
 * kit positions follow the rate change */
void app_sample_converted(const char *path)
{
    uint32_t old = 0;
    struct sample *s = smp_reload(path, &old);
    int k;
    if (!s) return;
    if (old && old != s->rate)
        for (k = 0; k < DM_KIT_CAP; k++) {
            struct kit_slot *ks = &A.kit.s[k];
            if (ks->smp != s) continue;
            ks->start = scale_pos(ks->start, old);
            ks->end = scale_pos(ks->end, old);
            ks->loop_start = scale_pos(ks->loop_start, old);
            ks->loop_end = scale_pos(ks->loop_end, old);
            app_mark_kit();
        }
    A.dirty = 1;
}

void app_resample_imported(void)
{
    static char names[200][128];          /* full file names (dm_list cuts at DM_NAME_MAX) */
    char dir[DM_PATH_MAX], path[DM_PATH_MAX + 128], pdir[DM_PATH_MAX], miss[DM_PATH_MAX];
    dmdir *d;
    dm_dirent de;
    char l1[24], l2[24];
    int n, i, k, todo = 0, frag = 0, ok = 0, defr = 0, bad = 0;
    uint32_t rate;
    if (!sys_storage_ok() || !A.proj.name[0]) return;
    project_dir(dir, sizeof dir, A.proj.name, "SAMPLES");
    n = 0;
    d = dmd_open(dir);
    while (d && n < 200 && dmd_read(d, &de)) {
        const char *x = strrchr(de.name, '.');
        if (de.dir || !x || !same_ci(x, ".wav")) continue;
        if (strlen(de.name) >= sizeof names[0]) { klog("resample: name too long %.20s", de.name); continue; }
        strcpy(names[n++], de.name);
    }
    if (d) dmd_close(d);
    for (i = 0; i < n; i++) {
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        if (dm_import_needed(path, 0)) todo++;
        else if (dm_fragments(path) > 1) frag++;      /* scattered on the card: rewritten in one run */
    }
    snprintf(l2, sizeof l2, "44.1k, %s", dm_import_16 == 2 ? "16-bit mono" : dm_import_16 ? "16-bit" : "bits kept");
    if (!todo && !frag) { ui_message("Resample imported", "Nothing to do", l2); return; }
    snprintf(l1, sizeof l1, "Convert %d, defrag %d?", todo, frag);
    if (!ui_confirm("Resample imported", l1, l2)) return;
    bg_wait();
    app_save_now();
    tracker_stop();
    engine_kill_all();
    kit_release(&A.kit);
    for (i = 0; i < n; i++) {
        char rel[DM_PATH_MAX];
        int r;
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        rate = 44100;
        dm_import_needed(path, &rate);
        r = dm_reimport(path, 1);
        if (!r) continue;
        klog("resample %.12s %s %u io%u", names[i], r == 2 ? "defrag" : r > 0 ? "ok" : "ERR",
             (unsigned)dm_conv_ms, (unsigned)dm_conv_io_ms);
        if (r < 0) { bad++; continue; }
        if (r == 2) { defr++; continue; }
        ok++;
        if (rate == 44100) continue;
        snprintf(rel, sizeof rel, "SAMPLES/%s", names[i]);
        for (k = 0; k < DM_KIT_CAP; k++) {        /* kit positions to the new rate */
            struct kit_slot *ks = &A.kit.s[k];
            if (!ks->file[0] || !same_ci(ks->file, rel)) continue;
            ks->start = scale_pos(ks->start, rate);
            ks->end = scale_pos(ks->end, rate);
            ks->loop_start = scale_pos(ks->loop_start, rate);
            ks->loop_end = scale_pos(ks->loop_end, rate);
        }
    }
    project_dir(pdir, sizeof pdir, A.proj.name, 0);
    kit_resolve(&A.kit, pdir, miss, sizeof miss);
    app_mark_kit();
    app_save_now();
    fs_log_append("/KERNEL.LOG");
    snprintf(l1, sizeof l1, "%d converted, %d defrag", ok, defr);
    snprintf(l2, sizeof l2, bad ? "%d FAILED (see log)" : "", bad);
    ui_message("Resample imported", l1, l2);
}

/* modal screens call this while they wait: faders, LEDs, autosave, copies */
/* ---------------------------------------------------------------- */
/* Wavetable tables (wave slots with WT frames / WT mipmap): built here, in
 * the UI task, 400 ms after the settings stop changing; one per call. */
static struct { uint32_t key, since, failed; } wtp[DM_KIT_CAP];

static int wt_wanted(const struct kit_slot *ks, uint32_t *st, uint32_t *en, uint32_t *n, uint32_t *want, int *mip)
{
    const struct sample *s = ks->smp;
    if (!s || s->sf || !s->data || ks->p.mode != PM_WAVE || (!ks->p.wt_frames && !ks->p.wt_mip))
        return 0;
    wt_region(ks, st, en);
    *n = wt_frame_size(ks);
    *want = wt_want_frames(ks->p.wt_frames);
    *mip = ks->p.wt_mip;
    return *n >= 2;
}

static void wt_drop(struct kit_slot *ks)
{
    struct wtable *t = ks->wt;
    ks->wt = 0;                           /* new notes stop using it first */
    if (t) { engine_kill_table(t); wt_free(t); }
}

static void wt_poll(void)
{
    static uint32_t last;
    uint32_t now = uptime_ms(), st, en, n, want, key;
    int i, mip;
    if (now - last < 100) return;
    last = now;
    for (i = 0; i < DM_KIT_CAP; i++) {
        struct kit_slot *ks = &A.kit.s[i];
        struct wtable *t = ks->wt, *nt;
        const char *err;
        if (!wt_wanted(ks, &st, &en, &n, &want, &mip)) {
            if (t) wt_drop(ks);
            wtp[i].key = 0;
            continue;
        }
        if (t && t->smp == ks->smp && t->sdata == ks->smp->data && t->st == st && t->en == en &&
            t->n == n && t->want == want && t->mip == mip)
            continue;                     /* up to date */
        key = (uint32_t)(uintptr_t)ks->smp * 31u ^ (uint32_t)(uintptr_t)ks->smp->data;
        key = ((key * 31u + st) * 31u + en) * 31u + n;
        key = (key * 31u + want) * 2u + (uint32_t)mip + 1u;
        if (key != wtp[i].key) { wtp[i].key = key; wtp[i].since = now; continue; }
        if (now - wtp[i].since < 400 || key == wtp[i].failed) continue;
        nt = wt_build(ks->smp, st, en, n, want, mip, &err);
        klog("wt %02d %s: %s %uK", i + 1, ks->smp->name, nt ? "built" : err, nt ? (unsigned)(nt->bytes / 1024) : 0);
        if (!nt) wtp[i].failed = key;
        if (t) wt_drop(ks);
        ks->wt = nt;
        A.dirty = 1;
        return;
    }
}

/* ---------------------------------------------------------------- */
/* Freeze (freeze.h): a slot with freeze on gets its rendered copy here,
 * in the UI task.  Turning it on renders at once; a baked setting changed
 * while on renders again FZ_WAIT_MS after the last change (the old copy
 * plays until then; the render blocks the screen, so the wait leaves time
 * for several changes in a row); off drops the copy at once. */
#define FZ_WAIT_MS 1500
static struct { uint32_t key, since, failed, built; uint8_t file; } fzp[DM_KIT_CAP];

static void fz_path(char *dst, size_t n, int i)    /* the copy on the card */
{
    char sub[16];
    snprintf(sub, sizeof sub, "FROZEN/%02d.wav", i + 1);
    project_dir(dst, n, A.proj.name, sub);
}

static void fz_install(int i, struct sample *z, uint32_t key)
{
    struct kit_slot *ks = &A.kit.s[i];
    struct sample *old = ks->fz;
    ks->fz = z;                           /* new notes play the new copy */
    fz_free(old);
    fzp[i].built = key;
    fzp[i].failed = 0;
    A.dirty = 1;
}

int app_fz_state(int i)                    /* 0 off, 1 copy up to date, 2 pending, 3 failed */
{
    const struct kit_slot *ks = &A.kit.s[i];
    if (!ks->p.freeze) return 0;
    if (!fz_possible(ks)) return 3;
    if (!fzp[i].built) return 2;
    if (ks->fz && fzp[i].built == fz_key(ks, engine_env_on())) return 1;
    return fzp[i].failed && fzp[i].failed == fz_key(ks, engine_env_on()) ? 3 : 2;
}

/* render kit sample i with its settings now (not installed) */
static struct sample *fz_make(int i, const char *title, const char **err)
{
    struct kit_slot *ks = &A.kit.s[i];
    struct kit_slot tmp = *ks;
    struct sample *z, *whole = 0;
    uint32_t t0;
    gfx_clear();
    ui_title(title);
    gfx_printf(0, 3, "Rendering %02d...", i + 1);
    lcd_flush();
    if (ks->smp->sf) {                    /* streamed: whole in RAM while it renders */
        whole = smp_get(ks->smp->path, 0, err);
        if (!whole) return 0;
        tmp.smp = whole;
    }
    t0 = TEST_US();
    z = fz_build(&tmp, AUDIO_RATE, err);
    if (whole) smp_put(whole, 0);         /* back to head + stream */
    if (z) klog("freeze %02d %s: %uK %ums", i + 1, ks->smp->name, (unsigned)(fz_bytes(z) / 1024),
                (unsigned)((TEST_US() - t0) / 1000));
    return z;
}

static void fz_render(int i, uint32_t key)
{
    struct kit_slot *ks = &A.kit.s[i];
    struct sample *z;
    const char *err = "";
    z = fz_make(i, "Freeze", &err);
    if (!z) goto fail;
    key = fz_key(ks, engine_env_on());
    fz_install(i, z, key);
    if (sys_storage_ok() && A.proj.name[0]) {   /* kept in the project: next time it loads */
        char path[DM_PATH_MAX];
        project_dir(path, sizeof path, A.proj.name, "FROZEN");
        dm_mkdir(path);
        fz_path(path, sizeof path, i);
        if (fz_save(z, path, key)) klog("freeze %02d: SAVE ERROR", i + 1);
        else fzp[i].file = 1;
    }
    return;
fail:
    klog("freeze %02d: %s", i + 1, err);
    fzp[i].failed = key;
    ui_message("Freeze failed", ks->smp->name, err);
    A.dirty = 1;
}

/* Resample: kit sample src as its frozen copy sounds (that copy when it
 * is up to date, else rendered now the same way) becomes a new WAV in the
 * project's SAMPLES (<name>_rs.wav, _rs2, ...) and kit sample dst plays it
 * with the live settings of src (the rest neutral).  src is not touched.
 * 0 = done. */
int app_resample(int src, int dst)
{
    struct kit_slot *ks = &A.kit.s[src];
    struct sample *z;
    struct sound_params np;
    const char *err = "";
    char dir[DM_PATH_MAX], path[DM_PATH_MAX + 48], stem[DM_NAME_MAX];
    int own = 0, k;
    if (!sys_storage_ok() || !A.proj.name[0] || src == dst || dst < 0 || dst >= A.kit.size) return -1;
    if (!fz_possible(ks)) {
        ui_message("Resample", ks->p.chop >= 2 ? "not with chop" : "no sample", 0);
        return -1;
    }
    if (app_fz_state(src) == 1) z = ks->fz;   /* the freeze copy itself */
    else {
        z = fz_make(src, "Resample", &err);
        own = 1;
        if (!z) { ui_message("Resample failed", ks->smp->name, err); A.dirty = 1; return -1; }
    }
    dm_strlcpy(stem, ks->smp->name, sizeof stem);
    if (strlen(stem) > 16) stem[16] = 0;
    project_dir(dir, sizeof dir, A.proj.name, "SAMPLES");
    dm_mkdir(dir);
    for (k = 1; k < 1000; k++) {
        if (k == 1) snprintf(path, sizeof path, "%s/%s_rs.wav", dir, stem);
        else snprintf(path, sizeof path, "%s/%s_rs%d.wav", dir, stem, k);
        if (!dm_exists(path)) break;
    }
    fz_resample_params(ks, &np);
    if (k == 1000 || fz_save(z, path, 0)) {
        if (own) fz_free(z);
        ui_message("Resample failed", "cannot write", path);
        A.dirty = 1;
        return -1;
    }
    klog("resample %02d -> %02d %s %uK", src + 1, dst + 1, path, (unsigned)(fz_bytes(z) / 1024));
    if (own) fz_free(z);
    app_set_slot(dst, path);              /* in the project already: no copy */
    if (A.kit.s[dst].smp && !strcmp(A.kit.s[dst].smp->path, path)) {
        A.kit.s[dst].p = np;
        app_mark_kit();
        A.dirty = 1;
        return 0;
    }
    A.dirty = 1;
    return -1;
}

static void fz_poll(void)
{
    static uint32_t last;
    uint32_t now = uptime_ms(), key;
    int i;
    static char proj[DM_NAME_MAX];
    if (now - last < 50) return;
    last = now;
    if (strcmp(proj, A.proj.name)) {      /* another project (or renamed): its own files;
                                           * a copy in memory (rename) stays valid */
        dm_strlcpy(proj, A.proj.name, sizeof proj);
        for (i = 0; i < DM_KIT_CAP; i++) {
            fzp[i].file = A.kit.s[i].fz != 0;
            fzp[i].failed = fzp[i].key = 0;
        }
    }
    for (i = 0; i < DM_KIT_CAP; i++) {
        struct kit_slot *ks = &A.kit.s[i];
        if (!ks->p.freeze || !fz_possible(ks)) {
            if (ks->fz) {                 /* off: the sample plays as always */
                struct sample *z = ks->fz;
                ks->fz = 0;
                fz_free(z);
                klog("freeze %02d off", i + 1);
                A.dirty = 1;
            }
            if (!ks->p.freeze && fzp[i].file && sys_storage_ok()) {   /* turned off: its file goes too */
                char path[DM_PATH_MAX];
                fz_path(path, sizeof path, i);
                dm_remove(path);
                fzp[i].file = 0;
            }
            fzp[i].key = fzp[i].built = fzp[i].failed = 0;
            continue;
        }
        /* wave with a precalculated table: wait for it (it is in the key) */
        {
            uint32_t a, b, c, w; int m;
            if (!ks->wt && wt_wanted(ks, &a, &b, &c, &w, &m) && wtp[i].failed != wtp[i].key) continue;
        }
        key = fz_key(ks, engine_env_on());
        if (ks->fz && key == fzp[i].built) continue;     /* up to date */
        if (key == fzp[i].failed) continue;
        if (!ks->fz && sys_storage_ok() && A.proj.name[0]) {   /* saved copy with these settings */
            char path[DM_PATH_MAX];
            struct sample *z;
            fz_path(path, sizeof path, i);
            z = fz_load(path, key, ks->smp->name);
            fzp[i].file = fzp[i].file || dm_exists(path) == 1;
            if (z) {
                klog("freeze %02d: loaded %uK", i + 1, (unsigned)(fz_bytes(z) / 1024));
                fz_install(i, z, key);
                continue;
            }
        }
        if (key != fzp[i].key) {
            fzp[i].key = key;
            fzp[i].since = now;
            if (ks->fz) continue;         /* edits while frozen: wait for the last one */
        } else if (ks->fz && now - fzp[i].since < FZ_WAIT_MS) continue;
        fz_render(i, key);
        return;                           /* one per call */
    }
}

void app_idle(void)
{
    uint32_t t0 = TEST_US(), t1;
    controls_poll();
    t1 = TEST_US();
    app_ctl_us += t1 - t0;
    autosave_poll();
    app_save_us += TEST_US() - t1;
    bg_poll();
    wt_poll();
    fz_poll();
    dspfx_set_bpm(tracker_song()->bpm);   /* synced delay times follow the tempo */
}

/* REC1-8: play sample bank*8+n and select it; also called from the
 * system's audio test screen (sys_set_pad_handler). */
static void pad_play(const struct panel_event *e)
{
    int i = A.bank * DM_PADS + (e->code - K_REC1);
    if (e->type == EV_PRESS) {
        A.sel = i;
        engine_trigger(i, 110, 0);
        A.dirty = 1;
    } else if (e->type == EV_RELEASE) {
        engine_note_off(i);
    }
}

/* Keys that work the same on every screen; 1 = consumed. */
int app_common_event(const struct panel_event *e)
{
    if (e->type == EV_JOG)
        return 0;
    if (e->code >= K_REC1 && e->code <= K_REC8) {
        if (A.screen == SCR_TRACK) tracker_pad(e);     /* inserts the pad's sample */
        else pad_play(e);
        return 1;
    }
    if (e->type != EV_PRESS)
        return 0;
    if (e->code == K_MENU) {
        app_main_menu();
        A.dirty = 1;
        return 1;
    }
    if (e->code == K_TRACK_EDIT) {           /* TRACK EDIT: the tracker, again = pattern menu */
        if (A.screen == SCR_TRACK) tracker_pattern_menu();
        A.screen = SCR_TRACK;
        A.dirty = 1;
        return 1;
    }
    if (e->code == K_STOP && !tracker_stop())  /* stops the tracker; already stopped: */
        engine_fade_all();                       /* silence what still sounds.  Not consumed */
    if (e->code == K_HOME) {
        A.screen = SCR_HOME;
        A.dirty = 1;
        return 1;
    }
    if (e->code == K_ASSIGN) {               /* ASSIGN: REVERB knob -> reverb / delay send */
        rev_knob_assign();
        return 1;
    }
    if (e->code == K_REVERB) {               /* REVERB: the DSP effect screen */
        fx_screen();
        A.dirty = 1;
        return 1;
    }
    return 0;
}

/* (k2.1, OPTIMIZATIONS.md §0) what the open screen shows that moves with no key: the loop draws again only when
 * this changed (it redrew every 120 ms with nothing changed).  The tracker: the step playing; home: the kit's
 * samples as they load (bg), the project's mark.  Keys set A.dirty. */
static uint32_t live_sig(void)
{
    uint32_t h = ui_sig(UI_SIG0, (uint32_t)A.screen), i;
    h = ui_sig(h, sys_storage_ok());
    if (A.screen == SCR_TRACK)
        return ui_sig(h, tracker_live());
    h = ui_sig(h, A.kit_dirty);
    h = ui_sig(h, (uint32_t)A.kit.size);
    for (i = 0; i < (uint32_t)A.kit.size; i++)
        h = ui_sig(h, (uint32_t)(uintptr_t)A.kit.s[i].smp);
    return h;
}

void app_redraw(void)
{
    gfx_clear();
    if (!sys_storage_ok()) {
        ui_title(app_name);
        gfx_printf(0, 2, "SD card not mounted");
        gfx_printf(0, 4, "MENU: system");
        lcd_flush();
        return;
    }
    led_set(LED_RECKEY, A.screen == SCR_TRACK && tracker_rec_on() ? LED_ON : LED_OFF);   /* REC = edit / record */
    if (A.screen == SCR_TRACK) tracker_draw();
    else home_draw();
    lcd_flush();
}

void app_main(void)
{
    struct panel_event e;
    int t;
    uint32_t last_draw = 0, sig = 0;

    mixspan_select();
    smp_init();
    engine_init(AUDIO_RATE);
    engine_set_clock(cpu_us);                  /* CPU guard: never more than real time */
    engine_set_kit(&A.kit);
    tracker_init();
    prefetch_select();                         /* voice prefetch by DMA (lines): always on; CHECK=1 tests it */
    bg_init();
    strm_task_start();
    cpulog_start();
    kit_defaults(&A.kit, "Kit 1");
    engine_set_running(1);
    audio_start(AUDIO_RATE, render_cb, 0);
    sys_set_pad_handler(pad_play);
    sys_add_app_item(poly_label, poly_pick);
    sys_add_app_item(import16_label, import16_toggle);
    sys_add_app_item(resample_label, app_resample_imported);
    sys_add_app_item(env_label, env_toggle);
    sys_set_shutdown_hook(app_power_off);      /* POWER / Apagar: save the project first */
    lcd_set_overlay(notice_draw);              /* app_notice over any screen */
    for (t = 0; t < DM_TRACKS; t++) {
        pot_last[t][0] = panel_pot(t, POT_VOL);
        pot_last[t][1] = panel_pot(t, POT_PAN);
        pot_last[t][2] = panel_pot(t, POT_REV);
    }
    master_last = panel_master();
    open_project();
    A.storage_gen = sys_storage_gen();
    A.dirty = 1;

    for (;;) {
        if (sys_storage_gen() != A.storage_gen) {        /* USB mode came and went */
            A.storage_gen = sys_storage_gen();
            engine_set_running(0);
            tracker_stop();
            engine_kill_all();
            if (sys_storage_ok()) {
                engine_set_running(1);
                audio_start(AUDIO_RATE, render_cb, 0);
                if (A.proj.name[0]) storage_back();     /* memory wins, unless the PC edited */
                else open_project();
            }
            A.dirty = 1;
        }
        /* redraw at most every UI_DRAW_MS: a fast jog sends many events,
         * each one used to redraw the whole screen (1.18: UI up to 40 % CPU) */
        app_where = (uint8_t)(A.screen == SCR_TRACK);
        if (uptime_ms() - last_draw >= UI_DRAW_MS) {   /* (k2.1) only what changed: a key, or live_sig() */
            uint32_t g = live_sig();
            if (A.dirty || (g != sig && uptime_ms() - last_draw >= UI_LIVE_MS)) {
                app_draws++;
                uint32_t t0 = TEST_US();
                app_redraw();
                app_draw_us += TEST_US() - t0;
                sig = g;
                A.dirty = 0;
                last_draw = uptime_ms();
            }
        }
        app_idle();
        if (!sys_get_event(&e, A.dirty ? 5 : 20))   /* faders polled at least every 20 ms */
            continue;
        app_events++;
        if (app_common_event(&e))
            continue;
        if (!sys_storage_ok())
            continue;
        A.dirty = 1;
        if (A.screen == SCR_TRACK) tracker_event(&e);
        else home_event(&e);
    }
}
