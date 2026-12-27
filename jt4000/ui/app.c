/*
 * JT-4000 on the DP-008EX: device application (screens, panel, files).
 * The synth itself is the portable core (core/); the kernel gives audio,
 * panel, LCD, SD (kfile), the panel controls (ctl), the DSP effects (fxui)
 * and the DSP library (dsplib: EMAC ladder filter, pitch, tables).
 *
 * Panel (see README.md):
 *   REC1-8     keyboard: degrees of the scale (SETTINGS: key, scale, octave)
 *   faders     F.Attack F.Decay F.Sustain F.Release | Attack Decay Sustain Release
 *   PAN 1-8    Cutoff Reso EnvAmt LFO1spd LFO1amt LFO2spd LFO2amt Portamento
 *   REV 1-8    OSC1wave OSC1param OSC1tune OSC2wave OSC2pwm OSC2tune OSC2fine Balance
 *   MASTER     output level
 *   HOME       preset screen: jog = preset, <<| |>> = octave
 *   F1-F4      OSC / LFO / VCF / VCA pages (jog = row, REC = edit, <<| |>> = -/+)
 *   METRO      ARP page (again: arp on / off)     REPEAT  arp latch on / off
 *   TRACK EDIT tracker (drum machine's, J-6 chords / phrases; again = patterns)
 *   PLAY / STOP  tracker, STOP when stopped = all notes off
 *   EQ         SETTINGS (voices, key, chord...)   REVERB  DSP effect
 *   ASSIGN     preset menu (store, rename, .syx import / export, init)
 *   UN/REDO    compare: stored preset <-> your edits
 *   MENU       system menu
 * Files: /JT4000/BANK.SYX (the 32 presets, JT-4000 SysEx), GLOBAL.BIN,
 * SEQ.BIN, FX.BIN; .syx to import / exported in /JT4000/SYX.
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "audio.h"
#include "dspfx.h"
#include "kfile.h"
#include "ctl.h"
#include "fxui.h"
#include "dsplib.h"
#include "jt.h"
#include "xeng_ui.h"
#include "jtrk.h"

const char app_name[] = "JT-4000 " JT_VERSION;

#define RATE      RATE_HZ
#define DIR       "/JT4000"
#define F_BANK    DIR "/BANK.SYX"
#define F_GLOBAL  DIR "/GLOBAL.BIN"
#define F_SEQ     DIR "/SEQ.BIN"
#define F_FX      DIR "/FX.BIN"
#define D_SYX     DIR "/SYX"
#define SAVE_MS   2000
#define DRAW_MS   40
#define LIVE_MS   120                    /* (k2.1) a value that moves by itself (the step, the voices' cap): its screen rate */

static jt_patch bank[JT_PRESETS];
static jt_patch ed;                        /* edit buffer: what plays */
static jt_patch undo_p;                    /* compare (UN/REDO) */
static int undo_ok = -1;                   /* preset the compare copy belongs to */
static struct jt_global G;
static struct jt_seq SEQ[JT_SEQS];
static struct ctl_state ctl;

enum { SCR_HOME, SCR_PAGE, SCR_ARP, SCR_TRK, SCR_SET };
static struct {
    int screen, page, edit, dirty;
    struct ui_list l;
    int glob_dirty, seq_dirty, fx_dirty;
    uint32_t changed;                      /* ms of the last unsaved change */
    uint32_t storage_gen;
    char note[24];                         /* notice line */
    uint32_t note_t;
    uint8_t pad_note[8], pads;             /* note each held pad plays, pads down */
    uint8_t pads_trk;                      /* a ported engine's pads held into TRACK EDIT */
    uint8_t last_ctl;
    uint32_t sig;                         /* (k2.1) live_sig() at the last redraw */
} U;

static void mark_glob(void) { U.glob_dirty = 1; U.changed = uptime_ms(); }

static void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void notice(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(U.note, sizeof U.note, fmt, ap);
    va_end(ap);
    U.note_t = uptime_ms();
    U.dirty = 1;
}

static int edited(void) { return memcmp(&ed, &bank[G.preset], sizeof ed) != 0; }

/* ---------------------------------------------------------------- */
/* files */
static int save_bank(void)
{
    static uint8_t b[JT_SYX_ALL_SIZE];
    int n = jt_syx_bank(bank, b);
    kf_mkdirs(DIR);
    return kf_write(F_BANK, b, (uint32_t)n);
}

static void save_rest(void)
{
    if (!sys_storage_ok()) return;
    kf_mkdirs(DIR);
    if (U.glob_dirty) {
        uint8_t b[4 + sizeof G];
        memcpy(b, "JTG1", 4);
        memcpy(b + 4, &G, sizeof G);
        if (!kf_write(F_GLOBAL, b, sizeof b)) U.glob_dirty = 0;
    }
    if (U.seq_dirty) {
        static uint8_t b[4 + sizeof SEQ];
        memcpy(b, "JTS1", 4);
        memcpy(b + 4, SEQ, sizeof SEQ);
        if (!kf_write(F_SEQ, b, sizeof b)) U.seq_dirty = 0;
    }
    if (U.fx_dirty) {
        static uint8_t b[FXUI_SNAP_MAX];
        int n = fxui_save(b, sizeof b);
        if (n && !kf_write(F_FX, b, (uint32_t)n)) U.fx_dirty = 0;
        if (!n) U.fx_dirty = 0;
    }
}

static void load_all(void)
{
    static uint8_t b[8192];               /* bank 2058 B, sequences 1060 B, FX snapshot */
    static jt_patch tmp[JT_PRESETS];
    int n;
    jt_factory(bank);
    jt_global_defaults(&G);
    for (n = 0; n < JT_SEQS; n++) jt_seq_clear(&SEQ[n]);
    if (!sys_storage_ok()) return;
    n = kf_read(F_BANK, b, sizeof b);
    if (n > 0 && jt_syx_parse(b, (uint32_t)n, tmp) == JT_PRESETS) memcpy(bank, tmp, sizeof bank);
    else if (save_bank() == 0) klog("jt: bank de fabrica escrito");
    n = kf_read(F_GLOBAL, b, sizeof b);
    if (n == 4 + (int)sizeof G && !memcmp(b, "JTG1", 4)) memcpy(&G, b + 4, sizeof G);
    jt_global_validate(&G);
    n = kf_read(F_SEQ, b, sizeof b);
    if (n == 4 + (int)sizeof SEQ && !memcmp(b, "JTS1", 4)) memcpy(SEQ, b + 4, sizeof SEQ);
    n = kf_read(F_FX, b, sizeof b);
    if (n > 0) fxui_load(b, n);
}

static void save_all(void)
{
    jtrk_save();
    U.glob_dirty = U.seq_dirty = U.fx_dirty = 1;
    save_rest();
}

/* ---------------------------------------------------------------- */
/* audio */
/* the render's load: its time over the time its frames last, per 0.2 s
 * (the kernel's own meter counts only in test builds) */
static uint32_t ld_us, ld_frames;
extern int32_t *volatile xh_auxp;              /* eng/xhost.h: the engines' third send */
static volatile uint32_t ld_pct;
uint32_t app_load_pct(void) { return ld_pct; }

static int render_cb(int32_t *lr, int32_t *send, uint32_t frames, void *ctx)
{
    uint32_t t0 = cpu_us();
    int snd = 0;                                /* (k2.1) 0: silence, nothing written (audio.h) */
    (void)ctx;
    xh_auxp = frames <= AUDIO_AUX_N ? audio_aux : 0;    /* the third send (xhost.h xh_fx_aux) */
    if (xui_engine()) {
        const struct jtrk_out *o = xui_trk_out();          /* its tracker mode: TRACK EDIT plays it */
        snd = o ? jtrk_render(o, lr, send, frames) : xui_render(lr, send, frames);
    } else if (xui_jt_ready()) snd = jtrk_render(&jtrk_jt, lr, send, frames);   /* tracker + JT engine */
    ld_us += cpu_us() - t0;                     /* (else an engine's code being loaded: silence) */
    if ((ld_frames += frames) >= RATE / 5) {    /* 0.2 s of audio = 200000 us */
        ld_pct = ld_us * 100u / (ld_frames * 10000u / (RATE / 100));   /* us x 100 / us of audio */
        ld_us = ld_frames = 0;
    }
    return snd;
}

static void load_preset(int i)
{
    i = (i + JT_PRESETS) % JT_PRESETS;
    G.preset = (uint8_t)i;
    memcpy(&ed, &bank[i], sizeof ed);
    undo_ok = -1;
    mark_glob();
    U.dirty = 1;
}

static void pad_event(const struct panel_event *e)
{
    int k = e->code - K_REC1;
    if (k < 0 || k > 7) return;
    if (xui_engine()) {                                     /* a ported engine plays */
        if (e->type == EV_PRESS) {
            U.pad_note[k] = (uint8_t)jt_pad_note(&G, k);
            U.pads |= 1u << k;
            if (U.screen == SCR_TRK && xui_trk_out()) {    /* TRACK EDIT: notes into the tracker */
                U.pads_trk |= 1u << k;
                jtrk_pad(k, U.pad_note[k], 1);
            } else xui_key(k, U.pad_note[k], 1);
        } else if (e->type == EV_RELEASE) {
            U.pads &= ~(1u << k);
            if (U.pads_trk & (1u << k)) {
                U.pads_trk &= (uint8_t)~(1u << k);
                jtrk_pad(k, U.pad_note[k], 0);
            } else xui_key(k, U.pad_note[k], 0);
        }
        return;
    }
    if (e->type == EV_PRESS) {
        int note = jt_pad_note(&G, k);
        U.pad_note[k] = (uint8_t)note;
        U.pads |= 1u << k;
        if (U.screen == SCR_TRK) jtrk_pad(k, note, 1);     /* TRACK EDIT: notes into the tracker */
        else jt_post(JC_KEY_ON, note);
        U.dirty = 1;
    } else if (e->type == EV_RELEASE) {
        U.pads &= ~(1u << k);
        jtrk_pad(k, U.pad_note[k], 0);                    /* its straight note, if it played one */
        jt_post(JC_KEY_OFF, U.pad_note[k]);
    }
}

/* ---------------------------------------------------------------- */
/* panel controls -> parameters */
static const int8_t ctl_param[CTL_N] = {
    JP_FENV_A, JP_FENV_D, JP_FENV_S, JP_FENV_R, JP_AENV_A, JP_AENV_D, JP_AENV_S, JP_AENV_R,
    JP_CUTOFF, JP_RESO, JP_FENV_AMT, JP_LFO1_SPEED, JP_LFO1_AMT, JP_LFO2_SPEED, JP_LFO2_AMT, JP_PORTA_AMT,
    JP_OSC1_WAVE, JP_OSC1_PARAM, JP_OSC1_COARSE, JP_OSC2_WAVE, JP_OSC2_PWM, JP_OSC2_COARSE, JP_OSC2_FINE, JP_BALANCE,
    -1,
};

static void controls_poll(void)
{
    uint32_t m = ctl_poll(&ctl);
    int i;
    if (!m) return;
    if (xui_engine()) {
        const char *t = xui_controls(m);
        if (m & (1u << CTL_MASTER)) { G.master = ctl_value(CTL_MASTER); mark_glob(); }
        if (t) notice("%s", t);
        U.dirty = 1;
        return;
    }
    for (i = 0; i < CTL_N; i++) {
        if (!(m & (1u << i))) continue;
        if (i == CTL_MASTER) {
            G.master = ctl_value(i);
            jt_engine_master(G.master);
            mark_glob();
            continue;
        }
        if (ctl_param[i] >= 0) {
            char v[16];
            jt_from_cc(&ed, ctl_param[i], ctl_value(i));
            jt_fmt(&ed, ctl_param[i], v, sizeof v);
            notice("%-10s %s", jt_params[ctl_param[i]].name, v);
            U.last_ctl = (uint8_t)ctl_param[i];
        }
    }
}

static void leds(void)
{
    static uint32_t last;
    int i, pos = jtrk_step(), eng = xui_engine() ? xui_pad_leds() : -1;
    if (uptime_ms() - last < 30) return;
    last = uptime_ms();
    for (i = 0; i < 8; i++)
        led_set(LED_REC1 + i, eng >= 0 ? (eng >> i & 1 ? LED_ON : LED_OFF)
                : (U.pads & (1u << i)) || (pos >= 0 && pos % 8 == i) ? LED_ON : LED_OFF);
    led_set(LED_RECKEY, xui_editing() || (U.screen == SCR_TRK && jtrk_rec_on() && (!xui_engine() || xui_trk_out()))
                        || (!xui_engine() && U.edit) ? LED_ON : LED_OFF);
    led_set(LED_UNREDO, edited() ? LED_ON : LED_OFF);
}

static void idle(void)
{
    controls_poll();
    leds();
    if (xui_engine()) {
        jtrk_target(xui_trk_out());                       /* the tracker's straight notes: the engine (or JT) */
        if (!xui_trk_out()) {
            if (jtrk_playing()) jtrk_stop();              /* out of its tracker mode: the tracker stops */
            if (U.screen == SCR_TRK) { U.screen = SCR_HOME; U.dirty = 1; }
        }
    } else jtrk_target(0);
    if (xui_trk_out() && jtrk_playing()) dspfx_set_bpm(jtrk_bpm());
    else dspfx_set_bpm(xui_bpm() ? xui_bpm() : jtrk_playing() ? jtrk_bpm() : G.bpm);   /* delay sync */
    jtrk_poll_save();
    xui_poll_save();
    if ((U.glob_dirty || U.seq_dirty || U.fx_dirty) && uptime_ms() - U.changed > SAVE_MS)
        save_rest();
    if (U.note[0] && uptime_ms() - U.note_t > 1500) {
        U.note[0] = 0;
        U.dirty = 1;
    }
}

/* ---------------------------------------------------------------- */
/* drawing helpers */
static const char *const note_nm[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

static void note_name(int n, char *b, int len)
{
    snprintf(b, len, "%s%d", note_nm[n % 12], n / 12 - 1);
}

/* text at double size: drawn in the last page, then scaled into page, page + 1 */
static void big_text(int x, int page, const char *s)
{
    uint8_t src[LCD_W];
    int c, w;
    gfx_fill(0, 56, LCD_W, 8, 0);
    w = gfx_text(0, 56, s);
    memcpy(src, lcd_fb[7], sizeof src);
    gfx_fill(0, 56, LCD_W, 8, 0);
    for (c = 0; c < w && x + 2 * c + 1 < LCD_W; c++) {
        uint16_t d = 0;
        int k;
        for (k = 0; k < 8; k++)
            if (src[c] & (1 << k)) d |= 3u << (2 * k);
        lcd_fb[page][x + 2 * c] = lcd_fb[page][x + 2 * c + 1] = (uint8_t)d;
        lcd_fb[page + 1][x + 2 * c] = lcd_fb[page + 1][x + 2 * c + 1] = (uint8_t)(d >> 8);
    }
}

static void title_bar(const char *what)
{
    char t[TEXT_COLS + 1], name[12];
    jt_name_get(&ed, name);
    snprintf(t, sizeof t, "%-4s P%02d %-9s%s", what, G.preset + 1, name, edited() ? "*" : "");
    ui_title(t);
}

/* ---------------------------------------------------------------- */
/* HOME */
static const char *const vm_nm[VM_COUNT] = { "POLY", "MONO", "UNISON" };
static const char *const sc_nm[SC_COUNT] = { "chrom", "major", "minor", "dorian", "mixo", "harm.m", "pent.M", "pent.m", "blues" };

static void home_draw(void)
{
    char name[12], t[TEXT_COLS + 1];
    struct jt_engine_stats st;
    jt_name_get(&ed, name);
    big_text(4, 2, name);
    snprintf(t, sizeof t, "JT-4000%s%s %s%d", G.arp_on ? " ARP" : "", jtrk_playing() ? " TRK" : "",
             vm_nm[G.voice_mode], G.voice_mode == VM_MONO ? 1 : G.voices);
    ui_title(t);
    gfx_printf(0, 1, "P%02d%s", G.preset + 1, edited() ? " edited" : "");
    jt_engine_stats(&st);
    gfx_printf(13, 4, "Oct%+d", G.octave);
    gfx_printf(0, 5, "%-2s %-7s %3dbpm", note_nm[G.root], sc_nm[G.scale], G.bpm);
    if (U.note[0]) gfx_printf(0, 6, "%.21s", U.note);
    else if (jtrk_playing()) gfx_printf(0, 6, "%.12s %02d/%02d", jtrk_name(), jtrk_step() + 1, jtrk_length());
    else if (G.arp_on) gfx_printf(0, 6, "ARP %s%s", G.arp_latch ? "latch " : "", jt_arp_count() ? "running" : "");
    if (st.cap < JT_MAXV && st.cap < G.voices) gfx_printf(15, 1, "CPU %d", st.cap);
    gfx_softkeys("OSC", "LFO", "VCF", "VCA");
}

static void home_event(const struct panel_event *e)
{
    if (e->type == EV_JOG && e->value) { load_preset(G.preset + e->value); return; }
    if (ui_pressed_rep(e, K_REW) && G.octave > -3) { G.octave--; mark_glob(); }
    if (ui_pressed_rep(e, K_FFWD) && G.octave < 3) { G.octave++; mark_glob(); }
}

/* ---------------------------------------------------------------- */
/* parameter pages */
static int page_rows[PG_COUNT][16], page_n[PG_COUNT];

static void pages_init(void)
{
    int i;
    for (i = 0; i < JP_COUNT; i++) {
        int pg = jt_params[i].page;
        page_rows[pg][page_n[pg]++] = i;
    }
}

static void page_item(int i, char *b, void *ctx)
{
    int id = page_rows[U.page][i];
    char v[16];
    (void)ctx;
    jt_fmt(&ed, id, v, sizeof v);
    snprintf(b, TEXT_COLS + 1, "%-10s%c%10.10s", jt_params[id].name, jt_params[id].ext ? '+' : ' ', v);
}

static void page_draw(void)
{
    static const char *const sk[PG_COUNT][2] = { { "OSC", "*OSC" }, { "LFO", "*LFO" }, { "VCF", "*VCF" }, { "VCA", "*VCA" } };
    title_bar(jt_page_name[U.page]);
    U.l.n = page_n[U.page];
    ui_list_draw(&U.l, 1, page_item, 0);
    gfx_softkeys(sk[0][U.page == 0], sk[1][U.page == 1], sk[2][U.page == 2], sk[3][U.page == 3]);
    if (U.edit) gfx_invert(122, 0, 6, 8);
}

static void page_change(int d)
{
    int id = page_rows[U.page][U.l.sel];
    jt_set(&ed, id, jt_get(&ed, id) + d);
}

static void open_page(int pg)
{
    if (U.screen == SCR_PAGE && U.page == pg) { U.edit = !U.edit; return; }
    U.screen = SCR_PAGE;
    U.page = pg;
    U.edit = 0;
    ui_list_init(&U.l, page_n[pg], 6);
}

static void page_event(const struct panel_event *e)
{
    if (ui_pressed_rep(e, K_REW)) { page_change(-1); return; }
    if (ui_pressed_rep(e, K_FFWD)) { page_change(1); return; }
    if (e->type == EV_PRESS && e->code == K_REC) { U.edit = !U.edit; return; }
    if (e->type == EV_JOG && e->value) {
        if (U.edit) page_change(e->value);
        else ui_list_move(&U.l, e->value);
    }
}

/* ---------------------------------------------------------------- */
/* settings lists (ARP, SETTINGS): rows on global fields */
static const char *const n_off[] = { "OFF", "ON" };
static const char *const n_am[AM_COUNT] = { "UP", "DOWN", "UP/DOWN", "RANDOM", "AS PLAYED" };
static const char *const n_rt[RT_COUNT] = { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
static const char *const n_sc[SC_COUNT] = { "CHROMATIC", "MAJOR", "MINOR", "DORIAN", "MIXOLYD", "HARM MIN", "PENTA MAJ", "PENTA MIN", "BLUES" };

struct srow { const char *name; void *p; uint8_t sgn; int16_t min, max; const char *const *names; const char *unit; };

#define R(n, f, lo, hi, nm, u) { n, &G.f, 0, lo, hi, nm, u }
#define RS(n, f, lo, hi, u) { n, &G.f, 1, lo, hi, 0, u }
static const struct srow arp_rows[] = {
    R("Arp", arp_on, 0, 1, n_off, 0),
    R("Mode", arp_mode, 0, AM_COUNT - 1, n_am, 0),
    R("Octaves", arp_oct, 1, 4, 0, 0),
    R("Rate", arp_rate, 0, RT_COUNT - 1, n_rt, 0),
    R("Gate", arp_gate, 5, 100, 0, "%"),
    R("Latch", arp_latch, 0, 1, n_off, 0),
    R("Tempo", bpm, 40, 240, 0, "bpm"),
    R("Swing", swing, 50, 75, 0, "%"),
};
static const struct srow set_rows[] = {
    R("Voice Mode", voice_mode, 0, VM_COUNT - 1, vm_nm, 0),
    R("Voices", voices, 1, JT_MAXV, 0, 0),
    R("Uni Detune", uni_detune, 0, 99, 0, 0),
    R("Spread", spread, 0, 99, 0, 0),
    R("Legato", legato, 0, 1, n_off, 0),
    R("Key", root, 0, 11, note_nm, 0),
    R("Scale", scale, 0, SC_COUNT - 1, n_sc, 0),
    RS("Octave", octave, -3, 3, 0),
    RS("Tune", tune, -50, 50, "ct"),
    R("Chord", chord_on, 0, 1, n_off, 0),
    R("Chord Notes", chord_n, 1, JT_CHORD_MAX, 0, 0),
    { "Chord Learn", 0, 0, 0, 0, 0, 0 },
    { "Engine", 0, 0, 0, 0, 0, 0 },
    { "CPU / Voices", 0, 0, 0, 0, 0, 0 },
};
#define NARP ((int)(sizeof arp_rows / sizeof arp_rows[0]))
#define NSET ((int)(sizeof set_rows / sizeof set_rows[0]))

static const struct srow *rows_cur(int *n)
{
    *n = U.screen == SCR_ARP ? NARP : NSET;
    return U.screen == SCR_ARP ? arp_rows : set_rows;
}

static int srow_get(const struct srow *r) { return r->sgn ? *(int8_t *)r->p : *(uint8_t *)r->p; }

static void srow_item(int i, char *b, void *ctx)
{
    int n;
    const struct srow *r = rows_cur(&n) + i;
    char v[16];
    (void)ctx;
    if (!r->p) {
        if (r->name[0] == 'E') snprintf(v, sizeof v, "%s", xui_engine_name());
        else if (r->name[0] == 'C' && r->name[1] == 'P') {
            struct jt_engine_stats st;
            jt_engine_stats(&st);
            snprintf(v, sizeof v, "%u%% %dv", (unsigned)app_load_pct(), st.voices);
        } else if (G.chord_n > 1) {
            int k, o = 0;
            for (k = 1; k < G.chord_n && o < 12; k++) o += snprintf(v + o, sizeof v - o, "%+d", G.chord[k]);
        } else snprintf(v, sizeof v, "REC");
        snprintf(b, TEXT_COLS + 1, "%-11s%10.10s", r->name, v);
        return;
    }
    if (r->names) snprintf(v, sizeof v, "%s", r->names[srow_get(r) - r->min]);
    else snprintf(v, sizeof v, r->sgn ? "%+d%s" : "%d%s", srow_get(r), r->unit ? r->unit : "");
    snprintf(b, TEXT_COLS + 1, "%-11s%10.10s", r->name, v);
}

static void chord_learn(void)
{
    struct panel_event e;
    int notes[JT_CHORD_MAX], n = 0, i;
    for (;;) {
        gfx_clear();
        ui_title("Chord Learn");
        gfx_printf(0, 2, "Press up to %d pads,", JT_CHORD_MAX);
        gfx_printf(0, 3, "lowest = the root");
        for (i = 0; i < n; i++) {
            char nm[6];
            note_name(notes[i], nm, sizeof nm);
            gfx_printf(i * 5, 5, "%s", nm);
        }
        gfx_softkeys("CANCL", "CLEAR", "", "OK");
        lcd_flush();
        while (!sys_get_event(&e, 50)) idle();
        if (e.code >= K_REC1 && e.code <= K_REC8 && e.type == EV_PRESS && n < JT_CHORD_MAX) {
            int nt = jt_pad_note(&G, e.code - K_REC1);
            jt_post(JC_NOTE_ON, nt);
            notes[n++] = nt;
        } else if (e.code >= K_REC1 && e.code <= K_REC8 && e.type == EV_RELEASE) {
            jt_post(JC_NOTE_OFF, jt_pad_note(&G, e.code - K_REC1));
        } else if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME)) return;
        else if (ui_pressed(&e, K_F2)) n = 0;
        else if (ui_pressed(&e, K_F4)) {
            int lo = 127, j;
            if (!n) return;
            for (i = 0; i < n; i++) if (notes[i] < lo) lo = notes[i];
            G.chord[0] = 0;
            G.chord_n = 1;
            for (i = 0; i < n; i++) {                        /* the root once, the rest above it */
                int d = notes[i] - lo, dup = 0;
                for (j = 0; j < G.chord_n; j++) dup |= G.chord[j] == d;
                if (!dup && G.chord_n < JT_CHORD_MAX) G.chord[G.chord_n++] = (int8_t)d;
            }
            G.chord_on = G.chord_n > 1;
            mark_glob();
            return;
        }
    }
}

static void srow_change(int d)
{
    int n, v;
    const struct srow *r = rows_cur(&n) + U.l.sel;
    if (!r->p) return;
    v = srow_get(r) + d;
    if (v < r->min) v = r->min;
    if (v > r->max) v = r->max;
    if (r->sgn) *(int8_t *)r->p = (int8_t)v;
    else *(uint8_t *)r->p = (uint8_t)v;
    if (r->p == &G.voice_mode || r->p == &G.voices) {
        jt_post(JC_ALL_OFF, 0);                           /* the voices are reassigned */
        xui_set_voices(G.voice_mode == VM_MONO ? 1 : G.voices);
    }
    mark_glob();
}

static void srow_draw(void)
{
    int n;
    rows_cur(&n);
    U.l.n = n;
    title_bar(U.screen == SCR_ARP ? "ARP" : "SET");
    ui_list_draw(&U.l, 1, srow_item, 0);
    gfx_softkeys("", "-", "+", U.edit ? "*EDIT" : "EDIT");
}

static void srow_event(const struct panel_event *e)
{
    int n;
    const struct srow *r = rows_cur(&n) + U.l.sel;
    if (ui_pressed_rep(e, K_F2) || ui_pressed_rep(e, K_REW)) { srow_change(-1); return; }
    if (ui_pressed_rep(e, K_F3) || ui_pressed_rep(e, K_FFWD)) { srow_change(1); return; }
    if (ui_pressed(e, K_F4) || (e->type == EV_PRESS && e->code == K_REC)) {
        if (!r->p && r->name[0] == 'C' && r->name[1] == 'h') chord_learn();
        else if (!r->p && r->name[0] == 'E') { if (xui_select() && xui_engine()) U.screen = SCR_HOME; }
        else U.edit = !U.edit;
        return;
    }
    if (e->type == EV_JOG && e->value) {
        if (U.edit) srow_change(e->value);
        else ui_list_move(&U.l, e->value);
    }
}

static void open_rows(int scr)
{
    int n;
    U.screen = scr;
    U.edit = 0;
    rows_cur(&n);
    ui_list_init(&U.l, n, 6);
}

/* ---------------------------------------------------------------- */
/* numeric picker (modal) */
static int pick_num(const char *title, const char *what, int v, int lo, int hi)
{
    struct panel_event e;
    for (;;) {
        gfx_clear();
        ui_title(title);
        gfx_printf(0, 2, "%s", what);
        gfx_printf(0, 4, "  < %d >", v);
        gfx_softkeys("CANCL", "-", "+", "OK");
        lcd_flush();
        while (!sys_get_event(&e, 50)) idle();
        if (e.type == EV_JOG) v += e.value;
        else if (ui_pressed_rep(&e, K_F2) || ui_pressed_rep(&e, K_REW)) v--;
        else if (ui_pressed_rep(&e, K_F3) || ui_pressed_rep(&e, K_FFWD)) v++;
        else if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME)) return -9999;
        else if (ui_pressed(&e, K_F4)) return v;
        if (v < lo) v = lo;
        if (v > hi) v = hi;
    }
}

/* ---------------------------------------------------------------- */
/* preset menu (ASSIGN) */
#define NFILES 24
#define FNLEN  40

static int file_pick(char *out)
{
    static char names[NFILES][FNLEN];
    const char *items[NFILES];
    int n, i;
    kf_mkdirs(D_SYX);
    n = kf_list(D_SYX, ".syx", names[0], NFILES, FNLEN);
    if (!n) {
        ui_message("Import", "No .syx files in", D_SYX);
        return 0;
    }
    for (i = 0; i < n; i++) items[i] = names[i];
    i = ui_menu("Import .syx", items, n, 0);
    if (i < 0) return 0;
    snprintf(out, 80, "%s/%s", D_SYX, names[i]);
    return 1;
}

static void import_syx(void)
{
    static uint8_t b[8192];
    static jt_patch tmp[JT_PRESETS];
    char path[80];
    int n, got;
    if (!file_pick(path)) return;
    n = kf_read(path, b, sizeof b);
    got = n > 0 ? jt_syx_parse(b, (uint32_t)n, tmp) : 0;
    if (got == JT_PRESETS) {
        if (!ui_confirm("Import bank", "Replace all 32", "presets?")) return;
        memcpy(bank, tmp, sizeof bank);
        save_bank();
        load_preset(G.preset);
        notice("Bank imported");
    } else if (got >= 1) {
        memcpy(&ed, &tmp[0], sizeof ed);                 /* into the edit buffer: store to keep */
        notice("Loaded: ASSIGN>Store");
    } else ui_message("Import", "Not JT-4000 data:", path + sizeof D_SYX);
}

static void export_syx(int all)
{
    static uint8_t b[JT_SYX_ALL_SIZE];
    static jt_patch tmp[JT_PRESETS];
    char path[80], name[12];
    int n, k;
    kf_mkdirs(D_SYX);
    if (all) {
        memcpy(tmp, bank, sizeof tmp);
        for (k = 0; k < JT_PRESETS; k++) jt_jt_compatible(&tmp[k]);
        n = jt_syx_bank(tmp, b);
        snprintf(path, sizeof path, "%s/BANK_JT.SYX", D_SYX);
    } else {
        tmp[0] = ed;
        jt_jt_compatible(&tmp[0]);
        n = jt_syx_one(&tmp[0], b);
        jt_name_get(&ed, name);
        for (k = 0; name[k]; k++)
            if (!((name[k] >= 'A' && name[k] <= 'Z') || (name[k] >= '0' && name[k] <= '9') || name[k] == '-')) name[k] = '_';
        snprintf(path, sizeof path, "%s/%s.SYX", D_SYX, name[0] ? name : "PRESET");
    }
    if (kf_write(path, b, (uint32_t)n) == 0) ui_message("Export", "Written:", path + sizeof DIR);
    else ui_message("Export", "Write failed", path);
}

static void preset_menu(void)
{
    static const char *const it[] = { "Store to slot", "Rename", "Revert edits", "Init patch",
                                      "Import .syx", "Export preset .syx", "Export bank .syx", "Factory bank" };
    char name[12];
    int v;
    switch (ui_menu("Preset", it, 8, 0)) {
    case 0:
        if ((v = pick_num("Store", "to preset slot", G.preset + 1, 1, JT_PRESETS)) > 0) {
            char l[22], nm[12];
            jt_name_get(&bank[v - 1], nm);
            snprintf(l, sizeof l, "over P%02d %s?", v, nm);
            if (v - 1 != G.preset && !ui_confirm("Store", "Write the edits", l)) return;
            bank[v - 1] = ed;
            G.preset = (uint8_t)(v - 1);
            mark_glob();
            if (save_bank()) notice("Store failed");
            else notice("Stored P%02d", v);
        }
        break;
    case 1:
        jt_name_get(&ed, name);
        if (ui_text_input("Name (9)", name, JT_NAME_LEN + 1)) jt_name_set(&ed, name);
        break;
    case 2: ed = bank[G.preset]; break;
    case 3: jt_init_patch(&ed); break;
    case 4: import_syx(); break;
    case 5: export_syx(0); break;
    case 6: export_syx(1); break;
    case 7:
        if (ui_confirm("Factory bank", "Replace all 32", "presets?")) {
            jt_factory(bank);
            save_bank();
            load_preset(G.preset);
        }
        break;
    }
}

/* (k2.1, OPTIMIZATIONS.md §0) what the open screen shows that moves with no key: the loop draws again only when
 * this changed (it redrew every 120 ms with nothing changed).  Keys, knobs and notices set U.dirty. */
#define SIG(v) (h = (h ^ (uint32_t)(v)) * 0x01000193u)
static uint32_t live_sig(void)
{
    uint32_t h = 0x811c9dc5u;
    if (xui_engine() && !(U.screen == SCR_TRK && xui_trk_out())) {
        if (xui_live()) SIG(uptime_ms() / LIVE_MS);
        return h;
    }
    SIG(jtrk_playing()); SIG(jtrk_step());
    if (U.screen == SCR_HOME) {
        struct jt_engine_stats st;
        jt_engine_stats(&st);
        SIG(st.cap); SIG(G.arp_on && jt_arp_count()); SIG(G.preset);
    }
    return h;
}
#undef SIG

/* ---------------------------------------------------------------- */
static void redraw(void)
{
    gfx_clear();
    if (xui_engine() && !(U.screen == SCR_TRK && xui_trk_out())) {
        xui_draw(U.note);
        lcd_flush();
        return;
    }
    switch (U.screen) {
    case SCR_PAGE: page_draw(); break;
    case SCR_ARP: case SCR_SET: srow_draw(); break;
    case SCR_TRK: jtrk_draw(); break;
    default: home_draw();
    }
    if (U.screen != SCR_HOME && U.note[0]) {              /* knob moves show over row 6 */
        gfx_fill(0, 48, LCD_W, 8, 0);
        gfx_printf(0, 6, "%.21s", U.note);
        gfx_line_inv(6);
    }
    lcd_flush();
}

static void fx_open(void)
{
    int k = fxui_screen(idle, pad_event);
    jt_engine_send_mode(dspfx_send_mode());
    xui_fx_changed();
    U.fx_dirty = 1;
    U.changed = uptime_ms();
    if (k == K_HOME) U.screen = SCR_HOME;
    else if (k == K_TRACK_EDIT) U.screen = SCR_TRK;
    else if (k == K_MENU) {
        jt_post(JC_ALL_OFF, 0);
        save_all();
        sys_menu();
    }
}

static void compare(void)
{
    if (edited()) {
        undo_p = ed;
        undo_ok = G.preset;
        ed = bank[G.preset];
        notice("Stored preset");
    } else if (undo_ok == G.preset) {
        ed = undo_p;
        notice("Your edits");
    }
}

/* a ported engine in its tracker mode: TRACK EDIT, PLAY / STOP drive the
 * tracker; on its screen the tracker's keys (F1-F4 too), HOME / METRO /
 * EQ back to the engine's pages; 1 = consumed */
static int trk_event(const struct panel_event *e)
{
    if (ui_pressed(e, K_TRACK_EDIT)) {
        if (U.screen == SCR_TRK) jtrk_pattern_menu();
        else U.screen = SCR_TRK;
        return 1;
    }
    if (ui_pressed(e, K_PLAY)) { jtrk_play(); return 1; }
    if (ui_pressed(e, K_STOP) && jtrk_stop()) return 1;  /* stopped: the engine's STOP (all off) */
    if (U.screen != SCR_TRK) return 0;
    if (ui_pressed(e, K_HOME) || ui_pressed(e, K_METRO) || ui_pressed(e, K_EQ)) { U.screen = SCR_HOME; return 0; }
    if (ui_pressed(e, K_STOP)) return 0;
    jtrk_event(e);
    return 1;
}

/* keys that work on every screen; 1 = consumed */
static int common_event(const struct panel_event *e)
{
    if (e->type != EV_JOG && e->code >= K_REC1 && e->code <= K_REC8) { pad_event(e); return 1; }
    if (xui_engine()) {                                     /* a ported engine: its own keys */
        if (ui_pressed(e, K_ASSIGN)) xui_menu();
        else if (ui_pressed(e, K_REVERB)) { fx_open(); if (U.screen == SCR_TRK) U.screen = SCR_HOME; }   /* the DSP effects, as everywhere */
        else if (ui_pressed(e, K_MENU)) { xui_save(); save_all(); sys_menu(); }
        else if (xui_trk_out() && trk_event(e)) ;                   /* its tracker mode: TRACK EDIT */
        else xui_event(e);
        if (!xui_engine()) { U.screen = SCR_HOME; U.edit = 0; }
        return 1;
    }
    if (e->type != EV_PRESS) return 0;
    switch (e->code) {
    case K_HOME:   U.screen = SCR_HOME; U.edit = 0; return 1;
    case K_F1: case K_F2: case K_F3: case K_F4:
        if (U.screen == SCR_HOME || U.screen == SCR_PAGE) { open_page(e->code - K_F1); return 1; }
        return 0;
    case K_METRO:
        if (U.screen == SCR_ARP) { G.arp_on = !G.arp_on; mark_glob(); }
        else open_rows(SCR_ARP);
        return 1;
    case K_EQ:     open_rows(SCR_SET); return 1;
    case K_TRACK_EDIT:                                    /* again: the pattern menu */
        if (U.screen == SCR_TRK) jtrk_pattern_menu();
        else { U.screen = SCR_TRK; U.edit = 0; }
        return 1;
    case K_REVERB: fx_open(); return 1;
    case K_ASSIGN: preset_menu(); return 1;
    case K_UNREDO: compare(); return 1;
    case K_REPEAT:
        G.arp_latch = !G.arp_latch;
        if (!G.arp_latch) jt_post(JC_ARP_CLEAR, 0);
        notice("Arp latch %s", G.arp_latch ? "ON" : "OFF");
        mark_glob();
        return 1;
    case K_PLAY:
        jtrk_play();
        return 1;
    case K_STOP:                                          /* stops the tracker; stopped: all notes off */
        if (!jtrk_stop()) jt_post(JC_ALL_OFF, 0);
        return 1;
    case K_MENU:
        jt_post(JC_ALL_OFF, 0);
        save_all();
        sys_menu();
        return 1;
    }
    return 0;
}

static void storage_back(void)
{
    audio_start(RATE, render_cb, 0);
    if (!sys_storage_ok()) return;
    save_all();                                           /* memory wins */
    save_bank();
}

static void power_off(void)
{
    jtrk_save();
    save_all();
    xui_save();
}

static void sys_pad(const struct panel_event *e) { pad_event(e); }

/* system menu entries: "Engine: X", "Polyphony: N" */
static void engine_label(char *b, int n) { snprintf(b, (size_t)n, "Engine: %s", xui_engine_name()); }
static void engine_pick(void)
{
    if (xui_select()) { U.screen = SCR_HOME; U.edit = 0; }
}

static void poly_label(char *b, int n)
{
    snprintf(b, (size_t)n, "Polyphony: %d", G.voice_mode == VM_MONO ? 1 : G.voices);
}

static void poly_pick(void)
{
    static const char *const opt[] = { "1", "2", "4", "6", "8", "10", "12", "14", "16" };
    static const uint8_t val[] = { 1, 2, 4, 6, 8, 10, 12, 14, 16 };
    int i, sel = 0, n = (int)(sizeof val / sizeof val[0]);
    for (i = 0; i < n; i++)
        if (val[i] <= G.voices) sel = i;
    i = ui_menu("Polyphony (voices)", opt, n, sel);
    if (i < 0) return;
    jt_post(JC_ALL_OFF, 0);                               /* the voices are reassigned */
    G.voices = val[i];
    if (G.voices == 1 && G.voice_mode == VM_POLY) G.voice_mode = VM_MONO;
    else if (G.voices > 1 && G.voice_mode == VM_MONO) G.voice_mode = VM_POLY;
    xui_set_voices(G.voice_mode == VM_MONO ? 1 : G.voices);   /* a ported engine's voices too (TRANCE) */
    mark_glob();
}

void app_main(void)
{
    struct panel_event e;
    uint32_t last = 0;
    xui_sram_init();                                      /* before any engine or DSP runs */
    jt_engine_init(RATE);
    jt_engine_set_clock(cpu_us);
    pages_init();
    load_all();
    jtrk_init(RATE);
    xui_set_voices(G.voice_mode == VM_MONO ? 1 : G.voices);   /* before the engine starts */
    xui_load();
    memcpy(&ed, &bank[G.preset], sizeof ed);
    jt_player_init(&G, SEQ);
    jt_engine_patch(&ed);
    ctl_sync(&ctl);
    G.master = ctl_value(CTL_MASTER);                     /* the fader where it is */
    jt_engine_master(G.master);
    jt_engine_send_mode(dspfx_send_mode());
    audio_start(RATE, render_cb, 0);
    sys_set_pad_handler(sys_pad);
    sys_set_shutdown_hook(power_off);
    sys_add_app_item(engine_label, engine_pick);
    sys_add_app_item(poly_label, poly_pick);
    U.storage_gen = sys_storage_gen();
    U.dirty = 1;
    klog("jt4000 %s", JT_VERSION);
    for (;;) {
        if (sys_storage_gen() != U.storage_gen) {        /* USB mode came and went */
            U.storage_gen = sys_storage_gen();
            storage_back();
            U.dirty = 1;
        }
        if (uptime_ms() - last >= DRAW_MS) {   /* (k2.1) only what changed: a key, or live_sig() at most every LIVE_MS */
            uint32_t g = live_sig();
            if (U.dirty || (g != U.sig && uptime_ms() - last >= LIVE_MS)) {
                redraw();
                U.sig = g;
                U.dirty = 0;
                last = uptime_ms();
            }
        }
        idle();
        if (!sys_get_event(&e, U.dirty ? 5 : 20))
            continue;
        U.dirty = 1;
        if (common_event(&e)) continue;
        switch (U.screen) {
        case SCR_PAGE: page_event(&e); break;
        case SCR_ARP: case SCR_SET: srow_event(&e); break;
        case SCR_TRK: jtrk_event(&e); break;
        default: home_event(&e);
        }
    }
}
